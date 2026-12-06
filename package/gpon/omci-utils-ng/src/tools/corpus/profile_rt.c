/* SPDX-License-Identifier: GPL-2.0-only */
/* profile_rt.c — the host half of the ROUND-TRIP FIXPOINT gate (W1203; W1189 §5 T1: tools/corpus/profile_roundtrip.py drives it).
 * TEST ONLY: never on a unit. It links THE code each step runs on the unit — omcid's loader and resolver (omcid_library.c,
 * omcid_config.c, omcid_profile.c: the omcid pure tier) and the applet's pure writer, installer and plan (src/profile/pf_doc.c,
 * pf_scan.c) — and reads a UNIT ROOT the way the daemon reads the unit:
 *
 *   R/usr/share/omci-ng/personas.json + R/usr/share/omci-ng/persona/<template>   the shipped library (omcid_library_refresh)
 *   R/etc/omci-ng/models/x_<name>.json                                         the owner's local profiles (ONE file each)
 *   R/etc/config/gpon (+ R/tmp/.uci/gpon)                                        UCI (ucf, the libuci model mibdump reads too)
 *   R/w532/env                                                                   the boot loader's variables (`name=value` lines)
 *   R/etc/mibs/<name>.ini                                                        the module's templates (is_file only)
 *
 *   profile_rt resolve --root R            one JSON line {"persona": <persona.json's member, version 2>, "owner": <owner.json's
 *                                          member: the owner's settings as read, W1419 P1>, "export": <omcid's
 *                                          profile_export answer> | null, "export_why": null | "<why not>",
 *                                          "policy_in_force": [the policy's items in force, the vocabulary's order]} — the
 *                                          resolve of a start (omcid_cfg_resolve + the options' parse), nothing started.
 *                                          `policy_in_force` is this tool's, not the document's: the persona member states
 *                                          each layer's policy and judges each owner's item, never the slots and behaviours
 *                                          after every layer (the document's own row of them is the pending `cells[]`)
 *   profile_rt write --answer FILE         the applet's export writer (pf_export_write: the allow-list, no line / verdict: this host
 *                                          has no status documents) over omcid's answer -> the export document on stdout
 *   profile_rt install --file EXPORT --dir D   the applet's installer (pf_import_read): D/<name>.json — the ONE file
 *                                          `omng profile import --install-only` writes; one JSON line {name, template (the
 *                                          model carries its own)}
 *   profile_rt check --root R --file F     THE loader (omcid_library_check_profile against R's library): {ok, error, name}
 *   profile_rt plan --root R --file EXPORT   the applet's installer's read of EXPORT (pf_import_read), then the trial's ONE
 *                                          write in the agent's syntax: uci:gpon.onu.persona=<the profile's name> (W1334 §5.6
 *                                          "Writers": an import types no owner option; the plan's own document is THE resolver's
 *                                          answer on the unit — omcid --check-profile --resolve, W1432 §5 — which this host tool
 *                                          does not run)
 *   profile_rt olt-keys                    every option of GPON_KEYS with GK_OLT ("part of what the OLT sees"), one per line
 *   profile_rt grammar                     W1334 part O6d (W1431 §2.7): THE GRAMMAR'S PRODUCT, read from the product's tables —
 *                                          one JSON line {"attr_words", "class_words", "actions", "masked" (the row grammar's
 *                                          words: omng_prof_rows' formatter and action table), "access" (the class parser's
 *                                          ACCESS table: omcid_library_access_word), "attr_states" {FORM: [STATE…]}, "class_states",
 *                                          "answer_forms", "answer_layers", "omcc_runs" (part O6e (2): the OMCC version the
 *                                          module runs where no owner's option sets one, OMCID_OMCC_DEFAULT_TEXT)}. An
 *                                          attribute's STATES are the class parser's: a
 *                                          restatement — each ACCESS word, "no access" (an attrs item without one), and its
 *                                          members absent / not_read / not_uploaded / table; a bare entry — "access RW" /
 *                                          "access R" (its access item's writability), "no access", absent, present,
 *                                          not_uploaded, table, "not readable" (omcid's class has no R for it), and in both
 *                                          forms `defaults` (an attribute with a default) and `unsupported` (W1334 part M31:
 *                                          one the stock ONT's record HOLDS and its Get / Set / upload do not reach — in the
 *                                          fact's `absent` too, told apart by its own member, never read as absent); none (no layer
 *                                          states the class) — each word omcid's model holds, table; the refused forms — "per
 *                                          OLT", "itself" (state "any")
 *   profile_rt states --root R             the states R's profile in force holds: one JSON line {"base", "attr": [{form, state,
 *                                          class, n}], "class": [{state, class}]} — per (form, state) its FIRST class and
 *                                          attribute in class order (the layers' entries, then omcid's model classes no layer
 *                                          states); the classes' states: in / out of the class set × the module keeps it or
 *                                          not, or "no class set read" (the rule in force reads none)
 *   profile_rt defaults --root R           W1334 part O6h: every attribute of every class fact R's profile in force gives over
 *                                          omcid's class (the layers' first entry; not per OLT, not of its own; on omcid's model of
 *                                          the layout the entry is laid on) — one JSON line {"base", "attr": [{class, n, form
 *                                          (restated | bare), value (none | zero | nonzero: the default's bytes where the loader
 *                                          laid them), taken (a row instance of the model's starts from it:
 *                                          a row of the class in force that states no value there), present, worded (its access
 *                                          word stated), held (part M31: the record holds it `unsupported`)}]}: the round trip's
 *                                          DEFAULT and FORM dimensions are drawn from it
 *   profile_rt facts --root R [--class C…]   W1334 part M31 (2): THE CLASS FACTS IN FORCE, as the module would run on them (the
 *                                          running profile set as the daemon sets it, omcid_profile_set): one JSON line {"base",
 *                                          "classes": [{class, form (restated | bare | own), held, absent (the record lacks it:
 *                                          absent and not held), present, not_uploaded, defaults [{n, hex}] (the bytes where the
 *                                          loader laid them), create (THE CREATE'S LAYOUT: dp_sbc_layout, the attributes a
 *                                          Create's content carries), parsed (a Create of the class parsed by dp_sbc_parse: the
 *                                          content 01 02 03 … laid into a zeroed image, its bytes up to the last attribute it
 *                                          carries), defined / readable / writable / uploaded (the one accessor, omcid_attr_shown,
 *                                          at the baseline OMCC version: both roots alike)}]} — per class every layer states in
 *                                          force (not per OLT) or an owner's attribute row names, in class order (attribute lists
 *                                          as numbers). No request is replayed: a Get's answer bytes and a Set's result are not
 *                                          in it. --class C (part O6i: repeated) also lists class C where no layer states it and
 *                                          no row names it — form "none", omcid's class on the layout the module registers under
 *                                          the configuration's run (omcid_prof_attr_layout): the model by name of a case whose
 *                                          row names a class no layer states
 *   profile_rt model                       omcid's model as a class entry is written over it (the round trip's synthetic
 *                                          library): one JSON line per class omcid models, {class, nlayouts, capability, pm,
 *                                          kept, layouts: [[{n, size, word, table}]]} — the sizes of the class the loader
 *                                          compares a restatement with (omcid_class_layout), the word omcid's model gives
 * (W1334 §5.6, part O3: `fact-words` and `qwords` left with r683's word tables — the fact kinds and the policy's words are the
 * tables of src/common/profile_fields.h, which a host tool reads through tools/profile_fields_src.py)
 *
 * rc 0 done · 1 the step refused (why on stderr, or in the line) · 2 usage / an unreadable input, or THIS TOOL'S READER BLIND:
 * the configuration has the custom profile gpon.onu.persona names (a section of type `profile`) and the resolver did not find it
 * (resolve, plan) — every proof over that root would measure the model alone, never the owner's profile (W1334 part O3: until
 * then io_uci_get answered no `pkg.sec`, and every custom-profile case of the round trip, the sweep and the dump ran so).
 * LIMITS: UCI through ucf (the daemon reads libuci); no netifd (the LCT device by the configuration's rule); the env with the
 * daemon's 64-byte value cap; nothing of omcid's run time (the asked / refused ledgers are empty: the same on both sides). */
