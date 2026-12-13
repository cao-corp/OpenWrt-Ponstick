/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_present_bound.c — THE BOUNDARY (W1440 S4b, omcid_present.h): what the OLT is answered and what the hardware is
 * programmed with when a model's QoS entities are BOUND at other ids than the engine's. Every check is named "present bound …".
 *
 * THE FIXTURE (a synthetic binding — no shipped model builds a BOUND entry yet; S4c's rule will): the module's own 8-T-CONT plan
 * (mibs/data_1g_8q_us1280_ds512.ini, no model), every engine instance of 262 / 277 / 278 bound, three of them NOT at their own id:
 *   two T-CONTs swapped (shown 0x8000 runs engine 0x8001 and the reverse); the queue block of engine T-CONT 0x8000 (engine queues
 *   0x8000-0x8007) shown at 0x8040-0x8047; the scheduler of engine T-CONT 0x8000 (engine 0xff00) shown at 0x0010; one queue
 *   (shown 0x8042) with a STATED attribute (maximum queue size, the OEM's value). The map below is the test's own: it never asks
 *   the module how to convert.
 *   equal     THE TEST THAT MATTERS: one transcript sent twice — in SHOWN ids to the bound module, in ENGINE ids (the same requests
 *             through the test's map) to an unbound one — and the driver ioctl streams are byte-equal, request for request
 *   shown     every answer the bound module gives reads shown ids: Gets of 262 / 277 / 278 / 268 (pointers), the baseline and
 *             extended MIB uploads (instances and pointer values, record by record against the unbound module's through the map)
 *   image     a Get of a stated attribute answers the shown image; a Set the engine carries out is the image's too; a Set the
 *             engine refuses is answered as the engine's path answers it and counted
 *   internal  in a bound class an engine instance no entry shows is no instance to the OLT and is never uploaded; a rebind gives
 *             it back */
#include "omcid_test.h"
#include "omcid_present.h"
#include "omcid_persona.h"   /* struct omcid_inst_idval: a row's values */
#include "omcid_ubusapi.h"   /* omcid_mib_origin */
#include "omcid_equip.h"     /* omcid_equip_test_result: the unsolicited test result */ /*@ W1440 part HV */
#include "crc32/crc32.h"
#include <string.h>
#include <stdio.h>

/* ---- the fixture's map: {class, shown, engine}; an id of 262 / 277 / 278 not listed is bound at its own id ---- */
static const struct { u16 cls, shown, engine; } g_moved[] = {
	{ 262, 0x8000, 0x8001 }, { 262, 0x8001, 0x8000 },
	{ 277, 0x8040, 0x8000 }, { 277, 0x8041, 0x8001 }, { 277, 0x8042, 0x8002 }, { 277, 0x8043, 0x8003 },
	{ 277, 0x8044, 0x8004 }, { 277, 0x8045, 0x8005 }, { 277, 0x8046, 0x8006 }, { 277, 0x8047, 0x8007 },
	{ 278, 0x0010, 0xff00 },
};
#define STATED_Q   0x8042u   /* shown queue whose attribute 2 the model states */
#define STATED_MQS 0x0123u

static bool bound_cls(u16 c) { return c == 262 || c == 277 || c == 278; }
static u16 sh2en(u16 cls, u16 id)
{
	for (u32 i = 0; i < ARRAY_LEN(g_moved); i++)
		if (g_moved[i].cls == cls && g_moved[i].shown == id)
			return g_moved[i].engine;
	for (u32 i = 0; i < ARRAY_LEN(g_moved); i++)
		if (g_moved[i].cls == cls && g_moved[i].engine == id)
			return 0xfffe;   /* (an engine id moved away: no shown entity there) */
	return id;
}
static u16 en2sh(u16 cls, u16 id)
{
	for (u32 i = 0; i < ARRAY_LEN(g_moved); i++)
		if (g_moved[i].cls == cls && g_moved[i].engine == id)
			return g_moved[i].shown;
	return id;
}

/* ---- the driver stream: every request {cmd, size, its bytes} as issued (before the fake answers) ---- */
static struct { bool on; u32 n, len; u8 buf[512 * 1024]; bool over; } g_rec;
static int (*g_fwd)(struct omci_ctx *, u32, void *, u32);
static int rec_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (g_rec.on) {
		u32 need = 8u + size;
		if (g_rec.len + need > sizeof g_rec.buf) {
			g_rec.over = true;
		} else {
			memcpy(g_rec.buf + g_rec.len, &cmd, 4);
			memcpy(g_rec.buf + g_rec.len + 4, &size, 4);
			if (size && data)
				memcpy(g_rec.buf + g_rec.len + 8, data, size);
			g_rec.len += need;
			g_rec.n++;
		}
	}
	return g_fwd ? g_fwd(ctx, cmd, data, size) : 0;
}

/* ---- one run's answers ---- */
#define NANS 400
struct run {
	u32 n;
	u16 len[NANS];
	u8 c[NANS][OMCI_EXT_CONTENT_MAX];
	u16 inst[NANS];
	u32 ioctl_n, ioctl_len;
	u8 *ioctl;
	u32 refused;
};
static struct run g_a, g_b;
static u8 g_ioa[512 * 1024], g_iob[512 * 1024];

static u32 mk_ext(u8 *buf, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content, u16 clen)
{
	u32 crc;
	set_be16(buf, tci);
	buf[2] = (u8)(action | OMCI_MT_AR);
	buf[3] = OMCI_DEV_EXTENDED;
	set_be16(buf + 4, cls);
	set_be16(buf + 6, inst);
	set_be16(buf + 8, clen);
	if (clen)
		memcpy(buf + 10, content, clen);
	crc = crc32_aal5(buf, 10u + clen);
	buf[10 + clen] = (u8)(crc >> 24); buf[11 + clen] = (u8)(crc >> 16);
	buf[12 + clen] = (u8)(crc >> 8);  buf[13 + clen] = (u8)crc;
	return 14u + clen;
}

/* one request: its answer's content kept (index returned), -1 = none */
static int ask(struct omci_ctx *ctx, struct mib *m, struct run *o, bool ext, u8 action, u16 cls, u16 inst, const u8 *c, u32 clen)
{
	u8 req[OMCI_FRAME_MAX], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u32 len;
	int n;
	u16 tci = (u16)(0x6000u + o->n);
	if (o->n >= NANS)
		return -1;
	if (ext)
		len = mk_ext(req, tci, action, cls, inst, c, (u16)clen);
	else if ((len = (u32)mk_req(req, tci, action, cls, inst, c, clen)) != OMCI_BASELINE_LEN)
		return -1;
	n = msg_handle(ctx, m, req, len, rsp, sizeof rsp);
	if (n <= 0 || omci_parse(rsp, (u32)n, &r) != 0)
		return -1;
	o->len[o->n] = r.content_len;
	o->inst[o->n] = r.instance;
	memcpy(o->c[o->n], r.content, r.content_len);
	return (int)o->n++;
}

/* the transcript, written in SHOWN ids; `bound` = sent as is to the bound module, else every id and pointer through the map */
#define ID(c, x) (bound ? (u16)(x) : sh2en((c), (x)))
enum { T_TC_GET, T_TC_SET, T_TS_GET, T_PQ_GET, T_CTP_CREATE, T_CTP_GET, T_PQ_SET7, T_PQ_SET6, T_PQ_GET2, T_PQ_STATED, T_PQ_SET3,
       T_PQ_GET3, T_TS_SET4, T_TS_SET1, T_TS_GET1, T_CTP2_CREATE, T_CTP2_GET, T_UPLOAD };
static int g_idx[T_UPLOAD + 1];
static u32 g_up_first, g_up_n, g_upx_first, g_upx_n;

/* tm: attribute 4 names the T-CONT itself (equal to attribute 2: the engine's option-2 rule, the T-CONT's first queue) */
static u32 ctp_content(struct mib *m, bool bound, bool tm, u8 *c)
{
	const struct me_class *k = mib_class_lookup(m, 268);
	u16 sbc = dp_sbc_layout(k);
	u32 cur = 0;
	for (u8 i = 0; k && i < k->nattr; i++) {
		const struct me_attr *a = &k->attrs[i];
		u32 v = 0;
		if (!(sbc & omci_attr_bit(a->number)))
			continue;
		switch (a->number) {
		case 1: v = tm ? 0x0102 : 0x0100; break;   /* (a synthetic GEM port id) */
		case 2: v = ID(262, 0x8001); break;        /* the T-CONT shown 0x8001 = engine 0x8000 */
		case 3: v = 3; break;                      /* bidirectional */
		case 4: v = tm ? ID(262, 0x8001) : ID(277, 0x8041); break;   /* its queue shown 0x8041 = engine 0x8001; or the T-CONT */
		case 7: v = ID(277, 0x0081); break;        /* a downstream queue (at its own id) */
		default: v = 0; break;
		}
		for (u8 b = 0; b < a->size; b++)
			c[cur + b] = (u8)(v >> (8u * (a->size - 1u - b)));
		cur += a->size;
	}
	return cur;
}

static void transcript(struct omci_ctx *ctx, struct mib *m, struct run *o, bool bound)
{
	u8 c[OMCI_EXT_CONTENT_MAX];
	int k;
	/* T-CONT: Get, then its Alloc-ID (a synthetic value) */
	set_be16(c, 0xe000);
	g_idx[T_TC_GET] = ask(ctx, m, o, false, OMCI_ACT_GET, 262, ID(262, 0x8000), c, 2);
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0400);
	g_idx[T_TC_SET] = ask(ctx, m, o, false, OMCI_ACT_SET, 262, ID(262, 0x8000), c, 4);
	/* the moved scheduler's attributes 1-4 */
	set_be16(c, 0xf000);
	g_idx[T_TS_GET] = ask(ctx, m, o, false, OMCI_ACT_GET, 278, ID(278, 0x0010), c, 2);
	/* a moved queue's related port and scheduler pointer */
	set_be16(c, 0x0600);
	g_idx[T_PQ_GET] = ask(ctx, m, o, false, OMCI_ACT_GET, 277, ID(277, 0x8040), c, 2);
	/* a GEM port network CTP pointing at shown ids, then read back */
	g_idx[T_CTP_CREATE] = ask(ctx, m, o, false, OMCI_ACT_CREATE, 268, 0x0101, c, ctp_content(m, bound, false, c));
	set_be16(c, 0x5200);
	g_idx[T_CTP_GET] = ask(ctx, m, o, false, OMCI_ACT_GET, 268, 0x0101, c, 2);
	/* a queue re-pointed at the moved scheduler (attribute 7) with a weight (8); another's related port (6: its T-CONT) */
	set_be16(c, 0x0300);
	set_be16(c + 2, ID(278, 0x0010));
	c[4] = 5;
	g_idx[T_PQ_SET7] = ask(ctx, m, o, false, OMCI_ACT_SET, 277, ID(277, 0x8043), c, 5);
	set_be16(c, 0x0400);
	set_be16(c + 2, ID(262, 0x8001));
	set_be16(c + 4, 0x0004);
	g_idx[T_PQ_SET6] = ask(ctx, m, o, false, OMCI_ACT_SET, 277, ID(277, 0x8044), c, 6);
	set_be16(c, 0x0700);
	g_idx[T_PQ_GET2] = ask(ctx, m, o, false, OMCI_ACT_GET, 277, ID(277, 0x8043), c, 2);
	/* the stated attribute; a Set the engine carries out; a Set it refuses (read-only) */
	set_be16(c, 0x4000);
	g_idx[T_PQ_STATED] = ask(ctx, m, o, false, OMCI_ACT_GET, 277, ID(277, STATED_Q), c, 2);
	set_be16(c, 0x2000);
	set_be16(c + 2, 0x0200);
	g_idx[T_PQ_SET3] = ask(ctx, m, o, false, OMCI_ACT_SET, 277, ID(277, STATED_Q), c, 4);
	set_be16(c, 0x2000);
	g_idx[T_PQ_GET3] = ask(ctx, m, o, false, OMCI_ACT_GET, 277, ID(277, STATED_Q), c, 2);
	set_be16(c, 0x1000);
	c[2] = 7;
	g_idx[T_TS_SET4] = ask(ctx, m, o, false, OMCI_ACT_SET, 278, ID(278, 0x0010), c, 3);
	set_be16(c, 0x8000);
	set_be16(c + 2, ID(262, 0x8002));
	g_idx[T_TS_SET1] = ask(ctx, m, o, false, OMCI_ACT_SET, 278, ID(278, 0x0010), c, 4);
	set_be16(c, 0x8000);
	g_idx[T_TS_GET1] = ask(ctx, m, o, false, OMCI_ACT_GET, 278, ID(278, 0x0010), c, 2);
	/* a GEM port network CTP whose upstream pointer names its T-CONT (the module runs option 2: the T-CONT's first queue) */
	g_idx[T_CTP2_CREATE] = ask(ctx, m, o, false, OMCI_ACT_CREATE, 268, 0x0102, c, ctp_content(m, bound, true, c));
	set_be16(c, 0x5200);
	g_idx[T_CTP2_GET] = ask(ctx, m, o, false, OMCI_ACT_GET, 268, 0x0102, c, 2);
	/* the baseline MIB upload, every record; then the extended one */
	k = ask(ctx, m, o, false, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0);
	g_idx[T_UPLOAD] = k;
	g_up_n = k >= 0 ? get_be16(o->c[k]) : 0;
	g_up_first = o->n;
	for (u32 i = 0; i < g_up_n && i < 300u; i++) {
		set_be16(c, (u16)i);
		(void)ask(ctx, m, o, false, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2);
	}
	k = ask(ctx, m, o, true, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0);
	g_upx_n = k >= 0 ? get_be16(o->c[k]) : 0;
	g_upx_first = o->n;
	for (u32 i = 0; i < g_upx_n && i < 40u; i++) {
		set_be16(c, (u16)i);
		(void)ask(ctx, m, o, true, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2);
	}
}

static bool env_up(struct omci_ctx **ctx, struct mib **m)
{
	omcid_test_persona_set(NULL);
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return false;
	*ctx = omcid_test_cli_ctx();
	*m = omcid_test_cli_mib();
	(void)omcid_mib_origin(*m, OMCID_ORIGIN_OLT);
	return true;
}

/* every engine instance of 262 / 277 / 278 bound: at the fixture's shown id, else at its own; the stated attribute's image */
static bool bind_all(struct mib *m)
{
	static const u16 cl[3] = { 262, 277, 278 };
	/*@ the stated value as a model's row states it (W1440 S4c: a bound entry points at the row's values at its shown id) */
	static const u8 mqs[2] = { STATED_MQS >> 8, STATED_MQS & 0xff };
	static const struct omcid_inst_val v2 = { 2, 2, mqs };
	static const struct omcid_inst_idval row = { STATED_Q, 1, &v2 };
	bool ok = true;
	for (u32 i = 0; i < 3; i++)
		for (const struct me *e = mib_me_next(m, cl[i], NULL); e; e = mib_me_next(m, cl[i], e)) {
			u16 sh = en2sh(cl[i], e->instance);
			ok = ok && omcid_present_bind(m, cl[i], sh, e->instance, cl[i] == 277 && sh == STATED_Q ? &row : NULL) == 0;
		}
	omcid_present_seal(m);
	return ok;
}

static bool one_run(bool bound, struct run *o, u8 *iobuf)
{
	struct omci_ctx *ctx;
	struct mib *m;
	u32 r0;
	memset(o, 0, sizeof *o);
	if (!env_up(&ctx, &m))
		return false;
	if (bound && !bind_all(m)) {
		omcid_test_cli_env_end();
		return false;
	}
	r0 = omcid_present_refusals();
	memset(&g_rec, 0, sizeof g_rec);
	g_fwd = ctx->dev_issue;
	ctx->dev_issue = rec_issue;
	g_rec.on = true;
	transcript(ctx, m, o, bound);
	g_rec.on = false;
	ctx->dev_issue = g_fwd;
	o->refused = omcid_present_refusals() - r0;
	o->ioctl_n = g_rec.n;
	o->ioctl_len = g_rec.len;
	o->ioctl = iobuf;
	memcpy(iobuf, g_rec.buf, g_rec.len);
	if (g_rec.over)
		o->ioctl_n = 0xffffffffu;
	omcid_test_cli_env_end();
	return true;
}

/* the value of attribute n in a Get answer (baseline) of class layout k: its bytes, NULL when not answered */
static const u8 *get_val(const struct run *o, int i, const struct me_class *k, u8 n)
{
	u16 mask;
	u32 cur = 3;
	if (i < 0 || o->len[i] < 3 || (o->c[i][0] != 0 && o->c[i][0] != 9))
		return NULL;
	mask = get_be16(o->c[i] + 1);
	for (u8 a = 1; a <= 16; a++) {
		const struct me_attr *at = NULL;
		if (!(mask & omci_attr_bit(a)))
			continue;
		for (u8 j = 0; j < k->nattr; j++)
			if (k->attrs[j].number == a)
				at = &k->attrs[j];
		if (!at)
			return NULL;
		if (a == n)
			return o->c[i] + cur;
		cur += at->size;
	}
	return NULL;
}

/* the transcript's writes on bound entities (shown ids, as written): a write the OLT was answered 0 for is what it reads of
 * the entity from then on (the shown image), whatever the engine carried out of it — the T-CONT's Alloc-ID here: the fake
 * driver refuses it, the default policy answers it done */
static const struct { u16 cls, shown; u8 attr, size; u32 v; int t; } g_wrote[] = {
	{ 262, 0x8000, 1, 2, 0x0400, T_TC_SET }, { 277, 0x8043, 7, 2, 0x0010, T_PQ_SET7 }, { 277, 0x8043, 8, 1, 5, T_PQ_SET7 },
	{ 277, 0x8044, 6, 4, 0x80010004u, T_PQ_SET6 }, { 277, STATED_Q, 3, 2, 0x0200, T_PQ_SET3 }, { 278, 0x0010, 4, 1, 7, T_TS_SET4 },
};

/* THE TEST'S OWN conversion of one upload record engine -> shown (its own pointer list, its own map) */
static void expect_record(const struct me_class *k, u16 cls, u16 inst, u16 mask, u8 *v, u32 len)
{
	u32 cur = 0;
	s32 t2 = -1;   /* (268: the engine's T-CONT pointer of the record, before conversion — attribute 4 equal to it names it) */
	for (u8 n = 1, c2 = 0; cls == 268 && k && n <= 2; n++)
		for (u8 j = 0; (mask & omci_attr_bit(n)) && j < k->nattr; j++)
			if (k->attrs[j].number == n) {
				if (n == 2 && c2 + 2u <= len)
					t2 = get_be16(v + c2);
				c2 = (u8)(c2 + k->attrs[j].size);
			}
	for (u8 n = 1; k && n <= 16; n++) {
		const struct me_attr *at = NULL;
		u16 tgt = 0;
		u32 off = 0;
		if (!(mask & omci_attr_bit(n)))
			continue;
		for (u8 j = 0; j < k->nattr; j++)
			if (k->attrs[j].number == n)
				at = &k->attrs[j];
		if (!at || cur + at->size > len)
			return;
		if ((cls == 268 && n == 2) || (cls == 278 && n == 1) || (cls == 277 && n == 6 && (inst & 0x8000u)))
			tgt = 262;
		else if (cls == 268 && n == 4 && t2 >= 0 && get_be16(v + cur) == (u16)t2)
			tgt = 262;
		else if (cls == 268 && (n == 4 || n == 7))
			tgt = 277;
		else if ((cls == 277 && n == 7) || (cls == 278 && n == 2))
			tgt = 278;
		bool wrote = false;
		for (u32 q = 0; q < ARRAY_LEN(g_wrote); q++)
			if (bound_cls(cls) && g_wrote[q].cls == cls && g_wrote[q].shown == en2sh(cls, inst) && g_wrote[q].attr == n &&
			    g_idx[g_wrote[q].t] >= 0 && g_a.c[g_idx[g_wrote[q].t]][0] == OMCI_MR_OK) {
				for (u8 b = 0; b < g_wrote[q].size; b++)
					v[cur + b] = (u8)(g_wrote[q].v >> (8u * (g_wrote[q].size - 1u - b)));
				wrote = true;
			}
		if (wrote)
			;
		else if (cls == 277 && en2sh(277, inst) == STATED_Q && n == 2)
			set_be16(v + cur, STATED_MQS);   /* the stated value */
		else if (tgt && get_be16(v + cur + off) != 0 && get_be16(v + cur + off) != 0xffff)
			set_be16(v + cur + off, en2sh(tgt, get_be16(v + cur + off)));
		cur += at->size;
	}
}

/*@ the bound run's upload against the unbound run's through the test's map, AS A SET (W1440 S4c: a presented class is uploaded in
 * the OLT's order, shown ids ascending — the swapped T-CONTs and the moved queue block change places): every record of the bound
 * run equals one unused record of the unbound run converted -> mismatching records */
static struct mib *g_lay_mib;
static const struct me_class *lay_of(u16 cls) { return g_lay_mib ? mib_class_lookup(g_lay_mib, cls) : NULL; }
static u8 g_exp[400][32];
static bool g_used[400];
static u32 upload_diff(u32 *moved_seen, u32 *engine_seen)
{
	u32 bad = 0, n = g_up_n < 300u ? g_up_n : 300u;
	bool seen[ARRAY_LEN(g_moved)];
	memset(seen, 0, sizeof seen);
	memset(g_used, 0, sizeof g_used);
	for (u32 i = 0; i < n && g_up_first + i < g_b.n; i++) {
		u8 *e = g_exp[i];
		u16 cls, inst;
		memcpy(e, g_b.c[g_up_first + i], 32);
		cls = get_be16(e);
		inst = get_be16(e + 2);
		expect_record(lay_of(cls), cls, inst, get_be16(e + 4), e + 6, OMCID_MIB_COPY_VALUES);
		if (bound_cls(cls))
			set_be16(e + 2, en2sh(cls, inst));
	}
	for (u32 i = 0; i < n && g_up_first + i < g_a.n; i++) {
		const u8 *a = g_a.c[g_up_first + i];
		bool hit = false;
		for (u32 k = 0; k < n && !hit; k++)
			if (!g_used[k] && !memcmp(a, g_exp[k], 32))
				hit = g_used[k] = true;
		if (!hit) {
			if (bad < 4)
				SAY("  present bound: upload record %u has no partner (class %u instance 0x%04x)\n", (unsigned)i,
				    (unsigned)get_be16(a), (unsigned)get_be16(a + 2));
			bad++;
		}
		for (u32 q = 0; q < ARRAY_LEN(g_moved); q++) {
			if (get_be16(a) == g_moved[q].cls && get_be16(a + 2) == g_moved[q].shown && !seen[q]) {
				seen[q] = true;
				(*moved_seen)++;
			}
			if (get_be16(a) == g_moved[q].cls && get_be16(a + 2) == g_moved[q].engine && sh2en(g_moved[q].cls,
			    g_moved[q].engine) == 0xfffe)
				(*engine_seen)++;
		}
	}
	return bad;
}

/* the extended upload: its records (every message's, in order) against the unbound run's converted, as a set */
static u8 g_xa[60000], g_xe[60000];
static u32 ext_records(const struct run *o, u8 *out, u32 cap, bool convert, u32 *nrec)
{
	u32 at = 0;
	*nrec = 0;
	for (u32 i = 0; i < g_upx_n && g_upx_first + i < o->n; i++) {
		const u8 *c = o->c[g_upx_first + i];
		u32 len = o->len[g_upx_first + i], off = 0;
		while (off + 6u <= len) {
			u16 cls = get_be16(c + off), inst = get_be16(c + off + 2), mask = get_be16(c + off + 4);
			const struct me_class *k = lay_of(cls);
			u32 vl = 0;
			for (u8 n = 1; k && n <= 16; n++)
				for (u8 j = 0; (mask & omci_attr_bit(n)) && j < k->nattr; j++)
					if (k->attrs[j].number == n)
						vl += k->attrs[j].size;
			if (!k || off + 6u + vl > len || at + 2u + 6u + vl > cap)
				return 0xffffffffu;
			set_be16(out + at, (u16)(6u + vl));
			memcpy(out + at + 2, c + off, 6u + vl);
			if (convert) {
				expect_record(k, cls, inst, mask, out + at + 8, vl);
				if (bound_cls(cls))
					set_be16(out + at + 4, en2sh(cls, inst));
			}
			at += 2u + 6u + vl;
			off += 6u + vl;
			(*nrec)++;
		}
		if (off != len)
			return 0xffffffffu;
	}
	return at;
}

static u32 upload_ext_diff(void)
{
	u32 na, ne, la = ext_records(&g_a, g_xa, sizeof g_xa, false, &na), le = ext_records(&g_b, g_xe, sizeof g_xe, true, &ne);
	u32 bad = 0;
	if (la == 0xffffffffu || le == 0xffffffffu || la != le || na != ne)
		return 1u + na;
	for (u32 oa = 0; oa < la; oa += 2u + get_be16(g_xa + oa)) {
		bool hit = false;
		for (u32 oe = 0; oe < le && !hit; oe += 2u + (get_be16(g_xe + oe) & 0x7fffu))
			if (!(g_xe[oe] & 0x80u) && get_be16(g_xe + oe) == get_be16(g_xa + oa) &&
			    !memcmp(g_xe + oe + 2, g_xa + oa + 2, get_be16(g_xa + oa))) {
				g_xe[oe] |= 0x80u;   /* (used) */
				hit = true;
			}
		bad += !hit;
	}
	return bad;
}

static void t_present_bound(void)
{
	struct omci_ctx *ctx;
	struct mib *m;
	bool ok = one_run(false, &g_b, g_iob) && one_run(true, &g_a, g_ioa);
	expect(ok, "present bound equal: the fixture builds, every engine instance of 262 / 277 / 278 binds, both runs answer");
	if (!ok)
		return;
	/* THE TEST THAT MATTERS: what the hardware is programmed with */
	expect(g_a.ioctl_n != 0xffffffffu && g_a.ioctl_n > 0 && g_a.ioctl_n == g_b.ioctl_n && g_a.ioctl_len == g_b.ioctl_len &&
	       !memcmp(g_a.ioctl, g_b.ioctl, g_a.ioctl_len),
	       "present bound equal: the transcript in shown ids to the bound module issues the driver stream of the same requests in "
	       "engine ids to an unbound one, byte for byte");
	if (g_a.ioctl_n != g_b.ioctl_n || g_a.ioctl_len != g_b.ioctl_len)
		SAY("  present bound: %u / %u ioctls, %u / %u bytes\n", (unsigned)g_a.ioctl_n, (unsigned)g_b.ioctl_n,
		    (unsigned)g_a.ioctl_len, (unsigned)g_b.ioctl_len);
	expect(g_a.n == g_b.n && g_up_n > 0 && g_upx_n > 0, "present bound equal: both runs answered every request");
	/* re-build one MIB for the layouts the checks read (no request sent) */
	if (!env_up(&ctx, &m))
		return;
	g_lay_mib = m;
	{
		const struct me_class *k262 = lay_of(262), *k268 = lay_of(268), *k277 = lay_of(277), *k278 = lay_of(278);
		const u8 *v, *w;
		bool same = true;
		/* answers that carry no id are the unbound module's, byte for byte */
		static const int plain[] = { T_TC_GET, T_TC_SET, T_CTP_CREATE, T_PQ_SET7, T_PQ_SET6, T_PQ_SET3, T_TS_SET4, T_TS_SET1 };
		for (u32 i = 0; i < ARRAY_LEN(plain); i++) {
			int x = g_idx[plain[i]];
			same = same && x >= 0 && g_a.len[x] == g_b.len[x] && !memcmp(g_a.c[x], g_b.c[x], g_a.len[x]);
		}
		expect(same, "present bound shown: the answers that carry no id equal the unbound module's (Sets, the Create, Gets)");
		v = get_val(&g_a, g_idx[T_TS_GET], k278, 1);
		w = get_val(&g_b, g_idx[T_TS_GET], k278, 1);
		expect(v && w && get_be16(v) == 0x8001 && get_be16(w) == 0x8000 && g_a.inst[g_idx[T_TS_GET]] == 0x0010,
		       "present bound shown: the moved scheduler answers at its shown id, its T-CONT pointer the shown T-CONT (0x8001)");
		v = get_val(&g_a, g_idx[T_PQ_GET], k277, 6);
		w = get_val(&g_a, g_idx[T_PQ_GET], k277, 7);
		expect(v && w && get_be16(v) == 0x8001 && get_be16(v + 2) == 0 && get_be16(w) == 0x0010,
		       "present bound shown: a moved queue's related port names the shown T-CONT, its scheduler pointer the shown "
		       "scheduler");
		v = get_val(&g_a, g_idx[T_CTP_GET], k268, 2);
		w = get_val(&g_a, g_idx[T_CTP_GET], k268, 4);
		{
			const u8 *b2 = get_val(&g_b, g_idx[T_CTP_GET], k268, 2), *b4 = get_val(&g_b, g_idx[T_CTP_GET], k268, 4);
			expect(v && w && b2 && b4 && get_be16(v) == 0x8001 && get_be16(b2) == 0x8000 &&
			       get_be16(w) == en2sh(277, get_be16(b4)),
			       "present bound shown: the GEM port network CTP created at shown ids reads them back (its T-CONT and queue "
			       "pointers), the engine holding the engine ids");
		}
		{
			const u8 *a2 = get_val(&g_a, g_idx[T_CTP2_GET], k268, 2), *a4 = get_val(&g_a, g_idx[T_CTP2_GET], k268, 4);
			const u8 *b2 = get_val(&g_b, g_idx[T_CTP2_GET], k268, 2), *b4 = get_val(&g_b, g_idx[T_CTP2_GET], k268, 4);
			expect(a2 && a4 && b2 && b4 && get_be16(a2) == 0x8001 && get_be16(b2) == 0x8000 &&
			       get_be16(a4) == (get_be16(b4) == get_be16(b2) ? 0x8001 : en2sh(277, get_be16(b4))) &&
			       g_a.c[g_idx[T_CTP2_CREATE]][0] == g_b.c[g_idx[T_CTP2_CREATE]][0],
			       "present bound shown: a GEM port network CTP whose upstream pointer names its T-CONT (equal to its T-CONT "
			       "pointer) is run as the engine runs that request in engine ids, and reads back in shown ids");
		}
		v = get_val(&g_a, g_idx[T_PQ_GET2], k277, 6);
		w = get_val(&g_a, g_idx[T_PQ_GET2], k277, 7);
		expect(v && w && get_be16(v) == 0x8001 && get_be16(w) == 0x0010,
		       "present bound shown: a queue re-pointed at the shown scheduler reads it back; its related port the shown T-CONT");
		v = get_val(&g_a, g_idx[T_PQ_STATED], k277, 2);
		w = get_val(&g_b, g_idx[T_PQ_STATED], k277, 2);
		expect(v && w && get_be16(v) == STATED_MQS && get_be16(w) != STATED_MQS,
		       "present bound image: a stated attribute answers the shown image (the OEM's value), the engine keeps its own");
		v = get_val(&g_a, g_idx[T_PQ_GET3], k277, 3);
		expect(v && get_be16(v) == 0x0200, "present bound image: a Set the engine carried out reads back as written");
		v = get_val(&g_a, g_idx[T_TS_GET1], k278, 1);
		w = get_val(&g_b, g_idx[T_TS_GET1], k278, 1);
		/* two Sets the engine refuses: the T-CONT's Alloc-ID (the fake driver: 3, the default policy answers it done) and the
		 * scheduler's read-only T-CONT pointer (9, answered 9) */
		expect(g_a.refused == 2 && g_b.refused == 0 && v && w && get_be16(v) == en2sh(262, get_be16(w)) &&
		       g_a.c[g_idx[T_TS_SET1]][0] == OMCI_MR_ATTR_FAILED,
		       "present bound image: a Set the engine refuses is answered as the engine's path answers it, counted, and the OLT "
		       "reads what the engine's path holds (through the map)");
		(void)k262;
		{
			u32 moved = 0, engine = 0, bad = upload_diff(&moved, &engine);
			expect(bad == 0 && moved == ARRAY_LEN(g_moved) && engine == 0,
			       "present bound shown: the baseline MIB upload is the unbound module's through the map, record for record as a "
			       "set (the OLT's order) — every moved entity at its shown id, no engine id it was moved from");
			if (bad || moved != ARRAY_LEN(g_moved) || engine)
				SAY("  present bound: upload %u records differ, %u moved seen, %u engine ids seen\n", (unsigned)bad,
				    (unsigned)moved, (unsigned)engine);
		}
		expect(upload_ext_diff() == 0,
		       "present bound shown: the extended MIB upload's records are the unbound module's through the map (as a set)");
	}
	omcid_test_cli_env_end();
	g_lay_mib = NULL;
	omcid_present_reset();   /* (no later test meets this file's entries) */
}
OMCID_UTEST(t_present_bound);

/* a bound class shows its entries alone; a rebind gives an engine instance back */
static void t_present_bound_internal(void)
{
	struct omci_ctx *ctx;
	struct mib *m;
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u32 seen = 0, other = 0;
	if (!env_up(&ctx, &m)) {
		expect(false, "present bound internal: the plan builds");
		return;
	}
	expect(omcid_present_bind(m, 278, 0x0010, 0xff00, NULL) == 0 && omcid_present_bind(m, 278, 0x0011, 0xff00, NULL) != 0 &&
	       omcid_present_bind(m, 278, 0x0010, 0xff01, NULL) != 0 && omcid_present_bind(m, 278, 0x0012, 0x1234, NULL) != 0,
	       "present bound internal: one binding per shown id and per engine instance, onto an instance the MIB holds");
	omcid_present_seal(m);
	(void)mib_copy_ex(ctx, m);
	for (u32 i = 0; mib_copy_at(m, i); i++)
		if (mib_copy_at(m, i)->class_id == 278) {
			seen += mib_copy_at(m, i)->instance == 0x0010;
			other += mib_copy_at(m, i)->instance != 0x0010;
		}
	expect(seen >= 1 && other == 0, "present bound internal: the snapshot (W1440 S4c: the OLT's space) holds the bound scheduler alone, at its shown id");
	set_be16(c, 0x8000);
	{
		/* (the answer an id no instance stands at gets — the default policy's, here — is what an internal one gets) */
		u8 none[OMCI_EXT_CONTENT_MAX], a1[OMCI_EXT_CONTENT_MAX], a2[OMCI_EXT_CONTENT_MAX];
		u32 nl = 0, l1 = 0, l2 = 0;
		bool ok = xfer(ctx, m, 0x6100, OMCI_ACT_GET, 278, 0x7777, c, 2, rsp, &r) == 0;
		if (ok) { nl = r.content_len; memcpy(none, r.content, nl); }
		ok = ok && xfer(ctx, m, 0x6101, OMCI_ACT_GET, 278, 0xff01, c, 2, rsp, &r) == 0;
		if (ok) { l1 = r.content_len; memcpy(a1, r.content, l1); }
		ok = ok && xfer(ctx, m, 0x6102, OMCI_ACT_GET, 278, 0xff00, c, 2, rsp, &r) == 0;
		if (ok) { l2 = r.content_len; memcpy(a2, r.content, l2); }
		expect(ok && nl == l1 && nl == l2 && !memcmp(none, a1, nl) && !memcmp(none, a2, nl) && get_be16(a1 + 3) != 0x8001,
		       "present bound internal: an engine scheduler no entry shows, and the bound one's own id, answer as an id with no "
		       "instance (none of the engine's values)");
	}
	expect(omcid_present_rebind(m, 278, 0x0010, 0xff01) == 0, "present bound internal: the entry rebinds onto another engine "
	       "instance");
	omcid_present_seal(m);
	expect(xfer(ctx, m, 0x6103, OMCI_ACT_GET, 278, 0x0010, c, 2, rsp, &r) == 0 && r.content[0] == 0 &&
	       r.instance == 0x0010 && get_be16(r.content + 3) == 0x8001 &&
	       !(mib_me_find(m, 278, 0xff01)->flags & OMCI_ME_F_NO_UPLOAD) && (mib_me_find(m, 278, 0xff00)->flags & OMCI_ME_F_NO_UPLOAD),
	       "present bound internal: after the rebind the shown id answers the new engine instance (its T-CONT 0x8001), which "
	       "is uploaded again, the old one internal");
	omcid_test_cli_env_end();
	/* the next MIB build empties the table (its BOUND entries with it): the boundary does nothing again */
	expect(env_up(&ctx, &m) && !omcid_present_active() && omcid_present_count() == 0,
	       "present bound internal: a MIB build empties the table of its BOUND entries");
	omcid_test_cli_env_end();
	omcid_present_reset();   /* (no later test meets this file's entries) */
}
OMCID_UTEST(t_present_bound_internal);

/*@ W1440 §2.2 EGRESS (part HV): the unsolicited TEST RESULT goes engine -> shown as alarms and AVCs do (omcid_equip_test_result
 * calls omcid_present_rsp_out). The fixture binds the ANI-G (engine 0x8001) at a shown id of its own — no model binds an ANI-G
 * today (only 262 / 277 / 278 are bound), the primitive takes any class — and the frame the daemon would send names that shown id;
 * unbound, the engine's own */
static void t_present_bound_test_result(void)
{
	struct omci_ctx *ctx;
	struct mib *m;
	u8 frame[OMCI_FRAME_MAX];
	int n;
	if (!env_up(&ctx, &m)) {
		expect(false, "present bound test result: the plan builds");
		return;
	}
	n = omcid_equip_test_result(ctx, 263, 0x8001, 0x2222, OMCI_DEV_BASELINE, frame, sizeof frame);
	expect(n > 8 && get_be16(frame + 4) == 263 && get_be16(frame + 6) == 0x8001,
	       "present bound test result: control — unbound, the ANI-G test result names the engine's id 0x8001");
	expect(omcid_present_bind(m, 263, 0x8091, 0x8001, NULL) == 0, "present bound test result: the ANI-G bound at shown 0x8091");
	omcid_present_seal(m);
	n = omcid_equip_test_result(ctx, 263, 0x8001, 0x2223, OMCI_DEV_BASELINE, frame, sizeof frame);
	expect(n > 8 && get_be16(frame + 4) == 263 && get_be16(frame + 6) == 0x8091 && frame[8] == 1,
	       "present bound test result: bound, the unsolicited test result names the SHOWN id 0x8091 (its readings unchanged)");
	omcid_test_cli_env_end();
	omcid_present_reset();   /* (no later test meets this file's entries) */
}
OMCID_UTEST(t_present_bound_test_result);
