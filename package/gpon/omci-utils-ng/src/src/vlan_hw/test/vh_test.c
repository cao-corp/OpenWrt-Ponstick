/* SPDX-License-Identifier: GPL-2.0-only */
/*@ vh_test.c — unit tests of vh.c, vlan_hw's pure tier (TASKS #542). Host x86_64 + ASan/UBSan and MIPS under qemu.
 * Every assertion name starts with "vh:"; the mutation runner (test/vh_mutate.py) keys on them.
 *
 *   vh_test                run every test
 *   vh_test --emit FILE    (host only) write the synthetic walk's document (the golden-schema check of vh_sbx.py)
 *
 * The fake transport is a synthetic GPE (no unit data): table rows SYNTHESIZED from the bit positions of W642 §1 (oracle), the
 * driver's reply format (COP rows word-reversed, PE rows in data order, W642 §2), every command logged and checked against the
 * verb table and every `gpetr` against its table's size.
 */
#include "vh.h"
#include "qh.h"
#include "omng_status.h"
#include "ngd_live.h"
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <errno.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

static int fails, checks;

static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

/* ---------------------------------------------------------------------------------------------- synthetic rows (DATA order) */
#define BIT(b) (1u << (b))
/* rule w0: zero/one/two [0..2], outer prio en [8] prio [11:9], vid en [12] vid [24:13], input tpid [25], de en [27] de [28];
 * w1: inner prio en [0] prio [3:1], vid en [4] vid [16:5], input tpid [17], de en [19] de [20], ethertype n at [20+n],
 * def [29], end [30], valid [31] */ /*@ W642 §1.2 */
#define R_OVID(v) (BIT(12) | ((u32)(v) << 13))
#define R_OPRIO(p) (BIT(8) | ((u32)(p) << 9))
#define R_IVID(v) (BIT(4) | ((u32)(v) << 5))
#define R_IPRIO(p) (BIT(0) | ((u32)(p) << 1))
/* treatment w1: taga treatment [3:0] vid [16:4] tpid [19:17], discard [24], outer not generate [25], inner not generate [26],
 * valid [31]; w0: tagb at the same positions */ /*@ W642 §1.3 */
#define TAG(tr, vid, tpid) ((u32)(tr) | ((u32)(vid) << 4) | ((u32)(tpid) << 17))
#define NONE_TAG TAG(15, 0, 0)

struct rule { u32 r0, r1, t0, t1; };
static const struct rule RULES[3] = {
	/* row 0: untagged -> add VLAN 100 prio 3 (taga), default rule */
	{ BIT(0), BIT(31) | BIT(29), NONE_TAG, BIT(31) | BIT(25) | BIT(26) | TAG(3, 100, 6) },
	/* row 1: single-tagged VLAN 10 carrying PPPoE -> replace by VLAN 20, priority copied from the received tag (9) */
	{ BIT(1) | R_OVID(10), BIT(31) | BIT(22), NONE_TAG, BIT(31) | BIT(25) | BIT(26) | TAG(9, 20, 6) },
	/* row 2: double-tagged outer 300 inner 400 prio 5 -> discard; the end of the set */
	{ BIT(2) | R_OVID(300), BIT(31) | BIT(30) | R_IVID(400) | R_IPRIO(5), 0, BIT(31) | BIT(24) },
};

struct fake {
	u32 calls, bad_verbs, bad_tr, per_verb[4], per_table[128], ev11;
	u32 die_at;
	bool short_words;           /* gpetr prints one word too few */
	bool rule_end_never;        /* set 0: no end bit anywhere */
};
static struct fake FK;

static s32 verb_ix(const char *v)
{
	for (u32 i = 0; i < vh_verbs_n; i++)
		if (str_eq(v, vh_verbs[i].verb)) return (s32)i;
	return -1;
}