#include "omcid.h"
#include "omcid_config.h"
#include "omcid_profile.h"
#include "omcid_library.h"
#include "omcid_equip.h"       /* OMCID_ENV_ABSENT */
#include "omcid_rbjson.h"
#include "../../src/profile/pf.h"
#include "../../src/common/gpon_keys.h"
#include "../../src/common/omng_prof_rows.h"
#include "../../src/common/omng_status.h"
#include "ucf/ucf.h"
#include "arena/arena.h"
#include "json/json.h"
#include "str/str.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *g_root = "";

static long slurp(const char *rel, char *buf, u32 cap)
{
	char p[1024];
	FILE *f;
	size_t n;
	snprintf(p, sizeof p, "%s%s%s", g_root, rel[0] == '/' ? "" : "/", rel);
	f = fopen(p, "rb");
	if (!f)
		return errno == ENOENT ? -ENOENT : -EIO;
	n = fread(buf, 1, cap - 1, f);
	if (n == cap - 1 && fgetc(f) != EOF) {
		fclose(f);
		return -EFBIG;
	}
	fclose(f);
	buf[n] = 0;
	return (long)n;
}

static long file_read(const char *path, char *buf, u32 cap)
{
	const char *r = g_root;
	long n;
	g_root = "";
	n = slurp(path, buf, cap);
	g_root = r;
	return n;
}

/* ------------------------------------------------------------------------------------------- the unit's inputs */
static long io_uci_get(void *user, const char *path, char *out, u32 cap)
{
	static char file[65536], delta[16384], arena_mem[1 << 18];
	char pk[64], frel[96], sec[64], opt[64];
	const char *dot1, *dot2;
	struct arena a;
	ucf_pkg p;
	strbuf sb;
	long n;
	size_t sl;
	(void)user;
	/* "pkg.sec.opt" -> the option; "pkg.sec" -> the section's TYPE, as `uci get` and the daemon's glue answer it
	 * (src/omcid/sysglue/uci_glue.c: the custom profile section is found by its type, omcid_config.c — W1334 §5.6) */
	dot1 = strchr(path, '.');
	dot2 = dot1 ? strchr(dot1 + 1, '.') : NULL;
	if (!dot2)
		dot2 = dot1 ? dot1 + strlen(dot1) : NULL;
	if (!dot1 || (size_t)(dot1 - path) >= sizeof pk)
		return -1;
	memcpy(pk, path, (size_t)(dot1 - path));
	pk[dot1 - path] = 0;
	arena_init(&a, arena_mem, sizeof arena_mem);
	if (ucf_init(&p, &a, pk))
		return -1;
	snprintf(frel, sizeof frel, "etc/config/%s", pk);
	n = slurp(frel, file, sizeof file);
	if (n >= 0 && ucf_parse(&p, file, (u32)n))
		return -1;
	snprintf(frel, sizeof frel, "tmp/.uci/%s", pk);
	n = slurp(frel, delta, sizeof delta);
	if (n > 0) {
		u32 ap = 0, sk = 0;
		(void)ucf_apply_delta(&p, delta, (u32)n, &ap, &sk);
	}
	sl = (size_t)(dot2 - dot1 - 1);
	if (sl >= sizeof sec || (*dot2 && strlen(dot2 + 1) >= sizeof opt))
		return -1;
	memcpy(sec, dot1 + 1, sl);
	sec[sl] = 0;
	if (*dot2)
		strcpy(opt, dot2 + 1);
	sb_init(&sb, out, cap);
	if (ucf_get_joined(&p, sec, *dot2 ? opt : NULL, &sb) < 0) {
		out[0] = 0;
		return -1;
	}
	return (long)sb.len;
}

static int io_env_get(void *user, const char *name, char *out, u32 cap)
{
	static char env[16384];
	long n = slurp("w532/env", env, sizeof env);
	size_t nl = strlen(name);
	(void)user;
	for (const char *l = env; n > 0 && *l;) {
		const char *e = strchr(l, '\n');
		size_t len = e ? (size_t)(e - l) : strlen(l);
		if (len > nl && !strncmp(l, name, nl) && l[nl] == '=') {
			size_t vl = len - nl - 1;
			if (!vl)
				return OMCID_ENV_ABSENT;
			if (vl > 64)
				vl = 64;
			if (vl >= cap)
				vl = cap - 1;
			memcpy(out, l + nl + 1, vl);
			out[vl] = 0;
			return 0;
		}
		if (!e)
			break;
		l = e + 1;
	}
	return OMCID_ENV_ABSENT;
}

