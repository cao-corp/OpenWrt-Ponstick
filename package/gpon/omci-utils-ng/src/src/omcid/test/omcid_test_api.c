/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_api.c — the ubus API's rt side (TASKS #632 N1.0; omcid_ubusapi.c) through a JSON test renderer of the reply
 * builder (sysglue/omcid_rb.h) — host + mips, no libubus. DESIGN_N1_UBUS_API §4 A5: the content is unit-tested here; the
 * real blobmsg path, the pipe equivalence on recorded sessions, the race, R1 and the mutants are
 * tools/omcid_exec_diff/api_xdiff.py's.
 *
 * The daemon environment is omcid_test_cli.c's (the PPTP template, -o 160 -g1): omcid_test_cli_env() & co. */
#include "omcid_test.h"
#include "omcid_cli.h"
#include "omcid_ubusapi.h"
#include "omcid_rbjson.h"
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

/* ======================================================= the JSON renderer: the product's (omcid_rbjson.c, the file's) */
static char g_jbuf[1u << 20];
static strbuf g_jsb;
static struct omcid_rbjson g_j;
static const struct omcid_rb_ops *g_jops;

static void j_begin(void)
{
	sb_init(&g_jsb, g_jbuf, sizeof g_jbuf);
	sb_putc(&g_jsb, '{');
	g_jops = omcid_rbjson_init(&g_j, &g_jsb, false);
}
static const char *j_end(void)
{
	sb_putc(&g_jsb, '}');
	return g_jbuf;
}

static const char *api(const struct omcid_api_req *r)
{
	j_begin();
	omcid_api_run(omcid_test_cli_ctx(), omcid_test_cli_mib(), r, g_jops);
	return j_end();
}

static bool has(const char *s, const char *needle) { return strstr(s, needle) != NULL; }

/* a number after `"key":` in s (the first one), -1 when absent */
static long jnum(const char *s, const char *key)
{
	char k[48];
	const char *p;
	long v = 0;
	snprintf(k, sizeof k, "\"%s\":", key);
	p = strstr(s, k);
	if (!p)
		return -1;
	p += strlen(k);
	while (*p >= '0' && *p <= '9')
		v = v * 10 + (*p++ - '0');
	return v;
}

/* ======================================================================================== the event sink (recorder) */
static struct { u32 n; char type[64][24]; char body[64][512]; } g_ev;
static char g_ebuf[4096];
static strbuf g_esb;
static struct omcid_rbjson g_ej;
static bool g_subs = true;
static bool ev_has(int obj) { (void)obj; return g_subs; }
static const struct omcid_rb_ops *ev_begin(int obj)
{
	(void)obj;
	sb_init(&g_esb, g_ebuf, sizeof g_ebuf);
	sb_putc(&g_esb, '{');
	return omcid_rbjson_init(&g_ej, &g_esb, false);
}
static void ev_send(int obj, const char *type)
{
	(void)obj;
	sb_putc(&g_esb, '}');
	if (g_ev.n < 64) {
		strlcpy(g_ev.type[g_ev.n], type, sizeof g_ev.type[0]);
		strlcpy(g_ev.body[g_ev.n], g_ebuf, sizeof g_ev.body[0]);
	}
	g_ev.n++;
}
static const struct omcid_ev_sink g_sink = { ev_has, ev_begin, ev_send };

/* the env's omcid section: a few members of each kind (the daemon's are omcid_cfg_render + omcid_api_facts_render) */
static void status_fix(const struct omcid_rb_ops *rb)
{
	rb->u32(rb->u, "version", 1);
	rb->str(rb->u, "config", "uci");
	rb->table_open(rb->u, "mib");
	rb->str(rb->u, "template", "x.ini");
	rb->u32(rb->u, "mes", 111);
	omcid_rb_kstr(rb, "error", "");
	rb->boolean(rb->u, "loaded", true);
	rb->table_open(rb->u, "edits");
	rb->array_open(rb->u, "moved");
	rb->array_close(rb->u);
	rb->array_open(rb->u, "values");
	omcid_rb_num(rb, NULL, 1);
	omcid_rb_num(rb, NULL, -2);
	omcid_rb_num(rb, NULL, 4294967296ll);
	rb->array_close(rb->u);
	rb->table_close(rb->u);
	rb->table_close(rb->u);
}
static u64 g_clock = 123456u;                        /*@ the env's clock (W914: the kept `cli` reply's expiry) */
static u64 fake_now(void) { return g_clock; }
static const struct omcid_api_env g_env = { .status = status_fix, .now_ms = fake_now };

static void req0(struct omcid_api_req *r, int kind)
{
	memset(r, 0, sizeof *r);
	r->kind = kind;
	r->values = r->meta = true;
}

