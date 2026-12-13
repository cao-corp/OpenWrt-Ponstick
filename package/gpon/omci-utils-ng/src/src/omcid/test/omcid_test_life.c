/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_life.c — THE LIFETIME OF WHAT THE PERSONA LIBRARY HANDS OUT, under the daemon's own sequence (W1303 after the
 * W1310 review). The independent review replayed omcid_main.c's calls around the library on the host ASan build and found two
 * sequences an owner can produce that left the running MIB's class pointers and the running profile's base in freed memory
 * (its harness: ~/ma5671a_scratch_keep/agents/W1310/harness/omcid_test_w1310.c — these tests are its scenarios, in the tree).
 * The replica below calls what omcid_main.c calls, in its order:
 *   lib_keep()        omcid_library_keep(the live configurations' libraries, their bases)   (g_cfg, g_ncfg, g_refcfg)
 *   lib_refresh()     omcid_library_refresh, lib_keep
 *   resolve_new()     lib_refresh, then a resolve into g_ncfg
 *   rq_run, no plan   g_cfg = g_ncfg ("adopt at once"), omcid_profile_set
 *   rq_run, a plan    g_pcfg = g_cfg, teardown, g_cfg = g_ncfg, omcid_profile_set, the MIB build, omcid_profile_set
 *   rq_run, dry       resolve_new and the plan only
 *   profile_resolve   a draft's resolve into a scratch configuration, zeroed, lib_keep
 * and asks ASan (__asan_address_is_poisoned: the host test is built -fsanitize=address) whether the MIB — its class array and
 * every ME's class — or the running profile holds freed memory, whether the MIB's persona classes are still entries the
 * per-class facts are read from (omcid_persona_lib_of), and what the loader holds (one copy per device in force). The library,
 * the resolver, the plan, the MIB and the dispatcher are the real code. Each check is named "persona life …"
 * (cli_mutants.py PLF). Off the host (no ASan) the freed-memory checks cannot see and say nothing (poisoned() is false).
 * t_persona_life_rows_installed (W1334 part O6b): an installed ROWS model (an export carrying mib_rows_text) coming into and
 * leaving force, its rows_in_force changing under the daemon, and its file changed after the library read it — its checks are
 * named "persona life installed rows …", so the loader's "installed rows" mutants are judged by them too. */
#include "omcid_test.h"
#include "omcid_config.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_profile.h"
#include "omcid_reload.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin: an OLT frame */
#include "omng_status.h"     /* omng_json_str: a template inline, as the export writes it */
#include "str/str.h"
#include "json/json.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
static bool poisoned(const void *p) { return p && __asan_address_is_poisoned(p); }
#else
static bool poisoned(const void *p) { (void)p; return false; }
#endif

/* ---- the owner's profile directory, in memory ---- */
#define L_DIR "LIFELOCAL/"
struct lfile { const char *name, *text; };
static const struct lfile *g_lf;
static u32 g_nlf;
static bool g_tables_fail;
/* a file that CHANGES after its first read: every later read of g_flip_name answers g_flip_text */ /*@ W1334 part O6b */
static const char *g_flip_name, *g_flip_text;
static u32 g_flip_reads;

static long l_read(void *user, const char *path, char *buf, u32 cap)
{
	if (g_tables_fail && strstr(path, "oem_tables/"))
		return -ENOENT;
	if (strncmp(path, L_DIR, sizeof L_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	for (u32 i = 0; i < g_nlf; i++)
		if (str_eq(g_lf[i].name, path + sizeof L_DIR - 1)) {
			const char *t = g_flip_name && str_eq(g_lf[i].name, g_flip_name) && ++g_flip_reads > 1 ? g_flip_text :
					g_lf[i].text;
			size_t n = strlen(t);
			if (n >= cap)
				return -EFBIG;
			memcpy(buf, t, n + 1);
			if (!strchr(buf, '"'))   /* (a fixture written with ' quotes; a real JSON as it is) */
				for (char *s = buf; *s; s++)
					if (*s == '\'')
						*s = '"';
			return strstr(g_lf[i].name, ".json") ? omcid_test_fmt4(buf, cap) : (long)n;
		}
	return -ENOENT;
}

static long l_list(void *user, const char *dir, char *names, u32 cap)
{
	u32 o = 0;
	(void)user;
	if (!str_eq(dir, L_DIR))
		return -ENOENT;
	for (u32 i = 0; i < g_nlf; i++) {
		size_t n = strlen(g_lf[i].name) + 1;
		if (o + n > cap)
			return -EFBIG;
		memcpy(names + o, g_lf[i].name, n);
		o += (u32)n;
	}
	return (long)o;
}

static void files(const struct lfile *f, u32 n)
{
	g_lf = f;
	g_nlf = n;
}

/* ---- the configuration's inputs ---- */
struct lkv { const char *k, *v; };
static const struct lkv *g_uci;
static long u_get(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct lkv *p = g_uci; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}
static int u_env(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name; (void)out; (void)cap;
	return -16;
}
static bool u_file(void *user, const char *path)
{
	(void)user;
	return str_eq(path, "/etc/mibs/data_1g_8q_us1280_ds512.ini");
}

/* ---- the daemon's configurations (omcid_main.c g_cfg / g_ncfg / g_pcfg / g_refcfg) ---- */
static struct omcid_cfg G_cfg, G_ncfg, G_pcfg, G_refcfg;
static struct omcid_opts G_opts, G_nopts;

static void opts_of(const struct omcid_cfg *c, struct omcid_opts *o)
{
	static char *av[OMCID_CFG_ARGV_MAX + 2];
	int n = 0;
	av[n++] = (char *)"omcid";
	for (int i = 0; i < c->argc; i++)
		av[n++] = (char *)c->argv[i];
	(void)omcid_opts_parse(o, n, av, NULL);
}

static void d_keep(void)   /* omcid_main.c lib_keep (+ the tests' own library, which every other test reads) */
{
	const struct omcid_library *const live[] = { G_cfg.lib, G_ncfg.lib, G_refcfg.lib, omcid_test_library() };
	const struct omcid_persona *const bases[] = { G_cfg.prof.base, G_ncfg.prof.base, G_refcfg.prof.base };
	omcid_library_keep(live, ARRAY_LEN(live), bases, ARRAY_LEN(bases));
}

static void d_lib_refresh(void)   /* omcid_main.c lib_refresh */
{
	(void)omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), L_DIR, l_read, l_list, NULL);
	d_keep();
}

static void d_resolve_new(const struct lkv *uci)   /* omcid_main.c resolve_new */
{
	struct omcid_cfg_io io = { NULL, u_get, u_env, u_file, NULL, 0 };
	d_lib_refresh();
	g_uci = uci;
	omcid_cfg_resolve(&G_ncfg, 0, &io);
	opts_of(&G_ncfg, &G_nopts);
}

static bool d_build(void)
{
	const struct omcid_persona *b = G_cfg.prof.base;
	if (b && b->mib)
		return omcid_test_cli_env_text(b->mib, b->mib_len, 160);
	return omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini");
}

/* the start (main: lib_refresh, the resolve of g_cfg, omcid_profile_set, the MIB build) */
static bool d_start(const struct lkv *uci)
{
	struct omcid_cfg_io io = { NULL, u_get, u_env, u_file, NULL, 0 };
	memset(&G_cfg, 0, sizeof G_cfg);
	memset(&G_ncfg, 0, sizeof G_ncfg);
	memset(&G_pcfg, 0, sizeof G_pcfg);
	memset(&G_refcfg, 0, sizeof G_refcfg);
	d_lib_refresh();
	g_uci = uci;
	omcid_cfg_resolve(&G_cfg, 0, &io);
	opts_of(&G_cfg, &G_opts);
	omcid_profile_set(&G_cfg.prof);
	return d_build();
}

/* one reload (omcid_main.c rq_run): the plan, then "adopt at once" or the re-registration; the plan's count */
static u32 d_reload(const struct lkv *uci)
{
	static struct omcid_rl_plan p;
	memset(&p, 0, sizeof p);
	p.dbg_level = -1;
	d_resolve_new(uci);
	omcid_rl_plan(&p, &G_cfg, &G_opts, &G_ncfg, &G_nopts);
	if (p.n) {
		omcid_cfg_copy(&G_pcfg, &G_cfg);
		omcid_rereg_teardown(omcid_test_cli_ctx(), omcid_test_cli_mib());
		omcid_test_cli_env_end();
		omcid_cfg_copy(&G_cfg, &G_ncfg);
		opts_of(&G_cfg, &G_opts);
		omcid_profile_set(&G_cfg.prof);
		(void)d_build();
	} else {
		omcid_cfg_copy(&G_cfg, &G_ncfg);
		opts_of(&G_cfg, &G_opts);
	}
	omcid_profile_set(&G_cfg.prof);
	return p.n;
}

static void d_dry(const struct lkv *uci)   /* rq_run with r->dry (a model file installed or removed: the library read again) */
{
	static struct omcid_rl_plan p;
	memset(&p, 0, sizeof p);
	p.dbg_level = -1;
	d_resolve_new(uci);
	omcid_rl_plan(&p, &G_cfg, &G_opts, &G_ncfg, &G_nopts);
}

static void d_preview(const struct lkv *uci)   /* api_profile_resolve: a draft's resolve, zeroed, lib_keep */
{
	static struct omcid_cfg d;
	struct omcid_cfg_io io = { NULL, u_get, u_env, u_file, NULL, 0 };
	g_uci = uci;
	omcid_cfg_resolve(&d, 0, &io);
	memset(&d, 0, sizeof d);
	d_keep();
}

static void d_end(void)
{
	omcid_test_cli_env_end();
	omcid_profile_set(NULL);
	omcid_persona_mib_bind();   /* (no MIB holds a base now) */
	memset(&G_cfg, 0, sizeof G_cfg);
	memset(&G_ncfg, 0, sizeof G_ncfg);
	memset(&G_pcfg, 0, sizeof G_pcfg);
	memset(&G_refcfg, 0, sizeof G_refcfg);
	files(NULL, 0);
	g_tables_fail = false;
	g_flip_name = NULL;
	omcid_test_lib_sweep();
}

/* every class pointer the MIB holds (its class array and every ME's class) in freed memory */
static u32 mib_dangling(void)
{
	struct mib *m = omcid_test_cli_mib();
	u32 n = 0;
	for (u32 i = 0; i < m->nclass; i++) {
		const struct me *me = NULL;
		n += poisoned(m->classes[i].cls);
		while ((me = mib_me_next(m, m->classes[i].class_id, me)) != NULL)
			n += poisoned(me->cls);
	}
	return n;
}

/* the MIB's persona classes, and how many of them omcid_persona_lib_of finds as an entry */
static u32 mib_known(void)
{
	struct mib *m = omcid_test_cli_mib();
	u32 k = 0;
	for (u32 i = 0; i < m->nclass; i++)
		if (!poisoned(m->classes[i].cls))
			k += omcid_persona_lib_of(m->classes[i].cls) != NULL;
	return k;
}

static bool profile_live(void)
{
	return !poisoned(G_cfg.prof.base) && !poisoned(omcid_persona_get());
}

/* an OLT Get of instance 0 on every class of the MIB: any freed read is ASan's own report */
static void get_every_class(void)
{
	struct mib *m = omcid_test_cli_mib();
	for (u32 k = 0; k < m->nclass; k++) {
		u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[2] = { 0x80, 0x00 };
		if (mk_req(req, (u16)(0x100 + k), OMCI_ACT_GET, m->classes[k].class_id, 0, c, 2) == OMCI_BASELINE_LEN)
			(void)msg_handle(omcid_test_cli_ctx(), m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	}
}

/* every ME's answer to an OLT Get of its first four attributes, hashed (FNV-1a over the whole response), and how many answered 5 */
static u32 answers(u32 *n5)
{
	struct mib *m = omcid_test_cli_mib();
	u32 h = 2166136261u, five = 0;
	for (u32 i = 0; i < m->nclass; i++) {
		const struct me *me = NULL;
		while ((me = mib_me_next(m, m->classes[i].class_id, me)) != NULL) {
			u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[2] = { 0xf0, 0x00 };
			u8 org;
			int n = -1;
			if (mk_req(req, 0x2222, OMCI_ACT_GET, me->class_id, me->instance, c, 2) == OMCI_BASELINE_LEN) {
				org = omcid_mib_origin(m, OMCID_ORIGIN_OLT);
				n = msg_handle(omcid_test_cli_ctx(), m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
				(void)omcid_mib_origin(m, org);
			}
			five += n > 8 && rsp[8] == OMCI_MR_UNKNOWN_ME_INST;
			for (int k = 2; k < n; k++)   /* (from byte 2: the TCI differs per request) */
				h = (h ^ rsp[k]) * 16777619u;
		}
	}
	if (n5)
		*n5 = five;
	return h;
}

static double now_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* the CPU time this thread has used (-1: the clock cannot be read). Under qemu-user the guest thread's clock is its host
 * thread's (the guest's code and qemu's translation of it). */
static double cpu_s(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t))
		return -1.0;
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static u32 copies(u32 *docs)
{
	return omcid_library_tables_held(docs, NULL);
}

static const struct lkv ID_R[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" }, { NULL, NULL } };
/*@ (W1439 part RG: the ZTE F601 — an automatic rows model whose rows are provisional — since the G-010G-D became by name only) */
static const struct lkv ID_Z[] = { { "gpon.onu.vendor_id", "ZTEG" }, { "gpon.onu.equipment_id", "F601" },
				   { NULL, NULL } };
static const struct lkv ID_F[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" }, { NULL, NULL } };
static const struct lkv ID_N[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" }, { NULL, NULL } };

#define L_ONE "{'format': 4, 'device': {'name': 'x_one', 'label': 'Local one', 'family': 'huawei', 'omcc': 128}}"
#define CIG_SHA "66975ac450c47909b09ca65b9bfc5a11599eca9ef0862bec2d11427b81b01ca0"
#define L_MINE(label) "{'format': 4, 'device': {'name': 'x_mine', 'label': '" label "', 'family': 'cig', 'mib_text': 'TMPL', " \
		      "'policy': {'unknown_class': '4', 'absent_instance': '5', 'get_undefined': '9_masks'}, 'omcc': 160, " \
		      "'oem_tables': {'id': 'cig_3FE49717AOCK38', 'sha256': '" CIG_SHA "', 'label': 'Nokia G-010G-R (CIG G-97C)'}}}"

/*@ W1310 M1: the G-010G-R in force by the identity; `omng profile import` of a profile the owner does not select (its dry-run
 * reload), then two Save & Apply. The import changes the library (another content key) and the plan re-registers nothing */
static void t_persona_life_import(void)
{
	static const struct lfile one[] = { { "x_one.json", L_ONE } };
	const struct omcid_persona *b0;
	u32 k0, n, docs = 0, bad = 0;
	files(NULL, 0);
	if (!d_start(ID_R)) {
		expect(0, "persona life import: the start's MIB builds under the G-010G-R");
		d_end();
		return;
	}
	b0 = G_cfg.prof.base;
	k0 = mib_known();
	expect(b0 && str_eq(b0->name, "g010g_r") && k0 > 50, "persona life import: the G-010G-R's classes are entries of the profile "
	       "in force at the start");
	files(one, 1);
	d_dry(ID_R);
	bad += !profile_live() || mib_dangling();
	n = d_reload(ID_R);
	n += d_reload(ID_R);
	expect(n == 0, "persona life import: the import and the saves re-register nothing (the plan's rule)");
	expect(G_cfg.prof.base == b0, "persona life import: one device, one copy — the library another, the base the same copy");
	expect(mib_known() == k0, "persona life import: after the saves every persona class of the MIB is still an entry the class "
	       "facts are read from (omcid_persona_lib_of)");
	bad += !profile_live() || mib_dangling();
	expect(!bad, "persona life import: no class pointer of the MIB and no base of the running profile is in freed memory");
	get_every_class();
	d_lib_refresh();
	expect(copies(&docs) == 1 && docs == 1, "persona life import: after a sweep the loader holds one copy and one table: the base "
	       "in force's");
	d_end();
}
OMCID_UTEST(t_persona_life_import);

/* a fixture ('…' quotes) as the installed ONE file: its 'TMPL' the template text ini, inline as the export
 * writes it (omng_json_str); out (cap) */ /*@ W1334 part O6b */
#define L_DOC_MAX (OMCID_LIB_LOCAL_MODEL_MAX + 6u * OMCID_LIB_TMPL_MAX)
static const char *with_tmpl(char *out, size_t cap, const char *fixture, const char *ini)
{
	const char *at = strstr(fixture, "'TMPL'");
	strbuf sb;
	sb_init(&sb, out, (u32)cap);
	for (const char *s = fixture; at && s < at; s++)
		sb_putc(&sb, *s == '\'' ? '"' : *s);
	omng_json_str(&sb, ini);
	for (const char *s = at ? at + 6 : ""; *s; s++)
		sb_putc(&sb, *s == '\'' ? '"' : *s);
	return at && sb_ok(&sb) ? out : "";
}

/*@ the owner's OWN profile on the G-010G-R's OEM table (its template inline), in force by name; its file then changes in a way
 * the OLT cannot see (W1310's master hole: the label — the text really is replaced) or another profile appears beside it; two
 * reloads. The MIB was built from the first copy and keeps reading it until the next build */
static void life_own(bool label)
{
	static char ini[OMCID_LIB_TMPL_MAX], da[L_DOC_MAX], db[L_DOC_MAX], dl[L_DOC_MAX];
	static struct lfile fa[1], fb[1], fc[2];
	static const struct lkv ID_M[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" },
					   { "gpon.onu.persona", "x_mine" }, { NULL, NULL } };
	char path[200], t[160];
	u32 k0, n, h0, h1, f0 = 0, f1 = 0;
	const char *w = label ? "the label edited" : "another profile beside it";
	snprintf(path, sizeof path, "%sg010g_r.ini", omcid_test_lib_tmpl());
	if (omcid_test_lib_read(NULL, path, ini, sizeof ini) <= 0) {
		expect(0, "persona life own: the G-010G-R's template is readable");
		return;
	}
	fa[0] = (struct lfile){ "x_mine.json", with_tmpl(da, sizeof da, L_MINE("Mine"), ini) };
	fb[0] = (struct lfile){ "x_mine.json", with_tmpl(db, sizeof db, L_MINE("Mine, renamed"), ini) };
	fc[0] = fa[0];
	fc[1] = (struct lfile){ "x_one.json", L_ONE };
	files(fa, 1);
	if (!d_start(ID_M) || !G_cfg.prof.base || !str_eq(G_cfg.prof.base->name, "x_mine")) {
		expect(0, "persona life own: the start runs the owner's profile on the OEM table");
		d_end();
		return;
	}
	k0 = mib_known();
	h0 = answers(&f0);
	if (label)
		files(fb, 1);
	else
		files(fc, 2);
	n = d_reload(ID_M);
	n += d_reload(ID_M);
	snprintf(t, sizeof t, "persona life own (%s): every ME answers an OLT Get as before (W1310 R1: the running base stays the "
		 "MIB's until the next build)", w);
	h1 = answers(&f1);
	expect(h1 == h0 && f1 == f0, t);
	snprintf(t, sizeof t, "persona life own (%s): two reloads re-register nothing", w);
	expect(n == 0, t);
	snprintf(t, sizeof t, "persona life own (%s): every persona class of the MIB is still an entry the class facts are read "
		 "from", w);
	expect(k0 > 50 && mib_known() == k0, t);
	snprintf(t, sizeof t, "persona life own (%s): no class pointer of the MIB and no base of the running profile is in freed "
		 "memory", w);
	expect(!mib_dangling() && profile_live(), t);
	get_every_class();
	/* twelve more edits of the label: no copy piles up (the MIB's base, the configuration's newest: at most two) */
	if (label) {
		static char lb[sizeof L_MINE("Mine 4294967295")];   /* (the whole document: a shorter buffer cut it, x_mine was refused
								      * and the G-010G-R chosen by the identity instead) */
		static struct lfile fe[1];
		u32 docs = 0;
		for (u32 i = 0; i < 12; i++) {   /* (one buffer: each reload reads the file before the next edit) */
			snprintf(lb, sizeof lb, L_MINE("Mine %u"), (unsigned)i);
			fe[0] = (struct lfile){ "x_mine.json", with_tmpl(dl, sizeof dl, lb, ini) };
			files(fe, 1);
			(void)d_reload(ID_M);
		}
		d_lib_refresh();
		expect(copies(&docs) <= 2 && docs == 1 && answers(NULL) == h0,
		       "persona life own (twelve label edits): at most two copies held, one table, the answers unchanged");
	}
	d_end();
}
static void t_persona_life_own(void)
{
	life_own(true);
	life_own(false);
}
OMCID_UTEST(t_persona_life_own);

/*@ W1310 M2: an OEM-table device in force; a file of the profile directory that does not load appears (two libraries then share
 * the shipped text's own entry array), one reload, then a dry-run reload (nothing adopted, omcid_profile_set not called) */
static void t_persona_life_bad_file(void)
{
	static const struct lfile bad[] = { { "x_bad.json", "{'format': 4," } };
	const struct lkv *const ids[2] = { ID_Z, ID_R };
	u32 badn = 0;
	for (u32 i = 0; i < 2; i++) {
		files(NULL, 0);
		if (!d_start(ids[i]) || !G_cfg.prof.base) {
			expect(0, "persona life bad file: the start runs an OEM-table device");
			d_end();
			return;
		}
		files(bad, 1);
		(void)d_reload(ids[i]);
		(void)d_reload(ids[i]);
		badn += !profile_live() || mib_dangling();
		d_dry(ids[i]);
		badn += !profile_live() || mib_dangling();
		get_every_class();
		d_end();
	}
	expect(!badn, "persona life bad file: after the reloads and a dry run the base of the configuration in force and of the "
	       "running profile is live, and so is every class pointer of the MIB (the ZTE F601 and the G-010G-R)");
}
OMCID_UTEST(t_persona_life_bad_file);

/* N persona changes, each a re-registration, an OLT Get on every class after each; after each change and a sweep the loader
 * holds the persona in force's table alone */
static void t_persona_life_changes(void)
{
	static const struct lkv *const SEQ[] = { ID_Z, ID_R, ID_F, ID_R, ID_N, ID_Z, ID_R, ID_Z };
	u32 bad = 0, over = 0;
	files(NULL, 0);
	if (!d_start(ID_R)) {
		expect(0, "persona life changes: the start's MIB builds");
		d_end();
		return;
	}
	for (u32 i = 0; i < 3u * ARRAY_LEN(SEQ); i++) {
		u32 docs = 0, c;
		const struct omcid_persona *b;
		(void)d_reload(SEQ[i % ARRAY_LEN(SEQ)]);
		bad += mib_dangling() != 0 || !profile_live();
		get_every_class();
		d_lib_refresh();
		c = copies(&docs);
		b = G_cfg.prof.base;
		/*@ (W1441 FLIP: a model with rows holds its attached copy too — the FGW6 since the flip — a table only with an OEM table) */
		over += c != (u32)(b && (b->oem_merged || b->inst)) || docs != (u32)(b && b->oem_merged);
	}
	expect(!bad, "persona life changes: across 24 changes no pointer of the MIB or of the running profile is in freed memory");
	expect(!over, "persona life changes: after each change and a sweep the loader holds the in-force base's copy and table "
	       "alone (none under a persona without an OEM table)");
	d_end();
}
OMCID_UTEST(t_persona_life_changes);

/* the previews (`profile_resolve`): a draft's base is merged and goes at once */
static void t_persona_life_previews(void)
{
	u32 docs = 9, c;
	files(NULL, 0);
	if (!d_start(ID_F)) {
		expect(0, "persona life previews: the start's MIB builds");
		d_end();
		return;
	}
	for (u32 i = 0; i < 6; i++)
		d_preview(i & 1u ? ID_R : ID_Z);
	c = copies(&docs);
	expect(c == (u32)(G_cfg.prof.base && G_cfg.prof.base->inst) && docs == 0,   /*@ (W1441 FLIP: the FGW6's own rows copy) */
	       "persona life previews: six previews of the two OEM devices with the FGW6 in force leave no OEM "
	       "table in memory");
	d_end();
}
OMCID_UTEST(t_persona_life_previews);

/* a table document that cannot be read at a reload: no device in force, the device and the reason named, nothing freed under
 * the MIB; readable again, the next reload takes the device */
static void t_persona_life_unreadable(void)
{
	files(NULL, 0);
	if (!d_start(ID_F)) {
		expect(0, "persona life unreadable: the start's MIB builds");
		d_end();
		return;
	}
	g_tables_fail = true;
	(void)d_reload(ID_R);
	expect(!G_cfg.prof.base && G_cfg.prof.table_dev && G_cfg.prof.table_why[0] && !mib_dangling(),
	       "persona life unreadable: no device persona, the device and the reason named, no freed pointer in the MIB");
	g_tables_fail = false;
	(void)d_reload(ID_R);
	expect(G_cfg.prof.base && str_eq(G_cfg.prof.base->name, "g010g_r") && !G_cfg.prof.table_dev,
	       "persona life unreadable: the table readable again, the next reload takes the device");
	d_end();
}
OMCID_UTEST(t_persona_life_unreadable);

/*@ W1310 R2: reloads that change nothing cost nothing — no hold added per reload, and a pass of OLT Gets on every ME plus an upload
 * snapshot costs as much after 300 such reloads as at the start.
 * "Costs" is the WORK an answer takes (a reload that leaves state behind makes the answer's walk longer), so the bound is on the
 * thread's CPU time, never on wall time (W1334 T6): a busy host stretches wall time without changing the work — the wall-time
 * check failed on MIPS under qemu at load 23 on 16 cores and passed alone, and twelve busy loops sharing the test's CPU from
 * after the start's pass failed it on every run, host and MIPS. CPU time takes no run-queue wait (and no stop of a tracer).
 * Both are printed; the bound (4 x the start + 10 ms) is the wall-time check's own. */
static void t_persona_life_idle(void)
{
	u32 h1, hn;
	double t0, t1, c0, c1, a, ac;
	files(NULL, 0);
	if (!d_start(ID_R)) {
		expect(0, "persona life idle: the start's MIB builds");
		d_end();
		return;
	}
	a = now_s();
	ac = cpu_s();
	(void)answers(NULL);
	(void)mib_copy_ex(omcid_test_cli_ctx(), omcid_test_cli_mib());
	c0 = cpu_s() - ac;
	t0 = now_s() - a;
	(void)d_reload(ID_R);
	h1 = omcid_library_holds(omcid_persona_get());
	for (u32 i = 0; i < 300; i++)
		(void)d_reload(ID_R);
	hn = omcid_library_holds(omcid_persona_get());
	a = now_s();
	ac = cpu_s();
	(void)answers(NULL);
	(void)mib_copy_ex(omcid_test_cli_ctx(), omcid_test_cli_mib());
	c1 = cpu_s() - ac;
	t1 = now_s() - a;
	SAY("    persona life idle: a Gets pass + snapshot %.4f s of CPU at the start, %.4f s after 300 reloads (wall %.4f s, %.4f s); "
	    "holds %u then %u\n", c0, c1, t0, t1, (unsigned)h1, (unsigned)hn);
	expect(h1 == hn && h1 > 0, "persona life idle: 300 reloads that change nothing add no hold on the running base");
	expect(ac >= 0 && c0 > 0 && c1 > 0, "persona life idle: the thread's CPU clock reads, and moves over a pass");
	expect(c1 <= 4.0 * c0 + 0.01, "persona life idle: answering after 300 idle reloads is as fast as at the start (CPU time)");
	d_end();
}
OMCID_UTEST(t_persona_life_idle);

/*@ W1310 R3: an import's dry run moves the library; an OLT MIB reset under a template device (the FGW6) must still load the running
 * base's own template (omcid_persona_template, by name — the daemon's tmpl_load reads it), so the template's MEs come back */
static const struct omcid_cfg *g_tcfg;
static int life_tmpl(struct omci_ctx *ctx, struct mib *mib)
{
	static struct omcid_mibfile_res res;
	u32 n = 0;
	const char *t = omcid_persona_template(g_tcfg->tmpl, &n);
	if (!t)
		return -1;   /* (the daemon would open the word as a file: none) */
	memset(&res, 0, sizeof res);
	return omcid_mibfile_load(ctx, mib, t, n, &res);
}

static u32 me_count(void)
{
	struct mib *m = omcid_test_cli_mib();
	u32 n = 0;
	for (u32 i = 0; i < m->nclass; i++)
		for (const struct me *me = NULL; (me = mib_me_next(m, m->classes[i].class_id, me)) != NULL;)
			n++;
	return n;
}

static void t_persona_life_reset_template(void)
{
	static const struct lfile one[] = { { "x_one.json", L_ONE } };
	int (*was)(struct omci_ctx *, struct mib *);
	u32 before, after;
	int rc;
	files(NULL, 0);
	if (!d_start(ID_F) || !G_cfg.prof.base || !str_eq(G_cfg.prof.base->name, "fgw6")) {
		expect(0, "persona life reset: the start runs the FGW6 on its own template");
		d_end();
		return;
	}
	files(one, 1);
	d_dry(ID_F);   /* omng profile import: the library moves */
	g_tcfg = &G_cfg;
	before = me_count();
	was = omcid_test_cli_ctx()->run.tmpl_load;
	omcid_test_cli_ctx()->run.tmpl_load = life_tmpl;
	rc = mib_reset_ex(omcid_test_cli_ctx(), omcid_test_cli_mib(), true);
	omcid_test_cli_ctx()->run.tmpl_load = was;
	after = me_count();
	expect(rc == 0 && before > 20 && after == before, "persona life reset: after an import's dry run an OLT MIB reset under the "
	       "FGW6 loads its own template again (every template ME back)");
	d_end();
}
OMCID_UTEST(t_persona_life_reset_template);

/*@ W1310 N9 (last look): a fact of the base the plan applies LIVE — the owner's own profile in force, one fixed answer edited
 * (Set of ONU-G: result 3 -> 6). The plan re-registers nothing (fixed answers are live, omcid_profile.c keys_build), so the next
 * OLT request gets the new answer: live facts are the configuration's newest base, while the MIB's classes stay the build's */
#define L_FA(res) "{'format': 4, 'device': {'name': 'x_mine', 'label': 'Mine', 'family': 'cig', 'mib_text': 'TMPL', " \
		  "'policy': {'unknown_class': '4', 'absent_instance': '5', 'get_undefined': '9_masks'}, 'omcc': 160, " \
		  "'fixed_answers': [{'class': 256, 'action': 'set', 'result': " res "}], " \
		  "'oem_tables': {'id': 'cig_3FE49717AOCK38', 'sha256': '" CIG_SHA "', 'label': 'Nokia G-010G-R (CIG G-97C)'}}}"
static u8 set_onu_g(void)
{
	struct mib *m = omcid_test_cli_mib();
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[3] = { 0x10, 0x00, 2 };   /* attribute 4, one byte */
	u8 org = omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	int n = mk_req(req, 0x6000, OMCI_ACT_SET, 256, 0, c, 3) == OMCI_BASELINE_LEN ?
		msg_handle(omcid_test_cli_ctx(), m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp) : -1;
	(void)omcid_mib_origin(m, org);
	return n == OMCI_BASELINE_LEN ? rsp[8] : 0xff;
}

static void t_persona_life_live_fact(void)
{
	static char ini[OMCID_LIB_TMPL_MAX], d3[L_DOC_MAX], d6[L_DOC_MAX];
	static struct lfile f3[1], f6[1];
	static const struct lkv ID_M[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" },
					   { "gpon.onu.persona", "x_mine" }, { NULL, NULL } };
	char path[200];
	u32 k0, n;
	u8 r0, r1, r2;
	snprintf(path, sizeof path, "%sg010g_r.ini", omcid_test_lib_tmpl());
	if (omcid_test_lib_read(NULL, path, ini, sizeof ini) <= 0) {
		expect(0, "persona life live fact: the G-010G-R's template is readable");
		return;
	}
	f3[0] = (struct lfile){ "x_mine.json", with_tmpl(d3, sizeof d3, L_FA("3"), ini) };
	f6[0] = (struct lfile){ "x_mine.json", with_tmpl(d6, sizeof d6, L_FA("6"), ini) };
	files(f3, 1);
	if (!d_start(ID_M)) {
		expect(0, "persona life live fact: the start's MIB builds");
		d_end();
		return;
	}
	k0 = mib_known();
	r0 = set_onu_g();
	files(f6, 1);
	n = d_reload(ID_M);
	r1 = set_onu_g();
	n += d_reload(ID_M);
	r2 = set_onu_g();
	expect(r0 == 3 && n == 0 && r1 == 6 && r2 == 6, "persona life live fact: a fixed answer edited 3 -> 6 (applied live, no "
	       "re-registration) answers the next OLT request with 6");
	expect(mib_known() == k0 && !mib_dangling(), "persona life live fact: the MIB's persona classes stay entries read for their "
	       "facts, nothing freed");
	d_end();
}
OMCID_UTEST(t_persona_life_live_fact);

/*@ W1310 N10 (master's own): EXPORT, INSTALL, CHOOSE — the profile in force exported (omcid_profile_export), installed as
 * x_<name> (`omng profile import --install-only`; the library read again: a dry-run reload), then chosen by the import's one
 * write, gpon.onu.persona (Save & Apply).
 * The plan re-registers nothing (`persona resolve keep`), the device's NAME changes: every ME answers as before and the MIB's
 * persona classes stay entries (class identity is the MIB's base, whatever the name). The G-010G-R by the identity, then the
 * FGW6 */
static char g_kjson[OMCID_LIB_LOCAL_TEXT_MAX], g_kname[40], g_kfile[48];
static bool keep_local(const char *exp)
{
	struct jv doc, dev, mod, nm;
	strbuf sb;
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &doc) || !jv_get(doc, "device", &dev) || !jv_get(dev, "name", &nm) ||
	    !jv_str(nm, g_kname, sizeof g_kname) || !jv_get(doc, "model", &mod))
		return false;
	sb_init(&sb, g_kjson, sizeof g_kjson);
	sb_puts(&sb, "{\"format\": 4, \"device\": ");
	sb_putn(&sb, dev.p, dev.n);
	sb_puts(&sb, ", \"model\": ");
	sb_putn(&sb, mod.p, mod.n);   /* (ONE file: its template and rows inline, as `omng profile import` installs it) */
	sb_putc(&sb, '}');
	snprintf(g_kfile, sizeof g_kfile, "%s.json", g_kname);
	return sb_ok(&sb);
}

/*@ the configuration after the import's trial (W1334 §5.6 "Writers", part P1: its ONE write, gpon.onu.persona = the installed
 * copy g_kname) into u (at least 10 rows): every option of id as it was, the base the copy */
static void plan_writes(const struct lkv *id, struct lkv *u)
{
	u32 nu = 0;
	for (const struct lkv *q = id; q->k && nu < 8u; q++)
		if (!str_eq(q->k, "gpon.onu.persona"))
			u[nu++] = *q;
	u[nu++] = (struct lkv){ "gpon.onu.persona", g_kname };
	u[nu] = (struct lkv){ NULL, NULL };
}

static void life_keep_choose(const struct lkv *id, const char *who)
{
	static char exp[262144];
	static struct lfile kf[1];
	static struct lkv u[10];
	strbuf sb;
	char why[200] = "", t[200];
	const struct omcid_persona *b0;
	u32 k0, h0, h1, f0 = 0, f1 = 0, n;
	files(NULL, 0);
	if (!d_start(id) || !(b0 = G_cfg.prof.base)) {
		expect(0, "persona life keep: the start runs a device");
		d_end();
		return;
	}
	k0 = mib_known();
	h0 = answers(&f0);
	sb_init(&sb, exp, sizeof exp);
	if (omcid_profile_export(&G_cfg, &sb, why, sizeof why) != 0 || !keep_local(exp)) {
		expect(0, "persona life keep: the profile in force exports and installs");
		d_end();
		return;
	}
	plan_writes(id, u);
	kf[0] = (struct lfile){ g_kfile, g_kjson };
	files(kf, 1);
	d_dry(id);                 /* the file installed (omng profile import --install-only), the library read again */
	n = d_reload(u);           /* the owner chooses it: Save & Apply */
	n += d_reload(u);
	h1 = answers(&f1);
	SAY("    persona life keep (%s): kept as %s, plan %u, base %s, answers %s (5s %u -> %u), entries %u -> %u, local %s\n", who,
	    g_kname, (unsigned)n, G_cfg.prof.base ? G_cfg.prof.base->name : "(none)", h1 == h0 ? "same" : "DIFFER", (unsigned)f0,
	    (unsigned)f1, (unsigned)k0, (unsigned)mib_known(),
	    G_cfg.lib && G_cfg.lib->nlocal ? (G_cfg.lib->local[0].loaded ? "loaded" : G_cfg.lib->local[0].error) : "none");
	snprintf(t, sizeof t, "persona life keep (%s): choosing the kept copy re-registers nothing, every ME answers as before and "
		 "the MIB's persona classes stay entries", who);
	expect(n == 0 && G_cfg.prof.base && str_eq(G_cfg.prof.base->name, g_kname) && h1 == h0 && f1 == f0 && mib_known() == k0 &&
	       !mib_dangling(), t);
	d_end();
}

static void t_persona_life_keep_choose(void)
{
	life_keep_choose(ID_R, "the G-010G-R");
	life_keep_choose(ID_F, "the FGW6");
}
OMCID_UTEST(t_persona_life_keep_choose);


/*@ W1334 part O6b (piece 3): AN INSTALLED ROWS MODEL under the daemon's sequence. The ZTE F601 in force by its identity (its rows
 * model's rows provisional: held), its export installed as the owner's x_<name> beside another profile and chosen by name;
 * the file then changes under the daemon, model.rows_in_force by turns as exported ([]), absent (W1431 §4, part O6d: the file
 * does not load, by name — one spelling), ["provisional"] (every row of it), [] and ["model"] (a class no row of it is: the
 * model not in force, said); then the model leaves force (the G-010G-R by its identity) and the sweep runs. Then the case the loader guards: the file CHANGED after the library read it — the model not in
 * force, by name, the library and the other document loading — and consistent again. Under ASan every freed read is ASan's own
 * report and a leak LeakSanitizer's at the exit; the checks ask the loader what it holds (omcid_library_rows_held) */
#if defined(__SANITIZE_ADDRESS__)
#define L_ASAN true
#else
#define L_ASAN false
#endif

/* the kept document (g_kjson: its device + model) with model.rows_in_force replaced by rif (its JSON text; NULL: absent) */
static bool rif_doc(char *out, u32 cap, const char *rif)
{
	struct jv doc, dev, mod, k, v;
	struct jit it;
	strbuf sb;
	bool first = true;
	if (!jv_strict(g_kjson, (u32)strlen(g_kjson), 16, true, &doc) || !jv_get(doc, "device", &dev) ||
	    !jv_get(doc, "model", &mod) || !jit_start(mod, &it))
		return false;
	sb_init(&sb, out, cap);
	sb_puts(&sb, "{\"format\": 4, \"device\": ");
	sb_putn(&sb, dev.p, dev.n);
	sb_puts(&sb, ", \"model\": {");
	while (jit_next(&it, &k, &v)) {
		if (k.n == sizeof "\"rows_in_force\"" - 1 && !memcmp(k.p, "\"rows_in_force\"", k.n))
			continue;
		sb_puts(&sb, first ? "" : ", ");
		sb_putn(&sb, k.p, k.n);
		sb_puts(&sb, ": ");
		sb_putn(&sb, v.p, v.n);
		first = false;
	}
	if (rif)
		sb_printf(&sb, ", \"rows_in_force\": %s", rif);
	sb_puts(&sb, "}}");
	return sb_ok(&sb);
}

/* the running profile's model layer: its provisional rows in force */
static bool rows_in(void)
{
	int l = omcid_prof_role(&G_cfg.prof, OMCID_PK_MODEL);
	return l >= 0 && omcid_prof_in(&G_cfg.prof, OMCID_PF_INSTANCES, (u32)l, OMCID_PEV_PROVISIONAL);
}

static bool local_loaded(const char *file)
{
	for (u32 i = 0; G_cfg.lib && i < G_cfg.lib->nlocal; i++)
		if (str_eq(G_cfg.lib->local[i].file, file))
			return G_cfg.lib->local[i].loaded;
	return false;
}

/* why the local document `file` did not load ("" = it did, or it is not listed) */
static const char *local_error(const char *file)
{
	for (u32 i = 0; G_cfg.lib && i < G_cfg.lib->nlocal; i++)
		if (str_eq(G_cfg.lib->local[i].file, file))
			return G_cfg.lib->local[i].error;
	return "";
}

static void t_persona_life_rows_installed(void)
{
	enum { CAP = OMCID_LIB_LOCAL_TEXT_MAX };
	static char exp[262144], v_abs[CAP], v_prov[CAP], v_none[CAP], v_model[CAP], v_chg[CAP + 2];
	static struct lfile kf[2];
	static struct lkv u[10];
	static const struct { const char *rif, *what; int state; bool rereg; } STEP[] = {
		{ NULL, "as exported ([\"provisional\"]: W1443 PF)", 1, false },   /* (state 1 in force, 0 held, -1 the model not in force,
										 * -2 the file refused) */
		{ NULL, "absent", -2, false },   /* (the base by identity: the same profile as the copy's — nothing to re-register) */
		{ "[\"provisional\"]", "[\"provisional\"]", 1, false },   /*@ (W1443 PF: the base by identity presents the rows already) */
		{ "[]", "[]", 0, true },
		{ "[\"model\"]", "[\"model\"]", -1, true },
	};
	char *const vdoc[] = { g_kjson, v_abs, v_prov, v_none, v_model };
	struct jv doc, rif;
	strbuf sb;
	char why[200] = "", t[300];
	const struct omcid_persona *b;
	const struct omcid_inst *last = NULL;
	u32 nrows0, held, n;
	bool ok;
	files(NULL, 0);
	if (!d_start(ID_Z) || !(b = G_cfg.prof.base) || !b->inst) {
		expect(0, "persona life installed rows: the start runs the ZTE F601 with its rows");
		d_end();
		return;
	}
	nrows0 = b->inst->nrows;
	sb_init(&sb, exp, sizeof exp);
	ok = omcid_profile_export(&G_cfg, &sb, why, sizeof why) == 0 && keep_local(exp) &&
	     jv_strict(exp, (u32)strlen(exp), 16, true, &doc) && jv_get(doc, "model.rows_in_force", &rif) && jv_count(rif) == 1 &&
	     strstr(g_kjson, "\"mib_rows_text\"") && rows_in();
	SAY("    persona life installed rows: %s exported as %s (%u rows, %u bytes)%s%s\n", b->name, g_kname, (unsigned)nrows0,
	    (unsigned)strlen(g_kjson), why[0] ? ": " : "", why);
	expect(ok, "persona life installed rows: the ZTE F601 by its identity exports its rows document whole (mib_rows_text) and "
	       "rows_in_force [\"provisional\"] (its entry states provisional_in_force: its provisional rows in force, W1443 PF)");
	if (!ok || !rif_doc(v_abs, CAP, NULL) || !rif_doc(v_prov, CAP, STEP[2].rif) || !rif_doc(v_none, CAP, STEP[3].rif) ||
	    !rif_doc(v_model, CAP, STEP[4].rif)) {
		expect(0, "persona life installed rows: the installed documents are made");
		d_end();
		return;
	}
	plan_writes(ID_Z, u);
	kf[1] = (struct lfile){ "x_one.json", L_ONE };
	for (u32 s = 0; s < ARRAY_LEN(STEP); s++) {
		bool in, by_name;
		kf[0] = (struct lfile){ g_kfile, vdoc[s] };
		files(kf, 2);
		if (!s)
			d_dry(ID_Z);   /* the file installed (omng profile import --install-only), the library read again */
		n = d_reload(u);
		b = G_cfg.prof.base;
		in = rows_in();
		held = omcid_library_rows_held(NULL);
		by_name = b && str_eq(b->name, g_kname) && b->inst && b->inst->nrows == nrows0;
		if (by_name)
			last = b->inst;
		SAY("    persona life installed rows: rows_in_force %s: plan %u, base %s, rows %u, provisional %s, rows held %u%s%s\n",
		    STEP[s].what, (unsigned)n, b ? b->name : "(none)", b && b->inst ? (unsigned)b->inst->nrows : 0u,
		    in ? "in force" : "not in force", (unsigned)held, b ? "" : ": ", b ? "" : G_cfg.prof.table_why);
		snprintf(t, sizeof t, "persona life installed rows: rows_in_force %s — %s, %s, no freed memory held", STEP[s].what,
			 STEP[s].state > 0 ? "the kept copy in force with its rows in force" : STEP[s].state == 0 ?
			 "the kept copy in force, its rows attached and held" : STEP[s].state == -2 ?
			 "the file does not load, said by name (rows_in_force), the base another" : "the model not in force, said by name",
			 STEP[s].rereg ? "the plan re-registers" : "the plan re-registers nothing");
		ok = (STEP[s].rereg ? n > 0 : n == 0) && !mib_dangling() && profile_live();
		if (STEP[s].state >= 0)
			ok = ok && by_name && in == (STEP[s].state > 0);
		else if (STEP[s].state == -2)   /* mib_rows_text without rows_in_force */ /*@ W1431 §4 (part O6d) */
			ok = ok && !by_name && !local_loaded(g_kfile) && strstr(local_error(g_kfile), "rows_in_force") &&
			     local_loaded("x_one.json");
		else
			ok = ok && !b && strstr(G_cfg.prof.table_why, "rows_in_force names model, which no row of the document is") &&
			     strstr(G_cfg.prof.table_why, g_kname);
		expect(ok, t);
	}
	/* the model leaves force: the G-010G-R by its identity (the persona unset), then the sweep */
	n = d_reload(ID_R);
	d_lib_refresh();
	held = omcid_library_rows_held(NULL);
	b = G_cfg.prof.base;
	SAY("    persona life installed rows: left force: plan %u, base %s, rows held %u, the kept copy's rows %s\n", (unsigned)n,
	    b ? b->name : "(none)", (unsigned)held, last && poisoned(last) ? "freed" : "not seen freed");
	/*@ (W1334 part M5 (2b): the G-010G-R is a rows model — its own rows document is the one held; the kept copy's are freed) */
	expect(n > 0 && b && str_eq(b->name, "g010g_r") && b->inst && held == 1 && last &&
	       poisoned(last) == L_ASAN && !mib_dangling() && profile_live(),
	       "persona life installed rows: the model leaves force — after the sweep only the G-010G-R's own rows are held, the "
	       "kept copy's rows freed, no freed memory held");
	d_end();
	/* THE FILE CHANGED AFTER THE LIBRARY READ IT: the library reads the document (["provisional"]: every row), the attach reads
	 * it again and finds another text — the model is not in force, by name; the library, its shipped devices and the other
	 * document load */
	snprintf(v_chg, sizeof v_chg, "%s ", v_prov);
	files(NULL, 0);
	if (!d_start(ID_R)) {
		expect(0, "persona life installed rows: the start runs the G-010G-R");
		d_end();
		return;
	}
	kf[0] = (struct lfile){ g_kfile, v_prov };
	files(kf, 2);
	g_flip_name = g_kfile;
	g_flip_text = v_chg;
	g_flip_reads = 0;
	n = d_reload(u);
	b = G_cfg.prof.base;
	SAY("    persona life installed rows: changed after the read (%u reads): base %s: %s\n", (unsigned)g_flip_reads,
	    b ? b->name : "(none)", G_cfg.prof.table_why);
	expect(!b && strstr(G_cfg.prof.table_why, "changed since the library read them") && G_cfg.prof.table_dev &&
	       strstr(G_cfg.prof.table_why, G_cfg.prof.table_dev) && G_cfg.lib && G_cfg.lib->loaded && G_cfg.lib->ndev > 50 &&
	       local_loaded("x_one.json") && local_loaded(g_kfile) && !mib_dangling() && profile_live(),
	       "persona life installed rows: the document changed after the library read it — the model not in force, said by "
	       "name; the library, its shipped devices and the other document loaded; no freed memory held");
	g_flip_name = NULL;
	n = d_reload(u);
	b = G_cfg.prof.base;
	expect(n > 0 && b && str_eq(b->name, g_kname) && b->inst && b->inst->nrows == nrows0 && rows_in() && !mib_dangling() &&
	       profile_live(), "persona life installed rows: the document consistent again — the kept copy in force, every row "
	       "in force");
	d_end();
	expect(omcid_library_rows_held(NULL) == 0, "persona life installed rows: after the end no rows are held");
}
OMCID_UTEST(t_persona_life_rows_installed);