static bool io_is_file(void *user, const char *path)
{
	char p[1024];
	struct stat st;
	(void)user;
	snprintf(p, sizeof p, "%s%s", g_root, path);
	return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static long lib_read(void *user, const char *path, char *buf, u32 cap)
{
	(void)user;
	return slurp(path, buf, cap);
}

static long lib_list(void *user, const char *dir, char *names, u32 cap)
{
	char p[1024];
	DIR *d;
	struct dirent *e;
	u32 o = 0;
	(void)user;
	snprintf(p, sizeof p, "%s%s", g_root, dir);
	d = opendir(p);
	if (!d)
		return errno == ENOENT ? -ENOENT : -EIO;
	while ((e = readdir(d)) != NULL) {
		size_t l = strlen(e->d_name) + 1u;
		if (e->d_name[0] == '.')
			continue;
		if (o + l > cap) {
			closedir(d);
			return -EFBIG;
		}
		memcpy(names + o, e->d_name, l);
		o += (u32)l;
	}
	closedir(d);
	return (long)o;
}

static const struct omcid_cfg_io g_io = { NULL, io_uci_get, io_env_get, io_is_file, NULL, 0 };
static struct omcid_cfg g_cfg;
static struct omcid_opts g_opts;

/* the start's resolve: the library a start would load now, the configuration, the options' parse (what -o / -i / -p run) */
/* the TYPE of section `sec` of R's gpon configuration (the file + its saved delta), read through ucf DIRECTLY — never through
 * io_uci_get, the reader resolve_seen() checks; "" when the section is absent or the file cannot be read */
static void gpon_section_type(const char *sec, char *out, u32 cap)
{
	static char file[65536], delta[16384], arena_mem[1 << 18];
	struct arena a;
	ucf_pkg p;
	strbuf sb;
	long n;
	out[0] = 0;
	arena_init(&a, arena_mem, sizeof arena_mem);
	if (ucf_init(&p, &a, "gpon"))
		return;
	n = slurp("etc/config/gpon", file, sizeof file);
	if (n < 0 || ucf_parse(&p, file, (u32)n))
		return;
	n = slurp("tmp/.uci/gpon", delta, sizeof delta);
	if (n > 0) {
		u32 ap = 0, sk = 0;
		(void)ucf_apply_delta(&p, delta, (u32)n, &ap, &sk);
	}
	sb_init(&sb, out, cap);
	if (ucf_get_joined(&p, sec, NULL, &sb) < 0)
		out[0] = 0;
}

/* after resolve(): false (and the reason on stderr) when R's configuration has the custom profile the option names and the
 * resolver did not find it — this tool's reader is blind, not the owner's profile refused (a name with no section stays the
 * resolver's to refuse: base.option.rejected) */
static bool resolve_seen(void)
{
	char type[32];
	if (!g_cfg.prof_sec[0] || g_cfg.prof_found)
		return true;
	gpon_section_type(g_cfg.prof_sec, type, sizeof type);
	if (strcmp(type, "profile"))
		return true;
	fprintf(stderr, "profile_rt: the configuration has the custom profile '%s' but the resolver did not find it: this tool "
		"cannot read its section, so nothing of the owner's profile would be measured\n", g_cfg.prof_sec);
	return false;
}

static const struct omcid_library *resolve(void)
{
	char *argv[OMCID_CFG_ARGV_MAX + 1];
	const struct omcid_library *lib = omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR,
								 lib_read, lib_list, NULL);
	omcid_cfg_resolve(&g_cfg, 0, &g_io);
	argv[0] = (char *)"omcid";
	for (int i = 0; i < g_cfg.argc; i++)
		argv[i + 1] = (char *)g_cfg.argv[i];
	if (omcid_opts_parse(&g_opts, g_cfg.argc + 1, argv, NULL))
		memset(&g_opts, 0, sizeof g_opts);
	return lib;
}

static char g_big[512 * 1024], g_exp[PF_FILE_MAX];
_Static_assert(PF_DEVICE_MAX == OMCID_LIB_LOCAL_TEXT_MAX, "the applet installs what the loader reads (W1334 part O6b)");
_Static_assert(PF_FILE_MAX == OMCID_LIB_EXPORT_MAX, "the applet reads the export omcid writes (W1334 part O6b)");

static int cmd_resolve(void)
{
	struct omcid_rbjson j;
	strbuf sb, eb;
	char why[200] = "";
	int erc;
	(void)resolve();
	if (!resolve_seen())
		return 2;
	sb_init(&eb, g_exp, sizeof g_exp);
	erc = omcid_profile_export(&g_cfg, &eb, why, sizeof why);
	sb_init(&sb, g_big, sizeof g_big);
	sb_putc(&sb, '{');
	{
		const struct omcid_rb_ops *rb = omcid_rbjson_init(&j, &sb, false);
		omcid_profile_render(rb, &g_cfg, &g_opts);
		omcid_profile_owner_render(rb, &g_cfg, &g_opts);   /* (W1419 P1: owner.json's member, beside the persona) */
	}
	sb_puts(&sb, ",\"export\":");
	if (erc == 0 && sb_ok(&eb))
		sb_putn(&sb, g_exp, (u32)eb.len);
	else
		sb_puts(&sb, "null");
	sb_puts(&sb, ",\"export_why\":");
	if (erc == 0 && sb_ok(&eb)) sb_puts(&sb, "null"); else omng_json_str(&sb, why[0] ? why : "the export does not fit");
	/* the policy IN FORCE as the resolver laid it (struct omcid_profile.policy: the first layer's in force, the custom
	 * profile's slot and behaviour items over it) — by its items, through the one item reader the keys digest it with. A
	 * host tool reads this, never a policy it rebuilds from the facts and the change rows (W1334 part O3: a resolver that
	 * judged an owner's item and never laid it passed every such rebuild) */
	sb_puts(&sb, ",\"policy_in_force\":[");
	{
		char it[48];
		bool first = true;
		for (u32 i = 0; omcid_library_policy_item(&g_cfg.prof.policy, i, it, sizeof it); i++)
			if (it[0]) {
				if (!first)
					sb_putc(&sb, ',');
				omng_json_str(&sb, it);
				first = false;
			}
	}
	sb_puts(&sb, "]}\n");
	if (!sb_ok(&sb)) {
		fprintf(stderr, "profile_rt: the document does not fit\n");
		return 1;
	}
	fwrite(g_big, 1, sb.len, stdout);
	return 0;
}

