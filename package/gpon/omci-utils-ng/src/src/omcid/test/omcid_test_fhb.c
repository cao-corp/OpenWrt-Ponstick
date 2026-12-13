/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_fhb.c — W1439 part FHB: what the LENIENT default carries out that stock2 refuses — what the hardware is programmed
 * with and what the OLT reads back. Every check is named "fhb …".
 *   t_fhb_ctp_queue_carried   OMCID-FIX(ctp queue carried): an OLT's GEM port network CTP whose upstream queue pointer names no
 *                             ME 277, on a T-CONT the MIB holds, under the default policy -> carried: result 0, the CTP in the
 *                             MIB with the OLT's attribute 4 (read back as written), recorded `carried` in `not_run`, nothing
 *                             stored — and its driver requests byte-equal to those of the same Create naming the T-CONT's first
 *                             upstream queue (the queue a CTP naming the T-CONT itself gets). The same under a model's `success`
 *                             rule; under a `refuse` rule stock2's refusal (3, attribute 4), nothing in the MIB, nothing
 *                             recorded; a T-CONT the module lacks stays today's (stored, not built); a CLI frame keeps stock2's
 *                             answer.
 *   t_fhb_iw_option_kept      OMCID-FIX(iw option kept): an OLT's GEM interworking TP whose only fault is an interworking option
 *                             outside stock2's {1, 5, 6} -> carried (the OLT's value kept, recorded `carried`), its driver
 *                             requests byte-equal to option 1's on a TP whose service profile names no MAC bridge (both: the
 *                             GPIX map and the GAL loopback, no walk); a `refuse` rule keeps stock2's refusal (3, attribute 2);
 *                             a TP whose CTP is missing keeps its refusal (stored, not built). The FiberHome line's sequence
 *                             end to end: the CTP and the TP both in the MIB.
 * The template is the module's VEIP one (mibs/data_1v_8q.ini: T-CONTs 0x8000-0x8007, 8 upstream queues each from 0x8000, ONU-G
 * attribute 4 = 2; the default OMCC 0xA0 is in stock2's mask 1020, so its validate requires attribute 4 to name a queue). */
#include "omcid_test.h"
#include "omcid_persona.h"
#include "omcid_present.h"
#include "omcid_qos.h"       /* omcid_gemctp_us_queue */
#include "omcid_rbjson.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin */
#include "omcid_svc.h"       /* P4: the Service Map document */
#include "omcid_place.h"
#include <string.h>
#include <stdio.h>

/* ---- the driver stream of one request (the binding test's recorder) ---- */
static struct { bool on; u32 len; u8 buf[32 * 1024]; } g_rec;
static int (*g_fwd)(struct omci_ctx *, u32, void *, u32);
static int rec_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (g_rec.on && g_rec.len + 8u + size <= sizeof g_rec.buf) {
		memcpy(g_rec.buf + g_rec.len, &cmd, 4);
		memcpy(g_rec.buf + g_rec.len + 4, &size, 4);
		if (size && data)
			memcpy(g_rec.buf + g_rec.len + 8, data, size);
		g_rec.len += 8u + size;
	}
	return g_fwd ? g_fwd(ctx, cmd, data, size) : 0;
}

static u16 g_tci = 0x7100;
static struct omci_msg g_r;
static u8 g_rsp[OMCI_FRAME_MAX];
/* one request through the dispatcher -> its result byte (0xff none); its driver stream into out (*ol) when out */
static u8 ask(u8 act, u16 cls, u16 inst, const u8 *c, u32 clen, u8 *out, u32 *ol)
{
	struct omci_ctx *ctx = omcid_test_cli_ctx();
	int rc;
	memset(&g_rec, 0, sizeof g_rec);
	g_fwd = ctx->dev_issue;
	ctx->dev_issue = rec_issue;
	g_rec.on = true;
	rc = xfer(ctx, omcid_test_cli_mib(), g_tci++, act, cls, inst, c, clen, g_rsp, &g_r);
	g_rec.on = false;
	ctx->dev_issue = g_fwd;
	if (out && ol) {
		memcpy(out, g_rec.buf, g_rec.len);
		*ol = g_rec.len;
	}
	return rc == 0 && g_r.content_len ? g_r.content[0] : 0xffu;
}