/* ======================================================================================================= the tests */
static void t_api_basics(void)
{
	static struct omcid_api_req r;
	const char *s;
	omcid_test_cli_mib()->gen = 0;   /* the static MIB carries gen across the tests' builds (as across a daemon's) */
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	omcid_api_reset_state();
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	req0(&r, OMCID_API_MIB_STATE);
	s = api(&r);
	expect(has(s, "\"ok\":true") && jnum(s, "gen") == 1 && jnum(s, "seq") == 0 && jnum(s, "me_count") > 100,
	       "api: mib.state after the start = gen 1 seq 0");
	expect(has(s, "\"by\":\"start\""), "api: mib.state last_reset.by = start (the build)");
	/*@ status: the env's omcid section, its members rendered straight into the reply (W906: no text parsed back) */
	req0(&r, OMCID_API_STATUS);
	s = api(&r);
	expect(has(s, "\"template\":\"x.ini\"") && has(s, "\"values\":[1,-2,4294967296]") && has(s, "\"error\":null"),
	       "api: status = the section's values (strings, null, signed / 64-bit numbers, arrays)");
	expect(has(s, "\"events\":{\"omcid\":") && has(s, "\"api\":{\"served\":"), "api: status carries events + api blocks");
	/*@ (TASKS #658, W906 / W907: the JSON reader omcid_api_json_to_rb went with policy.test's `check` table, its last caller) */
	/* `services` = the Service Map document; with omcid_svc.c's no-op bodies (no compile
	 * has run) it is the EMPTY document — every member of the schema, the compile-derived ones null, the lists empty. Part 1
	 * replaces this check with its own (omcid/test/t_svc*) when it fills the bodies */ /*@ TASKS #672 (W970 §2.2, W972 step 0) */
	req0(&r, OMCID_API_SERVICES);
	expect(str_eq(api(&r), "{\"tool\":\"service_map\",\"v\":1,\"pid\":null,\"mib_gen\":null,\"compiled_ms\":null,\"router_point\":null,"
			      "\"lan\":null,\"untagged\":null,\"double_tagged\":null,\"service_check\":null,\"not_run\":[],\"not_run_more\":0,\"td_unit\":null,\"services\":[],\"tconts\":[],"
			      "\"local\":{\"untag\":null,\"tvlan\":[],\"mgmt_vid\":null,"
			      "\"mgmt_delivered\":null,\"mgmt_placed\":null,\"mgmt_why\":null,\"mgmt_reason\":null,\"refused\":[]},\"overlay\":[],\"conflicts\":[],\"unknown\":[],\"updated_s\":null}"),
	       "api: services before any compile = the empty Service Map document");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_basics);

/* me.get vs meadg (the pipe), the errors, the secret marks */
static void t_api_me_get(void)
{
	static struct omcid_api_req r;
	const char *s;
	char want[160];
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	req0(&r, OMCID_API_ME_GET);
	r.cls = 999;
	expect(has(api(&r), "\"errorcode\":-8"), "api: me.get class 999 -> -8 (no_class)");
	r.cls = 256;
	r.inst = 9;
	expect(has(api(&r), "\"errorcode\":-11"), "api: me.get 256/9 -> -11 (no_me)");
	r.inst = 0;
	s = api(&r);
	expect(has(s, "\"3\":{\"raw\":\"") && !has(s, "secret") && !has(s, "masked"),
	       "api: ONU-G attr 3 (serial) in clear, no secret / masked mark (D38: nothing on the unit masks)");
	/* meadg 2 0 1 == me.get {2, 0, attrs [1]} */
	req0(&r, OMCID_API_ME_GET);
	r.cls = 2;
	r.have = OMCID_AH_ATTRS;
	r.nattrs = 2;
	r.attrs[0] = 1;
	r.attrs[1] = 9;
	s = api(&r);
	{
		const char *p = omcid_test_cli_req("meadg 2 0 1\n");
		u32 v = 0;
		expect(strstr(p, "errorcode=0 attr_data=") == p, "api: meadg 2 0 1 answers");
		(void)parse_u32(p + 22, NULL, 16, &v);
		snprintf(want, sizeof want, "\"1\":{\"raw\":\"%02x\"}", v);
	}
	expect(has(s, want), "api: me.get 2/0 attr 1 == meadg 2 0 1");
	expect(has(s, "\"refused\":{\"9\":{\"error\":\"no_attr\",\"errorcode\":-7}}") &&
	       str_eq(omcid_test_cli_req("meadg 2 0 9\n"), "errorcode=-7\n"),
	       "api: me.get attr 9 refused -7 == meadg 2 0 9's");
	req0(&r, OMCID_API_ME_GET);
	r.cls = 2;
	r.have = OMCID_AH_INTERVAL;
	r.interval = 3;
	expect(has(api(&r), "\"errorcode\":-14"), "api: me.get interval 3 -> -14 (meg's)");
	/*@ W1135 (TASKS #726 A1): me.get asks the OLT path's validity rule — ME 310 attribute 6 (OMCID-FIX(me310 a6 at any omcc))
	 * at the env's -o 160 answers its rows, not "not_valid" -14 (sudo r677); attribute 7 stays refused -14 for both */
	expect(str_startswith(omcid_test_cli_req("mec 45 1\n"), "errorcode=0") &&
	       str_startswith(omcid_test_cli_req("mec 47 1 1 1 1 257 0 1 01 1 1\n"), "errorcode=0") &&
	       str_startswith(omcid_test_cli_req("mec 310 1 0 0 64 0 0\n"), "errorcode=0"), "api: ME 45 / 47 / 310 instance 1 made");
	req0(&r, OMCID_API_ME_GET);
	r.cls = 310;
	r.inst = 1;
	r.have = OMCID_AH_ATTRS;
	r.nattrs = 2;
	r.attrs[0] = 6;
	r.attrs[1] = 7;
	s = api(&r);
	expect(has(s, "\"6\":{\"rows\":[") && has(s, "\"refused\":{\"7\":{\"error\":\"not_valid\",\"errorcode\":-14}}") &&
	       !has(s, "\"6\":{\"error\""), "api: me.get 310 attr 6 at OMCC 0xA0 -> its rows (the OLT's rule), attr 7 -> -14");
	(void)omcid_test_cli_req("med 310 1\n");
	(void)omcid_test_cli_req("med 47 1\n");
	(void)omcid_test_cli_req("med 45 1\n");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_me_get);