/* one table row in DATA order; false = the driver answers an error code */
static bool model_row(u32 table, u32 row, u32 *d)
{
	memset(d, 0, 8 * sizeof *d);
	switch (table) {
	case 33:   /* US GEM: w1[31] valid, ext VLAN en w0[15] idx w0[14:8] egress mode w0[21:20] incremental w0[19] */
		if (row == 3) { d[0] = BIT(15) | (2u << 8) | (1u << 20) | 9u; d[1] = BIT(31); }
		if (row == 0) { d[0] = 5; d[1] = BIT(31); }
		return true;
	case 25:   /* DS GEM: w3[31] valid, ext VLAN en w2[20] idx w2[19:13] ingress mode w2[11:10]; lan w3[19:17]; bp w0[6:0] */
		if (row == 3) { d[0] = 1; d[2] = BIT(20) | (3u << 13) | (2u << 10); d[3] = BIT(31) | (0u << 17); }
		if (row == 0) { d[0] = 4 | (5u << 8); d[3] = BIT(31) | (1u << 12) | (1u << 17); }
		return true;
	case 67:   /*@ LAN port (W642 §1.6) */
		if (row == 0) {
			d[0] = BIT(31);
			d[2] = (5u << 6);                                            /* mc ingress index 5 */
			d[3] = BIT(7) | 0u | (2u << 18) | BIT(15) | (1u << 8) | (1u << 16) | BIT(31) | BIT(20);
			d[4] = (128u << 8) | 7u;                                    /* upstream: bridge port 7, base queue 128, option 0 */
			d[5] = BIT(7) | 9u;                                         /* egress2 -> set 9 (rows 1020..) */
		}
		if (row == 4) d[0] = BIT(31);
		if (row == 6) { d[3] = BIT(7) | 11u; }                           /* not valid: its pointer is never followed */
		return true;
	case 65:   /* bridge port: w0[31] valid */ /*@ W642 §1.5 */
		if (row == 0) { d[0] = BIT(31) | (1u << 8) | 3u; d[1] = 7; d[2] = 7u << 16; d[3] = BIT(1) | BIT(6) | BIT(2) | (2u << 16) | (3u << 19); }
		if (row == 1) { d[0] = BIT(31) | 4u; }
		if (row == 87) { d[0] = BIT(31); d[2] = 9u << 16; d[3] = BIT(1); }
		return true;
	case 17:   /* tagging filter raw row: w0[16] */
		if (row == 7) { d[0] = BIT(16) | BIT(19) | 0x0fffu; d[1] = BIT(31); }
		return true;
	case 41:   /* ext VLAN: w0 = out tpid [31:16] | in tpid [15:0]; w1[31] valid, ptr [29:16], dscp [2:0] */
		if (row == 0) { d[0] = 0x88a88100u; d[1] = BIT(31) | (0u << 16) | 2u; }
		if (row == 1) { d[0] = 0x81008100u; d[1] = BIT(31) | (64u << 16); }
		if (row == 2) { d[0] = 0x81008100u; d[1] = BIT(31) | (128u << 16); }
		if (row == 3) { d[0] = 0x81008100u; d[1] = (192u << 16); }          /* void */
		if (row == 9) { d[0] = 0x81008100u; d[1] = BIT(31) | (1020u << 16); }
		return true;
	case 42: case 43:
		if (row < 3) {
			const struct rule *x = &RULES[row];
			if (table == 42) { d[0] = x->r0; d[1] = x->r1 & (FK.rule_end_never ? ~BIT(30) : ~0u); }
			else { d[0] = x->t0; d[1] = x->t1; }
		} else if (row == 64 && table == 42) {
			d[1] = BIT(30);                                              /* an empty set: slot 0 invalid + end */ /*@ §3 */
		} else if (row >= 128 && row < 192 && table == 42) {
			d[0] = BIT(1); d[1] = BIT(31);                               /* 64 valid rules, no end bit */
		} else if (row >= 128 && row < 192) {
			d[1] = BIT(31) | BIT(26) | NONE_TAG;
		} else if (row >= 1020 && table == 42) {
			d[0] = BIT(0); d[1] = BIT(31);
		} else if (row >= 1020) {
			d[1] = BIT(31) | BIT(25) | BIT(26) | NONE_TAG;
		}
		return true;
	}
	return false;
}