static char g_in[PF_FILE_MAX + 1];

static int cmd_write(const char *answer)
{
	struct pf_export_in in;
	strbuf sb;
	char why[200] = "";
	long n = file_read(answer, g_in, sizeof g_in);
	if (n <= 0) {
		fprintf(stderr, "profile_rt: %s cannot be read\n", answer);
		return 2;
	}
	memset(&in, 0, sizeof in);
	if (!jv_strict(g_in, (u32)n, 32, true, &in.answer)) {
		fprintf(stderr, "profile_rt: %s is not one JSON object\n", answer);
		return 2;
	}
	in.made_with = "profile_rt";
	sb_init(&sb, g_big, sizeof g_big);
	if (pf_export_write(&in, &sb, why, sizeof why) != 0) {
		fprintf(stderr, "profile_rt: the writer refuses: %s\n", why);
		return 1;
	}
	fwrite(g_big, 1, sb.len, stdout);
	return 0;
}

static char g_dev[PF_DEVICE_MAX + 1024];

static int read_import(const char *file, struct pf_imp *imp, strbuf *dev)
{
	char why[200] = "";
	long n = file_read(file, g_in, sizeof g_in);
	if (n <= 0) {
		fprintf(stderr, "profile_rt: %s cannot be read\n", file);
		return 2;
	}
	sb_init(dev, g_dev, sizeof g_dev);
	if (pf_import_read(g_in, (u32)n, imp, dev, why, sizeof why) != 0) {
		fprintf(stderr, "profile_rt: the installer refuses: %s\n", why);
		return 1;
	}
	return 0;
}

static int write_file(const char *dir, const char *name, const char *ext, const char *p, size_t n)
{
	char path[1024];
	FILE *f;
	snprintf(path, sizeof path, "%s/%s%s", dir, name, ext);
	f = fopen(path, "wb");
	if (!f || fwrite(p, 1, n, f) != n || fclose(f)) {
		fprintf(stderr, "profile_rt: %s cannot be written\n", path);
		return 2;
	}
	return 0;
}

static int cmd_install(const char *file, const char *dir)
{
	struct pf_imp imp;
	strbuf dev;
	int rc = read_import(file, &imp, &dev);
	if (rc)
		return rc;
	if (write_file(dir, imp.name, ".json", g_dev, dev.len))
		return 2;
	printf("{\"name\":\"%s\",\"template\":%s}\n", imp.name, imp.own_template ? "true" : "false");
	return 0;
}

static int cmd_check(const char *file)
{
	const struct omcid_library *lib = omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR,
								 lib_read, lib_list, NULL);
	struct omcid_lib_local res;
	long n = file_read(file, g_in, sizeof g_in);
	strbuf sb;
	bool ok;
	if (n <= 0) {
		fprintf(stderr, "profile_rt: %s cannot be read\n", file);
		return 2;
	}
	memset(&res, 0, sizeof res);
	ok = omcid_library_check_profile(lib, NULL, g_in, (u32)n, &res) && lib->loaded;
	sb_init(&sb, g_big, sizeof g_big);
	sb_printf(&sb, "{\"ok\":%s,\"error\":", ok ? "true" : "false");
	if (res.error[0]) omng_json_str(&sb, res.error); else if (!lib->loaded) omng_json_str(&sb, lib->error); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"name\":");
	if (res.name[0]) omng_json_str(&sb, res.name); else sb_puts(&sb, "null");
	sb_puts(&sb, "}\n");
	fwrite(g_big, 1, sb.len, stdout);
	return ok ? 0 : 1;
}

static int cmd_plan(const char *file)
{
	struct pf_imp imp;
	strbuf dev;
	int rc = read_import(file, &imp, &dev);
	if (rc)
		return rc;
	(void)resolve();
	if (!resolve_seen())
		return 2;
	printf("uci:gpon.onu.persona=%s\n", imp.name);
	return 0;
}

static int cmd_olt_keys(void)
{
	for (size_t i = 0; i < GPON_KEYS_N; i++)
		if (GPON_KEYS[i].flags & GK_OLT)
			printf("%s\n", GPON_KEYS[i].key);
	return 0;
}

/* ---------------------------------------------------------------- W1334 part O6d: the grammar's product, its states */
/* omcid's word of a model attribute (the class parser's ACCESS table), NULL for a combination no word says */
static const char *model_word(const struct omcid_model_attr *ma)
{
	return omcid_library_access_word(omcid_library_access_index((ma->prop & OMCID_AP_RD) != 0, (ma->prop & OMCID_AP_WR) != 0,
								      (ma->prop & OMCID_AP_SBC) != 0));
}
static bool model_table(const struct omcid_model_attr *ma)
{
	return (ma->prop & OMCID_AP_TABLE) || ma->fmt == OMCID_FMT_TBL;
}
/* the words omcid's model holds, in the access table's order */
static bool model_holds(const char *w)
{
	for (u32 i = 0; i < omcid_model_nclasses; i++)
		for (u8 a = 0; a < omcid_model_classes[i].nattr; a++) {
			const char *x = model_word(&omcid_model_classes[i].attrs[a]);
			if (x && !strcmp(x, w))
				return true;
		}
	return false;
}
static const char *const ST_RESTATED[] = { "no access", "absent", "not_read", "not_uploaded", "table", "defaults",
					   "unsupported", NULL };   /* + ACCESS */
static const char *const ST_BARE[] = { "access RW", "access R", "no access", "absent", "present", "not_uploaded", "table",
				       "not readable", "defaults", "unsupported", NULL };
/* W1334 part M31 (W1434 §1.3): attribute bit b of the class fact is HELD — `unsupported`: the record holds it, the OLT's Get, Set
 * and upload do not reach it. The fact keeps it in `absent` too (the OLT's readers), so every reading of the fact here asks this
 * first: a held attribute is never read as one the record lacks, nor as one not read */
static bool held(const struct omcid_lib_class *lc, u16 b)
{
	return lc && (lc->unsupported & b) != 0;   /* rt-mutant:held */
}
/* attribute n's default in class fact lc has a NON-ZERO byte (its bytes where the loader laid them: def_on's offsets) — the
 * default dimension's value column (W1334 part O6h; the engine's own test of it left with the refusal it served, part O6i) */
