/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_present.c — THE PRESENTATION TABLE (W1440 S3, omcid_present.h): what the OLT is answered and what the hardware gets
 * for an instance a model's rows state at an id the module does not hold. On the SHIPPED library, the household's model
 * (ptin_ont7sfu_bl) chosen BY NAME and built as a unit builds it (omcid_test_cli_env_byname), on the module's PPTP template.
 * Every check is named "persona present …" (test/cli_mutants.py PRS):
 *   shown     the stated slot-2 card pair (0x0102), the RF card pair and RF video UNI (0x0103) are SHOWN entries, never engine
 *             MIB instances — no engine walk over class 6 meets them, so a shown card of the UNI's type can never become the UNI's
 *             card (omcid_me_uni.c circuit_pack_admin, omcid_powershed.c shed_uni); the module's ANI-side pair stands at the
 *             stated id of a PON type (0x0181), the template's 0x0180 gone
 *   answered  a Get of a shown card answers the row's plug-in type; a Set of its administrative state issues NO driver
 *             request, is answered 0 and a Get after it reads the written value; the engine's card keeps its own
 *   upload    (W1440 S3J, the join) under the household's upload plan the shown slot-2 cardholder is packed at its plan record's
 *             place by the plan's masks; the announced count is the records that follow; with no plan (the GN630V) the shown
 *             UNIs are uploaded in their class's place in instance order; the OEM's LCT 83 #0 its row does not withhold (the
 *             Leox) is uploaded once, a Set of it kept in its image with no driver request; a hidden shown instance (the
 *             F6600P's 83 #0, its row's not_uploaded) never is
 *   empty     a MIB build with no model leaves the table empty */
#include "omcid_test.h"
#include "omcid_config.h"
#include "omcid_persona.h"
#include "omcid_present.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin */
#include "omcid_rbjson.h"    /* W1446 ED3: the editor's read rendered as JSON */
#include <string.h>
#include <stdio.h>

static u32 g_ioctls;
static int (*g_fwd)(struct omci_ctx *, u32, void *, u32);
static int count_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	g_ioctls++;
	return g_fwd ? g_fwd(ctx, cmd, data, size) : 0;
}

/* a Get of one attribute of (cls, inst): its first value byte, -1 = not answered 0 with that attribute */
static int get1(struct omci_ctx *ctx, struct mib *m, u16 tci, u16 cls, u16 inst, u8 attr)
{
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u16 bit = (u16)(0x8000u >> (attr - 1u));
	c[0] = (u8)(bit >> 8);
	c[1] = (u8)bit;
	if (xfer(ctx, m, tci, OMCI_ACT_GET, cls, inst, c, 2, rsp, &r) < 0 || r.content_len < 4 || r.content[0] != 0 ||
	    get_be16(r.content + 1) != bit)
		return -1;
	return r.content[3];
}