/*@ the write cores (meads / mec / med: the command pipe, the one write path since W906 — TASKS #658 D3): the generation pair,
 * the origin, the events; B3d's seq + 1 */
static void t_api_writes_gen(void)
{
	struct mib *m;
	u32 seq0;
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	m = omcid_test_cli_mib();
	omcid_api_reset_state();
	omcid_api_set_env(&g_env);
	memset(&g_ev, 0, sizeof g_ev);
	g_subs = true;
	omcid_api_set_sink(&g_sink);
	seq0 = m->seq;
	expect(str_eq(omcid_test_cli_req("meads 2 0 1 05\n"), "errorcode=0\n") && m->mib_data_sync == 5 && m->seq > seq0,
	       "api: meads 2 0 1 05 -> data sync 5, seq moved");
	expect(g_ev.n >= 1 && str_eq(g_ev.type[g_ev.n - 1], "mib.change") && has(g_ev.body[g_ev.n - 1], "\"op\":\"set\"") &&
	       has(g_ev.body[g_ev.n - 1], "\"origin\":\"cli\""), "api: meads -> one mib.change {op set, origin cli}");
	/* create (template line) + delete */
	seq0 = m->seq;
	expect(str_eq(omcid_test_cli_req("mec 45 7 0 1 1 32768 20 2 15 0 0 300\n"), "errorcode=0\n") && mib_me_find(m, 45, 7) &&
	       mib_me_find(m, 45, 7)->origin == OMCID_ORIGIN_CLI && m->seq > seq0, "api: mec -> the ME, origin cli, seq moved");
	expect(str_eq(omcid_test_cli_req("mec 45 7 0 1 1 32768 20 2 15 0 0 300\n"), "errorcode=-10\n"),
	       "api: mec twice -> -10 (exists)");
	seq0 = m->seq;
	expect(strstr(omcid_test_cli_req("med 45 7\n"), "errorcode=0") && !mib_me_find(m, 45, 7) && m->seq == seq0 + 1u,
	       "api: med -> gone, seq + 1 (B3d)");
	expect(strstr(omcid_test_cli_req("med 45 7\n"), "errorcode=-11") != NULL, "api: med twice -> -11");
	expect(mib_me_find(m, 256, 0)->origin == OMCID_ORIGIN_TEMPLATE, "api: a template ME -> origin template");
	/* a rebuild: gen + 1, seq 0, the mib.reset event */
	{
		u32 g = m->gen;
		(void)omcid_test_cli_req("mr\n");
		expect(m->gen == g + 1u && m->seq == 0 && m->last_reset_by == OMCID_ORIGIN_CLI,
		       "api: mr (data sync 5) rebuilds: gen + 1, seq 0, by cli");
		expect(str_eq(g_ev.type[(g_ev.n - 1) % 64], "mib.reset") && has(g_ev.body[(g_ev.n - 1) % 64], "\"by\":\"cli\""),
		       "api: the rebuild sends mib.reset {by cli}");
	}
	/* no subscriber: nothing built, "ev" not counted */
	g_subs = false;
	{
		u32 n = g_ev.n;
		(void)omcid_test_cli_req("meads 2 0 1 06\n");
		expect(g_ev.n == n, "api: no subscriber -> no event built");
	}
	omcid_api_set_sink(NULL);
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_writes_gen);