static bool def_nonzero(const struct omcid_lib_class *lc, u8 n)
{
	const struct me_attr *a = NULL;
	for (u8 i = 0; lc->def_on && i < lc->def_on->nattr && !a; i++)
		if (lc->def_on->attrs[i].number == n)
			a = &lc->def_on->attrs[i];
	for (u16 b = 0; a && b < a->size && (u32)a->offset + b < OMCID_ME_DATA_MAX; b++)
		if (lc->def[a->offset + b])
			return true;
	return false;
}
static const char *const FORMS[] = { "restated", "bare", "none", "per OLT", "itself", NULL };
static const char *const ST_CLASS[] = { "in the set, kept", "in the set, not kept", "out of the set, kept",
					"out of the set, not kept", "no class set read", NULL };
static const char *const ANS_FORMS[] = { "class-wide", "an instance", "a mask", NULL };
static const char *const ANS_LAYERS[] = { "none", "class-wide", "naming an instance", "naming a mask", NULL };

static void json_words(strbuf *sb, const char *key, const char *const *w, bool first)
{
	sb_printf(sb, "%s\"%s\":[", first ? "" : ",", key);
	for (u32 i = 0; w[i]; i++) {
		if (i)
			sb_putc(sb, ',');
		omng_json_str(sb, w[i]);
	}
	sb_putc(sb, ']');
}
static int cmd_grammar(void)
{
	static const char *aw[8], *cw[8], *mw[8], *rs[16], *nn[8];
	static char text[16][16];
	const char *const *act = omng_prow_action_words();
	const char *masked[OMNG_PACT__N + 1];
	u32 na = 0, nc = 0, nm = 0, nr = 0, nnn = 0, k = 0;
	strbuf sb;
	/* the row grammar's words, through its formatter: an attr row / a class row of each access value it formats */
	for (u8 v = 0; v < 8u; v++) {
		struct omng_prow r = { .kind = OMNG_PROW_ATTR, .cls = 1, .attr = 1, .access = v };
		char t[32], *eq;
		omng_prow_format(&r, t, sizeof t);
		if ((eq = strchr(t, '=')) && na < ARRAY_LEN(aw)) {
			snprintf(text[k], sizeof text[k], "%s", eq + 1);
			aw[na++] = text[k++];
		}
		r.kind = OMNG_PROW_CLASS;
		omng_prow_format(&r, t, sizeof t);
		if ((eq = strchr(t, '=')) && nc < ARRAY_LEN(cw)) {
			snprintf(text[k], sizeof text[k], "%s", eq + 1);
			cw[nc++] = text[k++];
		}
	}
	for (u32 i = 0; act[i]; i++)
		if (omng_prow_action_masked(i))
			masked[nm++] = act[i];
	masked[nm] = NULL;
	for (int i = 0; omcid_library_access_word(i); i++)
		mw[i] = omcid_library_access_word(i), mw[i + 1] = NULL, rs[nr++] = omcid_library_access_word(i);
	for (u32 i = 0; ST_RESTATED[i]; i++)
		rs[nr++] = ST_RESTATED[i];
	rs[nr] = NULL;
	for (int i = 0; omcid_library_access_word(i); i++)
		if (model_holds(omcid_library_access_word(i)))
			nn[nnn++] = omcid_library_access_word(i);
	nn[nnn++] = "table";
	nn[nnn] = NULL;
	aw[na] = NULL;
	cw[nc] = NULL;
	sb_init(&sb, g_big, sizeof g_big);
	sb_putc(&sb, '{');
	json_words(&sb, "attr_words", aw, true);
	json_words(&sb, "class_words", cw, false);
	json_words(&sb, "actions", act, false);
	json_words(&sb, "masked", masked, false);
	json_words(&sb, "access", mw, false);
	json_words(&sb, "forms", FORMS, false);
	sb_puts(&sb, ",\"attr_states\":{");
	json_words(&sb, "restated", rs, true);
	json_words(&sb, "bare", ST_BARE, false);
	json_words(&sb, "none", nn, false);
	{
		static const char *const ANY[] = { "any", NULL };
		json_words(&sb, "per OLT", ANY, false);
		json_words(&sb, "itself", ANY, false);
	}
	sb_putc(&sb, '}');
	json_words(&sb, "class_states", ST_CLASS, false);
	json_words(&sb, "answer_forms", ANS_FORMS, false);
	json_words(&sb, "answer_layers", ANS_LAYERS, false);
	sb_puts(&sb, ",\"omcc_runs\":");   /* (part O6e (2): the version the module runs where no owner's option sets one) */
	omng_json_str(&sb, OMCID_OMCC_DEFAULT_TEXT);
	sb_puts(&sb, "}\n");
	if (!sb_ok(&sb))
		return 1;
	fwrite(g_big, 1, sb.len, stdout);
	return 0;
}

/* the first layer stating cls in force states it per OLT: an entry under a mode or a when (the resolver's own test,
 * omcid_profile.c variant_class, on the layer omcid_prof_lib_class reads) */