static long fake_call(void *ctx, const char *cmd, char *rep, u32 cap)
{
	struct fake *f = ctx;
	char verb[40];
	u32 n, a = 0, row = 0;
	strbuf sb;
	const char *sp = strchr(cmd, ' ');
	f->calls++;
	if (f->die_at && f->calls >= f->die_at) return -EPIPE;
	if (!sp || (u32)(sp - cmd) >= sizeof verb) { f->bad_verbs++; return -EIO; }
	n = (u32)(sp - cmd);
	memcpy(verb, cmd, n);
	verb[n] = 0;
	s32 vi = verb_ix(verb);
	if (vi < 0) { f->bad_verbs++; return -EIO; }
	f->per_verb[vi]++;
	sb_init(&sb, rep, cap);
	if (str_eq(verb, "gpetr")) {
		const char *e;
		u32 d[8];
		static const u32 rows[][3] = { { 17, 128, 2 }, { 25, 256, 4 }, { 33, 256, 2 }, { 41, 128, 2 }, { 42, 1024, 2 },
					       { 43, 1024, 2 }, { 65, 88, 4 }, { 67, 8, 8 } };
		u32 nw = 0;
		bool rev = true;
		if (parse_u32(sp + 1, &e, 10, &a) || *e != ' ' || parse_u32_full(e + 1, 10, &row)) { f->bad_verbs++; return -EIO; }
		for (u32 i = 0; i < ARRAY_LEN(rows); i++)
			if (rows[i][0] == a) { nw = rows[i][2]; rev = a < 64; if (row >= rows[i][1]) f->bad_tr++; }
		if (!nw) { f->bad_tr++; sb_puts(&sb, "errorcode=-5\n"); return (long)sb.len; }
		if (a < 128) f->per_table[a]++;
		if (a == 41 && row == 11) f->ev11++;
		model_row(a, row, d);
		sb_puts(&sb, "errorcode=0 data=");
		for (u32 k = f->short_words ? 1 : 0; k < nw; k++) sb_printf(&sb, "%08x ", rev ? d[nw - 1 - k] : d[k]);
		sb_puts(&sb, "\n");
	} else if (parse_u32_full(sp + 1, 10, &a)) {
		f->bad_verbs++;
		return -EIO;
	} else if (str_eq(verb, "gpegpg")) {
		u32 idx = a == 391 ? 3 : a == 100 ? 0 : 99;
		if (idx == 99)
			sb_printf(&sb, "errorcode=-3011 gem_port_id=%u gem_port_index=77 gem_port_is_omci=0 gem_port_is_mc=0 "
				     "data_direction=0 gem_port_enable=0 encryption_enable=0 ", a);
		else
			sb_printf(&sb, "errorcode=0 gem_port_id=%u gem_port_index=%u gem_port_is_omci=0 gem_port_is_mc=0 "
				     "data_direction=3 gem_port_enable=1 encryption_enable=0 ", a, idx);
	} else if (str_eq(verb, "gpevtfg")) {
		if (a == 7)
			sb_printf(&sb, "errorcode=0 index=7 vlan_count=2 vlan=\"%u %u \" vlan_mask=4095 pass_on_match_enable=1 "
				     "tagged_drop_enable=0 tagged_pass_enable=0 ", 100u | (3u << 13), 200u);
		else
			sb_printf(&sb, "errorcode=-3011 index=%u vlan_count=0 vlan=\"\" vlan_mask=0 pass_on_match_enable=0 "
				     "tagged_drop_enable=0 tagged_pass_enable=0 ", a);
	}
	return (long)sb.len;
}

static char rep[QH_REPLY_CAP];
static char doc[512 * 1024];

static void walk(struct qh_io *io, strbuf *sb, const struct qh_opts *o)
{
	memset(io, 0, sizeof *io);
	io->call = fake_call;
	io->ctx = &FK;
	io->reply = rep;
	io->cap = sizeof rep;
	sb_init(sb, doc, sizeof doc);
	vh_collect(io, sb, o);
}

static bool has(const strbuf *sb, const char *s) { return strstr(sb->buf, s) != NULL; }

static char one[4096];
static const char *rule(u32 row, u32 r0, u32 r1, u32 t0, u32 t1)
{
	strbuf sb;
	u32 r[2] = { r0, r1 }, t[2] = { t0, t1 };
	sb_init(&sb, one, sizeof one);
	vh_rule_json(&sb, row, r, t);
	return sb_ok(&sb) ? one : "";
}
static bool rhas(const char *s) { return strstr(one, s) != NULL; }

