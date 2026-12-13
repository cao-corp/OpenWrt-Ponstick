/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_asked.c — W1158 (TASKS #738 / #737 item 3): "WHAT THE OLT ASKED" (omcid_asked.h), through the real dispatcher on
 * omcid's own MIB and a fake driver:
 *
 *   t_asked_answers   every answer kind from the path that gives it: carried_out (ONU-G Get), kept (a Create of a class omcid
 *                     lacks, a Set of an absent instance — the default policy's store), as_oem (a Get of what nobody created),
 *                     refused with its reason (an ANI-G Test the handler refuses — a select other than the self test 7 —:
 *                     parameter, the result Laz's and Micallan's OLTs got; a second Create: exists; a Get of an absent software image: own_entity), the
 *                     stock ONT's reasons (the Huawei stack's Create of 350: oem_refuses; the G-010G-R's Create of 441:
 *                     oem_lacks_class), a promiscuous persona's success (as_oem), the CLI's frames never recorded
 *   t_asked_resource  a write the driver cannot fit (a Set of ME 84 whose new tagging filter has no room): refused, `driver`
 *   t_asked_after     what the OLT did after a refusal: the same again (retried — a new TCI, or the same TCI answered from the
 *                     cache), another request (moved_on), a MIB reset (reset + last_before_reset of the newest refusal only)
 *   t_asked_expects   per class: the attribute NUMBERS read and written (Get / Get current data / Set masks), Creates, Deletes,
 *                     Tests and their select bytes — never a value
 *   t_asked_bound     every bound filled: the document fits OMCID_ASKED_DOC_CAP; a full ledger gives way with its oldest
 *                     carried_out row, never a refused one (rows_dropped then); a full class table with the class seen least
 *                     lately; the record's size (printed: the memory it costs)
 *   t_asked_doc       the document: the envelope, the section == the ubus method's members, valid for status_check.py (on the
 *                     host with OMCID_STATUS_JSON: the fixture `make test-omcid-status` validates)
 *   t_asked_installed under an INSTALLED model naming classes with its own texts: every class name is omcid's own (no text
 *                     of the installed document in the document)
 */
#include "omcid_test.h"
#include "omcid_asked.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_oltreq.h"
#include "omcid_svc.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_ubusapi.h"
#include "omcid_vlan.h"
#include "omcid_rbjson.h"
#include "str/str.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CANARY "LEDGERCANARY0738"   /* status_check.py also looks for its hex */

static struct omci_ctx C;
static struct mib M;
static struct cap K;
static u16 g_tci = 0x7000;
static u32 g_fail_cmd;
static u64 g_mono = 100;

static bool mono(void *user, u64 *s)
{
	(void)user;
	*s = g_mono;
	return true;
}