static bool per_olt(const struct omcid_profile *p, u16 cls)
{
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		bool stated = false, var = false;
		for (u32 i = 0; q && i < q->nclasses; i++)
			if (q->classes[i].cls.class_id == cls && omcid_prof_in(p, OMCID_PF_CLASSES, l, q->classes[i].evidence)) {
				stated = true;
				var = var || q->classes[i].when || q->classes[i].mode;
			}
		if (stated)
			return var;
	}
	return false;
}
#define ST_MAX 64u
struct st_hit { const char *form, *state; u16 cls; u8 n; };
static struct st_hit g_hit[ST_MAX];
static u32 g_nhit;
static void hit(const char *form, const char *state, u16 cls, u8 n)
{
	for (u32 i = 0; i < g_nhit; i++)
		if (!strcmp(g_hit[i].form, form) && !strcmp(g_hit[i].state, state))
			return;   /* (the first in class order) */
	if (g_nhit < ST_MAX)
		g_hit[g_nhit++] = (struct st_hit){ form, state, cls, n };
}
/* every state attribute n of class fact lc (form restated / bare; NULL: none) holds */
static void attr_states(u16 cls, const struct omcid_lib_class *lc, const struct omcid_model_attr *ma, bool restated)
{
	u16 b = omci_attr_bit(ma->n);
	const char *form = !lc ? "none" : restated ? "restated" : "bare";
	if (!lc) {
		const char *w = model_word(ma);
		if (w)
			hit(form, w, cls, ma->n);
	} else if (restated) {
		if (lc->present & b)
			hit(form, ((lc->sbc_on | lc->sbc_off) & b) ? omcid_library_access_word(omcid_library_access_index(
				!(lc->rd_off & b), (lc->wr_on & b) != 0, (lc->sbc_on & b) != 0)) : "no access", cls, ma->n);
		else
			hit(form, held(lc, b) ? "unsupported" : (lc->absent & b) ? "absent" : "not_read", cls, ma->n);
	} else {
		if (lc->wr_on & b)
			hit(form, "access RW", cls, ma->n);
		else if (lc->wr_off & b)
			hit(form, "access R", cls, ma->n);
		else if (!((lc->present | lc->absent) & b))
			hit(form, "no access", cls, ma->n);
		if (held(lc, b))
			hit(form, "unsupported", cls, ma->n);
		else if (lc->absent & b)
			hit(form, "absent", cls, ma->n);
		if (lc->present & b)
			hit(form, "present", cls, ma->n);
		if (!(ma->prop & OMCID_AP_RD))
			hit(form, "not readable", cls, ma->n);
	}
	if (lc && (lc->not_uploaded & b))
		hit(form, "not_uploaded", cls, ma->n);
	if (lc && (lc->def_mask & b))   /* (the class parser's `defaults`: an attribute with a default) */
		hit(form, "defaults", cls, ma->n);
	if (model_table(ma))
		hit(form, "table", cls, ma->n);
}
static int cmd_states(void)
{
	static bool stated[65536];
	const struct omcid_profile *p;
	bool read;
	strbuf sb;
	(void)resolve();
	if (!resolve_seen())
		return 2;
	p = &g_cfg.prof;
	memset(stated, 0, sizeof stated);
	g_nhit = 0;
	/* the layers' classes, in class order: each one's fact in force and its form */
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u32 i = 0; q && i < q->nclasses; i++)
			stated[q->classes[i].cls.class_id] = true;
	}
	for (u32 c = 1; c < 65536u; c++) {
		const struct omcid_lib_class *lc;
		const struct omcid_model_class *mc;
		if (!stated[c] || !(lc = omcid_prof_lib_class(p, (u16)c)))
			continue;
		mc = omcid_prof_attr_model(p, (u16)c, lc);
		if (!mc || !mc->fallback || !mc->nattr)
			continue;
		if (per_olt(p, (u16)c)) {
			hit("per OLT", "any", (u16)c, mc->attrs[0].n);
			continue;
		}
		if (lc->cls.attrs || lc->unknown) {
			hit("itself", "any", (u16)c, mc->attrs[0].n);
			continue;
		}
		for (u8 a = 0; a < mc->nattr; a++)
			attr_states((u16)c, lc, &mc->attrs[a], lc->restated);   /* (W1334 part O6h: the form, the fact's member) */
	}
	/* the classes no layer states, omcid's model's own */
	for (u32 i = 0; i < omcid_model_nclasses; i++) {
		const struct omcid_model_class *mc = &omcid_model_classes[i];
		if (stated[mc->class_id] || !mc->fallback)
			continue;
		for (u8 a = 0; a < mc->nattr; a++)
			attr_states(mc->class_id, NULL, &mc->attrs[a], false);
	}
	sb_init(&sb, g_big, sizeof g_big);
	sb_puts(&sb, "{\"base\":");
	omng_json_str(&sb, p->base ? p->base->name : "");
	sb_puts(&sb, ",\"why\":");   /* (W1443 PF: the loader's reason when the device chosen did not load) */
	omng_json_str(&sb, p->table_dev ? p->table_why : "");
	sb_puts(&sb, ",\"attr\":[");
	for (u32 i = 0; i < g_nhit; i++) {
		sb_printf(&sb, "%s{\"form\":", i ? "," : "");
		omng_json_str(&sb, g_hit[i].form);
		sb_puts(&sb, ",\"state\":");
		omng_json_str(&sb, g_hit[i].state);
		sb_printf(&sb, ",\"class\":%u,\"n\":%u}", (unsigned)g_hit[i].cls, (unsigned)g_hit[i].n);
	}
	/* the class rows' states: read like class_row judges (omcid_profile.c: a class set is read unless an own rule's policy
	 * has no word of its own that reads it) */
	sb_puts(&sb, "],\"class\":[");
	read = !omcid_prof_own_rule(p) || omcid_policy_reads_set(&p->policy);
	{
		bool done[ARRAY_LEN(ST_CLASS)] = { false };
		bool first = true;
		for (u32 i = 0; i < omcid_model_nclasses; i++) {
			u16 c = omcid_model_classes[i].class_id;
			u32 s = !read ? 4u : (omcid_prof_known(p, c) ? 0u : 2u) + (omcid_module_keeps(c) ? 0u : 1u);
			if (omcid_class_is_capability(c) || done[s])
				continue;
			done[s] = true;
			sb_printf(&sb, "%s{\"state\":", first ? "" : ",");
			omng_json_str(&sb, ST_CLASS[s]);
			sb_printf(&sb, ",\"class\":%u}", (unsigned)c);
			first = false;
		}
	}
	sb_puts(&sb, "]}\n");
	if (!sb_ok(&sb))
		return 1;
	fwrite(g_big, 1, sb.len, stdout);
	return 0;
}

/* W1334 part O6h: a row instance of the profile's model starts from attribute n's default — a row of class cls (a list row, in
 * the base's attached rows) that states no value at n (what it names but its per-unit attributes: omcid_persona.c row_states) */