/* ---------------------------------------------------------------------------------------------- tests */
static void t_cmd(void)
{
	char b[48];
	u32 bad = 0;
	expect(vh_cmd(b, sizeof b, "gpevtfg", 127) == 11 && str_eq(b, "gpevtfg 127"), "vh: cmd: built");
	static const char *const refuse[] = { "gpevtfs", "gpevtfc", "gpevtfd", "gpe_ext_vlan_set", "gpetw", "gpe_table_write",
		"gpets", "gtcag", "onurg", "gpegcg", "", "gpegpg;true", "gpeeqcg" };
	for (u32 i = 0; i < ARRAY_LEN(refuse); i++) bad += vh_cmd(b, sizeof b, refuse[i], 0) >= 0;
	expect(bad == 0 && vh_cmd(b, sizeof b, NULL, 0) < 0, "vh: cmd: every verb outside the table is refused");
	bad = 0;
	for (u32 i = 0; i < vh_verbs_n; i++) bad += ngd_live_verb_forbidden(vh_verbs[i].verb);
	expect(bad == 0, "vh: never-list: no vlan_hw verb is on the sampler's never-list");
	static const char *const never[] = { "gtcag", "gtc_counter_get", "gpegcg", "lan_counter_get", "onurg", "gtc_counter_reset" };
	bad = 0;
	for (u32 i = 0; i < ARRAY_LEN(never); i++) bad += !ngd_live_verb_forbidden(never[i]) || vh_cmd(b, sizeof b, never[i], 0) >= 0;
	expect(bad == 0, "vh: never-list: every never-list verb is refused by vh_cmd");
	expect(vh_cmd(b, sizeof b, "gpetr", 41) < 0, "vh: tr: the one-argument builder refuses gpetr");
}

static void t_tr(void)
{
	char b[48];
	u32 bad = 0;
	static const u32 ok[][2] = { { 17, 127 }, { 25, 255 }, { 33, 0 }, { 41, 127 }, { 42, 1023 }, { 43, 0 }, { 65, 87 }, { 67, 7 } };
	for (u32 i = 0; i < ARRAY_LEN(ok); i++) bad += vh_cmd_tr(b, sizeof b, ok[i][0], ok[i][1]) < 0;
	expect(bad == 0 && vh_cmd_tr(b, sizeof b, 42, 1023) == 13 && str_eq(b, "gpetr 42 1023"), "vh: tr: the seven tables, inside");
	static const u32 refuse[][2] = { { 17, 128 }, { 25, 256 }, { 33, 256 }, { 41, 128 }, { 42, 1024 }, { 43, 1024 }, { 65, 88 },
					 { 67, 8 }, { 42, 0x10000u }, { 42, 0xffffffffu }, { 18, 0 }, { 11, 0 }, { 0, 0 }, { 64, 0 },
					 { 66, 0 }, { 0xffffffffu, 0 } };
	bad = 0;
	for (u32 i = 0; i < ARRAY_LEN(refuse); i++) bad += vh_cmd_tr(b, sizeof b, refuse[i][0], refuse[i][1]) >= 0;
	expect(bad == 0, "vh: tr: any other table, any row outside the table refused (an unmasked row would change the command)");
	expect(vh_table_words(67) == 8 && !vh_table_reversed(67) && !vh_table_reversed(65) && vh_table_reversed(42) &&
	       vh_table_words(25) == 4 && vh_table_words(41) == 2, "vh: tr: word counts and order per table (W642 §2)");
	expect(vh_cmd_tr(b, 10, 42, 1000) < 0, "vh: tr: no room refused");
}