/* a Create's content of class cls from attribute values v[n] (its set-by-create attributes, in order) */
static u32 create_content(u16 cls, const u32 *v, u8 *c)
{
	const struct me_class *k = mib_class_lookup(omcid_test_cli_mib(), cls);
	u16 sbc = dp_sbc_layout(k);
	u32 cur = 0;
	for (u8 i = 0; k && i < k->nattr; i++) {
		const struct me_attr *a = &k->attrs[i];
		if (!(sbc & omci_attr_bit(a->number)))
			continue;
		for (u8 b = 0; b < a->size; b++)
			c[cur + b] = (u8)(v[a->number] >> (8u * (a->size - 1u - b)));
		cur += a->size;
	}
	return cur;
}

/* a GEM port network CTP: port id, T-CONT, direction 3, upstream pointer, downstream queue none */
static u32 ctp(u16 port, u16 tcont, u16 us, u8 *c)
{
	u32 v[17] = { 0 };
	v[1] = port; v[2] = tcont; v[3] = 3; v[4] = us; v[7] = 0xffff;
	return create_content(268, v, c);
}

/* a GEM interworking TP: its CTP, the option, service profile / interworking TP / GAL profile pointers 0 */
static u32 iwtp(u16 ctp_inst, u8 opt, u8 *c)
{
	u32 v[17] = { 0 };
	v[1] = ctp_inst; v[2] = opt;
	return create_content(266, v, c);
}

static char g_nr[4096];
static const char *not_run(void)
{
	struct omcid_rbjson j;
	strbuf sb;
	sb_init(&sb, g_nr, sizeof g_nr);
	sb_putc(&sb, '{');
	omcid_present_not_run_render(omcid_rbjson_init(&j, &sb, false));
	sb_putc(&sb, '}');
	(void)sb_ok(&sb);
	return g_nr;
}

/* the T-CONT's first upstream queue as the MIB says (the first ME 277 whose related port names it) — the test's own reading */
static u16 first_queue(u16 tcont)
{
	struct mib *m = omcid_test_cli_mib();
	for (struct me *q = mib_me_next(m, 277, NULL); q; q = mib_me_next(m, 277, q))
		if (get_be16(q->data + 9) == tcont)
			return q->instance;
	return 0;
}