/* mib.dump: one call vs pages (every page within its budget, the same MEs in md's order), the cursor guard */
static void t_api_dump_pages(void)
{
	static struct omcid_api_req r;
	static char one[1u << 20];
	static char cat[1u << 20];
	char cur[48];
	u32 pages = 0, catn = 0, maxp = 0;
	bool bad = false;
	struct mib *m;
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	m = omcid_test_cli_mib();
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	req0(&r, OMCID_API_MIB_DUMP);
	strlcpy(one, api(&r), sizeof one);
	expect(has(one, "\"next\":null") && jnum(one, "me_count") == (long)m->me_count, "api: one-call dump holds the MIB");
	cur[0] = 0;
	for (;;) {
		const char *s, *a, *b;
		req0(&r, OMCID_API_MIB_DUMP);
		r.max_bytes = 4096;
		if (cur[0]) {
			r.have = OMCID_AH_CURSOR;
			strlcpy(r.cursor, cur, sizeof r.cursor);
		}
		s = api(&r);
		pages++;
		if (g_jsb.len > maxp)
			maxp = g_jsb.len;
		a = strstr(s, "\"mes\":[");
		b = a ? strstr(a, "],\"classes\"") : NULL;
		if (!a || !b) {
			bad = true;
			break;
		}
		a += 7;
		if (catn && b > a)
			cat[catn++] = ',';
		memcpy(cat + catn, a, (u32)(b - a));
		catn += (u32)(b - a);
		cat[catn] = 0;
		a = strstr(s, "\"next\":\"");
		if (!a)
			break;
		a += 8;
		b = strchr(a, '"');
		memcpy(cur, a, (u32)(b - a));
		cur[b - a] = 0;
		if (pages > 1000) {
			bad = true;
			break;
		}
	}
	expect(!bad && pages > 5, "api: a 4096-byte paging walks the MIB in pages");
	expect(maxp <= 4096u, "api: every page within max_bytes (JSON renderer's bytes)");
	{
		const char *a = strstr(one, "\"mes\":["), *b = strstr(one, "],\"classes\"");
		expect(a && b && (u32)(b - a - 7) == catn && memcmp(a + 7, cat, catn) == 0,
		       "api: the pages' MEs concatenated == the one-call dump's, byte for byte");
	}
	/* the cursor guard: a store between pages -> "changed" */
	req0(&r, OMCID_API_MIB_DUMP);
	r.max_bytes = 4096;
	snprintf(r.cursor, sizeof r.cursor, "%u:%u:3", m->gen, m->seq);
	r.have = OMCID_AH_CURSOR;
	expect(has(api(&r), "\"ok\":true"), "api: a current cursor pages on");
	(void)omcid_test_cli_req("meads 2 0 1 09\n");
	expect(has(api(&r), "\"error\":\"changed\""), "api: a store since the cursor -> changed");
	strlcpy(r.cursor, "1:x:3", sizeof r.cursor);
	expect(has(api(&r), "\"error\":\"invalid\""), "api: a malformed cursor -> invalid");
	req0(&r, OMCID_API_MIB_DUMP);
	r.max_bytes = 100;
	expect(has(api(&r), "\"error\":\"invalid\""), "api: max_bytes under 4096 -> invalid");
	/* classes filter + values off */
	req0(&r, OMCID_API_MIB_DUMP);
	r.have = OMCID_AH_CLASSES;
	r.nclasses = 1;
	r.classes[0] = 256;
	r.values = false;
	{
		const char *s = api(&r);
		expect(has(s, "{\"class\":256,\"inst\":0,\"upload\":\"yes\",\"origin\":\"template\"}") && !has(s, "\"class\":2,"),
		       "api: classes [256], values false -> the list only");
	}
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_dump_pages);

/* the GTC serial planted in the harness's driver (a synthetic
 * canary) reaches ONU-G 3 AND both circuit packs' attribute 3 (6/0x0180, 6/0xff01: omcid answers them from the same ioctl),
 * IN CLEAR — mib.dump carries it at all three and me.get of a circuit pack too, with no "secret" / "masked" mark anywhere:
 * nothing on the unit masks; the logger's export is the one place that strips (pon_watch, the strippers). An argument
 * `mask_secret` (the pre-W815 API) is IGNORED (blobmsg drops an unknown member): the values stay. */ /*@ D38 (W815; W813 planted this canary to prove the opposite) */
static u32 count_of(const char *s, const char *needle)
{
	u32 n = 0, k = strlen(needle);
	for (const char *p = strstr(s, needle); p; p = strstr(p + k, needle))
		n++;
	return n;
}
static void t_api_serial_canary(void)
{
	static struct omcid_api_req r;
	static const u8 sn[8] = { 'Z', 'Z', 'C', 'N', 0xC4, 0x4A, 0x52, 0x59 };   /* synthetic: no unit's serial */
	const char *hex = "5a5a434ec44a5259";
	const char *s;
	u32 n;
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	omcid_test_cli_serial(sn);
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	req0(&r, OMCID_API_MIB_DUMP);
	s = api(&r);
	n = count_of(s, hex);
	expect(has(s, "\"next\":null") && n == 3u && !has(s, "\"secret\"") && !has(s, "\"masked\""),
	       "api: mib.dump carries the planted GTC serial IN CLEAR at ONU-G 3 and both circuit packs' attribute 3 (3), no "
	       "secret / masked mark anywhere (D38)");
	req0(&r, OMCID_API_ME_GET);
	r.cls = 6;
	r.inst = 0x0180;
	s = api(&r);
	expect(has(s, "\"3\":{\"raw\":\"5a5a434ec44a5259\"}") && has(s, "\"5\":{\"raw\":\"") && !has(s, "secret"),
	       "api: me.get 6/0x0180: the circuit pack's serial in clear (D38)");
	omcid_test_cli_serial(NULL);
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_serial_canary);

/* A2 (ii) on the template's MIB: for EVERY ME and attribute 1..16, me.get {attrs: [1..16]} answers what meadg C I A does —
 * the value bytes (a table attribute: meadg prints the stored row-sized bytes, me.get the rows: not compared), or the same
 * errorcode in "refused" (-7 not in the class, -14 not valid at this OMCC) */