static void t_rule(void)
{
	rule(0, RULES[0].r0, RULES[0].r1, RULES[0].t0, RULES[0].t1);
	expect(rhas("{\"row\":0,\"treatment_valid\":1,\"raw\":\"00000001 a0000000 0000000f 860c0643\"") &&
	       rhas("\"filter\":{\"tags\":[0],\"default\":true,\"ethertype\":[],\"outer\":{\"prio\":null,\"vid\":null,"
		    "\"input_tpid\":false,\"de\":null},\"inner\":{\"prio\":null,\"vid\":null,\"input_tpid\":false,\"de\":null}}") &&
	       rhas("\"treatment\":{\"discard\":false,\"keep_outer\":false,\"keep_inner\":false,\"taga\":{\"treatment\":3,"
		    "\"vid\":100,\"tpid\":6},\"tagb\":{\"treatment\":15,\"vid\":0,\"tpid\":0}}"),
	       "vh: rule: the oracle-named fields (W642 §1.2/§1.3), raw in data order");
	expect(rhas("\"from\":{\"tags\":0,\"vid\":null,\"prio\":null,\"inner_vid\":null,\"inner_prio\":null,\"ethertype\":null}") &&
	       rhas("\"to\":{\"discard\":false,\"tags\":1,\"vid\":100,\"prio\":3,\"vid_copy\":null,\"prio_copy\":null,\"added\":1,"
		    "\"removed\":0,\"stack\":[{\"src\":\"taga\",\"vid_code\":100,\"prio_code\":3,\"tpid_code\":6}]}") &&
	       rhas("\"unnamed_bits\":false}"), "vh: rule: untagged + one tag added");
	rule(1, RULES[1].r0, RULES[1].r1, RULES[1].t0, RULES[1].t1);
	expect(rhas("\"from\":{\"tags\":1,\"vid\":10,\"prio\":null,\"inner_vid\":null,\"inner_prio\":null,\"ethertype\":\"pppoe\"}") &&
	       rhas("\"to\":{\"discard\":false,\"tags\":1,\"vid\":20,\"prio\":null,\"vid_copy\":null,\"prio_copy\":\"inner\","
		    "\"added\":1,\"removed\":1,"), "vh: rule: a single-tagged frame's tag is the OUTER filter, a copy of it is "
	       "named like model.uc names the only tag (inner)");
	rule(2, RULES[2].r0, RULES[2].r1, RULES[2].t0, RULES[2].t1);
	expect(rhas("\"from\":{\"tags\":2,\"vid\":300,\"prio\":null,\"inner_vid\":400,\"inner_prio\":5,\"ethertype\":null}") &&
	       rhas("\"to\":{\"discard\":true,\"tags\":null,\"vid\":null,\"prio\":null,\"vid_copy\":null,\"prio_copy\":null,"
		    "\"added\":null,\"removed\":null,\"stack\":[]}"), "vh: rule: double-tagged discard");
	/* double-tagged, the outer tag removed, the inner kept: the inner VID goes on */
	rule(9, BIT(2) | R_OVID(5), BIT(31) | R_IVID(6), NONE_TAG, BIT(31) | BIT(25) | NONE_TAG);
	expect(rhas("\"to\":{\"discard\":false,\"tags\":1,\"vid\":6,\"prio\":null,\"vid_copy\":\"inner\",\"prio_copy\":null,"
		    "\"added\":0,\"removed\":1,\"stack\":[{\"src\":\"rx_inner\",\"vid_code\":null,\"prio_code\":null,\"tpid_code\":null}]}"), "vh: rule: outer removed, inner kept");
	/* single-tagged kept + a tag added on top (taga), the VID copied from the received inner (absent on a single tag) */
	rule(9, BIT(1), BIT(31), NONE_TAG, BIT(31) | BIT(26) | TAG(8, 4096, 2));
	expect(rhas("\"tags\":2,\"vid\":null,\"prio\":null,\"vid_copy\":\"absent\",\"prio_copy\":\"absent\",\"added\":1,\"removed\":0,"
		    "\"stack\":[{\"src\":\"taga\",\"vid_code\":4096,\"prio_code\":8,\"tpid_code\":2},{\"src\":\"rx_outer\",\"vid_code\":null,\"prio_code\":null,\"tpid_code\":null}]"),
	       "vh: rule: a copy from a tag the frame lacks is \"absent\", the kept tag stays under the added one");
	/* double-tagged, two tags added (taga then tagb), both received kept: copies resolve to the filter's values */
	rule(9, BIT(2) | R_OVID(7), BIT(31) | R_IVID(8), TAG(1, 4096, 4), BIT(31) | TAG(9, 4097, 4));
	expect(rhas("\"tags\":4,\"vid\":7,\"prio\":null,\"vid_copy\":\"outer\",\"prio_copy\":\"outer\",\"added\":2,\"removed\":0,"
		    "\"stack\":[{\"src\":\"taga\",") && rhas("{\"src\":\"tagb\",\"vid_code\":4096,\"prio_code\":1,\"tpid_code\":4},"
		    "{\"src\":\"rx_outer\",\"vid_code\":null,\"prio_code\":null,\"tpid_code\":null},{\"src\":\"rx_inner\",\"vid_code\":null,\"prio_code\":null,\"tpid_code\":null}]"), "vh: rule: tag order taga, tagb, received outer, received inner");
	rule(9, BIT(2), BIT(31), TAG(2, 7, 6), BIT(31) | TAG(11, 5, 6));
	expect(rhas("\"tags\":3,\"vid\":7,\"prio\":2,\"vid_copy\":null,\"prio_copy\":null,\"added\":1,\"removed\":0,\"stack\":[{\"src\":\"tagb\""),
	       "vh: rule: treatments 11-15 add no tag (taga 11 skipped, tagb on top)");
	rule(9, BIT(0) | BIT(1), BIT(31), NONE_TAG, BIT(31));
	expect(rhas("\"tags\":[0,1],") && rhas("\"from\":null,\"to\":null"), "vh: rule: two tag counts -> no from/to");
	rule(9, BIT(1) | BIT(26), BIT(31) | BIT(18), NONE_TAG, BIT(31));
	expect(rhas("\"unnamed_bits\":true}"), "vh: rule: a bit the oracle names nowhere is flagged");
	rule(9, BIT(1) | R_OPRIO(4), BIT(31) | BIT(25) | BIT(24), NONE_TAG, BIT(31) | BIT(26) | TAG(10, 4097, 3));
	expect(rhas("\"ethertype\":[4,5]") && rhas("\"from\":{\"tags\":1,\"vid\":null,\"prio\":4,\"inner_vid\":null,\"inner_prio\":null,\"ethertype\":null}") &&
	       rhas("\"vid_copy\":\"inner\",\"prio_copy\":\"dscp\""), "vh: rule: two ethertype filters -> no single ethertype; DSCP prio");
}