static void t_persona_present(void)
{
	static struct omcid_cfg bc;
	const char *const by[] = { "gpon.onu.persona", "ptin_ont7sfu_bl", "gpon.onu.uni_type", "pptp", NULL };
	struct omci_ctx *ctx;
	struct mib *m;
	u8 rsp[OMCI_FRAME_MAX], set[3];
	struct omci_msg r;
	u32 walk = 0, shown6 = 0;
	bool built;
	built = omcid_test_cli_env_byname(&bc, by, NULL) && bc.prof.base && str_eq(bc.prof.base->name, "ptin_ont7sfu_bl");
	expect(built, "persona present shown: the household's model builds by name on the module's PPTP template");
	if (!built) {
		omcid_test_cli_env_byname_end();
		return;
	}
	ctx = omcid_test_cli_ctx();
	m = omcid_test_cli_mib();
	(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	{
		static const struct { u16 cls, inst; } want[] = { { 5, 0x0102 }, { 5, 0x0103 }, { 6, 0x0102 }, { 6, 0x0103 },
								  { 82, 0x0103 } };
		bool all = true;
		for (u32 i = 0; i < ARRAY_LEN(want); i++) {
			const struct omcid_present_ent *e = omcid_present_find(want[i].cls, want[i].inst);
			all = all && e && e->kind == OMCID_PRESENT_SHOWN && !mib_me_find(m, want[i].cls, want[i].inst);
		}
		expect(all, "persona present shown: the slot-2 card pair, the RF card pair and the RF video UNI are SHOWN entries, none "
		       "an engine MIB instance");
	}
	for (const struct me *p = mib_me_next(m, 6, NULL); p; p = mib_me_next(m, 6, p)) {
		walk++;
		shown6 += omcid_present_find(6, p->instance) != NULL;
	}
	/* (the harness builds without the owner's transform stage, so the UNI's pair stays at the template's 0xff01 and, not stated,
	 * is not laid: the engine's cards here are the ANI's alone — on a unit the UNI's at 0x0101 too) */
	expect(walk >= 1 && shown6 == 0 && mib_me_find(m, 6, 0x0181),
	       "persona present shown: the engine's walk over circuit packs meets no shown card — a shown card of any type never "
	       "becomes the UNI's card");
	expect(mib_me_find(m, 5, 0x0181) && mib_me_find(m, 6, 0x0181) && !mib_me_find(m, 5, 0x0180) && !mib_me_find(m, 6, 0x0180),
	       "persona present shown: the module's ANI-side card pair stands at the stated id of a PON type (0x0181), not 0x0180");
	/* THE JOIN (W1440 S3J): under the household's upload plan a shown instance is packed at its record's place, by its mask */
	{
		u32 n0102 = 0, k0101 = 0, ann;
		bool order = false, masks = true;
		(void)xfer(ctx, m, 0x5010, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
		ann = r.content_len >= 2 ? get_be16(r.content) : 0;
		for (u32 i = 0; i < m->copy_num; i++) {
			const struct mib_copy_entry *e = mib_copy_at(m, i);
			if (e->class_id == 5 && e->instance == 0x0101)
				k0101 = i + 1u;
			if (e->class_id == 5 && e->instance == 0x0102) {
				order = order || (n0102 == 0 && i == k0101);
				masks = masks && e->attr_mask == (n0102 ? 0x0e00u : 0xf000u);
				n0102++;
			}
		}
		expect(n0102 == 2 && order && masks,
		       "persona present upload: the shown slot-2 cardholder is packed at its plan record's place (after 0x0101's), "
		       "by the plan's masks 0xf000 / 0x0e00");
		expect(ann == m->copy_num && mib_copy_at(m, m->copy_num) == NULL && m->copy_num && mib_copy_at(m, m->copy_num - 1u),
		       "persona present upload: the MIB upload's announced count is the records that follow");
	}
	expect(get1(ctx, m, 0x5001, 6, 0x0102, 1) == 0x20 && get1(ctx, m, 0x5002, 5, 0x0103, 1) == 0x26,
	       "persona present answered: a Get of a shown card answers the row's plug-in type (slot 2: 32, the RF card: 38)");
	{
		int real0 = get1(ctx, m, 0x5003, 6, 0x0181, 6);
		g_fwd = ctx->dev_issue;
		ctx->dev_issue = count_issue;
		g_ioctls = 0;
		set[0] = 0x04;   /* attribute 6, administrative state */
		set[1] = 0x00;
		set[2] = 1;      /* locked */
		(void)xfer(ctx, m, 0x5004, OMCI_ACT_SET, 6, 0x0102, set, 3, rsp, &r);
		ctx->dev_issue = g_fwd;
		expect(g_ioctls == 0 && r.content_len >= 1 && r.content[0] == 0,
		       "persona present answered: a Set of a shown card's administrative state issues no driver request, answered 0");
		expect(get1(ctx, m, 0x5005, 6, 0x0102, 6) == 1 && get1(ctx, m, 0x5006, 6, 0x0181, 6) == real0,
		       "persona present answered: a Get after the Set reads the written value; the engine's card keeps its own");
		if (g_ioctls)
			SAY("  persona present: %u driver request(s) for the shown card's Set\n", (unsigned)g_ioctls);
	}
	omcid_test_cli_env_byname_end();
	/* THE JOIN without a plan: the Skyworth GN630V by name on the PPTP template — its rows' further UNIs (11 #0x0102-0x0104)
	 * are shown and uploaded in their class's place in instance order (no plan names them) */
	{
		const char *const cw[] = { "gpon.onu.persona", "cwtc_gn630v", "gpon.onu.uni_type", "pptp", NULL };
		bool ok = omcid_test_cli_env_byname(&bc, cw, NULL) && bc.prof.base && str_eq(bc.prof.base->name, "cwtc_gn630v");
		u32 prev11 = 0, seen = 0;
		bool sorted = true;
		struct mib *cm = omcid_test_cli_mib();
		if (ok) {
			(void)omcid_mib_origin(cm, OMCID_ORIGIN_OLT);
			(void)xfer(omcid_test_cli_ctx(), cm, 0x5020, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
			for (u32 i = 0; i < cm->copy_num; i++) {
				const struct mib_copy_entry *e = mib_copy_at(cm, i);
				if (e->class_id != 11)
					continue;
				sorted = sorted && e->instance >= prev11;
				prev11 = e->instance;
				seen |= e->instance >= 0x0102 && e->instance <= 0x0104 ? 1u << (e->instance - 0x0102) : 0u;
			}
		}
		expect(ok && seen == 7u && sorted && omcid_present_find(11, 0x0102) && !mib_me_find(cm, 11, 0x0102),
		       "persona present upload: with no plan the shown UNIs 11 #0x0102-0x0104 are uploaded in their class's place, "
		       "in instance order");
		omcid_test_cli_env_byname_end();
	}
	/* THE OEM'S LCT (W1441 BR, design §2.7): the Leox LXT-010S-H by name states its LCT 83 #0 without withholding it — a SHOWN entry,
	 * uploaded once (stock2's "83 never uploaded" is the rule of the module's own LCT, not the OEM's); a Set of its administrative
	 * state is kept in its image with no driver request — nothing reaches the module's management port — and the module's own
	 * 83, where the build made one, keeps its own state */
	{
		const char *const lx[] = { "gpon.onu.persona", "leox_lxt_010s_h", "gpon.onu.uni_type", "pptp", NULL };
		bool ok = omcid_test_cli_env_byname(&bc, lx, NULL) && bc.prof.base && str_eq(bc.prof.base->name, "leox_lxt_010s_h");
		const struct omcid_present_ent *e = ok ? omcid_present_find(83, 0) : NULL;
		struct mib *lm = omcid_test_cli_mib();
		struct omci_ctx *lc = omcid_test_cli_ctx();
		const struct me *own = NULL;
		u8 own0 = 0;
		u32 up = 0;
		if (e) {
			(void)omcid_mib_origin(lm, OMCID_ORIGIN_OLT);
			(void)xfer(lc, lm, 0x5040, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
			for (u32 i = 0; i < lm->copy_num; i++)
				up += mib_copy_at(lm, i)->class_id == 83 && mib_copy_at(lm, i)->instance == 0;
			own = mib_me_next(lm, 83, NULL);
			own0 = own ? own->data[0] : 0;
		}
		expect(e && e->kind == OMCID_PRESENT_SHOWN && !e->hidden && !mib_me_find(lm, 83, 0) && up == 1,
		       "persona present upload: the OEM's LCT 83 #0 its row does not withhold is a SHOWN entry, uploaded once");
		if (e) {
			g_fwd = lc->dev_issue;
			lc->dev_issue = count_issue;
			g_ioctls = 0;
			set[0] = 0x80;   /* attribute 1, administrative state */
			set[1] = 0x00;
			set[2] = 1;      /* locked */
			(void)xfer(lc, lm, 0x5041, OMCI_ACT_SET, 83, 0, set, 3, rsp, &r);
			lc->dev_issue = g_fwd;
			expect(g_ioctls == 0 && r.content_len >= 1 && r.content[0] == 0 && get1(lc, lm, 0x5042, 83, 0, 1) == 1 &&
			       (!own || own->data[0] == own0),
			       "persona present answered: a Set of the OEM's LCT's administrative state is answered 0 and kept in its image "
			       "with no driver request; the module's own LCT keeps its state");
			if (g_ioctls || r.content_len < 1 || r.content[0])
				SAY("  persona present: the shown 83's Set answered %d, %u driver request(s)\n",
				    r.content_len ? (int)r.content[0] : -1, (unsigned)g_ioctls);
		}
		omcid_test_cli_env_byname_end();
	}
	/* a HIDDEN entry is never uploaded: the ZTE F6600P by name states its LCT 83 #0 and its row withholds it (not_uploaded: the
	 * `?` of its line) — the F601 states the same */
	{
		const char *const zf[] = { "gpon.onu.persona", "zte_f6600p", "gpon.onu.uni_type", "pptp", NULL };
		bool ok = omcid_test_cli_env_byname(&bc, zf, NULL) && bc.prof.base && str_eq(bc.prof.base->name, "zte_f6600p");
		const struct omcid_present_ent *e = ok ? omcid_present_find(83, 0) : NULL;
		bool up = false;
		struct mib *zm = omcid_test_cli_mib();
		if (e) {
			(void)omcid_mib_origin(zm, OMCID_ORIGIN_OLT);
			(void)xfer(omcid_test_cli_ctx(), zm, 0x5030, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
			for (u32 i = 0; i < zm->copy_num; i++)
				up = up || (mib_copy_at(zm, i)->class_id == 83 && mib_copy_at(zm, i)->instance == 0);
		}
		expect(e && e->hidden && !up, "persona present upload: a hidden shown instance (83 #0) is never uploaded");
		omcid_test_cli_env_byname_end();
	}
	/* no model: the table is empty after the MIB build */
	omcid_test_persona_set(NULL);
	built = omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini");
	expect(built && omcid_present_count() == 0 && mib_me_find(omcid_test_cli_mib(), 6, 0x0180),
	       "persona present empty: a MIB build with no model leaves the table empty (the module's ANI pair at 0x0180)");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_persona_present);

/* ==== W1443 SV: THE SHOWN VALUES (omcid_present.c over_build) — a model's values on an instance the MODULE holds, laid over the
 * answer at the OMCI boundary, never on the instance. synth_rows BY NAME on the module's VEIP template (its 329 #0x0101), its
 * compiled rows document planted with a row of the VEIP in THE LIBRARY FORM: attributes 1 (administrative state, writable) = 01,
 * 2 (operational state, read-only) = 01, 4 (TCP/UDP pointer, writable) = 0x1234 with get_own 4, 5 (IANA assigned port, read-only)
 * upload 0x0001 / Get 0x0002 — every check is named "persona present shown values …":
 *   B      a read-only attribute is the model's in a Get, before and after any Set (2, 5)
 *   split  the upload carries the row's upload values (1, 2, 4, 5 = 01, 01, 0x1234, 0x0001), a Get its Get values (5 = 0x0002) and
 *          the module's own where get_own names it (4 = the engine's 0x0000)
 *   C      a writable attribute is the model's until the OLT writes it: Set 1 = 0 answered done, a Get then reads the engine's
 *   engine the module's instance keeps its own bytes throughout (nothing it did not configure changes what it runs) */
static const char SV_AT[] = "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]}";
static const char SV_TO[] = "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]},{\"class\":329,\"evidence\":\"provisional\",\"ids\":[257],"
			    "\"id_common\":{\"1\":\"01\",\"2\":\"01\",\"4\":\"1234\",\"5\":\"0001\"},\"id_get_common\":{\"5\":\"0002\"},"
			    "\"get_own\":[4]}";

/* attribute n of a value area (mask, layout k, the values at p, len bytes): its bytes, NULL = not there */
static const u8 *sv_at(const struct me_class *k, u16 mask, const u8 *p, u32 len, u8 n)
{
	u32 cur = 0;
	for (u8 i = 1; k && i <= 16; i++) {
		const struct me_attr *a = NULL;
		for (u8 j = 0; j < k->nattr && !a; j++)
			if (k->attrs[j].number == i)
				a = &k->attrs[j];
		if (!a || !(mask & omci_attr_bit(i)))
			continue;
		if (cur + a->size > len)
			return NULL;
		if (i == n)
			return p + cur;
		cur += a->size;
	}
	return NULL;
}

static u32 sv_off(const struct me_class *k, u8 n)
{
	for (u8 j = 0; k && j < k->nattr; j++)
		if (k->attrs[j].number == n)
			return k->attrs[j].offset;
	return 0;
}

static bool sv_get(struct omci_ctx *ctx, struct mib *m, u16 tci, const struct me_class *k, u16 mask, u16 *a1, u16 *a2, u16 *a4,
		   u16 *a5)
{
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	const u8 *v1, *v2, *v4, *v5;
	set_be16(c, mask);
	if (xfer(ctx, m, tci, OMCI_ACT_GET, 329, 0x0101, c, 2, rsp, &r) < 0 || r.content_len < 4 || r.content[0] != 0)
		return false;
	mask = (u16)get_be16(r.content + 1);
	v1 = sv_at(k, mask, r.content + 3, r.content_len - 3u, 1);
	v2 = sv_at(k, mask, r.content + 3, r.content_len - 3u, 2);
	v4 = sv_at(k, mask, r.content + 3, r.content_len - 3u, 4);
	v5 = sv_at(k, mask, r.content + 3, r.content_len - 3u, 5);
	if (!v1 || !v2 || !v4 || !v5)
		return false;
	*a1 = v1[0];
	*a2 = v2[0];
	*a4 = (u16)get_be16(v4);
	*a5 = (u16)get_be16(v5);
	return true;
}

static void t_persona_present_over(void)
{
	struct mib *m = omcid_test_rows_planted(SV_AT, SV_TO, NULL, 0);
	struct omci_ctx *ctx = omcid_test_cli_ctx();
	const struct me *me = m ? mib_me_find(m, 329, 0x0101) : NULL;
	const struct me_class *k = me ? me->cls : NULL;
	u8 rsp[OMCI_FRAME_MAX], img[OMCID_ME_DATA_MAX], set[3];
	struct omci_msg r;
	u16 g1 = 0, g2 = 0, g4 = 0, g5 = 0, h1 = 0, h2 = 0, h4 = 0, h5 = 0;
	bool got, got2, up = false;
	expect(me && k, "persona present shown values: synth_rows by name, its VEIP row planted, builds on the VEIP template "
	       "(329 #0x0101 the module's)");
	if (!me || !k) {
		omcid_test_rows_planted_end();
		return;
	}
	memcpy(img, me->data, sizeof img);
	got = sv_get(ctx, m, 0x5100, k, 0xd800, &g1, &g2, &g4, &g5);
	expect(got && g2 == 1 && g5 == 0x0002, "persona present shown values B: a Get answers the read-only attributes the "
	       "model's (operational state 01, IANA port its Get value 0x0002)");
	expect(got && g1 == 1 && g4 == (u16)get_be16(sv_at(k, 0x1000, me->data + sv_off(k, 4), 2, 4)), "persona present shown values split: a writable attribute the "
	       "OLT never wrote reads the model's (administrative state 01); get_own reads the module's own (TCP/UDP pointer)");
	(void)xfer(ctx, m, 0x5101, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		const u8 *v1, *v2, *v4, *v5;
		if (e->class_id != 329 || e->instance != 0x0101)
			continue;
		v1 = sv_at(k, e->attr_mask, e->values, e->nvalues, 1);
		v2 = sv_at(k, e->attr_mask, e->values, e->nvalues, 2);
		v4 = sv_at(k, e->attr_mask, e->values, e->nvalues, 4);
		v5 = sv_at(k, e->attr_mask, e->values, e->nvalues, 5);
		up = (!v1 || v1[0] == 1) && (!v2 || v2[0] == 1) && (!v4 || get_be16(v4) == 0x1234) && (!v5 || get_be16(v5) == 1) &&
		     (v1 || v2 || v4 || v5);
	}
	expect(up, "persona present shown values split: the upload carries the row's upload values (01, 01, 0x1234, 0x0001)");
	set[0] = 0x80;   /* attribute 1, administrative state */
	set[1] = 0x00;
	set[2] = 0;      /* unlocked */
	(void)xfer(ctx, m, 0x5102, OMCI_ACT_SET, 329, 0x0101, set, 3, rsp, &r);
	got2 = r.content_len >= 1 && r.content[0] == 0 && sv_get(ctx, m, 0x5103, k, 0xd800, &h1, &h2, &h4, &h5);
	expect(got2 && h1 == me->data[0] && h1 == 0 && h2 == 1 && h5 == 0x0002,
	       "persona present shown values C: a Set of the administrative state answered done — a Get then reads the engine's (0), "
	       "the read-only attributes still the model's");
	expect(!memcmp(img + 1, me->data + 1, k->data_size - 1u) && img[0] == 0,
	       "persona present shown values engine: the module's VEIP keeps its own bytes (the shown values never laid on it)");
	if (!got || !got2 || !up)
		SAY("  persona present shown values: get %d (%u %u %04x %04x), after the Set %d (%u %u %04x %04x), upload %d\n", got,
		    (unsigned)g1, (unsigned)g2, (unsigned)g4, (unsigned)g5, got2, (unsigned)h1, (unsigned)h2, (unsigned)h4,
		    (unsigned)h5, up);
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_persona_present_over);

/* W1443 SV (E): UNI-G 264 TAKES ITS VALUES — a row of a class the module gives, at an id the module holds, states shown values:
 * the module's own 264 #0x0101 (the PPTP template's) stands with its own bytes and the OLT reads the row's. synth_rows by name on
 * the module's PPTP template, its compiled rows planted with a 264 row in its ids alone stating the HG8010H's config option status
 * 0x000e (1, writable) and management capability 00 (3, read-only). Before the rule the row's values made a LINE, and the template
 * made 264 #0x0101 with the OEM's bytes — which the module's validation refuses ("Managed Entity 264@257 creation error -1",
 * omcid_me_uni.c unig_rules: attribute 1 within 0x7000). Checks named "persona present shown values 264 …" */
static const char SV264_AT[] = "{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]}],\"not_created\":[53]";
static const char SV264_TO[] = "{\"class\":83,\"evidence\":\"model\",\"ids\":[257,1281]},{\"class\":264,\"evidence\":\"provisional\","
			       "\"ids\":[257],\"id_common\":{\"1\":\"000e\",\"2\":\"00\",\"3\":\"00\",\"4\":\"0000\"}}],"
			       "\"not_created\":[53],\"ids_alone\":[264]";

static void t_persona_present_over_264(void)
{
	static char tmpl[16384];
	long n = omcid_test_lib_read(NULL, "src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini", tmpl, sizeof tmpl);
	struct mib *m = n > 0 ? omcid_test_rows_planted(SV264_AT, SV264_TO, tmpl, (u32)n) : NULL;
	const struct me *g = m ? mib_me_find(m, 264, 0x0101) : NULL;
	u8 c[2] = { 0x80, 0x00 }, rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u16 eng = g ? (u16)get_be16(g->data) : 0xffffu, shown = 0;
	expect(g && eng != 0x000e && omcid_persona_module_gives(264) && !omcid_test_cli_tmpl_res()->err,
	       "persona present shown values 264: the row's values never make a line — the module's own 264 #0x0101 stands, built, "
	       "with its own config option status (no creation error)");
	if (g && xfer(omcid_test_cli_ctx(), m, 0x5200, OMCI_ACT_GET, 264, 0x0101, c, 2, rsp, &r) == 0 && r.content_len >= 5 &&
	    r.content[0] == 0)
		shown = (u16)get_be16(r.content + 3);
	expect(shown == 0x000e && g && get_be16(g->data) == eng,
	       "persona present shown values 264: a Get of its config option status answers the row's 0x000e; the module's own "
	       "instance keeps its bytes");
	if (!g || shown != 0x000e)
		SAY("  persona present shown values 264: instance %s, engine %04x, shown %04x, template error %d\n", g ? "held" : "absent",
		    (unsigned)eng, (unsigned)shown, omcid_test_cli_tmpl_res()->err);
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_persona_present_over_264);

/* ==== W1446 ED1 (4), ED3 (TASKS #871): THE UNIT'S OWN VALUES (omcid_present.c; gpon.onu.unit_cell) — a card value of the unit's
 * own, shown at the OMCI boundary on ANY instance of its class the model in force presents (ED3: whether or not a row marks the
 * attribute per_unit), over what the model states there, never laid on the module's instance. synth_rows by name on the module's
 * VEIP template (its card pairs 0x0180 and 0x0101). Every check is named "persona present unit …":
 *   (1) its rows planted with a cardholder row marking 4 per unit and a circuit pack row marking 3, 4, 5, 9 per unit, at both ids;
 *       six planted values (ZQ…): 6.384.3 / 6.384.4 / 5.384.4 / 6.257.5 at marked coordinates, 5.384.5 at one no row marks,
 *       6.258.3 at a card the model does not present
 *   none     with no value set, every one of those attributes answers the module's own (the planted rows alone change nothing)
 *   shown    a Get and the upload answer the unit's own bytes at each of the five presented coordinates, marked or not (a zero
 *            byte inside the serial kept)
 *   aside    the value at 6.258.3 is shown nowhere: set aside, and the editor's read (unit_cells) names it alone
 *   read     the editor's read lists every presented card's kinds with the model's default and the unit's value
 *   engine   the module's instances keep their own bytes throughout
 *   (2) "a model that marks nothing": card rows that name nothing, the text giving 6.384.4 the model's version — with no value the
 *       OLT reads the model's; with a unit value at 6.384.4 and 5.257.5 the upload and a Get answer the unit's, and the read keeps
 *       the model's version as the default
 *   (no "written" check: none of the six kinds is writable in omcid's own class tables — omcid_me_equip.c, writable 0 — so the
 *   rule "the unit's until the OLT writes it" acts only where a stock ONT's class layout restates one RW) */
static const char UN_AT[] = "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]}";
static const char UN_TX_AT[] = "7 0\\n7 1\\n";
static const char UN_TX_TO[] = "7 0\\n7 1\\n5 384 248 248\\n5 257 48 48\\n6 384 248 1\\n6 257 48 1\\n";
static const char UN_TO[] = "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]},{\"class\":5,\"evidence\":\"model\",\"ids\":[384,257],"
			    "\"named\":[4],\"unit\":[4]},{\"class\":6,\"evidence\":\"model\",\"ids\":[384,257],\"named\":[3,4,5,9],"
			    "\"unit\":[3,4,5,9]}";

/* a Get of one attribute of (cls, inst) on layout k: its n bytes into out; false = not answered 0 with it */
static bool un_get(struct omci_ctx *ctx, struct mib *m, u16 tci, u16 cls, u16 inst, u8 attr, u8 *out, u32 n)
{
	u8 c[2], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	set_be16(c, omci_attr_bit(attr));
	if (xfer(ctx, m, tci, OMCI_ACT_GET, cls, inst, c, 2, rsp, &r) < 0 || r.content_len < 3u + n || r.content[0] != 0 ||
	    get_be16(r.content + 1) != omci_attr_bit(attr))
		return false;
	memcpy(out, r.content + 3, n);
	return true;
}

/* the upload's bytes of attribute attr of (cls, inst) (layout k), NULL = not uploaded */
static const u8 *un_up(struct mib *m, const struct me_class *k, u16 cls, u16 inst, u8 attr)
{
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		const u8 *v = e->class_id == cls && e->instance == inst ? sv_at(k, e->attr_mask, e->values, e->nvalues, attr) : NULL;
		if (v)
			return v;
	}
	return NULL;
}

static void t_persona_present_unit(void)
{
	static struct omcid_ident id;
	static const struct { u16 cls, inst; u8 attr, len; const char *b; bool shown; } V[] = {
		{ 6, 384, 3, 8, "ZQ\0\x01\x02\x03\x04\x05", true }, { 6, 384, 4, 14, "ZQVERSION14CHR", true },
		{ 5, 384, 4, 20, "ZQEXPECTEDEQUIPMENT7", true }, { 6, 257, 5, 4, "ZQVN", true },
		{ 5, 384, 5, 20, "ZQACTUALEQUIPMENT777", true }, { 6, 258, 3, 8, "ZQSERIAL", false } };
	u8 rsp[OMCI_FRAME_MAX], got[20], own[ARRAY_LEN(V)][20], img5[OMCID_ME_DATA_MAX], img6[OMCID_ME_DATA_MAX];
	struct omci_msg r;
	struct mib *m;
	struct omci_ctx *ctx;
	const struct me *c5, *c6;
	bool none = true, shown = true, up = true;
	/* none: the planted rows, no value set */
	omcid_ident_set(NULL);
	m = omcid_test_rows_planted2(UN_AT, UN_TO, UN_TX_AT, UN_TX_TO, NULL, 0);
	ctx = omcid_test_cli_ctx();
	expect(m && mib_me_find(m, 5, 0x0180) && mib_me_find(m, 6, 0x0180) && mib_me_find(m, 6, 0x0101),
	       "persona present unit: synth_rows by name, its card rows planted, builds on the VEIP template (the card pairs 0x0180, 0x0101)");
	if (!m || !mib_me_find(m, 6, 0x0180))
		SAY("  persona present unit: %s, template error %d at line %u: %s\n", m ? "no card 6 #0x0180" : "no MIB",
		    omcid_test_cli_tmpl_res()->err, (unsigned)omcid_test_cli_tmpl_res()->err_line, omcid_test_cli_tmpl_res()->msg);
	if (!m) {
		omcid_test_rows_planted_end();
		return;
	}
	for (u32 i = 0; i < ARRAY_LEN(V); i++) {
		const struct me *x = mib_me_find(m, V[i].cls, V[i].inst);
		const struct me_attr *a = NULL;
		for (u8 j = 0; x && j < x->cls->nattr && !a; j++)
			if (x->cls->attrs[j].number == V[i].attr)
				a = &x->cls->attrs[j];
		memset(own[i], 0, sizeof own[i]);
		if (x && a)
			memcpy(own[i], x->data + a->offset, a->size);
		if (x)
			none = none && un_get(ctx, m, (u16)(0x5300 + i), V[i].cls, V[i].inst, V[i].attr, got, V[i].len) &&
			       !memcmp(got, own[i], V[i].len);
	}
	expect(none, "persona present unit none: with no value set every marked attribute answers the module's own");
	omcid_test_rows_planted_end();
	/* the six planted values in the identity in force */
	memset(&id, 0, sizeof id);
	id.on = true;
	id.tm = -1;
	id.omcc = -1;
	id.product = -1;
	for (u32 i = 0; i < ARRAY_LEN(V); i++) {
		id.unit[i].cls = V[i].cls;
		id.unit[i].inst = V[i].inst;
		id.unit[i].attr = V[i].attr;
		id.unit[i].len = V[i].len;
		memcpy(id.unit[i].b, V[i].b, V[i].len);
	}
	id.unit_n = (u8)ARRAY_LEN(V);
	omcid_ident_set(&id);
	m = omcid_test_rows_planted2(UN_AT, UN_TO, UN_TX_AT, UN_TX_TO, NULL, 0);
	ctx = omcid_test_cli_ctx();
	c5 = m ? mib_me_find(m, 5, 0x0180) : NULL;
	c6 = m ? mib_me_find(m, 6, 0x0180) : NULL;
	if (!c5 || !c6) {
		expect(false, "persona present unit: the build with the unit's own values");
		omcid_ident_set(NULL);
		omcid_test_rows_planted_end();
		return;
	}
	memcpy(img5, c5->data, sizeof img5);
	memcpy(img6, c6->data, sizeof img6);
	(void)xfer(ctx, m, 0x5310, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
	for (u32 i = 0; i < ARRAY_LEN(V); i++) {
		const struct me *x = mib_me_find(m, V[i].cls, V[i].inst);
		const u8 *u = x ? un_up(m, x->cls, V[i].cls, V[i].inst, V[i].attr) : NULL;
		bool g = x && un_get(ctx, m, (u16)(0x5320 + i), V[i].cls, V[i].inst, V[i].attr, got, V[i].len);
		if (V[i].shown) {
			shown = shown && g && !memcmp(got, V[i].b, V[i].len);
			up = up && u && !memcmp(u, V[i].b, V[i].len);
		}
		if (V[i].shown && !(g && !memcmp(got, V[i].b, V[i].len)))
			SAY("  persona present unit: %u.%u.%u not shown in a Get (answered %d)\n", (unsigned)V[i].cls, (unsigned)V[i].inst,
			    (unsigned)V[i].attr, g);
	}
	expect(shown, "persona present unit shown: a Get answers the unit's own bytes at each presented coordinate, marked or not "
	       "(6.384.3 with its zero byte, 6.384.4, 5.384.4, 6.257.5, 5.384.5)");
	expect(up, "persona present unit shown: the upload carries them");
	expect(!memcmp(img6, c6->data, sizeof img6) && !memcmp(img5, c5->data, sizeof img5),
	       "persona present unit engine: the module's instances keep their own bytes (the unit's values never laid on them)");
	{   /* the editor's read */
		static char buf[16384];
		strbuf sb;
		struct omcid_rbjson j;
		const struct omcid_rb_ops *rb;
		sb_init(&sb, buf, sizeof buf);
		rb = omcid_rbjson_init(&j, &sb, false);
		rb->table_open(rb->u, NULL);
		omcid_present_unit_render(ctx, m, rb);
		rb->table_close(rb->u);
		expect(!sb.overflow && strstr(buf, "\"set_aside\":[{\"class\":6,\"instance\":258,\"attr\":3}]") &&
		       strstr(buf, "\"set_aside_n\":1") && strstr(buf, "\"shown\":5") && strstr(buf, "\"taken\":6"),
		       "persona present unit aside: 6.258.3 (no such card) is shown nowhere — the read sets it aside, alone");
		expect(strstr(buf, "{\"class\":6,\"instance\":384,\"attr\":4,\"size\":14,\"from\":\"module\",\"default\":\"") &&
		       strstr(buf, "\",\"unit\":\"5a5156455253494f4e3134434852\"}") &&
		       strstr(buf, "{\"class\":6,\"instance\":257,\"attr\":9,\"size\":20,\"from\":\"module\"") &&
		       strstr(buf, "\"kinds\":[{\"class\":5,\"attr\":4,\"size\":20},"),
		       "persona present unit read: every presented card's kinds with the model's default and the unit's value (6.384.4: the "
		       "unit's ZQVERSION14CHR)");
		if (sb.overflow || !strstr(buf, "\"set_aside_n\":1"))
			SAY("  persona present unit read: %.600s\n", buf);
	}
	omcid_ident_set(NULL);
	omcid_test_rows_planted_end();
	/* (2) a model that marks nothing */
	{
		static const char TO2[] = "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]},{\"class\":5,\"evidence\":\"model\",\"ids\":[384,257]},"
					  "{\"class\":6,\"evidence\":\"model\",\"ids\":[384,257]}";
		static const char TX2[] = "7 0\\n7 1\\n5 384 248 248\\n5 257 48 48\\n6 384 248 1 \\\"ZQSER008\\\" \\\"ZQMODELVERSION\\\"\\n"
					  "6 257 48 1\\n";
		bool none2, shown2 = false, up2 = false;
		m = omcid_test_rows_planted2(UN_AT, TO2, UN_TX_AT, TX2, NULL, 0);
		ctx = omcid_test_cli_ctx();
		none2 = m && un_get(ctx, m, 0x5340, 6, 384, 4, got, 14) && !memcmp(got, "ZQMODELVERSION", 14);
		expect(none2, "persona present unit marks nothing: with no value the OLT reads the model's version at 6.384.4");
		if (m && !none2)
			SAY("  persona present unit marks nothing: 6.384.4 reads %.14s, template error %d: %s\n", got,
			    omcid_test_cli_tmpl_res()->err, omcid_test_cli_tmpl_res()->msg);
		omcid_test_rows_planted_end();
		memset(&id, 0, sizeof id);
		id.on = true;
		id.tm = -1;
		id.omcc = -1;
		id.product = -1;
		id.unit[0] = (struct gk_ucell){ .cls = 6, .inst = 384, .attr = 4, .len = 14 };
		memcpy(id.unit[0].b, "ZQUNITVERSION1", 14);
		id.unit[1] = (struct gk_ucell){ .cls = 5, .inst = 257, .attr = 5, .len = 20 };
		memcpy(id.unit[1].b, "ZQCARDACTUALEQUIP257", 20);
		id.unit_n = 2;
		omcid_ident_set(&id);
		m = omcid_test_rows_planted2(UN_AT, TO2, UN_TX_AT, TX2, NULL, 0);
		ctx = omcid_test_cli_ctx();
		if (m) {
			const struct me *x6 = mib_me_find(m, 6, 384), *x5 = mib_me_find(m, 5, 257);
			const u8 *u6, *u5;
			shown2 = un_get(ctx, m, 0x5341, 6, 384, 4, got, 14) && !memcmp(got, "ZQUNITVERSION1", 14) &&
				 un_get(ctx, m, 0x5342, 5, 257, 5, got, 20) && !memcmp(got, "ZQCARDACTUALEQUIP257", 20);
			(void)xfer(ctx, m, 0x5343, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
			u6 = x6 ? un_up(m, x6->cls, 6, 384, 4) : NULL;
			u5 = x5 ? un_up(m, x5->cls, 5, 257, 5) : NULL;
			up2 = u6 && !memcmp(u6, "ZQUNITVERSION1", 14) && u5 && !memcmp(u5, "ZQCARDACTUALEQUIP257", 20);
			{
				static char buf2[16384];
				strbuf sb;
				struct omcid_rbjson j;
				const struct omcid_rb_ops *rb;
				sb_init(&sb, buf2, sizeof buf2);
				rb = omcid_rbjson_init(&j, &sb, false);
				rb->table_open(rb->u, NULL);
				omcid_present_unit_render(ctx, m, rb);
				rb->table_close(rb->u);
				expect(!sb.overflow && strstr(buf2, "\"attr\":4,\"size\":14,\"from\":\"module\",\"default\":\"5a514d4f44454c56455253494f4e\","
							      "\"unit\":\"5a51554e495456455253494f4e31\"") && strstr(buf2, "\"set_aside_n\":0"),
				       "persona present unit marks nothing: the read keeps the model's version as the default beside the unit's");
			}
		}
		expect(shown2, "persona present unit marks nothing: a unit value on its card (6.384.4 over the model's version, 5.257.5) "
		       "answers a Get");
		expect(up2, "persona present unit marks nothing: and the upload carries it");
		omcid_ident_set(NULL);
		omcid_test_rows_planted_end();
	}
}
OMCID_UTEST(t_persona_present_unit);

/* ==== W1446 IDR (TASKS #871): THE CARD-IDENTITY DERIVATION (omcid_config.h card_src; a model's cp_hw_ver_sync) — the value the
 * original takes from the unit's own identity, laid on the card at its init (omcid_me_equip.c circuit_pack_init), 6.3 at its read
 * (the getter's GTC serial unless the derivation lays another source), and the unit's own value over it at the OMCI boundary.
 * synth_rows by name, card rows that name nothing, the text giving 6.384.4 the model's version (ZQMODELVERSION) — every check named
 * "persona present derived …":
 *   derived  6.4 <- ont_version (ZQDERIVEDVERS1) and 6.3 <- empty: a Get and the upload answer the derived bytes, over the model's
 *            version and over the GTC serial
 *   unit     the unit's own value at 6.384.4 goes over the derivation (unit > derived > the model's)
 *   (nothing set = as today: "persona present unit marks nothing" above reads the model's version with no identity) */
static void t_persona_present_derived(void)
{
	static struct omcid_ident id;
	static const char TO2[] = "{\"class\":7,\"evidence\":\"model\",\"ids\":[0,1]},{\"class\":5,\"evidence\":\"model\",\"ids\":[384,257]},"
				  "{\"class\":6,\"evidence\":\"model\",\"ids\":[384,257]}";
	static const char TX2[] = "7 0\\n7 1\\n5 384 248 248\\n5 257 48 48\\n6 384 248 1 \\\"ZQSER008\\\" \\\"ZQMODELVERSION\\\"\\n"
				  "6 257 48 1\\n";
	static const u8 zero8[8] = { 0 };
	u8 got[20], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct mib *m;
	struct omci_ctx *ctx;
	bool der = false, up = false, un = false;
	memset(&id, 0, sizeof id);
	id.on = true;
	id.tm = -1;
	id.omcc = -1;
	id.product = -1;
	id.card_src[gk_ucell_kind_of(6, 4)] = GK_CS_ONT_VERSION;
	id.card_src[gk_ucell_kind_of(6, 3)] = GK_CS_EMPTY;
	t_card_set(&id, 6, 4, "ZQDERIVEDVERS1", 14);
	t_card_set(&id, 6, 3, "", 0);
	omcid_ident_set(&id);
	m = omcid_test_rows_planted2(UN_AT, TO2, UN_TX_AT, TX2, NULL, 0);
	ctx = omcid_test_cli_ctx();
	if (m) {
		const struct me *x6 = mib_me_find(m, 6, 384);
		const u8 *u6;
		der = un_get(ctx, m, 0x5401, 6, 384, 4, got, 14) && !memcmp(got, "ZQDERIVEDVERS1", 14) &&
		      un_get(ctx, m, 0x5402, 6, 384, 3, got, 8) && !memcmp(got, zero8, 8);
		(void)xfer(ctx, m, 0x5403, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r);
		u6 = x6 ? un_up(m, x6->cls, 6, 384, 4) : NULL;
		up = u6 && !memcmp(u6, "ZQDERIVEDVERS1", 14);
	}
	expect(der, "persona present derived: a Get answers 6.4 <- ont_version over the model's version, and 6.3 <- empty over the GTC "
	       "serial");
	expect(up, "persona present derived: the upload carries the derived version");
	omcid_test_rows_planted_end();
	id.unit[0] = (struct gk_ucell){ .cls = 6, .inst = 384, .attr = 4, .len = 14 };
	memcpy(id.unit[0].b, "ZQUNITVERSION1", 14);
	id.unit_n = 1;
	m = omcid_test_rows_planted2(UN_AT, TO2, UN_TX_AT, TX2, NULL, 0);
	ctx = omcid_test_cli_ctx();
	un = m && un_get(ctx, m, 0x5404, 6, 384, 4, got, 14) && !memcmp(got, "ZQUNITVERSION1", 14) &&
	     un_get(ctx, m, 0x5405, 6, 257, 4, got, 14) && !memcmp(got, "ZQDERIVEDVERS1", 14);
	expect(un, "persona present derived unit: the unit's own value at 6.384.4 goes over the derivation; 6.257.4 keeps the derived");
	omcid_ident_set(NULL);
	omcid_test_rows_planted_end();
}
OMCID_UTEST(t_persona_present_derived);
