/* SPDX-License-Identifier: GPL-2.0-only */
/*@ qh_test.c — unit tests of qh.c, qos_hw's pure tier (TASKS #498 phase 5). Host x86_64 + ASan/UBSan and MIPS under qemu.
 * Every assertion name starts with "qh:"; the mutation runner (test/qh_mutate.py) keys on them.
 *
 *   qh_test                run every test
 *   qh_test --emit FILE    (host only) write the synthetic walk's document (the golden-schema check of qh_sbx.py)
 *
 * The fake transport is a synthetic GPE (no unit data): 2 valid T-CONTs of 32, 3 GEM port IDs of 4096 (with their US / DS GEM
 * port table rows, W631: valid, void, an errored read), 3 enabled queues, 2 schedulers, 1 shaper, 2 meters; every command it
 * receives is logged and checked against the verb table, and every `gpetr` against the two tables and their 256 rows.
 */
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

/* ---------------------------------------------------------------------------------------------- the fake GPE */
struct fake {
	u32 calls, bad_verbs, per_verb[16];
	u32 die_at;                 /* the transport fails from this call on (0 = never) */
	const char *drop_field;     /* a reply of `drop_verb` lacks this field */
	const char *drop_verb;
	bool eio_verb_tcont;        /* gpe_tcont_get answers -EIO (no text) */
	bool tr_words_short;        /* gpetr prints one word too few */
	u32 bad_tr;                 /* gpetr commands outside table 25 / 33, row 0..255 */
};
static struct fake FK;

static s32 verb_ix(const char *v)
{
	for (u32 i = 0; i < qh_verbs_n; i++)
		if (str_eq(v, qh_verbs[i].verb)) return (s32)i;
	return -1;
}