static void t_api_me_get_vs_meadg(void)
{
	static struct omcid_api_req r;
	static char s[1u << 16];
	struct mib *m;
	u32 n = 0, bad = 0, refused14 = 0;
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	m = omcid_test_cli_mib();
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	for (struct me *me = omcid_mib_walk(m, NULL); me; me = omcid_mib_walk(m, me)) {
		req0(&r, OMCID_API_ME_GET);
		r.cls = me->class_id;
		r.inst = me->instance;
		r.have = OMCID_AH_ATTRS;
		r.nattrs = 16;
		for (u32 a = 0; a < 16; a++)
			r.attrs[a] = a + 1u;
		strlcpy(s, api(&r), sizeof s);
		for (u32 a = 1; a <= 16; a++) {
			char q[40], want[160], hx[520];
			const char *p, *e;
			int ec;
			u32 k = 0;
			snprintf(q, sizeof q, "meadg %u %u %u\n", me->class_id, me->instance, a);
			p = omcid_test_cli_req(q);
			if (strstr(p, "errorcode=") != p) {
				bad++;
				continue;
			}
			{
				const char *d = p + 10;
				bool neg = *d == '-';
				ec = 0;
				for (d += neg; *d >= '0' && *d <= '9'; d++)
					ec = ec * 10 + (*d - '0');
				ec = neg ? -ec : ec;
			}
			n++;
			if (ec) {
				snprintf(want, sizeof want, "\"%u\":{\"error\":\"%s\",\"errorcode\":%d}", a, ec == -14 ? "not_valid" :
					    omcid_api_errname(ec), ec);
				refused14 += ec == -14;
				if (!has(s, want))
					bad++;
				continue;
			}
			e = strstr(p, "attr_data=");
			for (p = e ? e + 10 : ""; *p && *p != '\n' && k + 2 < sizeof hx; p++)
				if (*p != ' ')
					hx[k++] = *p;
			hx[k] = 0;
			snprintf(want, sizeof want, "\"%u\":{\"raw\":\"%s\"}", a, hx);
			if (!has(s, want)) {
				snprintf(q, sizeof q, "\"%u\":{\"rows\":[", a);
				if (!has(s, q) && !(me->class_id == 257 && a == 10))   /* SysUpTime: a clock */
					bad++;
			}
		}
	}
	expect(n > 1000u && bad == 0, "api: me.get == meadg for every ME and attribute 1..16 of the template's MIB");
	SAY("    api: me.get vs meadg: %u (ME, attribute) pairs, %u refused -14, %u differ\n", n, refused14, bad);
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_me_get_vs_meadg);

/* r684 part IM1: the read rpcd luci.gpon `iphost` makes for ONU Configuration › What the OLT sees — me.get
 * {134, 0, attrs [2]} — answers the host NETDEV's MAC (the cli env's seam: ac:9a:96:00:02:00), uploaded, whatever the ME's
 * stored image held before the read: a value written into the image (the pipe's meads, which an OLT Set of this read-only
 * attribute cannot do) is not what the OLT reads, and the read does not answer it */ /*@ TASKS #824 */
static void t_api_iphost_mac(void)
{
	static struct omcid_api_req r;
	const char *s;
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	expect(str_startswith(omcid_test_cli_req("meads 134 0 2 11 22 33 44 55 66\n"), "errorcode=0"),
	       "api: IM1 ME 134/0's stored attribute 2 set to 11:22:33:44:55:66 through the pipe");
	req0(&r, OMCID_API_ME_GET);
	r.cls = 134;
	r.have = OMCID_AH_ATTRS;
	r.nattrs = 1;
	r.attrs[0] = 2;
	s = api(&r);
	expect(has(s, "\"ok\":true") && has(s, "\"upload\":\"yes\"") && has(s, "\"2\":{\"raw\":\"ac9a96000200\"}") &&
	       !has(s, "112233445566"), "api: IM1 me.get {134, 0, [2]} = the host netdev's MAC, uploaded — never the stored bytes");
	req0(&r, OMCID_API_ME_GET);
	r.cls = 134;
	r.inst = 1;
	expect(has(api(&r), "\"errorcode\":-11"), "api: IM1 me.get 134/1 on a template with IP host 0 alone -> -11 (no_me)");
	/* r684 part IH1: mib.state names THE IP host (omcid_me_uni.c) — 0 here; a MIB that shows the OLT IP host 1
	 * alone (made here through the pipe: 0 deleted, 1 created) names 1, and me.get {134, 1, [2]} answers the netdev's MAC */ /*@ TASKS #825 */
	req0(&r, OMCID_API_MIB_STATE);
	expect(has(api(&r), "\"iphost\":0"), "api: IH1 mib.state iphost 0 (the module template's IP host)");
	expect(str_startswith(omcid_test_cli_req("med 134 0\n"), "errorcode=0"), "api: IH1 ME 134/0 deleted through the pipe");
	req0(&r, OMCID_API_MIB_STATE);
	expect(has(api(&r), "\"iphost\":null"), "api: IH1 mib.state iphost null (no IP host left)");
	expect(str_startswith(omcid_test_cli_req("mec 134 1\n"), "errorcode=0"), "api: IH1 ME 134/1 created through the pipe");
	req0(&r, OMCID_API_MIB_STATE);
	expect(has(api(&r), "\"iphost\":1"), "api: IH1 mib.state iphost 1 (the one IP host shown)");
	req0(&r, OMCID_API_ME_GET);
	r.cls = 134;
	r.inst = 1;
	r.have = OMCID_AH_ATTRS;
	r.nattrs = 1;
	r.attrs[0] = 2;
	s = api(&r);
	expect(has(s, "\"ok\":true") && has(s, "\"upload\":\"yes\"") && has(s, "\"2\":{\"raw\":\"ac9a96000200\"}"),
	       "api: IH1 me.get {134, 1, [2]} = the host netdev's MAC (IP host 1 bound to the host interface)");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_iphost_mac);