static bool row_takes(const struct omcid_profile *p, u16 cls, u8 n)
{
	const struct omcid_inst *in = p->base ? p->base->inst : NULL;
	for (u32 i = 0; in && i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		if (r->cls == cls && !r->parent && !((r->named & ~r->unit) & omci_attr_bit(n)))
			return true;
	}
	return false;
}
static int cmd_defaults(void)
{
	static bool stated[65536];
	const struct omcid_profile *p;
	bool first = true;
	strbuf sb;
	(void)resolve();
	if (!resolve_seen())
		return 2;
	p = &g_cfg.prof;
	memset(stated, 0, sizeof stated);
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u32 i = 0; q && i < q->nclasses; i++)
			stated[q->classes[i].cls.class_id] = true;
	}
	sb_init(&sb, g_big, sizeof g_big);
	sb_puts(&sb, "{\"base\":");
	omng_json_str(&sb, p->base ? p->base->name : "");
	sb_puts(&sb, ",\"why\":");   /* (W1443 PF: the loader's reason when the device chosen did not load) */
	omng_json_str(&sb, p->table_dev ? p->table_why : "");
	sb_puts(&sb, ",\"attr\":[");
	for (u32 c = 1; c < 65536u; c++) {
		const struct omcid_lib_class *lc;
		const struct omcid_model_class *mc;
		if (!stated[c] || !(lc = omcid_prof_lib_class(p, (u16)c)) || per_olt(p, (u16)c) || lc->cls.attrs || lc->unknown)
			continue;
		if (!(mc = omcid_prof_attr_model(p, (u16)c, lc)) || !mc->fallback)
			continue;
		for (u8 a = 0; a < mc->nattr; a++) {
			u8 n = mc->attrs[a].n;
			u16 b = omci_attr_bit(n);
			const char *v = !(lc->def && (lc->def_mask & b)) ? "none" : def_nonzero(lc, n) ? "nonzero" : "zero";
			sb_printf(&sb, "%s{\"class\":%u,\"n\":%u,\"form\":\"%s\",\"value\":\"%s\",\"taken\":%s,\"present\":%s,"
				  "\"worded\":%s,\"held\":%s}", first ? "" : ",", (unsigned)c, (unsigned)n,
				  lc->restated ? "restated" : "bare", v, row_takes(p, (u16)c, n) ? "true" : "false",
				  (lc->present & b) ? "true" : "false", ((lc->sbc_on | lc->sbc_off) & b) ? "true" : "false",
				  held(lc, b) ? "true" : "false");
			first = false;
		}
	}
	sb_puts(&sb, "]}\n");
	if (!sb_ok(&sb))
		return 1;
	fwrite(g_big, 1, sb.len, stdout);
	return 0;
}

/* W1334 part M31 (2): THE CLASS FACTS IN FORCE, as the module runs on them (see the head comment) — what the round trip compares
 * A against B beside the key: a held attribute's place in a Create, its default, its absence from the upload, read through the
 * product's own functions (dp_sbc_layout / dp_sbc_parse, omcid_attr_shown), never rebuilt here */
static void json_mask(strbuf *sb, const char *key, u16 m)
{
	bool first = true;
	sb_printf(sb, ",\"%s\":[", key);
	for (u8 n = 1; n <= 16u; n++)
		if (m & omci_attr_bit(n)) {
			sb_printf(sb, "%s%u", first ? "" : ",", (unsigned)n);
			first = false;
		}
	sb_putc(sb, ']');
}
static bool g_also[65536];   /* (facts --class: listed though no layer states it and no row names it) */
static int cmd_facts(void)
{
	static bool stated[65536];
	static struct mib fmib;           /* (the accessor's Get / upload predicates read the MIB's context: one at the baseline
					   *  OMCC version, both roots alike — the run is the MIB dump's axis) */
	static struct omci_ctx fctx;
	static u8 content[OMCID_ME_DATA_MAX], data[OMCID_ME_DATA_MAX];
	const struct omcid_profile *p;
	bool first = true;
	strbuf sb;
	(void)resolve();
	if (!resolve_seen())
		return 2;
	p = &g_cfg.prof;
	omcid_profile_set(p);   /* (the daemon's: the class facts in force are the running profile's, owner's rows laid) */
	memset(&fctx, 0, sizeof fctx);
	fmib.ctx = &fctx;
	memset(stated, 0, sizeof stated);
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u32 i = 0; q && i < q->nclasses; i++)
			stated[q->classes[i].cls.class_id] = true;
	}
	for (u32 i = 0; i < p->nattr; i++)
		stated[p->attr[i].cls] = true;
	for (u32 i = 0; i < sizeof content; i++)
		content[i] = (u8)(i + 1u);
	sb_init(&sb, g_big, sizeof g_big);
	sb_puts(&sb, "{\"base\":");
	omng_json_str(&sb, p->base ? p->base->name : "");
	sb_puts(&sb, ",\"why\":");   /* (W1443 PF: the loader's reason when the device chosen did not load) */
	omng_json_str(&sb, p->table_dev ? p->table_why : "");
	sb_puts(&sb, ",\"classes\":[");
	for (u32 c = 1; c < 65536u; c++) {
		const struct omcid_lib_class *lc;
		const struct me_class *k;
		struct omci_msg req;
		u16 sbc, def = 0, dfn = 0, rd = 0, wr = 0, up = 0, end = 0, hm = 0;
		if ((!stated[c] && !g_also[c]) || per_olt(p, (u16)c))
			continue;
		lc = stated[c] ? omcid_persona_class_fact((u16)c) : NULL;
		if (stated[c] && !lc)
			continue;
		for (u8 n = 1; lc && n <= 16u; n++)   /* (the one reading of a held attribute) */
			hm |= held(lc, omci_attr_bit(n)) ? omci_attr_bit(n) : 0u;
		/* (a class with no fact — part O6i's --class: omcid's own class, on the layout the module registers under the run) */
		k = !lc ? omcid_class_layout((u16)c, omcid_prof_attr_layout(p, (u16)c, NULL)) :
		    lc->cls.attrs ? &lc->cls : lc->def_on ? lc->def_on : omcid_class_layout((u16)c, 1u);
		if (!k)
			continue;
		sb_printf(&sb, "%s{\"class\":%u,\"form\":\"%s\"", first ? "" : ",", (unsigned)c,
			  !lc ? "none" : lc->restated ? "restated" : lc->cls.attrs ? "own" : "bare");
		first = false;
		json_mask(&sb, "held", hm);
		json_mask(&sb, "absent", lc ? (u16)(lc->absent & ~hm) : 0u);
		json_mask(&sb, "present", lc ? lc->present : 0u);
		json_mask(&sb, "not_uploaded", lc ? lc->not_uploaded : 0u);
		sb_puts(&sb, ",\"defaults\":[");
		for (u8 a = 0; lc && lc->def && lc->def_on && a < lc->def_on->nattr; a++) {
			const struct me_attr *at = &lc->def_on->attrs[a];
			if (!(lc->def_mask & omci_attr_bit(at->number)) || (u32)at->offset + at->size > OMCID_ME_DATA_MAX)
				continue;
			sb_printf(&sb, "%s{\"n\":%u,\"hex\":\"", def ? "," : "", (unsigned)at->number);
			for (u16 b = 0; b < at->size; b++)
				sb_printf(&sb, "%02x", lc->def[at->offset + b]);
			sb_puts(&sb, "\"}");
			def |= omci_attr_bit(at->number);
		}
		sb_putc(&sb, ']');
		sbc = dp_sbc_layout(k);
		json_mask(&sb, "create", sbc);
		memset(&req, 0, sizeof req);
		memset(data, 0, sizeof data);
		req.class_id = (u16)c;
		req.action = OMCI_ACT_CREATE;
		req.content = content;
		req.content_len = (u16)sizeof content;
		dp_sbc_parse(k, &req, data);
		for (u8 a = 0; a < k->nattr; a++) {
			const struct me_attr *at = &k->attrs[a];
			struct omcid_attr_shown sh;
			u16 b = omci_attr_bit(at->number);
			if ((sbc & b) && at->offset + at->size > end)
				end = (u16)(at->offset + at->size);
			omcid_attr_shown(&fmib, k, at->number, &sh);
			dfn |= sh.defined ? b : 0u;
			rd |= sh.readable ? b : 0u;
			wr |= sh.writable ? b : 0u;
			up |= sh.uploaded ? b : 0u;
		}
		sb_puts(&sb, ",\"parsed\":\"");
		for (u16 b = 0; b < end && b < OMCID_ME_DATA_MAX; b++)
			sb_printf(&sb, "%02x", data[b]);
		sb_putc(&sb, '"');
		json_mask(&sb, "defined", dfn);
		json_mask(&sb, "readable", rd);
		json_mask(&sb, "writable", wr);
		json_mask(&sb, "uploaded", up);
		sb_putc(&sb, '}');
	}
	sb_puts(&sb, "]}\n");
	omcid_profile_set(NULL);
	if (!sb_ok(&sb)) {
		fprintf(stderr, "profile_rt: the class facts do not fit\n");
		return 1;
	}
	fwrite(g_big, 1, sb.len, stdout);
	return 0;
}