static void t_walk(void)
{
	struct qh_io io;
	strbuf sb;
	struct qh_opts o = { VH_GEM_IDS, NULL, 0 };
	memset(&FK, 0, sizeof FK);
	walk(&io, &sb, &o);
	expect(sb_ok(&sb) && FK.bad_verbs == 0 && FK.bad_tr == 0 && io.nerr == 0 && !io.dead, "vh: walk: clean, every row in bounds");
	expect(FK.per_verb[verb_ix("gpegpg")] == 4096 && FK.per_table[33] == 2 && FK.per_table[25] == 2 && FK.per_table[67] == 8 &&
	       FK.per_table[65] == 88 && FK.per_verb[verb_ix("gpevtfg")] == 2 && FK.per_table[17] == 1,
	       "vh: walk: 4096 GEM IDs, two rows per kept GEM port, 8 LAN + 88 bridge port rows, each referenced filter once");
	/* ext VLAN sets referenced: GEM 391 US -> 2, DS -> 3; LAN 0 ingress 0, egress 1, mc ingress 5 */
	expect(FK.per_table[41] == 6 && FK.ev11 == 0, "vh: walk: each referenced ext VLAN set read once (never a void LAN row's pointer)");
	/* rules: set 0 rows 0..2 (end at 2) = 3 rule + 3 treatment; set 1 row 64 (empty, end) = 1; set 2 rows 128..191 = 64 + 64;
	 * set 9 rows 1020..1023 (the table ends) = 4 + 4 */
	expect(FK.per_table[42] == 3 + 1 + 64 + 4 && FK.per_table[43] == 3 + 64 + 4, "vh: walk: rules read until the end bit, at most 64, "
	       "a treatment only for a valid rule");
	expect(has(&sb, "\"gem_ports\":[{\"id\":100,\"idx\":0,\"is_omci\":0,\"is_mc\":0,\"direction\":3,\"us\":{\"incremental\":0,"
			"\"ext_vlan\":null},\"ds\":{\"lan_port\":1,\"bridge_ports\":[4,5],\"ext_vlan\":null}},") &&
	       has(&sb, "{\"id\":391,\"idx\":3,\"is_omci\":0,\"is_mc\":0,\"direction\":3,\"us\":{\"incremental\":0,\"ext_vlan\":"
		   "{\"index\":2,\"mode\":1}},\"ds\":{\"lan_port\":0,\"bridge_ports\":[1],\"ext_vlan\":{\"index\":3,\"mode\":2}}}]"),
	       "vh: walk: GEM ports: US/DS ext VLAN pointers (W631 §1.1/§1.2), errorcode != 0 dropped");
	expect(has(&sb, "\"lan_ports\":[{\"idx\":0,\"incremental\":1,\"ingress\":{\"index\":0,\"mode\":2},\"egress\":{\"index\":1,"
			"\"mode\":1},\"egress2\":{\"index\":9,\"mode\":0},\"mc_ingress\":{\"index\":5},\"mc_egress\":null,"
			"\"interworking\":{\"option\":0,\"bridge_port\":7,\"base_queue\":128}},{\"idx\":4,\"incremental\":0,"
			"\"ingress\":null,\"egress\":null,\"egress2\":null,\"mc_ingress\":null,\"mc_egress\":null,"
			"\"interworking\":{\"option\":0,\"bridge_port\":0,\"base_queue\":0}}]"),
	       "vh: walk: LAN ports: valid rows only, their five ext VLAN pointers (W642 §1.6) and the upstream bridge port (w4)");
	expect(has(&sb, "\"bridge_ports\":[{\"idx\":0,\"bridge\":2,\"tp_type\":1,\"tp\":3,\"state\":3,\"ingress_filter\":7,"
			"\"egress_filter\":7,\"ingress_untagged_drop\":1,\"egress_untagged_drop\":0},{\"idx\":1,\"bridge\":0,\"tp_type\":0,"
			"\"tp\":4,\"state\":0,\"ingress_filter\":null,\"egress_filter\":null,") && has(&sb, "{\"idx\":87,"),
	       "vh: walk: bridge ports: valid rows, filters only when enabled (W642 §1.5)");
	expect(has(&sb, "\"tagging_filters\":[{\"idx\":7,\"tci_mask\":4095,\"pass_on_match\":1,\"tagged_drop\":0,\"tagged_pass\":0,"
			"\"investigate\":\"vid\",\"tagged\":\"positive\",\"untagged_drop_bit\":1,\"tcis\":[24676,200],\"vids\":[100,200]}]"),
	       "vh: walk: tagging filters: gpevtfg's list, -3011 = absent, the raw row's w0[16]");
	expect(has(&sb, "\"ext_vlans\":[{\"idx\":0,\"valid\":1,\"input_tpid\":33024,\"output_tpid\":34984,\"rule_ptr\":0,\"dscp_ptr\":2,"
			"\"used_by\":[{\"by\":\"lan_ingress\",\"gem\":null,\"lan_port\":0,\"mode\":2}],\"rules\":[{\"row\":0,") &&
	       has(&sb, "{\"row\":2,\"treatment_valid\":1,") && has(&sb, "],\"rule_count\":3,\"rows_read\":3,\"end_seen\":true}"),
	       "vh: walk: ext VLAN set: TPIDs, pointer, who uses it, its rules up to the end bit");
	expect(has(&sb, "{\"idx\":1,\"valid\":1,\"input_tpid\":33024,\"output_tpid\":33024,\"rule_ptr\":64,\"dscp_ptr\":0,\"used_by\":"
			"[{\"by\":\"lan_egress\",\"gem\":null,\"lan_port\":0,\"mode\":1}],\"rules\":[],\"rule_count\":0,\"rows_read\":1,\"end_seen\":true}"),
	       "vh: walk: an empty set (slot 0 invalid + end) has no rules");
	expect(has(&sb, "\"used_by\":[{\"by\":\"gem_us\",\"gem\":391,\"lan_port\":null,\"mode\":1}],") && has(&sb, "\"rule_count\":64,\"rows_read\":64,"
			"\"end_seen\":false}") && has(&sb, "{\"idx\":3,\"valid\":0,") && has(&sb, "\"by\":\"gem_ds\",\"gem\":391,\"lan_port\":null,\"mode\":2}],"
			"\"rules\":[],\"rule_count\":0,\"rows_read\":0,\"end_seen\":false}") && has(&sb, "\"by\":\"lan_mc_ingress\""),
	       "vh: walk: no end bit -> 64 rows and end_seen false; a void set reads no rule");
	expect(io.calls == FK.calls && has(&sb, "\"errors\":[],\"cost_ms\":0}"), "vh: walk: calls counted, the tail");
}