/*@ TASKS #632 N1.1 (DESIGN_N1 §2.5): the facts omcid.json and `status` carry — session (the PLOAM state event), mib_state
 * (gen, data sync, the resets by who asked, the newest one), olt (the OLT-G an OLT-origin Set stored: the attributes its mask
 * named; a CLI replay of the same Set is not the provider's) — and the section's composition through the builder (the file's
 * text: omcid_main.c doc_write) */
static int facts_tx(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	(void)frame;
	(void)len;
	return 0;
}

static void t_api_facts(void)
{
	static char buf[16384];
	static struct omcid_api_req r;
	struct mib *m;
	strbuf sb;
	u8 f[OMCI_BASELINE_LEN], c[26];
	u8 org;
	omcid_test_cli_mib()->gen = 0;   /* the start's build (by start): the static MIB carries gen across the tests' builds */
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	m = omcid_test_cli_mib();
	omcid_api_reset_state();
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	sb_init(&sb, buf, sizeof buf);
	omcid_api_facts_text(&sb, m);
	expect(has(buf, "\"session\":{\"ploam_state\":null,\"ploam_prev\":null,\"since_mono_ms\":null}") &&
	       has(buf, "\"olt\":{\"known\":false,\"vendor_id\":null,\"equipment_id\":null,\"version\":null,\"set_mono_ms\":null}") &&
	       has(buf, "\"resets\":{\"olt\":0,\"cli\":0,\"reregister\":0}") &&
	       has(buf, "\"by\":\"start\"") && !has(buf, "\"seq\""), "facts: nothing known yet; the start's build; seq not published");
	omcid_api_ev_session(5, 4);
	(void)omcid_test_cli_req("mr\n");
	/* an OLT-G Set by the OLT: vendor id + equipment id (mask 0xC000) */
	c[0] = 0xC0;
	c[1] = 0x00;
	memcpy(c + 2, "HWTC", 4);
	memcpy(c + 6, "MA5800-X7           ", 20);
	(void)mk_req(f, 0x0101, OMCI_ACT_SET, 131, 0, c, sizeof c);
	org = omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	(void)omcid_core_rx(omcid_test_cli_ctx(), m, f, sizeof f, facts_tx, NULL);
	(void)omcid_mib_origin(m, org);
	/* the same Set with another vendor through the pipe (a replay): not the provider's */
	memcpy(c + 2, "ZZZZ", 4);
	(void)mk_req(f, 0x0102, OMCI_ACT_SET, 131, 0, c, sizeof c);
	{
		char q[200];
		u32 k = (u32)snprintf(q, sizeof q, "rmr");
		for (u32 i = 0; i < sizeof f; i++)
			k += (u32)snprintf(q + k, sizeof q - k, " %02x", f[i]);
		snprintf(q + k, sizeof q - k, "\n");
		(void)omcid_test_cli_req(q);
	}
	expect(memcmp(mib_me_find(m, 131, 0)->data, "ZZZZ", 4) == 0, "facts: the rmr Set itself was stored (the control)");
	sb_init(&sb, buf, sizeof buf);
	omcid_api_facts_text(&sb, m);
	expect(has(buf, "\"session\":{\"ploam_state\":5,\"ploam_prev\":4,\"since_mono_ms\":123456}"), "facts: session = the event");
	expect(has(buf, "\"resets\":{\"olt\":0,\"cli\":1,") && has(buf, "\"by\":\"cli\""), "facts: mr -> resets.cli 1, last_reset by cli");
	expect(has(buf, "\"olt\":{\"known\":true,\"vendor_id\":\"48575443\",\"equipment_id\":\"4d41353830302d58372020202020202020202020\","
		   "\"version\":null,\"set_mono_ms\":123456}"), "facts: olt = the OLT's Set (vendor + equipment id), not the rmr's");
	/* the file's composition (omcid_main.c doc_write): after the envelope's members, the section table, the configuration's
	 * members, then the facts as its last members */
	{
		struct omcid_rbjson j;
		const struct omcid_rb_ops *rb;
		sb_init(&sb, buf, sizeof buf);
		sb_puts(&sb, "{\"pid\":1");
		rb = omcid_rbjson_init(&j, &sb, true);
		rb->table_open(rb->u, "omcid");
		status_fix(rb);
		omcid_api_facts_render(rb, m);
		rb->table_close(rb->u);
		sb_putc(&sb, '}');
		expect(strstr(buf, "{\"pid\":1,\"omcid\":{\"version\":1,\"config\":\"uci\",\"mib\":{") == buf &&
		       has(buf, "\"values\":[1,-2,4294967296]}},\"session\":{") && has(buf, "\"set_mono_ms\":123456}") &&
		       sb_ok(&sb) && buf[sb.len - 1] == '}' && buf[sb.len - 2] == '}' && buf[sb.len - 3] == '}',
		       "facts: the section = the configuration's members, then the facts, inside one object");
	}
	req0(&r, OMCID_API_STATUS);
	expect(has(api(&r), "\"template\":\"x.ini\""), "facts: status still renders the env's section");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_facts);



/* the `cli` method — stock2's command line, its FIFO pipe gone. The text is what
 * omcid_cli_request prints for the same request (the golden replay above holds that to stock2's), byte for byte through the
 * reply builder; a reply longer than OMCI_CLI_PAGE comes in pages from ONE kept copy, which expires OMCI_CLI_HOLD_MS after
 * its last page and is replaced by a newer long reply; the refusals; `quit`. */ /*@ W914 (TASKS #658 D3: ONE transport) */