static int as_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	if (g_fail_cmd && cmd == g_fail_cmd)
		return -1;   /* the driver refuses it (a GPE table full) */
	switch (cmd) {
	case OMCID_IOC_GPE_TAGGING_FILTER_CREATE:
		w[0] = 3;
		return 0;
	case OMCID_IOC_GPE_TAGGING_FILTER_DELETE:
	case OMCID_IOC_GPE_EXT_VLAN_GET:
	case OMCID_IOC_GPE_EXT_VLAN_SET:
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

static void afix(const struct omcid_persona *p)
{
	struct omcid_oltreq_hooks h;
	omcid_test_persona_set(NULL);
	omcid_test_persona_set(p);
	omcid_test_stack_set(NULL);
	mib_init(&M);
	cap_ctx(&C, &M, &K);
	K.fake = true;
	g_fail_cmd = 0;
	C.dev_issue = as_issue;
	omcid_omcc_version_set(0xa0);
	omci_tbl_clock_set(NULL);
	omcid_svc_doc_at(NULL);
	omcid_svc_init(&C);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	(void)mib_me_create(&M, 256, 0, NULL);
	(void)mib_me_create(&M, 257, 0, NULL);
	(void)mib_me_create(&M, 263, 0x8001, NULL);
	memset(&h, 0, sizeof h);
	h.mono_s = mono;
	omcid_oltreq_hooks_set(&h);
	g_mono = 100;
	omcid_asked_init(4242, NULL);
}

static void afix_done(void)
{
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(NULL);
	omcid_oltreq_hooks_set(NULL);
}

static struct omci_msg g_r;
static u8 g_rsp[OMCI_FRAME_MAX];
static u8 send_o(u8 origin, u16 tci, u8 action, u16 cls, u16 inst, const u8 *c, u32 n)
{
	u8 prev = omcid_mib_origin(&M, origin);
	int rc = xfer(&C, &M, tci, action, cls, inst, c, n, g_rsp, &g_r);
	omcid_mib_origin(&M, prev);
	return rc == 0 && g_r.content_len ? g_r.content[0] : 0xff;
}
static u8 olt(u8 action, u16 cls, u16 inst, const u8 *c, u32 n) { return send_o(OMCID_ORIGIN_OLT, g_tci++, action, cls, inst, c, n); }
static u8 olt_get(u16 cls, u16 inst, u16 mask)
{
	u8 c[2];
	set_be16(c, mask);
	return olt(OMCI_ACT_GET, cls, inst, c, 2);
}
static u8 olt_test(u16 cls, u16 inst, u8 sel)
{
	u8 c[1] = { sel };
	return olt(OMCI_ACT_TEST, cls, inst, c, 1);
}

/* the row of (cls, action, kind): NULL when none */
static const struct omcid_asked_row *row(u16 cls, u8 action, u8 kind)
{
	const struct omcid_asked_row *r;
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		if (r->cls == cls && r->action == action && r->kind == kind)
			return r;
	return NULL;
}
static const struct omcid_asked_cls *cls_of(u16 cls)
{
	const struct omcid_asked_cls *c;
	for (u32 i = 0; (c = omcid_asked_cls_at(i)) != NULL; i++)
		if (c->cls == cls)
			return c;
	return NULL;
}
static void dump_rows(const char *why)
{
	const struct omcid_asked_row *r;
	SAY("  %s:\n", why);
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		SAY("    %u/%u %s result %u why %s n %u\n", r->cls, r->action, omcid_asked_kind_name(r->kind), r->result,
		    omcid_asked_why_name(r->why) ? omcid_asked_why_name(r->why) : "-", r->n);
}

/* ------------------------------------------------------------------------------------------------ the answers */
static void t_asked_answers(void)
{
	const struct omcid_asked_row *r;
	struct omcid_asked_counts n;
	u8 c[32];
	afix(NULL);
	expect(olt_get(256, 0, 0xc000) == OMCI_MR_OK && (r = row(256, OMCI_ACT_GET, OMCID_ASK_CARRIED_OUT)) && r->n == 1 &&
	       r->result == 0 && r->why == OMCID_WHY_NONE && r->ninst == 1 && r->inst[0] == 0 && r->first_s == 100,
	       "asked answers: an ONU-G Get -> carried_out, its instance and time");
	memset(c, 0, sizeof c);
	expect(olt(OMCI_ACT_CREATE, 65000, 1, c, 4) == OMCI_MR_OK && (r = row(65000, OMCI_ACT_CREATE, OMCID_ASK_KEPT)) &&
	       r->result == 0, "asked answers: a Create of a class omcid lacks (the default policy stores it) -> kept");
	expect(olt(OMCI_ACT_SET, 65000, 1, (const u8 *)"\x80\x00\x01", 3) == OMCI_MR_OK &&
	       row(65000, OMCI_ACT_SET, OMCID_ASK_KEPT), "asked answers: a Set of the stored entity (answered from the store) -> kept");
	c[0] = 0x81; c[3] = 0x06; c[4] = 0x60;
	expect(olt(OMCI_ACT_SET, 11, 0x0102, c, 5) == OMCI_MR_OK && row(11, OMCI_ACT_SET, OMCID_ASK_KEPT),
	       "asked answers: a Set of a PPTP the module lacks -> kept (configured, never driven)");
	expect(olt_get(441, 0, 0x8000) == OMCI_MR_OK && (r = row(441, OMCI_ACT_GET, OMCID_ASK_AS_OEM)) && r->result == 0,
	       "asked answers: a Get of what nobody created -> as_oem (answered as the stock ONT's present ME)");
	/*@ Laz's and Micallan's OLTs got 3 to their ANI-G Test: the handler's answer to a select other than the self test (7) */
	expect(olt_test(263, 0x8001, 0x00) == OMCI_MR_PARAM_ERR && (r = row(263, OMCI_ACT_TEST, OMCID_ASK_REFUSED)) &&
	       r->result == OMCI_MR_PARAM_ERR && r->why == OMCID_WHY_PARAMETER && r->inst[0] == 0x8001,
	       "asked answers: an ANI-G Test the handler refuses (select 0, not the self test) -> refused, result 3, why parameter");
	expect(olt(OMCI_ACT_CREATE, 11, 0x0101, c, 0) == OMCI_MR_INSTANCE_EXISTS &&
	       (r = row(11, OMCI_ACT_CREATE, OMCID_ASK_REFUSED)) && r->why == OMCID_WHY_EXISTS,
	       "asked answers: a Create of an ME that exists -> refused, exists");
	expect(olt_get(7, 5, 0x8000) == OMCI_MR_UNKNOWN_ME_INST && (r = row(7, OMCI_ACT_GET, OMCID_ASK_REFUSED)) &&
	       r->why == OMCID_WHY_OWN_ENTITY,
	       "asked answers: a Get of a software image the module lacks -> refused, own_entity (the module's own answer)");
	/* the CLI's frames: never the OLT's */
	(void)send_o(OMCID_ORIGIN_CLI, g_tci++, OMCI_ACT_GET, 256, 0, (const u8 *)"\x80\x00", 2);
	omcid_asked_counts(&n);
	expect(n.requests == 8 && n.by_kind[OMCID_ASK_CARRIED_OUT] == 1 && n.by_kind[OMCID_ASK_KEPT] == 3 &&
	       n.by_kind[OMCID_ASK_AS_OEM] == 1 && n.by_kind[OMCID_ASK_REFUSED] == 3 && n.by_kind[OMCID_ASK_OWNER] == 0,
	       "asked answers: the totals per answer; a CLI frame is not recorded");
	if (n.requests != 8)
		dump_rows("rows");
	/*@ a MIB upload: its answers carry no result byte (the command count, then each ME's class / instance / data: ONU-G's class
	 * 0x0100 starts with 1) — every one answered is carried out (Micallan's replay had 177 "refused 1" before this rule) */
	afix(NULL);
	(void)olt(OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0);
	{
		bool high = false;
		u16 seq[2];
		for (u16 i = 0; i < 12; i++) {
			set_be16((u8 *)seq, i);
			(void)olt(OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, (const u8 *)seq, 2);
			high = high || (g_r.content_len && g_r.content[0] != 0);
		}
		expect(high && !row(2, OMCI_ACT_MIB_UPLOAD_NEXT, OMCID_ASK_REFUSED) &&
		       (r = row(2, OMCI_ACT_MIB_UPLOAD_NEXT, OMCID_ASK_CARRIED_OUT)) && r->n == 12 && r->result == 0 &&
		       row(2, OMCI_ACT_MIB_UPLOAD, OMCID_ASK_CARRIED_OUT),
		       "asked answers: a MIB upload and its 12 upload-next answers (no result byte, one starting 0x01) -> carried_out");
	}
	/* the stock ONT's reasons */
	afix(NULL);
	omcid_test_stack_set(omcid_persona_family_of("HWTC"));
	memset(c, 0, sizeof c);
	expect(olt(OMCI_ACT_CREATE, 350, 1, c, 0) == OMCI_MR_NOT_SUPPORTED && (r = row(350, OMCI_ACT_CREATE, OMCID_ASK_REFUSED)) &&
	       r->why == OMCID_WHY_OEM_REFUSES && r->result == OMCI_MR_NOT_SUPPORTED,
	       "asked answers: the Huawei stack's Create of 350 -> refused, oem_refuses (its own result 2)");
	expect(olt_get(441, 0, 0x8000) == OMCI_MR_UNKNOWN_ME && (r = row(441, OMCI_ACT_GET, OMCID_ASK_REFUSED)) &&
	       r->why == OMCID_WHY_OEM_LACKS_CLASS, "asked answers: no Huawei stack has ME 441 -> refused, oem_lacks_class");
	afix(omcid_persona_find("g010g_r"));
	expect(olt(OMCI_ACT_CREATE, 441, 1, c, 0) == OMCI_MR_UNKNOWN_ME && (r = row(441, OMCI_ACT_CREATE, OMCID_ASK_REFUSED)) &&
	       r->why == OMCID_WHY_OEM_LACKS_CLASS, "asked answers: the G-010G-R lacks ME 441 -> its Create refused, oem_lacks_class");
	/* a promiscuous persona: a refused write answered done as its OEM does */
	afix(omcid_persona_find("fgw6"));
	memset(c, 0, sizeof c);
	expect(olt(OMCI_ACT_SET, 65000, 9, (const u8 *)"\x80\x00\x01", 3) == OMCI_MR_OK &&
	       (r = row(65000, OMCI_ACT_SET, OMCID_ASK_AS_OEM)) && r->result == 0,
	       "asked answers: under the promiscuous FGW6 a refused Set answered 0 -> as_oem");
	if (!row(65000, OMCI_ACT_SET, OMCID_ASK_AS_OEM))
		dump_rows("fgw6");
	/* a strict persona: the same Create refused with omcid's own reason */
	afix(omcid_persona_find("ma5671a_own"));
	expect(olt(OMCI_ACT_CREATE, 292, 0x0101, (const u8 *)"\x00\x07", 2) == OMCI_MR_UNKNOWN_ME &&
	       (r = row(292, OMCI_ACT_CREATE, OMCID_ASK_REFUSED)) && r->why == OMCID_WHY_UNKNOWN_CLASS,
	       "asked answers: under the strict ma5671a_own a Create 292 -> refused, unknown_class (Micallan's 292 -> 4)");
	afix_done();
}
OMCID_UTEST(t_asked_answers);

/* ------------------------------------------------------------------------------------------------ resource refusal */
static void t_asked_resource(void)
{
	const struct omcid_asked_row *r;
	u8 c[26];
	afix(NULL);
	{
		u8 b[17];
		msbp_content(b, 1, 0, 0x8000, 0, 300);
		(void)olt(OMCI_ACT_CREATE, 45, 1, b, 17);
		mbpcd_content(b, 1, 1, 0x0101, 0);
		b[2] = 1;
		expect(olt(OMCI_ACT_CREATE, 47, 0x0101, b, 14) == 0, "asked resource: fixture bridge port");
	}
	memset(c, 0, sizeof c);
	set_be16(c, 100);
	c[24] = 0x10;
	c[25] = 1;
	expect(olt(OMCI_ACT_CREATE, 84, 0x0101, c, 26) == 0, "asked resource: fixture ME 84");
	memset(c, 0, sizeof c);
	c[0] = 0x40; c[2] = 0x40;
	expect(olt(OMCI_ACT_SET, 84, 0x0101, c, 3) == OMCI_MR_OK && (r = row(84, OMCI_ACT_SET, OMCID_ASK_KEPT)) && r->result == 0,
	       "asked resource: a value the class refuses on an ME it has (held by the default policy) -> kept");
	expect(olt_get(84, 0x0101, 0x4000) == OMCI_MR_OK && row(84, OMCI_ACT_GET, OMCID_ASK_KEPT) &&
	       olt_get(84, 0x0101, 0x8000) == OMCI_MR_OK && row(84, OMCI_ACT_GET, OMCID_ASK_CARRIED_OUT),
	       "asked resource: a Get naming the held attribute -> kept (the value kept is read back); another attribute -> carried_out");
	g_fail_cmd = OMCID_IOC_GPE_TAGGING_FILTER_CREATE;
	memset(c, 0, sizeof c);
	c[0] = 0x80;
	set_be16(c + 2, 200);
	expect(olt(OMCI_ACT_SET, 84, 0x0101, c, 26) != OMCI_MR_OK && (r = row(84, OMCI_ACT_SET, OMCID_ASK_REFUSED)) &&
	       r->why == OMCID_WHY_DRIVER, "asked resource: the driver has no room for the filter -> refused, driver");
	g_fail_cmd = 0;
	{
		struct omcid_asked_obs o;
		u8 w = 0;
		memset(&o, 0, sizeof o);
		o.cls = 84;
		o.action = OMCI_ACT_SET;
		o.result = OMCI_MR_PROC_ERR;
		o.own = OMCI_MR_PROC_ERR;
		o.cause = OMCID_RES_MEMORY;
		expect(omcid_asked_classify(&o, &w) == OMCID_ASK_REFUSED && w == OMCID_WHY_MEMORY,
		       "asked resource: a table that could not grow (the memory floor) -> refused, memory");
		o.cause = OMCID_RES_MIB;
		expect(omcid_asked_classify(&o, &w) == OMCID_ASK_REFUSED && w == OMCID_WHY_MIB_FULL,
		       "asked resource: no room in the MIB -> refused, mib_full");
		o.cause = OMCID_RES_NONE;
		o.result = 0xff;
		expect(omcid_asked_classify(&o, &w) == OMCID_ASK_CARRIED_OUT && w == OMCID_WHY_NONE,
		       "asked resource: no answer asked (an AR=0 download section) -> carried_out, result null");
	}
	afix_done();
}
OMCID_UTEST(t_asked_resource);

/* ------------------------------------------------------------------------------------------------ after a refusal */
static u32 g_txn;
static int tx_none(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx; (void)frame; (void)len;
	g_txn++;
	return 0;
}

static void t_asked_after(void)
{
	const struct omcid_asked_row *r;
	struct omcid_asked_counts n;
	afix(NULL);
	(void)olt_test(263, 0x8001, 0x00);
	g_mono = 200;
	(void)olt_test(263, 0x8001, 0x00);                      /* the same again: retried */
	g_mono = 300;
	(void)olt_get(256, 0, 0x8000);                           /* something else: moved on */
	/* through the core: the request, then the same frame again (its TCI): the retransmission cache answers, the ledger counts it */
	{
		u8 req[OMCI_BASELINE_LEN];
		int len = mk_req(req, g_tci++, OMCI_ACT_TEST, 263, 0x8001, (const u8 *)"\0", 1);
		omcid_retx_clear();
		expect(len == (int)OMCI_BASELINE_LEN && omcid_core_handle(&C, &M, req, (u32)len, tx_none, NULL) == 0 &&
		       g_txn == 1 && omcid_core_handle(&C, &M, req, (u32)len, tx_none, NULL) == 0 && g_txn == 2,
		       "asked after: (fixture) a Test through the core, then the same frame again from the cache");
	}
	(void)olt_test(263, 0x8001, 0x00);
	(void)olt(OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);            /* a MIB reset after it */
	r = row(263, OMCI_ACT_TEST, OMCID_ASK_REFUSED);
	omcid_asked_counts(&n);
	expect(r && r->n == 4 && r->retried == 2 && r->moved_on == 1 && r->reset == 1 && r->last_before_reset == 1 &&
	       r->first_s == 100 && r->last_s == 300, "asked after: retried (a new TCI, the cached TCI), moved on, a MIB reset, "
	       "the newest refusal before it; first / newest time");
	if (r && (r->retried != 2 || r->moved_on != 1 || r->reset != 1))
		SAY("  retried %u moved_on %u reset %u lbr %u n %u\n", r->retried, r->moved_on, r->reset, r->last_before_reset, r->n);
	expect(n.retransmitted == 1 && n.mib_resets == 1 && n.last_reset_s == 300 &&
	       row(2, OMCI_ACT_MIB_RESET, OMCID_ASK_CARRIED_OUT), "asked after: the counts (a retransmission, a MIB reset and its time)");
	(void)olt(OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);            /* no refusal since the last reset: nothing credited */
	expect(r->last_before_reset == 1 && r->reset == 1, "asked after: a MIB reset with no refusal since the previous credits none");
	afix_done();
}
OMCID_UTEST(t_asked_after);

/* ------------------------------------------------------------------------------------------------ expectations */
static void t_asked_expects(void)
{
	const struct omcid_asked_cls *c;
	u8 b[32];
	afix(NULL);
	(void)olt_get(256, 0, 0xc000);
	(void)olt_get(256, 0, 0x8000);
	set_be16(b, 0x2000);
	(void)olt(OMCI_ACT_GET_CURRENT, 256, 0, b, 2);
	memset(b, 0, sizeof b);
	b[0] = 0x81; b[3] = 0x06; b[4] = 0x60;
	(void)olt(OMCI_ACT_SET, 11, 0x0101, b, 5);
	(void)olt_test(263, 0x8001, 0x07);
	(void)olt_test(263, 0x8001, 0x07);
	(void)olt_test(263, 0x8001, 0x00);
	(void)olt(OMCI_ACT_CREATE, 65000, 1, b, 4);
	(void)olt(OMCI_ACT_DELETE, 65000, 1, NULL, 0);
	(void)olt(OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);
	c = cls_of(256);
	expect(c && c->read[0] == 2 && c->read[1] == 1 && c->read[2] == 1 && c->read[3] == 0 && c->written[0] == 0,
	       "asked expects: ONU-G attributes read 1 x2, 2 x1, 3 x1 (Get and Get current data masks)");
	c = cls_of(11);
	expect(c && c->written[0] == 1 && c->written[7] == 1 && c->written[1] == 0, "asked expects: PPTP attributes 1 and 8 written");
	c = cls_of(263);
	expect(c && c->tests == 3 && c->ntest == 2 && c->test_sel[0] == 0x07 && c->test_sel[1] == 0x00,
	       "asked expects: ANI-G tested 3 times, its two distinct selects (0x07 first)");
	c = cls_of(65000);
	expect(c && c->creates == 1 && c->deletes == 1, "asked expects: a Create and a Delete counted");
	expect(cls_of(2) == NULL, "asked expects: the MIB reset is a ledger row, not an expectation");
	afix_done();
}
OMCID_UTEST(t_asked_expects);

/*@ W1446 RU (TASKS #871, I3): asked_unknown — of a model's unknown attributes, those this line's OLT READ (Get / Get current data /
 * Get next naming them), with the count; a Set naming one is the OLT's own value and does not count; a coordinate of another form
 * and an attribute never read are left out */
static void t_asked_unknown(void)
{
	static const char *const ua[] = { "256.1", "256.4", "11.8", "263.5", "7.0.1", "bad" };
	static char out[1024];
	struct omcid_rbjson j;
	const struct omcid_rb_ops *rb;
	strbuf sb;
	u8 b[32];
	afix(NULL);
	(void)olt_get(256, 0, 0x8000);          /* 256.1 read twice */
	(void)olt_get(256, 0, 0x8000);
	memset(b, 0, sizeof b);
	b[0] = 0x01; b[3] = 0x05;               /* 11.8 written (mask 0x0100), never read */
	(void)olt(OMCI_ACT_SET, 11, 0x0101, b, 5);
	set_be16(b, 0x0800);                    /* 263.5 read once by Get current data */
	(void)olt(OMCI_ACT_GET_CURRENT, 263, 0x8001, b, 2);
	sb_init(&sb, out, sizeof out);
	sb_putc(&sb, '{');
	rb = omcid_rbjson_init(&j, &sb, false);
	omcid_asked_unknown_render(rb, ua, ARRAY_LEN(ua));
	sb_putc(&sb, '}');
	sb_putc(&sb, 0);
	expect(!sb.overflow && omcid_asked_reads(256, 1) == 2 && omcid_asked_reads(11, 8) == 0 &&
	       str_eq(out, "{\"asked_unknown\":[{\"attr\":\"256.1\",\"reads\":2},{\"attr\":\"263.5\",\"reads\":1}]}"),
	       "asked unknown: the unknown attributes the OLT read (256.1 x2, 263.5 x1); a written one (11.8), one never read (256.4) "
	       "and a coordinate that names no attribute are left out");
	if (!str_eq(out, "{\"asked_unknown\":[{\"attr\":\"256.1\",\"reads\":2},{\"attr\":\"263.5\",\"reads\":1}]}"))
		SAY("  asked unknown: %s\n", out);
	afix_done();
}
OMCID_UTEST(t_asked_unknown);

/* ------------------------------------------------------------------------------------------------ bounds */
static void t_asked_bound(void)
{
	static char doc[OMCID_ASKED_DOC_CAP];
	struct omcid_asked_obs o;
	struct omcid_asked_counts n;
	const struct omcid_asked_row *r;
	u8 content[2] = { 0xff, 0xff };
	u32 len, refused = 0;
	afix(NULL);
	SAY("  asked: the record holds %u bytes (%u rows x %u B, %u classes x %u B)\n", omcid_asked_bytes(),
	    OMCID_ASKED_ROWS, (unsigned)sizeof(struct omcid_asked_row), OMCID_ASKED_CLASSES,
	    (unsigned)sizeof(struct omcid_asked_cls));
	expect(omcid_asked_bytes() < 48u * 1024u, "asked bound: the record is under 48 KiB");
	/* every row and every class, each with every attribute read and written, 4 instances + more, 4 test selects + more */
	memset(&o, 0, sizeof o);
	o.content = content;
	o.content_len = 2;
	for (u32 i = 0; i < OMCID_ASKED_ROWS; i++) {
		o.cls = (u16)(60000u + i);
		o.action = (u8)(i & 1u ? OMCI_ACT_GET : OMCI_ACT_SET);
		o.result = o.own = (u8)(i < OMCID_ASKED_ROWS / 2u ? OMCI_MR_UNKNOWN_ME : OMCI_MR_OK);
		for (u16 k = 0; k < OMCID_ASKED_INST + 1u; k++) {
			o.inst = (u16)(0xff00u + k);
			g_mono = 1000u + i;
			omcid_asked_note(&o);
		}
	}
	for (u32 i = 0; i < OMCID_ASKED_CLASSES; i++) {
		o.cls = (u16)(60000u + i);
		o.action = OMCI_ACT_TEST;
		o.result = o.own = OMCI_MR_OK;
		for (u8 k = 0; k < OMCID_ASKED_TESTSEL + 1u; k++) {
			content[0] = (u8)(0xf0u + k);
			omcid_asked_note(&o);
		}
		content[0] = 0xff;
		o.action = OMCI_ACT_SET;
		omcid_asked_note(&o);
		o.action = OMCI_ACT_GET;
		omcid_asked_note(&o);
	}
	omcid_asked_counts(&n);
	len = omcid_asked_doc(doc, sizeof doc, 0xffffffffu, 0xffffffffu);
	SAY("  asked: every bound filled -> %u bytes of %u\n", len, (unsigned)sizeof doc);
	expect(len > 0 && doc[len - 1] == '\n', "asked bound: every bound filled, the document fits OMCID_ASKED_DOC_CAP");
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		refused += r->kind == OMCID_ASK_REFUSED;
	expect(refused == OMCID_ASKED_ROWS / 2u && n.rows_evicted > 0 && n.rows_dropped == 0,
	       "asked bound: a full ledger gives way with carried_out rows, never a refused one");
	/* now full of refused rows only: a new row is dropped, never one of them evicted */
	afix(NULL);
	o.action = OMCI_ACT_GET;
	o.result = o.own = OMCI_MR_UNKNOWN_ME;
	for (u32 i = 0; i < OMCID_ASKED_ROWS + 3u; i++) {
		o.cls = (u16)(50000u + i);
		omcid_asked_note(&o);
	}
	omcid_asked_counts(&n);
	expect(n.rows_dropped == 3 && n.rows_evicted == 0 && omcid_asked_row_at(OMCID_ASKED_ROWS - 1u) &&
	       omcid_asked_row_at(OMCID_ASKED_ROWS - 1u)->kind == OMCID_ASK_REFUSED,
	       "asked bound: a ledger full of refusals drops the new row (rows_dropped), keeps every refusal");
	expect(n.classes_dropped == OMCID_ASKED_ROWS + 3u - OMCID_ASKED_CLASSES && !cls_of(50000) &&
	       !cls_of((u16)(50000u + OMCID_ASKED_ROWS + 2u - OMCID_ASKED_CLASSES)) &&
	       cls_of((u16)(50000u + OMCID_ASKED_ROWS + 3u - OMCID_ASKED_CLASSES)) && cls_of((u16)(50000u + OMCID_ASKED_ROWS + 2u)),
	       "asked bound: a full class table gives way with the class seen least lately (the newest 96 kept)");
	afix_done();
}
OMCID_UTEST(t_asked_bound);

/* ------------------------------------------------------------------------------------------------ the document */
static void t_asked_doc(void)
{
	static char doc[OMCID_ASKED_DOC_CAP], ub[OMCID_ASKED_DOC_CAP];
	struct omcid_rbjson j;
	strbuf sb;
	const struct omcid_rb_ops *rb;
	const char *sec;
	u32 len;
	u8 c[32];
	afix(NULL);
	(void)olt(OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);
	(void)olt_get(256, 0, 0xc000);
	(void)olt_test(263, 0x8001, 0x00);
	g_mono = 160;
	(void)olt_test(263, 0x8001, 0x00);
	/* a value the OLT sent (a Create's body, a Set's bytes): kept by the store, never by the ledger (the canary) */
	memset(c, 0, sizeof c);
	memcpy(c, CANARY, sizeof CANARY - 1u);
	(void)olt(OMCI_ACT_CREATE, 65000, 1, c, sizeof CANARY - 1u);
	set_be16(c, 0x8000);
	memcpy(c + 2, CANARY, sizeof CANARY - 1u);
	(void)olt(OMCI_ACT_SET, 65000, 1, c, 2u + sizeof CANARY - 1u);
	(void)olt_get(441, 0, 0x8000);
	len = omcid_asked_doc(doc, sizeof doc, 42, 1042);
	expect(len > 0 && !strstr(doc, CANARY), "asked doc: never an attribute value (the canary the OLT wrote is not in it)");
	static const char head[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"olt_asked\",\"version\":\"omci-utils-ng omcid 1\","
				   "\"pid\":4242,\"olt_asked\":{\"since_s\":100,\"rule\":\"default\",\"persona\":null,";
	expect(len > 0 && strncmp(doc, head, sizeof head - 1u) == 0 &&
	       strstr(doc, "\"uptime_s\":42,\"updated_s\":1042}\n"), "asked doc: the envelope (omcid's uptime, then CLOCK_MONOTONIC)");
	expect(strstr(doc, "{\"class\":263,\"name\":\"ANI-G\",\"action\":\"test\",\"mt\":18,\"answer\":\"refused\",\"result\":3,"
			   "\"why\":\"parameter\",\"n\":2,\"first_s\":100,\"last_s\":160,\"instances\":[32769],\"instances_more\":false,"
			   "\"after\":{\"retried\":1,") != NULL, "asked doc: the ANI-G Test row (Laz's / Micallan's: refused 3, count, times)");
	if (!strstr(doc, "\"class\":263,\"name\":\"ANI-G\",\"action\":\"test\""))
		SAY("  %s\n", doc);
	expect(strstr(doc, "\"answer\":\"kept\"") && strstr(doc, "\"answer\":\"as_oem\"") && strstr(doc, "\"answer\":\"carried_out\"") &&
	       strstr(doc, "\"totals\":{\"carried_out\":2,\"kept\":2,\"as_oem\":1,\"refused\":2,\"owner\":0}") &&
	       strstr(doc, "\"row\":null") && !strstr(doc, "\"agent\""),
	       "asked doc: the answers, the totals, the owner's row reserved (null)");
	expect(strstr(doc, "{\"class\":256,\"name\":\"ONU-G\",\"read\":{\"1\":1,\"2\":1},\"written\":{},") &&
	       strstr(doc, "\"tests\":2,\"test_select\":[0],"), "asked doc: the expectations (attribute numbers, the test select)");
	/* the ubus method answers the same members */
	sb_init(&sb, ub, sizeof ub);
	sb_putc(&sb, '{');
	rb = omcid_rbjson_init(&j, &sb, false);
	omcid_asked_ubus(rb);
	sb_putc(&sb, '}');
	sec = strstr(doc, "\"olt_asked\":{");
	expect(!sb.overflow && sec && strncmp(sec + 12, ub, sb.len) == 0 && sec[12 + sb.len] == ',',
	       "asked doc: `ubus call omcid olt_asked` == the document's section");
#if !defined(__mips__)
	{
		const char *dir = getenv("OMCID_STATUS_JSON");
		if (dir && *dir) {
			char path[512];
			FILE *f;
			snprintf(path, sizeof path, "%s/olt_asked", dir);
			(void)mkdir(path, 0755);
			snprintf(path, sizeof path, "%s/olt_asked/olt_asked.json", dir);
			f = fopen(path, "wb");
			expect(f && fwrite(doc, 1, len, f) == len, "asked doc: written for status_check.py");
			if (f)
				fclose(f);
			snprintf(path, sizeof path, "%s/olt_asked/olt_asked.canaries", dir);
			f = fopen(path, "wb");
			if (f) {
				fputs(CANARY "\n", f);
				fclose(f);
			}
		}
	}
#endif
	afix_done();
}
OMCID_UTEST(t_asked_doc);

/* ------------------------------------------------------------------------------------------------ an installed model */
/* under an INSTALLED model (a local document, /etc/omci-ng/models/x_<name>.json, whose text is whoever made the
 * file's), the document's class names are omcid's own — the compiled model (omcid_model_find), never the classes the installed
 * document names. So olt_asked.json says nothing about where its model comes from and its names stay diagnostic: the document
 * renders no text the loader took. Planted: synthetic contact-like names on a class of the model's own (65001) and
 * on its restatement of a class omcid models (256); the positive control: the persona in force holds both texts */ /*@ W1334 part O6g; W1432 §8 */
#define AI_OWN "ZQ Contact61 zq.person61@example.invalid +00 5550161"
#define AI_RST "ZQ Contact62 zq.person62@example.invalid +00 5550162"
#define AI_DIR "ASKED_LOCAL/"
static const char AI_DOC[] = "{'format': 4, 'device': {'name': 'x_zq', 'label': 'x', 'evidence': 'provisional', "
			     "'classes': [{'class': 65001, 'name': '" AI_OWN "', 'creatable': true, "
			     "'attrs': [{'n': 1, 'size': 2, 'access': 'RW'}]}, {'class': 256, 'name': '" AI_RST "'}]}}";
static long ai_read(void *user, const char *path, char *buf, u32 cap)
{
	size_t n = sizeof AI_DOC - 1u;
	if (strncmp(path, AI_DIR, sizeof AI_DIR - 1u))
		return omcid_test_lib_read(user, path, buf, cap);
	if (strcmp(path + sizeof AI_DIR - 1u, "x_zq.json"))
		return -ENOENT;
	if (n >= cap)
		return -EFBIG;
	memcpy(buf, AI_DOC, n + 1u);
	for (char *s = buf; *s; s++)
		if (*s == '\'')
			*s = '"';
	return omcid_test_fmt4(buf, cap);
}
static long ai_list(void *user, const char *dir, char *names, u32 cap)
{
	static const char f[] = "x_zq.json";
	(void)user;
	if (strcmp(dir, AI_DIR))
		return -ENOENT;
	if (cap < sizeof f)
		return -EFBIG;
	memcpy(names, f, sizeof f);
	return (long)sizeof f;
}

static void t_asked_installed(void)
{
	static char doc[OMCID_ASKED_DOC_CAP];
	const struct omcid_library *l;
	const struct omcid_persona *p = NULL;
	bool own = false, rst = false;
	u32 len;
	u8 c[4] = { 0x80, 0x00, 0x00, 0x01 };
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(NULL, AI_DIR, ai_read, ai_list);
	for (u32 i = 0; l && i < l->n; i++)
		if (str_eq(l->p[i].name, "x_zq"))
			p = &l->p[i];
	for (u32 i = 0; p && i < p->nclasses; i++) {
		own = own || (p->classes[i].cls.class_id == 65001 && str_eq(p->classes[i].cls.name, AI_OWN));
		rst = rst || (p->classes[i].cls.class_id == 256 && str_eq(p->classes[i].cls.name, AI_RST));
	}
	expect(p && p->local && own && rst, "asked installed: the control — the installed model in force names its own class and "
					     "its restatement of ONU-G with the planted texts");
	for (u32 i = 0; !(p && own && rst) && l && i < l->nlocal; i++)
		SAY("  local %s: loaded %d %s\n", l->local[i].file, l->local[i].loaded, l->local[i].error);
	if (!p) {
		omcid_test_lib_sweep();
		return;
	}
	afix(p);
	(void)olt(OMCI_ACT_CREATE, 65001, 1, c + 2, 2);
	(void)olt(OMCI_ACT_SET, 65001, 1, c, sizeof c);
	(void)olt_get(65001, 1, 0x8000);
	(void)olt_get(256, 0, 0xc000);
	len = omcid_asked_doc(doc, sizeof doc, 42, 1042);
	expect(len > 0 && strstr(doc, "\"class\":65001,") && strstr(doc, "\"persona\":\"x_zq\""),
	       "asked installed: the OLT's requests of the model's class are recorded under the installed model");
	if (!strstr(doc, "\"class\":65001,"))
		SAY("  %s\n", doc);
	expect(len > 0 && !strstr(doc, "ZQ Contact") && !strstr(doc, "example.invalid") && !strstr(doc, "5550"),
	       "asked installed: no class name of the installed document is in olt_asked.json (asked[] and expects[])");
	expect(strstr(doc, "{\"class\":256,\"name\":\"ONU-G\",\"read\":") && strstr(doc, "{\"class\":65001,\"name\":null,\"read\":") &&
	       strstr(doc, "{\"class\":65001,\"name\":null,\"action\":\"set\""),
	       "asked installed: every name is omcid's own — ONU-G's the module's model's, the model's own class none");
	afix_done();
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_asked_installed);