static bool env(void)
{
	if (!omcid_test_cli_env("mibs/data_1v_8q.ini")) {
		expect(false, "fhb: the module's VEIP MIB builds");
		return false;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	return true;
}

static u16 get16(u16 cls, u16 inst, u8 n)
{
	const struct me_class *k = mib_class_lookup(omcid_test_cli_mib(), cls);
	u8 c[2], size = 0;
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			size = k->attrs[i].size;
	set_be16(c, omci_attr_bit(n));
	if (!size || ask(OMCI_ACT_GET, cls, inst, c, 2, NULL, NULL) != 0 || g_r.content_len < 3u + size)
		return 0xdead;
	return size == 1 ? g_r.content[3] : get_be16(g_r.content + 3);
}

#define ABSENT_Q 0x0200u   /* an upstream queue pointer the module's MIB does not hold (a vendor's own numbering) */

static void t_fhb_ctp_queue_carried(void)
{
	static u8 io_a[8192], io_b[8192];
	static struct omcid_persona fs;
	u8 c[48];
	u32 la = 0, lb = 0, n;
	u16 fq;
	u8 a, b;
	struct me *x;
	/* A: the default policy, a CTP naming a queue the module lacks */
	if (!env())
		return;
	expect(mib_me_find(omcid_test_cli_mib(), 277, ABSENT_Q) == NULL && mib_me_find(omcid_test_cli_mib(), 262, 0x8001) != NULL &&
	       mib_me_find(omcid_test_cli_mib(), 256, 0)->data[26] == 2,
	       "fhb ctp: the fixture (no ME 277 at the pointer, T-CONT 0x8001 held, ONU-G attribute 4 = 2)");
	fq = first_queue(0x8001);
	n = ctp(0x0401, 0x8001, ABSENT_Q, c);
	a = ask(OMCI_ACT_CREATE, 268, 0x0201, c, n, io_a, &la);
	x = mib_me_find(omcid_test_cli_mib(), 268, 0x0201);
	expect(a == 0 && x && get_be16(x->data + 5) == ABSENT_Q && omcid_accept_kind(268, 0x0201, NULL) == 0 && la > 0,
	       "fhb ctp: the default policy CARRIES OUT a CTP whose upstream queue the module lacks — result 0, in the MIB with the "
	       "OLT's attribute 4, nothing stored, driver requests issued");
	expect(get16(268, 0x0201, 4) == ABSENT_Q, "fhb ctp: the OLT reads its own attribute 4 back");
	expect(strstr(not_run(), "{\"class\":268,\"instance\":513,\"attrs\":[4],\"why\":\"carried\"}") != NULL,
	       "fhb ctp: recorded `carried` in \"configured, not run as asked\"");
	if (x) {
		u16 pq = 0;
		enum omcid_usq u = omcid_gemctp_us_queue(omcid_test_cli_ctx(), omcid_test_cli_mib(), x, false, &pq);
		expect(u == OMCID_USQ_CARRIED && pq == fq && fq != 0,
		       "fhb ctp: programmed (and shown by the Service Map's read) on the T-CONT's first upstream queue");
	}
	omcid_test_cli_env_end();
	/* B: the same Create naming that queue — the driver requests must be byte-equal */
	if (!env())
		return;
	n = ctp(0x0401, 0x8001, fq, c);
	b = ask(OMCI_ACT_CREATE, 268, 0x0201, c, n, io_b, &lb);
	expect(b == 0 && la == lb && !memcmp(io_a, io_b, la),
	       "fhb ctp matters: the carried CTP's driver requests equal those of the same Create naming the T-CONT's first upstream "
	       "queue, byte for byte");
	if (la != lb || memcmp(io_a, io_b, la))
		SAY("  fhb ctp: %u / %u driver bytes\n", (unsigned)la, (unsigned)lb);
	expect(strstr(not_run(), "\"class\":268") == NULL, "fhb ctp: a CTP naming a queue the module holds records nothing");
	/* a T-CONT the module lacks: today's (the default policy stores it, nothing built) */
	n = ctp(0x0402, 0x80ff, ABSENT_Q, c);
	a = ask(OMCI_ACT_CREATE, 268, 0x0202, c, n, NULL, NULL);
	expect(a == 0 && !mib_me_find(omcid_test_cli_mib(), 268, 0x0202) && omcid_accept_kind(268, 0x0202, NULL) == 1,
	       "fhb ctp: a CTP on a T-CONT the module lacks stays as today — answered done, stored, never built");
	/* a CLI frame keeps stock2's answer */
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_CLI);
	n = ctp(0x0403, 0x8002, ABSENT_Q, c);
	a = ask(OMCI_ACT_CREATE, 268, 0x0203, c, n, NULL, NULL);
	expect(a == OMCI_MR_PARAM_ERR && !mib_me_find(omcid_test_cli_mib(), 268, 0x0203),
	       "fhb ctp: a CLI Create keeps stock2's refusal (3)");
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	/* a Set of attribute 4 to a queue the module lacks on a CTP it holds: carried the same way */
	{
		u8 s[4];
		set_be16(s, omci_attr_bit(4));
		set_be16(s + 2, ABSENT_Q);
		a = ask(OMCI_ACT_SET, 268, 0x0201, s, 4, NULL, NULL);
		x = mib_me_find(omcid_test_cli_mib(), 268, 0x0201);
		expect(a == 0 && x && get_be16(x->data + 5) == ABSENT_Q && omcid_accept_kind(268, 0x0201, NULL) == 0 &&
		       strstr(not_run(), "{\"class\":268,\"instance\":513,\"attrs\":[4],\"why\":\"carried\"}") != NULL,
		       "fhb ctp: a Set of attribute 4 to a queue the module lacks is carried too (in the MIB, nothing held, recorded)");
	}
	/* a model's `success` rule: carried */
	memset(&fs, 0, sizeof fs);
	fs.name = "fhb";
	fs.kind = OMCID_PK_MODEL;
	fs.unsupported = OMCID_UNSUP_SUCCESS;
	fs.unsupported_set = true;
	omcid_test_persona_set(&fs);
	n = ctp(0x0404, 0x8003, ABSENT_Q, c);
	a = ask(OMCI_ACT_CREATE, 268, 0x0204, c, n, NULL, NULL);
	expect(omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS && a == 0 && mib_me_find(omcid_test_cli_mib(), 268, 0x0204),
	       "fhb ctp: under a model's `success` rule the CTP is carried out too");
	/* a `refuse` rule (ma5671a_own's): stock2's refusal */
	fs.unsupported = OMCID_UNSUP_REFUSE;
	omcid_test_persona_set(&fs);
	n = ctp(0x0405, 0x8004, ABSENT_Q, c);
	a = ask(OMCI_ACT_CREATE, 268, 0x0205, c, n, NULL, NULL);
	expect(omcid_persona_unsupported() == OMCID_UNSUP_REFUSE && a == OMCI_MR_PARAM_ERR && g_r.content_len >= 3 &&
	       get_be16(g_r.content + 1) == 0x1000 && !mib_me_find(omcid_test_cli_mib(), 268, 0x0205) &&
	       strstr(not_run(), "\"instance\":517") == NULL,
	       "fhb ctp: under a `refuse` rule stock2's refusal stands — 3, attribute 4, nothing in the MIB, nothing recorded");
	omcid_test_persona_set(NULL);
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_fhb_ctp_queue_carried);