static char g_cli_want[1u << 20];
static char g_cli_whole[1u << 20];
/* {"ok":true[,"more":T,"left":N],"text":<n bytes of s>} as the product's JSON backend renders it */
static const char *cli_json(u32 ticket, u32 left, const char *s, u32 n)
{
	static char seg[OMCI_CLI_PAGE + 1];
	struct omcid_rbjson j;
	const struct omcid_rb_ops *rb;
	strbuf sb;
	memcpy(seg, s, n);
	seg[n] = 0;
	sb_init(&sb, g_cli_want, sizeof g_cli_want);
	sb_putc(&sb, '{');
	rb = omcid_rbjson_init(&j, &sb, false);
	rb->boolean(rb->u, "ok", true);
	if (ticket) {
		rb->u32(rb->u, "more", ticket);
		rb->u32(rb->u, "left", left);
	}
	rb->str(rb->u, "text", seg);
	sb_putc(&sb, '}');
	return g_cli_want;
}

static void cli_req(struct omcid_api_req *r, const char *line)
{
	req0(r, OMCID_API_CLI);
	r->have = OMCID_AH_LINE;
	r->ptext = line;
	r->ptext_len = (u32)strlen(line);
}

static void t_api_cli(void)
{
	static struct omcid_api_req r;
	static const char *const reads[] = { "md\n", "meadg 2 0 1\nmeadg 256 0 1\n", "meg 256 0", "\n", " \t \n", "bogus 1 2\n",
					     "md --help\n", "what\n" };
	const char *s;
	u32 whole, ticket, left;
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))
		return;
	omcid_api_reset_state();
	omcid_api_set_env(&g_env);
	omcid_api_set_sink(NULL);
	g_clock = 123456u;
	/* one message: the text == the command line's reply for the same request (several lines, blanks, an unknown word, help) */
	for (u32 i = 0; i < ARRAY_LEN(reads); i++) {
		u32 n = (u32)strlen(omcid_test_cli_req(reads[i]));
		memcpy(g_cli_whole, omcid_test_cli_req(reads[i]), n + 1u);
		cli_req(&r, reads[i]);
		s = api(&r);
		expect(str_eq(s, cli_json(0, 0, g_cli_whole, n)), "cli method: one message = the command line's reply, byte for byte");
		if (!str_eq(s, g_cli_want))
			printf("    request %s\n    got  %.200s\n    want %.200s\n", reads[i], s, g_cli_want);
	}
	expect(omcid_api_cli_due() == 0, "cli method: a reply that fits one message is not kept");
	/* a long reply: two mda's (the template MIB's mda is ~246 kB; two pass OMCI_CLI_PAGE) */
	whole = (u32)strlen(omcid_test_cli_req("mda\nmda\n"));
	memcpy(g_cli_whole, omcid_test_cli_req("mda\nmda\n"), whole + 1u);
	expect(whole > OMCI_CLI_PAGE && whole <= 2u * OMCI_CLI_PAGE, "cli method: the long reply is two pages");
	cli_req(&r, "mda\nmda\n");
	s = api(&r);
	ticket = (u32)jnum(s, "more");
	left = (u32)jnum(s, "left");
	expect(ticket > 0 && left == whole - OMCI_CLI_PAGE, "cli method: the first page names the rest (more, left)");
	expect(str_eq(s, cli_json(ticket, left, g_cli_whole, OMCI_CLI_PAGE)), "cli method: the first page = the reply's first bytes");
	expect(omcid_api_cli_due() == g_clock + OMCI_CLI_HOLD_MS, "cli method: the rest is kept for OMCI_CLI_HOLD_MS");
	/* a short request meanwhile leaves the kept reply alone */
	cli_req(&r, "md\n");
	expect(has(api(&r), "\"ok\":true") && omcid_api_cli_due() != 0, "cli method: a short reply leaves the kept one");
	g_clock += OMCI_CLI_HOLD_MS - 1u;
	omcid_api_cli_tick(g_clock);
	req0(&r, OMCID_API_CLI);
	r.have = OMCID_AH_MORE;
	r.more = ticket;
	s = api(&r);
	expect(str_eq(s, cli_json(0, 0, g_cli_whole + OMCI_CLI_PAGE, whole - OMCI_CLI_PAGE)),
	       "cli method: the last page = the rest, no more (just inside the hold)");
	expect(omcid_api_cli_due() == 0, "cli method: the last page frees the kept reply");
	s = api(&r);
	expect(has(s, "\"ok\":false") && has(s, "\"error\":\"gone\""), "cli method: a page after the last -> gone");
	/* expiry: the loop's tick frees the rest once due; then the page is gone */
	cli_req(&r, "mda\nmda\n");
	ticket = (u32)jnum(api(&r), "more");
	expect(ticket > 0 && omcid_api_cli_due() == g_clock + OMCI_CLI_HOLD_MS, "cli method: a second long reply is kept");
	omcid_api_cli_tick(g_clock + OMCI_CLI_HOLD_MS - 1u);
	expect(omcid_api_cli_due() != 0, "cli method: the tick keeps it until it is due");
	omcid_api_cli_tick(g_clock + OMCI_CLI_HOLD_MS);
	expect(omcid_api_cli_due() == 0, "cli method: the tick frees it when due");
	req0(&r, OMCID_API_CLI);
	r.have = OMCID_AH_MORE;
	r.more = ticket;
	expect(has(api(&r), "\"error\":\"gone\""), "cli method: a page of an expired reply -> gone");
	/* expiry seen by the method itself (no tick in between) */
	cli_req(&r, "mda\nmda\n");
	ticket = (u32)jnum(api(&r), "more");
	g_clock += OMCI_CLI_HOLD_MS;
	req0(&r, OMCID_API_CLI);
	r.have = OMCID_AH_MORE;
	r.more = ticket;
	expect(has(api(&r), "\"error\":\"gone\"") && omcid_api_cli_due() == 0, "cli method: an expired reply is gone without a tick too");
	/* a newer long reply replaces the kept one */
	cli_req(&r, "mda\nmda\n");
	ticket = (u32)jnum(api(&r), "more");
	cli_req(&r, "mda\nmda\n");
	{
		u32 t2 = (u32)jnum(api(&r), "more");
		req0(&r, OMCID_API_CLI);
		r.have = OMCID_AH_MORE;
		r.more = ticket;
		expect(t2 != ticket && has(api(&r), "\"error\":\"gone\""), "cli method: a newer long reply replaces the kept one");
		r.more = t2;
		expect(has(api(&r), "\"ok\":true") && omcid_api_cli_due() == 0, "cli method: the newer one pages on");
	}
	/* the refusals: no line and no more; the glue's own refusal (a line over the limit) reaches the answer */
	req0(&r, OMCID_API_CLI);
	expect(has(api(&r), "\"error\":\"invalid\""), "cli method: neither line nor more -> invalid");
	cli_req(&r, "md\n");
	r.bad = 1;
	strlcpy(r.why, "line: at most 63999 bytes", sizeof r.why);
	s = api(&r);
	expect(has(s, "\"error\":\"invalid\"") && has(s, "63999"), "cli method: the glue's refusal is the answer");
	/* quit: answered, then the daemon's loop ends (omcid_main.c reads omcid_cli_quit_requested after the reply went) */
	cli_req(&r, "quit\n");
	expect(has(api(&r), "\"ok\":true") && omcid_cli_quit_requested(), "cli method: quit is answered and asks the loop to end");
	omcid_cli_reset();
	omcid_api_reset_state();
	expect(omcid_api_cli_due() == 0, "cli method: the state reset drops a kept reply");
	g_clock = 123456u;                                   /* the other tests read the env's clock as a constant */
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_api_cli);