/* omcid's model as a class entry is written over it: per class, each layout's attributes (the sizes of omcid_class_layout,
 * the loader's comparison; the word of omcid's model) */
static int cmd_model(void)
{
	for (u32 i = 0; i < omcid_model_nclasses; i++) {
		const struct omcid_model_class *mc0 = &omcid_model_classes[i];
		u16 id = mc0->class_id;
		u8 nl = omcid_class_nlayouts(id);
		strbuf sb;
		sb_init(&sb, g_big, sizeof g_big);
		sb_printf(&sb, "{\"class\":%u,\"nlayouts\":%u,\"capability\":%s,\"pm\":%s,\"kept\":%s,\"fallback\":%s,\"layouts\":[",
			  (unsigned)id, (unsigned)nl, omcid_class_is_capability(id) ? "true" : "false",
			  (mc0->flags & OMCID_MP_PM) ? "true" : "false", omcid_module_keeps(id) ? "true" : "false",
			  mc0->fallback ? "true" : "false");
		for (u8 l = 1; l <= nl; l++) {
			const struct me_class *k = omcid_class_layout(id, l);
			const struct omcid_model_class *mc = omcid_model_layout(id, l);
			sb_printf(&sb, "%s[", l > 1u ? "," : "");
			for (u8 a = 0; k && mc && a < k->nattr; a++) {
				const struct omcid_model_attr *ma = omcid_model_attr(mc, k->attrs[a].number);
				const char *w = ma ? model_word(ma) : NULL;
				sb_printf(&sb, "%s{\"n\":%u,\"size\":%u,\"word\":", a ? "," : "", (unsigned)k->attrs[a].number,
					  (unsigned)k->attrs[a].size);
				if (w)
					omng_json_str(&sb, w);
				else
					sb_puts(&sb, "null");
				sb_printf(&sb, ",\"table\":%s}", ma && model_table(ma) ? "true" : "false");
			}
			sb_putc(&sb, ']');
		}
		sb_puts(&sb, "]}\n");
		if (!sb_ok(&sb))
			return 1;
		fwrite(g_big, 1, sb.len, stdout);
	}
	return 0;
}

static int usage(void)
{
	fprintf(stderr, "usage: profile_rt resolve --root R | write --answer FILE | install --file EXPORT --dir D | "
			"check --root R --file F | plan --root R --file EXPORT | olt-keys | grammar | states --root R | defaults --root R | "
			"facts --root R [--class C]… | model\n");
	return 2;
}

int main(int argc, char **argv)
{
	const char *file = NULL, *dir = NULL, *answer = NULL;
	if (argc < 2)
		return usage();
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--root") && i + 1 < argc)
			g_root = argv[++i];
		else if (!strcmp(argv[i], "--file") && i + 1 < argc)
			file = argv[++i];
		else if (!strcmp(argv[i], "--dir") && i + 1 < argc)
			dir = argv[++i];
		else if (!strcmp(argv[i], "--answer") && i + 1 < argc)
			answer = argv[++i];
		else if (!strcmp(argv[i], "--class") && i + 1 < argc && atoi(argv[i + 1]) > 0 && atoi(argv[i + 1]) < 65536)
			g_also[atoi(argv[++i])] = true;
		else
			return usage();
	}
	if (!strcmp(argv[1], "resolve") && g_root[0])
		return cmd_resolve();
	if (!strcmp(argv[1], "write") && answer)
		return cmd_write(answer);
	if (!strcmp(argv[1], "install") && file && dir)
		return cmd_install(file, dir);
	if (!strcmp(argv[1], "check") && g_root[0] && file)
		return cmd_check(file);
	if (!strcmp(argv[1], "plan") && g_root[0] && file)
		return cmd_plan(file);
	if (!strcmp(argv[1], "olt-keys"))
		return cmd_olt_keys();
	if (!strcmp(argv[1], "grammar"))
		return cmd_grammar();
	if (!strcmp(argv[1], "states") && g_root[0])
		return cmd_states();
	if (!strcmp(argv[1], "defaults") && g_root[0])
		return cmd_defaults();
	if (!strcmp(argv[1], "facts") && g_root[0])
		return cmd_facts();
	if (!strcmp(argv[1], "model"))
		return cmd_model();
	return usage();
}