static void t_fhb_iw_option_kept(void)
{
	static u8 io_a[8192], io_b[8192];
	static struct omcid_persona fs;
	u8 c[48];
	u32 la = 0, lb = 0, n;
	u8 a, b;
	struct me *x;
	/* A: the FiberHome line's sequence — the CTP names a queue the module lacks, the TP an option outside {1, 5, 6} */
	if (!env())
		return;
	n = ctp(0x0401, 0x8001, ABSENT_Q, c);
	a = ask(OMCI_ACT_CREATE, 268, 0x0201, c, n, NULL, NULL);
	n = iwtp(0x0201, 16, c);
	b = ask(OMCI_ACT_CREATE, 266, 0x0301, c, n, io_a, &la);
	x = mib_me_find(omcid_test_cli_mib(), 266, 0x0301);
	expect(a == 0 && b == 0 && mib_me_find(omcid_test_cli_mib(), 268, 0x0201) && x && x->data[2] == 16 &&
	       omcid_accept_kind(266, 0x0301, NULL) == 0 && la > 0,
	       "fhb iw: the default policy carries out a GEM IW TP whose only fault is option 16 (outside stock2's {1, 5, 6}) — the "
	       "CTP and the TP both in the MIB, nothing stored");
	expect(get16(266, 0x0301, 2) == 16, "fhb iw: the OLT reads its own option back");
	expect(strstr(not_run(), "{\"class\":266,\"instance\":769,\"attrs\":[2],\"why\":\"carried\"}") != NULL,
	       "fhb iw: recorded `carried` in \"configured, not run as asked\"");
	omcid_test_cli_env_end();
	/* B: the same TP with option 1 (its service profile pointer names no MAC bridge): the same driver requests */
	if (!env())
		return;
	n = ctp(0x0401, 0x8001, ABSENT_Q, c);
	(void)ask(OMCI_ACT_CREATE, 268, 0x0201, c, n, NULL, NULL);
	n = iwtp(0x0201, 1, c);
	b = ask(OMCI_ACT_CREATE, 266, 0x0301, c, n, io_b, &lb);
	expect(b == 0 && la == lb && !memcmp(io_a, io_b, la),
	       "fhb iw matters: option 16's driver requests equal option 1's on a TP whose service profile names no bridge, byte for "
	       "byte (the GPIX map and the GAL loopback; no walk)");
	if (la != lb || memcmp(io_a, io_b, la))
		SAY("  fhb iw: %u / %u driver bytes\n", (unsigned)la, (unsigned)lb);
	expect(strstr(not_run(), "\"class\":266") == NULL, "fhb iw: option 1 records nothing");
	/* a TP whose CTP is missing AND whose option is outside the list: not its only fault — today's (stored, not built) */
	n = iwtp(0x02ff, 16, c);
	a = ask(OMCI_ACT_CREATE, 266, 0x0302, c, n, NULL, NULL);
	expect(a == 0 && !mib_me_find(omcid_test_cli_mib(), 266, 0x0302) && omcid_accept_kind(266, 0x0302, NULL) == 1,
	       "fhb iw: a TP naming a CTP the module lacks stays as today — answered done, stored, never built");
	/* a `refuse` rule: stock2's refusal */
	memset(&fs, 0, sizeof fs);
	fs.name = "fhb";
	fs.kind = OMCID_PK_MODEL;
	fs.unsupported = OMCID_UNSUP_REFUSE;
	fs.unsupported_set = true;
	omcid_test_persona_set(&fs);
	n = iwtp(0x0201, 16, c);
	a = ask(OMCI_ACT_CREATE, 266, 0x0303, c, n, NULL, NULL);
	expect(omcid_persona_unsupported() == OMCID_UNSUP_REFUSE && a == OMCI_MR_PARAM_ERR && g_r.content_len >= 3 &&
	       get_be16(g_r.content + 1) == 0x4000 && !mib_me_find(omcid_test_cli_mib(), 266, 0x0303),
	       "fhb iw: under a `refuse` rule stock2's refusal stands — 3, attribute 2, nothing in the MIB");
	omcid_test_persona_set(NULL);
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_fhb_iw_option_kept);