static long fake_call(void *ctx, const char *cmd, char *rep, u32 cap)
{
	struct fake *f = ctx;
	char verb[40];
	u32 n = 0, a = 0;
	strbuf sb;
	const char *sp = strchr(cmd, ' ');
	u32 row = 0;
	f->calls++;
	if (f->die_at && f->calls >= f->die_at) return -EPIPE;
	if (!sp || (u32)(sp - cmd) >= sizeof verb) { f->bad_verbs++; return -EIO; }
	n = (u32)(sp - cmd);
	memcpy(verb, cmd, n);
	verb[n] = 0;
	if (str_eq(verb, "gpetr")) {                    /* "gpetr <table> <row>" */
		const char *e;
		if (parse_u32(sp + 1, &e, 10, &a) || *e != ' ' || parse_u32_full(e + 1, 10, &row)) { f->bad_verbs++; return -EIO; }
		if ((a != 25 && a != 33) || row >= 256) f->bad_tr++;
	} else if (parse_u32_full(sp + 1, 10, &a)) {
		f->bad_verbs++;
		return -EIO;
	}
	s32 vi = verb_ix(verb);
	if (vi < 0) { f->bad_verbs++; return -EIO; }
	f->per_verb[vi]++;
	sb_init(&sb, rep, cap);
	if (str_eq(verb, "gpetr")) {
		/* rows in DATA order (d[0] = w0), printed reversed like the driver (gpe_table_raw_swap) */
		u32 d[4] = { 0, 0, 0, 0 }, nw = a == 33 ? 2 : 4;
		if (a == 33 && row == 0) { d[0] = 5; d[1] = 0x80000000u; }                       /* queue 5 */
		if (a == 33 && row == 1) {                                                       /* queue 200, meter 10, ext VLAN 9 */
			d[0] = 0x80000000u | (3u << 28) | (4u << 22) | (1u << 16) | (1u << 15) | (9u << 8) | 200u;
			d[1] = 0x80000000u | 10u;
		}
		if (a == 33 && row == 2) { sb_puts(&sb, "errorcode=-1\n"); return (long)sb.len; }
		if (a == 25 && row == 0) {                                                       /* two bridge ports 3, 10 */
			d[0] = 0x00000a03u;
			d[2] = (2u << 26) | (5u << 21) | (1u << 20) | (7u << 13) | (1u << 9) | 16u;
			d[3] = 0x80000000u | (1u << 21) | (2u << 17) | (1u << 12) | (3u << 3) | 6u;
		}
		if (a == 25 && row == 2) { d[0] = 17; d[3] = 0x80000000u | (1u << 28) | (1u << 20) | 5u; }  /* mc, loop to queue 17 */
		sb_puts(&sb, "errorcode=0 data=");
		for (u32 k = f->tr_words_short ? 1 : 0; k < nw; k++) sb_printf(&sb, "%08x ", d[nw - 1 - k]);
		sb_puts(&sb, "\n");
	} else if (str_eq(verb, "gpe_tcont_get")) {
		if (f->eio_verb_tcont) return -EIO;
		if (a >= 32) sb_printf(&sb, "errorcode=-5 tcont_idx=%u alloc_id=3228430336 reg_egress_port=1 pre_egress_port=2 ", a);
		else if (a == 0) sb_puts(&sb, "errorcode=0 tcont_idx=0 alloc_id=1024 reg_egress_port=0 pre_egress_port=127 ");
		else if (a == 3) sb_puts(&sb, "errorcode=0 tcont_idx=3 alloc_id=1100 reg_egress_port=127 pre_egress_port=127 ");
		else sb_printf(&sb, "errorcode=0 tcont_idx=%u alloc_id=255 reg_egress_port=127 pre_egress_port=127 ", a);
	} else if (str_eq(verb, "gpegpg")) {
		u32 idx = a == 1024 ? 0 : a == 1100 ? 1 : a == 2000 ? 2 : 99;
		if (idx == 99)    /* the driver prints its uninitialised out struct on an error (seen on the unit): never parsed */
			sb_printf(&sb, "errorcode=-3011 gem_port_id=%u gem_port_index=77 gem_port_is_omci=0 gem_port_is_mc=0 "
				     "data_direction=0 gem_port_enable=0 encryption_enable=0 ", a);
		else
			sb_printf(&sb, "errorcode=0 gem_port_id=%u gem_port_index=%u gem_port_is_omci=%u gem_port_is_mc=%u "
				     "data_direction=%u gem_port_enable=1 encryption_enable=%u ", a, idx, idx == 0, idx == 2,
				     idx == 2 ? 2 : 3, idx == 1);
	} else if (str_eq(verb, "gpeeqcg")) {
		bool en = a == 0 || a == 5 || a == 200;
		sb_printf(&sb, "errorcode=0 index=%u enable=%u sbin_enable=1 weight=%u wred_enable=0 avg_weight=3 "
			     "drop_threshold_unassigned=4 reservation_threshold=40 drop_threshold_red=0 drop_threshold_green_max=1280 "
			     "drop_threshold_green_min=1200 drop_threshold_yellow_max=1100 drop_threshold_yellow_min=1000 "
			     "drop_probability_green=0 drop_probability_yellow=5 coloring_mode=%u ", a, en, a + 1, a == 5 ? 2 : 0);
	} else if (str_eq(verb, "gpeeqg")) {
		u32 epn = a == 200 ? 64 : 0, sbin = a == 5 ? 9 : a == 200 ? 520 : 0;
		sb_printf(&sb, "errorcode=0 index=%u egress_port_number=%u scheduler_input=%u ", a, epn, sbin);
	} else if (str_eq(verb, "gpescg")) {
		sb_printf(&sb, "errorcode=0 index=%u output_enable=%u weight=%u ", a, a < 2, a * 10);
	} else if (str_eq(verb, "gpe_scheduler_get")) {
		sb_printf(&sb, "errorcode=0 index=%u use_tcont=%u level=%u scheduler_id=65280 port_idx=255 "
			     "connected_scheduler_index=93 use_regular=0 scheduler_policy=2 priority_weight=0 ", a, a == 0, a + 1);
	} else if (str_eq(verb, "gpetbscg")) {
		sb_printf(&sb, "errorcode=0 index=%u enable=%u mode=0 cir=312500000 pir=312500000 cbs=16000000 pbs=16000000 ", a,
			     a == 7);
	} else if (str_eq(verb, "gpetbsg")) {
		sb_printf(&sb, "errorcode=0 index=%u tbs_scheduler_block_input=9 ", a);       /* queue 5's input */
	} else if (str_eq(verb, "gpemcg")) {
		if (a == 0 || a == 10)
			sb_printf(&sb, "errorcode=0 index=%u cir=1000 pir=2000 cbs=100 pbs=200 color_aware=0 mode=1 ", a);
		else
			sb_printf(&sb, "errorcode=-3011 index=%u cir=0 pir=0 cbs=0 pbs=0 color_aware=0 mode=0 ", a);
	} else if (str_eq(verb, "gpeepcg")) {
		sb_printf(&sb, "errorcode=0 epn=%u enable=1 egress_port_threshold_unassigned=1375 egress_port_threshold_green=1300 "
			     "egress_port_threshold_yellow=1200 egress_port_threshold_red=1100 ", a);
	}
	if (f->drop_verb && str_eq(verb, f->drop_verb) && f->drop_field) {   /* remove " <field>=<value>" */
		char *p = (char *)strstr(rep, f->drop_field);
		if (p) *p = 'X';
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
	qh_collect(io, sb, o);
}

static bool has(const strbuf *sb, const char *s) { return strstr(sb->buf, s) != NULL; }

/* ---------------------------------------------------------------------------------------------- tests */
static void t_parse(void)
{
	u32 v = 0;
	s32 e = 0;
	expect(qh_field("errorcode=0 index=5 enable=1 sbin_enable=0 ", "enable", &v) && v == 1, "qh: parse: enable is not sbin_enable");
	expect(qh_field("errorcode=0 sbin_enable=0 enable=1", "enable", &v) && v == 1, "qh: parse: a field after its suffix twin");
	expect(qh_field("a=0x1F ", "a", &v) && v == 31, "qh: parse: hex");
	expect(!qh_field("a=-1 ", "a", &v) && !qh_field("a=12x ", "a", &v) && !qh_field("a= ", "a", &v), "qh: parse: garbage refused");
	expect(!qh_field("a=4294967296 ", "a", &v) && qh_field("a=4294967295", "a", &v) && v == 0xffffffffu, "qh: parse: u32 range");
	expect(!qh_field("xa=1 ", "a", &v), "qh: parse: a field is a whole token");
	expect(qh_errorcode("errorcode=-3011 x=1", &e) && e == -3011 && qh_errorcode("errorcode=0", &e) && e == 0,
	       "qh: parse: errorcode signed");
	expect(!qh_errorcode("x=1 ", &e) && !qh_errorcode("errorcode=- ", &e), "qh: parse: errorcode missing / empty");
}

static void t_cmd(void)
{
	char b[48];
	u32 bad = 0;
	expect(qh_cmd(b, sizeof b, "gpeeqcg", 255) == 11 && str_eq(b, "gpeeqcg 255"), "qh: cmd: built");
	static const char *const refuse[] = { "gpeeqcs", "gpe_egress_queue_cfg_set", "gtcag", "onurg", "gpegcg", "gtctcr",
		"gpe_tcont_set", "gtc_total_counter_reset", "gpeeqsg", "", "gpegpg;true" };
	for (u32 i = 0; i < ARRAY_LEN(refuse); i++) bad += qh_cmd(b, sizeof b, refuse[i], 0) >= 0;
	expect(bad == 0 && qh_cmd(b, sizeof b, NULL, 0) < 0, "qh: cmd: every verb outside the table is refused");
	expect(qh_cmd(b, 8, "gpe_scheduler_get", 1) < 0, "qh: cmd: no room refused");
	bad = 0;
	for (u32 i = 0; i < qh_verbs_n; i++) {
		const char *v = qh_verbs[i].verb;
		u32 n = (u32)strlen(v);
		bool get = (n > 1 && v[n - 1] == 'g') || (n > 4 && str_eq(v + n - 4, "_get"));
		bool tr = str_eq(v, "gpetr") && str_eq(qh_verbs[i].cls, "COP");    /* the one table read */ /*@ W631 */
		bad += !(get || tr) || strstr(v, "counter") || strstr(v, "reset") || strstr(v, "_set") ||
		       !(tr || str_eq(qh_verbs[i].cls, "NONE") || str_eq(qh_verbs[i].cls, "IND"));
	}
	expect(bad == 0, "qh: cmd: the table holds getters of class NONE / IND, and gpetr (COP) only");
	/*@ the live sampler's never-list (DESIGN §15) covers qos_hw's command set: no verb of the table is on it, and qh_cmd refuses
	 * a never-list verb even if one were added to the table */
	bad = 0;
	for (u32 i = 0; i < qh_verbs_n; i++) bad += ngd_live_verb_forbidden(qh_verbs[i].verb);
	expect(bad == 0, "qh: never-list: no qos_hw verb is on the sampler's never-list");
	static const char *const never[] = { "gtcag", "gtc_counter_get", "gpegcg", "gpe_gem_counter_get", "lan_counter_get",
		"gtctcr", "lanplsg", "calmr1490g", "gtccg", "gtcpg", "wolcg", "onurg", "gtc_counter_reset", "cal_mpd_gain_find" };
	bad = 0;
	for (u32 i = 0; i < ARRAY_LEN(never); i++) bad += !ngd_live_verb_forbidden(never[i]) || qh_cmd(b, sizeof b, never[i], 0) >= 0;
	expect(bad == 0, "qh: never-list: every never-list verb is refused by qh_cmd");
}

static void t_tr(void)
{
	char b[48];
	u32 bad = 0;
	expect(qh_cmd_tr(b, sizeof b, 33, 0) == 10 && str_eq(b, "gpetr 33 0") && qh_cmd_tr(b, sizeof b, 25, 255) == 12 &&
	       str_eq(b, "gpetr 25 255"), "qh: tr: the two GEM port tables, rows 0..255");
	static const u32 refuse[][2] = { { 33, 256 }, { 25, 1024 }, { 33, 65536 }, { 33, 0x10000u | 5u }, { 24, 0 }, { 26, 0 },
					 { 42, 0 }, { 0, 0 }, { 64, 0 }, { 0xffffffffu, 0 }, { 33, 0xffffffffu } };
	for (u32 i = 0; i < ARRAY_LEN(refuse); i++) bad += qh_cmd_tr(b, sizeof b, refuse[i][0], refuse[i][1]) >= 0;
	expect(bad == 0, "qh: tr: any other table, any row >= 256 refused (an unmasked row would change the COP command)");
	expect(qh_cmd(b, sizeof b, "gpetr", 33) < 0, "qh: tr: the one-argument builder refuses gpetr");
	expect(qh_cmd_tr(b, 10, 33, 0) < 0, "qh: tr: no room refused");
}

static void t_words(void)
{
	u32 w[4] = { 0, 0, 0, 0 };
	expect(qh_words("errorcode=0 data=80000000 0000000a \n", w, 2) && w[0] == 0x80000000u && w[1] == 10,
	       "qh: words: the driver's reply, in printed order");
	expect(qh_words("errorcode=0 data=00000001 00000002 00000003 DEADbeef \r\n", w, 4) && w[3] == 0xdeadbeefu,
	       "qh: words: four words, either hex case");
	expect(!qh_words("errorcode=0 data=80000000 \n", w, 2) && !qh_words("errorcode=0 data=1 2 \n", w, 2) &&
	       !qh_words("errorcode=0 data=00000001 00000002 00000003 \n", w, 2) && !qh_words("errorcode=0 data=0000000g 00000000 ", w, 2) &&
	       !qh_words("errorcode=0 data=00000000 00000000x", w, 2) && !qh_words("errorcode=-5\n", w, 2) &&
	       !qh_words("errorcode=0 xdata=00000000 00000000 ", w, 2), "qh: words: anything but exactly n 8-digit words refused");
}

static void t_walk(void)
{
	struct qh_io io;
	strbuf sb;
	struct qh_opts o = { QH_GEM_IDS, NULL, 0 };
	memset(&FK, 0, sizeof FK);
	walk(&io, &sb, &o);
	expect(sb_ok(&sb) && FK.bad_verbs == 0 && io.nerr == 0 && !io.dead, "qh: walk: clean");
	expect(FK.per_verb[verb_ix("gpe_tcont_get")] == 32 && FK.per_verb[verb_ix("gpegpg")] == 4096 &&
	       FK.per_verb[verb_ix("gpetr")] == 6 && FK.bad_tr == 0 &&
	       FK.per_verb[verb_ix("gpeeqcg")] == 256 && FK.per_verb[verb_ix("gpeeqg")] == 3 &&
	       FK.per_verb[verb_ix("gpescg")] == 128 && FK.per_verb[verb_ix("gpe_scheduler_get")] == 2 &&
	       FK.per_verb[verb_ix("gpetbscg")] == 256 && FK.per_verb[verb_ix("gpetbsg")] == 1 &&
	       FK.per_verb[verb_ix("gpemcg")] == 256 && FK.per_verb[verb_ix("gpeepcg")] == 2,
	       "qh: walk: the bounds (32 T-CONTs, 4096 GEM IDs, 256 queues, 128 schedulers, 256 shapers, 256 meter pairs), "
	       "a second getter only for kept objects, two table rows per kept GEM port, egress ports only the used ones");
	expect(io.calls == FK.calls && has(&sb, "\"calls\":5038,"), "qh: walk: calls counted");
	expect(has(&sb, "\"tconts\":[{\"idx\":0,\"alloc_id\":1024,\"egress_port\":0,\"preempt_port\":null},"
			"{\"idx\":3,\"alloc_id\":1100,\"egress_port\":null,\"preempt_port\":null}]"),
	       "qh: walk: T-CONTs: alloc_id 255 dropped, port 127 = null");
	expect(has(&sb, "\"gem_ports\":[{\"id\":1024,\"idx\":0,\"is_omci\":1,\"is_mc\":0,\"direction\":3,\"enable\":1,"
			"\"encryption\":0,") && has(&sb, "{\"id\":1100,") && has(&sb, "{\"id\":2000,\"idx\":2,\"is_omci\":0,\"is_mc\":1,\"direction\":2,") &&
	       !has(&sb, "\"idx\":77"), "qh: walk: GEM ports: errorcode != 0 dropped (its stale fields never read)");
	expect(has(&sb, "{\"idx\":5,\"egress_port\":0,\"sbin\":9,\"scheduler\":1,\"input\":1,\"tcont\":0,\"weight\":6,\"mode\":2,") &&
	       has(&sb, "{\"idx\":200,\"egress_port\":64,\"sbin\":520,\"scheduler\":65,\"input\":0,\"tcont\":null,") &&
	       !has(&sb, "{\"idx\":1,\"egress_port\""), "qh: walk: queues: enabled only, topology + T-CONT by egress port");
	expect(has(&sb, "\"p_yellow\":5,\"path\":[1,93],\"shaper\":7}") && has(&sb, "\"path\":[0],\"shaper\":null}") &&
	       has(&sb, "\"path\":[65],\"shaper\":null}"), "qh: walk: queues: the scheduler path (followed through kept, "
	       "chained schedulers only; a T-CONT end stops it) and the shaper on the queue's own input");
	expect(has(&sb, "\"encryption\":0,\"us_valid\":1,\"us\":{\"queue\":5,\"egress_port\":0,\"tcont\":0,\"meter\":null,"
			"\"queue_marking\":0,\"color_marking\":0,\"exception_profile\":0,\"ext_vlan\":null}"),
	       "qh: gem rows: US row -> queue, its egress port and T-CONT (words un-reversed)");
	expect(has(&sb, "\"us_valid\":1,\"us\":{\"queue\":200,\"egress_port\":64,\"tcont\":null,\"meter\":10,\"queue_marking\":4,"
			"\"color_marking\":1,\"exception_profile\":3,\"ext_vlan\":9}"), "qh: gem rows: US row bit fields (W631 §1.1)");
	expect(has(&sb, "\"ds_valid\":1,\"ds\":{\"bridge_ports\":[3,10],\"loop\":0,\"lan_port\":2,\"queue_select\":1,"
			"\"queue_offset\":3,\"mc\":0,\"interworking\":6,\"meter\":16,\"color_marking\":2,\"exception_profile\":5,"
			"\"ext_vlan\":7}}"), "qh: gem rows: DS row bit fields (W631 §1.2), max bridge index + 1 bridge ports");
	expect(has(&sb, "\"ds_valid\":0,\"ds\":null}") && has(&sb, "\"us_valid\":null,\"us\":null,\"ds_valid\":1,\"ds\":{"
			"\"bridge_ports\":[17],\"loop\":1,\"lan_port\":0,\"queue_select\":0,\"queue_offset\":0,\"mc\":1,"
			"\"interworking\":5,\"meter\":null,"), "qh: gem rows: a void row -> valid 0 + null; a failed read -> null + null");
	expect(has(&sb, "\"schedulers\":[{\"idx\":0,\"weight\":0,\"level\":1,\"use_tcont\":1,") &&
	       has(&sb, "{\"idx\":1,\"weight\":10,\"level\":2,\"use_tcont\":0,") && !has(&sb, "{\"idx\":2,\"weight\""),
	       "qh: walk: schedulers: output_enable only");
	expect(has(&sb, "\"shapers\":[{\"idx\":7,\"mode\":0,\"cir\":312500000,\"pir\":312500000,\"cbs\":16000000,\"pbs\":16000000,"
			"\"sbin\":9,\"scheduler\":1,\"input\":1}]"), "qh: walk: shapers: enabled only, with their scheduler input");
	expect(has(&sb, "\"meters\":[{\"idx\":0,\"cir\":1000,") && has(&sb, "{\"idx\":10,\"cir\":1000,") && !has(&sb, "{\"idx\":2,\"cir\""),
	       "qh: walk: meters: even indices, errorcode 0 only");
	expect(has(&sb, "\"egress_ports\":[{\"epn\":0,\"enable\":1,") && has(&sb, "{\"epn\":64,") && !has(&sb, "{\"epn\":127"),
	       "qh: walk: egress ports: those a T-CONT or queue names");
	expect(has(&sb, "\"errors\":[],\"cost_ms\":0}"), "qh: walk: the tail");
}

static void t_gem_options(void)
{
	struct qh_io io;
	strbuf sb;
	static const u16 ids[] = { 1100, 5000, 7 };
	struct qh_opts o = { 0, NULL, 0 };
	memset(&FK, 0, sizeof FK);
	walk(&io, &sb, &o);
	expect(FK.per_verb[verb_ix("gpegpg")] == 0 && has(&sb, "\"gem_ports\":[]"), "qh: gem: --gem-max 0 skips the walk");
	memset(&FK, 0, sizeof FK);
	o.gem_ids = ids;
	o.n_gem_ids = 3;
	walk(&io, &sb, &o);
	expect(FK.per_verb[verb_ix("gpegpg")] == 2 && has(&sb, "\"gem_ports\":[{\"id\":1100,\"idx\":1,") && !has(&sb, "\"id\":7,"),
	       "qh: gem: an ID list asks those (in range) only");
	memset(&FK, 0, sizeof FK);
	o.n_gem_ids = 0;
	o.gem_id_end = 1500;
	walk(&io, &sb, &o);
	expect(FK.per_verb[verb_ix("gpegpg")] == 1500 && has(&sb, "{\"id\":1100,") && !has(&sb, "{\"id\":2000,"), "qh: gem: --gem-max N");
}

static void t_errors(void)
{
	struct qh_io io;
	strbuf sb;
	struct qh_opts o = { QH_GEM_IDS, NULL, 0 };
	memset(&FK, 0, sizeof FK);
	FK.die_at = 40;                                      /* in the scheduler walk */
	walk(&io, &sb, &o);
	expect(io.dead && FK.calls == 40 && has(&sb, "\"errors\":[\"transport:gpescg\"]") && has(&sb, "\"queues\":[]") &&
	       has(&sb, "\"gem_ports\":[]") && has(&sb, "\"tconts\":[{\"idx\":0,") && sb_ok(&sb),
	       "qh: errors: a dead transport stops the walk, said once");
	memset(&FK, 0, sizeof FK);
	FK.die_at = 1960;                                    /* the first gpetr: 934 commands before the GEM walk + gpegpg 0..1024 */
	walk(&io, &sb, &o);
	expect(io.dead && FK.calls == 1960 && has(&sb, "\"errors\":[\"transport:gpetr\"]") &&
	       has(&sb, "{\"id\":1024,\"idx\":0,\"is_omci\":1,\"is_mc\":0,\"direction\":3,\"enable\":1,\"encryption\":0,"
		   "\"us_valid\":null,\"us\":null,\"ds_valid\":null,\"ds\":null}]") && sb_ok(&sb),
	       "qh: errors: the device dying on a table row: the GEM port kept with null rows, the walk stopped");
	memset(&FK, 0, sizeof FK);
	FK.tr_words_short = true;
	walk(&io, &sb, &o);
	expect(has(&sb, "\"errors\":[\"parse:gpetr\"]") && !has(&sb, "\"us_valid\":1") && !has(&sb, "\"ds_valid\":1") && !io.dead,
	       "qh: errors: a row with the wrong word count is a parse error, never decoded");
	memset(&FK, 0, sizeof FK);
	FK.drop_verb = "gpeeqg";
	FK.drop_field = "scheduler_input";
	walk(&io, &sb, &o);
	expect(has(&sb, "\"errors\":[\"parse:gpeeqg\"]") && has(&sb, "\"queues\":[]") && !io.dead, "qh: errors: a missing field "
	       "drops the object and names the verb once");
	memset(&FK, 0, sizeof FK);
	FK.drop_verb = "gpetbscg";
	FK.drop_field = "errorcode";
	walk(&io, &sb, &o);
	expect(has(&sb, "\"errors\":[\"parse:gpetbscg\"]") && has(&sb, "\"shapers\":[]"), "qh: errors: no errorcode = parse error");
	memset(&FK, 0, sizeof FK);
	FK.eio_verb_tcont = true;
	walk(&io, &sb, &o);
	expect(has(&sb, "\"tconts\":[]") && has(&sb, "\"errors\":[]") && !io.dead && has(&sb, "\"egress_ports\":[{\"epn\":0,"),
	       "qh: errors: a driver refusal (EIO) is an absent object, not an error");
}

#if !defined(__mips__)
static int emit(const char *path)
{
	struct qh_io io;
	strbuf sb;
	static char full[600 * 1024];
	struct qh_opts o = { QH_GEM_IDS, NULL, 0 };
	strbuf f;
	FILE *fp;
	memset(&FK, 0, sizeof FK);
	walk(&io, &sb, &o);
	sb_init(&f, full, sizeof full);
	omng_env_open(&f, "qos_hw", "t", 7);
	sb_puts(&f, ",\"qos_hw\":");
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
	t_parse();
	t_cmd();
	t_tr();
	t_words();
	t_walk();
	t_gem_options();
	t_errors();
	SAY("qh_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