static void t_bounds(void)
{
	struct qh_io io;
	strbuf sb;
	static const u16 ids[] = { 391 };
	struct qh_opts o = { 0, ids, 1 };
	memset(&FK, 0, sizeof FK);
	FK.rule_end_never = true;                            /* set 0: rows 0..2 valid, then invalid rows, never an end bit */
	walk(&io, &sb, &o);
	expect(FK.per_verb[verb_ix("gpegpg")] == 1 && FK.bad_tr == 0 && !io.dead, "vh: gem: an ID list asks those only");
	expect(has(&sb, "\"rule_ptr\":0,\"dscp_ptr\":2,") && has(&sb, "\"rule_count\":3,\"rows_read\":64,\"end_seen\":false}"),
	       "vh: bounds: without an end bit a set stops after 64 rows (ONU_GPE_MAX_VLANS), invalid rows skipped");
	expect(has(&sb, "\"rule_ptr\":1020,") && has(&sb, "\"rule_count\":4,\"rows_read\":4,\"end_seen\":false}"),
	       "vh: bounds: a set never reads past the rule table's last row (1023)");
}

static void t_errors(void)
{
	struct qh_io io;
	strbuf sb;
	struct qh_opts o = { VH_GEM_IDS, NULL, 0 };
	memset(&FK, 0, sizeof FK);
	FK.die_at = 4096 + 4 + 3;                            /* the 3rd LAN port row */
	walk(&io, &sb, &o);
	expect(io.dead && FK.calls == FK.die_at && has(&sb, "\"errors\":[\"transport:gpetr\"]") && has(&sb, "\"bridge_ports\":[]") &&
	       has(&sb, "\"ext_vlans\":[]") && sb_ok(&sb), "vh: errors: a dead transport stops the walk, said once");
	memset(&FK, 0, sizeof FK);
	FK.short_words = true;
	walk(&io, &sb, &o);
	expect(has(&sb, "\"errors\":[\"parse:gpetr\"]") && has(&sb, "\"lan_ports\":[]") && has(&sb, "\"us\":null,\"ds\":null") && !io.dead,
	       "vh: errors: a row with the wrong word count is a parse error, never decoded");
}

#if !defined(__mips__)
static int emit(const char *path)
{
	struct qh_io io;
	strbuf sb;
	static char full[600 * 1024];
	struct qh_opts o = { VH_GEM_IDS, NULL, 0 };
	strbuf f;
	FILE *fp;
	memset(&FK, 0, sizeof FK);
	walk(&io, &sb, &o);
	sb_init(&f, full, sizeof full);
	omng_env_open(&f, "vlan_hw", "t", 7);
	sb_puts(&f, ",\"vlan_hw\":");
	sb_puts(&f, sb.buf);
	omng_env_close(&f, 0, 5);
	if (!sb_ok(&f) || !(fp = fopen(path, "w"))) return 2;
	fwrite(f.buf, 1, f.len, fp);
	fclose(fp);
	return 0;
}
#endif

int main(int argc, char **argv)
{
#if !defined(__mips__)
	if (argc == 3 && str_eq(argv[1], "--emit")) return emit(argv[2]);
#endif
	(void)argc;
	(void)argv;
	t_cmd();
	t_tr();
	t_rule();
	t_walk();
	t_bounds();
	t_errors();
	SAY("vh_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