/* ---- P4: the Service Map lists what the module could not place ---- */
static char g_doc[49152];
/* the Service Map compiled now and its service `id` (its text up to the next service) -> NULL = not listed */
static const char *svc_text(const char *id)
{
	static char one[4096];
	struct omcid_intent in;
	char key[48];
	const char *p, *q;
	(void)omcid_svc_intent_parse(NULL, NULL, NULL, &in);
	(void)omcid_place_compile(omcid_test_cli_ctx(), &in, 1000);
	memset(g_doc, 0, sizeof g_doc);
	if (!omcid_svc_doc(g_doc, sizeof g_doc))
		return NULL;
	snprintf(key, sizeof key, "{\"id\":\"%s\"", id);
	if (!(p = strstr(g_doc, key)))
		return NULL;
	q = strstr(p + 1, "{\"id\":\"");
	snprintf(one, sizeof one, "%.*s", (int)(q ? (size_t)(q - p) : strlen(p)), p);
	return one;
}

static void t_fhb_service_map_lists(void)
{
	u8 c[48];
	u32 n;
	const char *s;
	if (!env())
		return;
	/* the FiberHome line's WAN: a carried CTP, a carried TP of option 16, and no bridge port */
	n = ctp(0x0401, 0x8001, ABSENT_Q, c);
	(void)ask(OMCI_ACT_CREATE, 268, 0x0201, c, n, NULL, NULL);
	n = iwtp(0x0201, 16, c);
	(void)ask(OMCI_ACT_CREATE, 266, 0x0301, c, n, NULL, NULL);
	s = svc_text("tp:0x0301");
	expect(s && strstr(s, "\"bridge\":null") && strstr(s, "\"class\":266,\"inst\":769") && strstr(s, "\"gems\":[1025]") &&
	       strstr(s, "\"role\":\"unicast\"") && strstr(s, "\"delivered\":\"no\"") && strstr(s, "\"stored\":false") &&
	       strstr(s, "\"decision\":\"not_delivered\"") && strstr(s, "\"reason\":\"no_bridge\""),
	       "fhb map: a unicast GEM IW TP on no bridge port is listed (tp:0x0301, its GEM port, not delivered, no_bridge)");
	if (!s || !strstr(s, "\"reason\":\"no_bridge\""))
		SAY("  fhb map: %s\n", s ? s : g_doc);
	/* stored by the default policy: a CTP on a T-CONT the module lacks, a TP on it, and a lone stored CTP */
	n = ctp(0x0402, 0x80ff, ABSENT_Q, c);
	(void)ask(OMCI_ACT_CREATE, 268, 0x0202, c, n, NULL, NULL);
	n = iwtp(0x0202, 1, c);
	(void)ask(OMCI_ACT_CREATE, 266, 0x0302, c, n, NULL, NULL);
	n = ctp(0x0403, 0x80fe, ABSENT_Q, c);
	(void)ask(OMCI_ACT_CREATE, 268, 0x0203, c, n, NULL, NULL);
	expect(omcid_accept_kind(268, 0x0202, NULL) == 1 && omcid_accept_kind(266, 0x0302, NULL) == 1 &&
	       omcid_accept_kind(268, 0x0203, NULL) == 1, "fhb map: the fixture (two CTPs and a TP stored by the default policy)");
	s = svc_text("tp:0x0302");
	expect(s && strstr(s, "\"class\":266,\"inst\":770") && strstr(s, "\"gems\":[1026]") && strstr(s, "\"stored\":true") &&
	       strstr(s, "\"decision\":\"stored_only\"") && strstr(s, "\"reason\":\"not_realised\"") && strstr(s, "\"delivered\":\"no\""),
	       "fhb map: a stored GEM IW TP is listed with its stored CTP's GEM port (tp:0x0302, stored_only, not_realised)");
	expect(svc_text("ctp:0x0202") == NULL, "fhb map: the stored CTP its TP names is not listed twice");
	s = svc_text("ctp:0x0203");
	expect(s && strstr(s, "\"class\":268,\"inst\":515") && strstr(s, "\"gems\":[1027]") && strstr(s, "\"stored\":true") &&
	       strstr(s, "\"reason\":\"not_realised\""),
	       "fhb map: a stored CTP no TP names is listed (ctp:0x0203, stored_only, not_realised)");
	expect(strstr(g_doc, "{\"class\":268,\"instance\":513,\"attrs\":[4],\"why\":\"carried\"}") &&
	       strstr(g_doc, "{\"class\":266,\"instance\":769,\"attrs\":[2],\"why\":\"carried\"}"),
	       "fhb map: the Service Map document carries the two `carried` lines (not_run)");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_fhb_service_map_lists);