/*@ ---------------------------------------------- W1230: profile_resolve's dispatch (the daemon's hook: omcid_main.c, its answer:
 * omcid_test_profile.c t_persona_profile_draft) — no set -> invalid; the hook gets the draft's text as the glue formatted it;
 * the hook's refusal -> {ok: false, error: refused, detail}; no hook wired -> error */
static char g_pr_seen[256];
static bool g_pr_ok;
static bool pr_hook(const struct omcid_rb_ops *rb, const char *draft, u32 n, char *why, u32 cap)
{
	snprintf(g_pr_seen, sizeof g_pr_seen, "%.*s", (int)n, draft);
	if (!g_pr_ok) {
		snprintf(why, cap, "the draft is not one JSON object of options and their values");
		return false;
	}
	rb->boolean(rb->u, "ok", true);
	rb->boolean(rb->u, "same", true);
	return true;
}
static const struct omcid_api_env g_env_pr = { .status = status_fix, .now_ms = fake_now, .profile_resolve = pr_hook };

static void t_api_profile_resolve(void)
{
	static struct omcid_api_req r;
	static const char draft[] = "{\"gpon.onu.tm_option\":\"2\"}";
	const char *s;
	omcid_api_reset_state();
	omcid_api_set_sink(NULL);
	omcid_api_set_env(&g_env);
	req0(&r, OMCID_API_PROFILE_RESOLVE);
	r.ptext = draft;
	r.ptext_len = (u32)strlen(draft);
	r.have = OMCID_AH_SET;
	s = api(&r);
	expect(has(s, "\"ok\":false") && has(s, "\"error\":\"error\""), "api: profile_resolve with no hook wired = error");
	omcid_api_set_env(&g_env_pr);
	req0(&r, OMCID_API_PROFILE_RESOLVE);
	s = api(&r);
	expect(has(s, "\"ok\":false") && has(s, "\"error\":\"invalid\"") && has(s, "takes set"),
	       "api: profile_resolve without set = invalid, naming the argument");
	g_pr_ok = true;
	g_pr_seen[0] = 0;
	r.ptext = draft;
	r.ptext_len = (u32)strlen(draft);
	r.have = OMCID_AH_SET;
	s = api(&r);
	expect(str_eq(g_pr_seen, draft) && str_eq(s, "{\"ok\":true,\"same\":true}"),
	       "api: profile_resolve hands the draft's text to the daemon's hook and answers what it renders");
	g_pr_ok = false;
	s = api(&r);
	expect(has(s, "\"ok\":false") && has(s, "\"error\":\"refused\"") && has(s, "not one JSON object"),
	       "api: profile_resolve's refusal = refused with the reason");
	omcid_api_set_env(&g_env);
}
OMCID_UTEST(t_api_profile_resolve);
