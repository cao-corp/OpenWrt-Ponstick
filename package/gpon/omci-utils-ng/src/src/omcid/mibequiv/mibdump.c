/* SPDX-License-Identifier: GPL-2.0-only */
/*@ mibdump.c — the host half of `make test-mib_build_equiv` (TASKS #619; mib_build_equiv.py drives it).
 *
 *   omcid_mibdump --root DIR [--doc FILE] [--persona FILE] [--owner FILE] [--export FILE] [--lan-mode N] [-- <omcid options>]
 *
 * Builds omcid's MIB exactly as the daemon's start does (omcid_main.c main) — the SAME option parse (omcid_opts_parse), the
 * SAME persona library load first (omcid_library_refresh over DIR's usr/share/omci-ng/personas.json, its persona/ templates
 * and oem_tables/, DIR's etc/omci-ng/models/), the SAME configuration resolution (omcid_cfg_resolve: no -p = the UCI start,
 * -p = the argv start), the SAME running profile handed over before the build (omcid_profile_set), the SAME template read
 * (a "persona:<name>" path = the model's own text, omcid_persona_template), loader and transform stage
 * (omcid_mibfile_load_x), the SAME init sequence (omci_api_init_seq + mib_init_ex) — on a fake device, and prints
 * everything an OLT or the driver could tell apart, one fact per line:
 *   library <loaded 0|1> <devices> <entries> <why not | ->  the persona library this start loaded (DIR without one: 0 0 0)
 *   tables <1 -|0 why>                                    the build's validator over that library (omcid_library_check_tables,
 *                                                         as omcid --check-profile calls it: a class the module keeps given
 *                                                         a layout of its own by a model's tables refuses it)
 *   persona <the model in force | ->                      the running profile's base (what its MIB text and answers are)
 *   opts <the effective options, -p's path excluded>     path <the template path>
 *   log <a decision line omcid prints (omcid_cfg_log)>
 *   create <class> <instance> <flags> <image hex>        every mib_me_create_ex the LOADER made, in order (the image handed
 *                                                         to the class's init: the transform stage's output; --wrap)
 *   me <class> <instance> <flags> <data hex>             the MIB after the build, class / instance order
 *   ioctl <fd> <cmd> <size> <request hex>                the device stream of the init sequence + the build
 *   upload <n> <content hex>                             the MIB upload's answer (n = -1) and every upload-next's (baseline)
 *   bind <class> <shown> <engine | ->                     W1440 S4c: THE BINDING as built (omcid_present.h), after the `me`
 *                                                         lines — each bound QoS entity (its OLT id, the engine instance it
 *                                                         runs), then each QoS entity shown alone (`-`); none where the model's
 *                                                         rows do not engage the rule (every shipped model today)
 * --doc FILE: also write the status document /var/run/omci-ng/omcid.json would hold after this start (STATUS_SCHEMA.md §24:
 * the daemon's own composition, omcid_doc_render — the section, then the facts; pid 1, the times 0) — `make test-omcid-json`
 * validates it against the schema. --persona FILE: the same for omcid's identity document /var/run/omci-ng/persona.json
 * (STATUS_SCHEMA.md §24.1, W1408: the member `persona`); --owner FILE for its third, /var/run/omci-ng/owner.json (§24.3, W1419
 * P1: the member `owner`, the owner's settings as read). Each into its own bound (omng_status.h): one over it is refused (rc 2).
 * --classes (W1334 part O6d, the round trip's REGISTRATION AXIS): also print, after the `me` lines, every class the MIB
 * registered — `class CLASS WHOSE NATTR n:size:r:w… sbc=MASK tbl=MASK`, WHOSE `model` (a library entry's own class: its own
 * layout, a derived class, a store-only one) or `omcid:L` (omcid's class, its layout L) — in the MIB's own order (by class
 * id: omcid_mib.c mib_register_class sorts and keeps a duplicate's FIRST registration, so the registration's order is not
 * observable but through which entry wins an id, which these lines show). No value.
 * --iphost (r684 part IH1): also print, after the `me` lines (and the `class` lines), `iphost <instance | ->` — THE IP host the
 * build bound to the host interface (omcid_me_uni.c THE IP HOST; `-` none): the binding is no byte of the MIB, and this fake
 * device has no host netdev, so an `me` or `upload` line never shows it.
 * --names (W1441 part FL): also print, after the `me` lines, `names <class> <instance> <class name>|<n>=<attribute name>|…` for every
 * ME in md's order — the names the CLI dump, ubus mib.dump (the LuCI MIB viewer, the logger's mib.log, `omng mib`) print, read
 * through THE record both read (omcid_cli.c omcid_mer_collect, values off): the proof that an installed table's change of text
 * changes no name an owner sees.
 * --export FILE: also write the export of the profile this start resolved (W1189: omcid_profile_export, what `ubus call omcid
 * profile_export` answers) — the gate profile_fields_check.py reads it (clause E); rc 2 when there is none.
 * DIR stands for the unit's root: etc/config/<pkg> + tmp/.uci/<pkg> (the uci CLI's view: the file + its saved delta),
 * w532/env (fw_printenv's lines, the first "name=" wins — vendor_init_equiv.py's stub), etc/mibs/<name>.ini, any -p path, and
 * etc/omci-ng/olt_kept — THE KEPT OLT (omcid_olt.h OMCID_OLT_KEPT_PATH, read through the daemon's reader: omcid_main.c
 * hook_olt_load): a model stating two or more modes builds its MIB in the mode its `when` picks on that OLT, the mode an unknown
 * OLT picks without one (W1334 part M12: every mode a model states is built by name — mibdump_persona.py, decode_compile_check.py).
 * A build never identifies an OLT: a record stored or a re-registration asked for is this tool's failure, rc 2.
 * The device answers like the unit test's recorder (capability 256 256 1 0 88 2594 4; port map {8, 0 .. 7}; every other
 * read zeros); no EEPROM hook (the ONU-G / ONU2-G inits keep the template's identity bytes, so the transform shows).
 * --lan-mode N (W1440 S0): the LAN port configuration read (FIO_LAN_PORT_CFG_GET) answers interface mode N, as a unit's does
 * once its bring-up configured the port (lan.sh / config_onu cb_sgmii_decode: 3 SGMII, 14 TBI_SERDES, 15 TBI_AUTODETECT, the
 * default). Without it the read answers mode 0 (OFF), and ME 11's init then hides its PPTP from the MIB upload
 * (omci_api_pptp_ethernet_uni_lan_is_available, stock2 @0x43f08c: "LAN not available" -> the hidden bit), so a PPTP build
 * uploads one record fewer than a unit does. tools/corpus/oem_upload_diff.py (the upload against the OEM's) passes it. The
 * default stays 0: the tools that compare two builds of this tool (mib_build_equiv, mib_slot_check, ...) see no change.
 * rc 0 printed · 1 the build failed (printed as `error …`) · 2 usage / unreadable input, a build that moved the kept OLT, or
 * THIS TOOL'S READER BLIND: DIR's
 * configuration has the custom profile gpon.onu.persona names (a section of type `profile`) and the resolver did not find it —
 * a dump of the model alone (W1334 part O3: until then io_uci_get answered no `pkg.sec`, and no custom profile was ever read).
 * LIMITS: UCI is read with ucf (the libuci model of ucf.h), the daemon reads it with libuci; the env with the 64-byte
 * cap of the daemon's fw_printenv read. The extended (0x0B) upload is not printed (the same snapshot, packed otherwise).
 * A DIR with no library builds what a unit with none would (the module's own profile): the `library` line says so, and
 * `make test-mibdump-persona` (mibdump_persona.py) is the control that this tool builds a MODEL's MIB when DIR has one.
 * Until W1400 it loaded no library, set no running profile and read no "persona:" path: every root naming a model built the
 * module's template — the tools that lay roots WITHOUT a library (mib_build_equiv, mib_slot_check, ip_hosts_check, the
 * docfix document) were never affected.
 */
#include "omcid.h"
#include "omcid_config.h"
#include "omcid_library.h"   /* the persona library, loaded as the daemon's start loads it */ /*@ W1400 */
#include "omcid_persona.h"   /* a "persona:<name>" template */ /*@ W1400 */
#include "omcid_present.h"   /*@ W1440 S4c: the binding as built (`bind` lines) */
#include "omcid_profile.h"   /*@ W1189: --export; W1400: the running profile (omcid_profile_set) */
#include "omcid_olt.h"       /* the kept OLT (the mode a model's MIB is built in) */ /*@ W1334 part M12 */
#include "omcid_equip.h"
#include "omcid_uni.h"         /* r684 part IH1: --iphost (THE IP host) */
#include "omcid_cli.h"         /* --names (omcid_mer_collect) */ /*@ W1441 part FL */
#include "omcid_ubusapi.h"   /*@ TASKS #632 N1.1: the facts the document carries (session, mib_state, olt) */
#include "pol/pol_det.h"     /*@ TASKS #632 N2.7: ... and the engine's detectors (detect) */
#include "omcid_facts.h"     /* one renderer */ /*@ W906 */
#include "omcid_rbjson.h"    /* the document's text from the builder the daemon's `status` uses */ /*@ W906 */
#include "ucf/ucf.h"
#include "../../common/omng_status.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "str/str.h"
#include "arena/arena.h"
#include "ucf/ucf.h"

static const char *g_root = "";
static FILE *g_out;
static u32 g_lan_mode;   /* --lan-mode: the LAN port configuration read's interface mode (0 = OFF: the recorder's zeros) */

static long slurp(const char *rel, char *buf, u32 cap)
{
	char p[512];
	FILE *f;
	size_t n;
	snprintf(p, sizeof p, "%s%s%s", g_root, rel[0] == '/' ? "" : "/", rel);
	f = fopen(p, "rb");
	if (!f)
		return -1;
	n = fread(buf, 1, cap - 1, f);
	fclose(f);
	buf[n] = 0;
	return (long)n;
}

/* ----------------------------------------------------------------------------- the inputs (struct omcid_cfg_io) */
static long io_uci_get(void *user, const char *path, char *out, u32 cap)
{
	static char file[65536], delta[16384], arena_mem[1 << 18];
	char pk[64], frel[96];
	const char *dot1, *dot2;
	struct arena a;
	ucf_pkg p;
	strbuf sb;
	long n;
	int rc;
	(void)user;
	/*@ "pkg.sec.opt" -> the option; "pkg.sec" -> the section's TYPE, as `uci get` and the daemon's glue answer it
	 * (sysglue/uci_glue.c: the custom profile section is found by its type, omcid_config.c — W1334 §5.6) */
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
		return -1;            /* a file libuci refuses: every get fails */
	snprintf(frel, sizeof frel, "tmp/.uci/%s", pk);
	n = slurp(frel, delta, sizeof delta);
	if (n > 0) {
		u32 ap = 0, sk = 0;
		(void)ucf_apply_delta(&p, delta, (u32)n, &ap, &sk);
	}
	{
		char sec[64], opt[64];
		size_t sl = (size_t)(dot2 - dot1 - 1);
		if (sl >= sizeof sec || (*dot2 && strlen(dot2 + 1) >= sizeof opt))
			return -1;
		memcpy(sec, dot1 + 1, sl);
		sec[sl] = 0;
		if (*dot2)
			strcpy(opt, dot2 + 1);
		sb_init(&sb, out, cap);
		rc = ucf_get_joined(&p, sec, *dot2 ? opt : NULL, &sb);
	}
	if (rc < 0) {
		out[0] = 0;
		return -1;
	}
	return (long)sb.len;
}

/* the TYPE of section `sec` of DIR's gpon configuration (the file + its saved delta), read through ucf DIRECTLY — never through
 * io_uci_get, the reader main() checks with it; "" when the section is absent or the file cannot be read */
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

/* the daemon's hook_env_get over vendor_init_equiv's fw_printenv stub: the first "name=" line; nothing / no '=' value ->
 * absent; at most 64 characters */
static int io_env_get(void *user, const char *name, char *out, u32 cap)
{
	static char env[8192];
	long n = slurp("w532/env", env, sizeof env);
	size_t nl = strlen(name);
	(void)user;
	if (n < 0)
		return OMCID_ENV_ABSENT;
	for (char *l = env; *l;) {
		char *e = strchr(l, '\n');
		size_t ll = e ? (size_t)(e - l) : strlen(l);
		if (ll > nl && !strncmp(l, name, nl) && l[nl] == '=') {
			const char *v = l + nl + 1;
			u32 k = 0;
			if (ll == nl + 1)
				return OMCID_ENV_ABSENT;
			for (u32 i = 0; i < cap; i++)
				out[i] = 0;
			while (k < 64u && k < cap && (size_t)(v - l) + k < ll) {
				out[k] = v[k];
				k++;
			}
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
	char p[512];
	struct stat st;
	(void)user;
	snprintf(p, sizeof p, "%s%s", g_root, path);
	return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* the persona library's two readers (omcid_lib_read_fn / omcid_lib_list_fn) — the daemon's lib_read / lib_list
 * (omcid_main.c) over DIR: io_read_file's contract (at most cap - 1 bytes, NUL-terminated; -EFBIG when more is there, never
 * a silent cut) and a directory's entry names, each NUL-terminated (dot entries skipped) */ /*@ W1400 */
static long lib_read(void *user, const char *path, char *buf, u32 cap)
{
	char p[512];
	FILE *f;
	size_t n;
	(void)user;
	if (!cap)
		return -EINVAL;
	snprintf(p, sizeof p, "%s%s", g_root, path);
	f = fopen(p, "rb");
	if (!f)
		return errno == ENOENT ? -ENOENT : -EIO;
	n = fread(buf, 1, cap - 1u, f);
	if (n == cap - 1u && fgetc(f) != EOF) {
		fclose(f);
		return -EFBIG;
	}
	fclose(f);
	buf[n] = 0;
	return (long)n;
}

static long lib_list(void *user, const char *dir, char *names, u32 cap)
{
	char p[512];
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

/* THE KEPT OLT — the daemon's hooks (omcid_main.c g_olt_hooks) over DIR: the record is read as the daemon reads
 * it (no file = no record); a store or a re-registration would be a build that moved the OLT — refused (main: rc 2) */ /*@ W1334 part M12 */
static bool g_olt_moved;
static long olt_load(void *user, char *buf, u32 cap)
{
	return lib_read(user, OMCID_OLT_KEPT_PATH, buf, cap);
}

static int olt_store(void *user, const char *line, u32 len)
{
	(void)user;
	(void)line;
	(void)len;
	g_olt_moved = true;
	return -1;
}

static void olt_reregister(void *user, const char *line)
{
	(void)user;
	(void)line;
	g_olt_moved = true;
}

static const struct omcid_olt_hooks g_olt_hooks = { .load = olt_load, .store = olt_store, .reregister = olt_reregister };

/* ----------------------------------------------------------------------------- the device */
static int dev_issue(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	(void)ctx;
	fprintf(g_out, "ioctl %d 0x%08x %u ", fd, cmd, size);
	for (u32 i = 0; data && i < size; i++)
		fprintf(g_out, "%02x", ((const u8 *)data)[i]);
	fputc('\n', g_out);
	if (data && size && ((cmd >> 29) & 2u)) {
		u32 *w = (u32 *)data;
		u8 *b = (u8 *)data;
		memset(data, 0, size);
		if (cmd == OMCID_IOC_GPE_CAPABILITY_GET && size >= 28) {
			w[0] = 256; w[1] = 256; w[2] = 1; w[3] = 0; w[4] = 88; w[5] = 2594; w[6] = 4;
		} else if (cmd == OMCID_IOC_ONU_PORTMAP_GET && size >= 9) {
			b[0] = 8;   /* data_8g_4q.ini describes 8 LAN ports (the unit test's corpus run uses 8 too) */
			for (u8 i = 0; i < 8; i++)
				b[1 + i] = i;
		} else if (cmd == OMCID_IOC_LAN_PORT_CFG_GET && size >= 20) {
			w[4] = g_lan_mode;   /* struct lan_port_cfg_751 .mode (offset 0x10): the port the bring-up configured */
		}
	}
	return 0;
}
static int dev_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return dev_issue(ctx, OMCID_FD_ONU, cmd, data, size); }
static int dev_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return dev_issue(ctx, OMCID_FD_OPTIC, cmd, data, size); }

/* every mib_me_create_ex the loader makes (omcid_mibfile.c -> omcid_mib.c is a cross-object call: --wrap sees it) */
struct me *__real_mib_me_create_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance, u32 flags,
				   const u8 *init_data, int *err);
struct me *__wrap_mib_me_create_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance, u32 flags,
				   const u8 *init_data, int *err);
struct me *__wrap_mib_me_create_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance, u32 flags,
				   const u8 *init_data, int *err)
{
	fprintf(g_out, "create %u %u 0x%x ", class_id, instance, flags);
	for (u32 i = 0; init_data && i < OMCID_ME_DATA_MAX; i++)
		fprintf(g_out, "%02x", init_data[i]);
	fputc('\n', g_out);
	return __real_mib_me_create_ex(ctx, m, class_id, instance, flags, init_data, err);
}

/* ----------------------------------------------------------------------------- the build */
static struct omcid_opts g_opts;
static struct omcid_cfg g_cfg;
static char g_tmpl[65536];
static struct omcid_mibfile_res g_res;

static int tmpl_load(struct omci_ctx *ctx, struct mib *mib)
{
	const char *path = g_opts.mib_path ? g_opts.mib_path : "/etc/mib.ini";
	const char *ptext;
	u32 plen;
	long n;
	/* the daemon's tmpl_load (omcid_main.c): "persona:<name>" = the running model's own text, embedded — no file */ /*@ W1400 */
	if ((ptext = omcid_persona_template(path, &plen)) != NULL && plen < sizeof g_tmpl) {
		n = (long)plen;
		memcpy(g_tmpl, ptext, (size_t)n);
		g_tmpl[n] = 0;
	} else
		n = slurp(path, g_tmpl, sizeof g_tmpl);
	if (n < 0) {
		fprintf(g_out, "error Can't open config file %s\n", g_opts.mib_path ? g_opts.mib_path : "/etc/mib.ini");
		return -1;
	}
	return omcid_mibfile_load_x(ctx, mib, g_tmpl, (u32)n, &g_res, g_cfg.from_uci ? &g_cfg.xf : NULL);
}

static void say_line(void *user, const char *line)
{
	(void)user;
	fprintf(g_out, "log %s\n", line);
}

static int upload(struct omci_ctx *ctx, struct mib *m)
{
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	int n;
	u32 cnt;
	(void)omci_frame_baseline(req, 0x10, OMCI_ACT_MIB_UPLOAD | OMCI_MT_AR, 2, 0, NULL, 0);
	n = msg_handle(ctx, m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	if (n <= 0 || omci_parse(rsp, (u32)n, &r) != 0) {
		fprintf(g_out, "upload -1 none\n");
		return -1;
	}
	cnt = (u32)r.content[0] << 8 | r.content[1];
	fprintf(g_out, "upload -1 %u\n", cnt);
	for (u32 i = 0; i < cnt; i++) {
		c[0] = (u8)(i >> 8);
		c[1] = (u8)i;
		(void)omci_frame_baseline(req, (u16)(0x100 + i), OMCI_ACT_MIB_UPLOAD_NEXT | OMCI_MT_AR, 2, 0, c, 2);
		n = msg_handle(ctx, m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
		if (n <= 0 || omci_parse(rsp, (u32)n, &r) != 0) {
			fprintf(g_out, "upload %u none\n", i);
			continue;
		}
		fprintf(g_out, "upload %u ", i);
		for (u32 k = 0; k < 32; k++)
			fprintf(g_out, "%02x", r.content[k]);
		fputc('\n', g_out);
	}
	return 0;
}

/*@ TASKS #632 N2.7: omcid.json's detect at the start (nothing seen yet): the daemon's renderer (omcid_facts.c, called by
 * omcid_det_facts) on the pure machine's start state */
static void doc_facts(const struct omcid_rb_ops *rb, void *u)
{
	omcid_api_facts_render(rb, u);
}

static void doc_detect(const struct omcid_rb_ops *rb)
{
	static struct pol_det d;
	pol_det_init(&d);
	omcid_detect_render(rb, &d);
}

int main(int argc, char **argv)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static char *cargv[64];
	static struct omcid_cfg_io io = { NULL, io_uci_get, io_env_get, io_is_file, NULL, 0 };   /* no netifd: the rule over the configuration */ /*@ W1035 */
	const char *doc = NULL, *pdoc = NULL, *odoc = NULL, *exp = NULL;
	bool classes = false, iphost = false, names = false;
	const struct omcid_library *lib;
	int i, n = 0, rc;
	g_out = stdout;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--root") && i + 1 < argc)
			g_root = argv[++i];
		else if (!strcmp(argv[i], "--doc") && i + 1 < argc)
			doc = argv[++i];
		else if (!strcmp(argv[i], "--persona") && i + 1 < argc)
			pdoc = argv[++i];
		else if (!strcmp(argv[i], "--owner") && i + 1 < argc)
			odoc = argv[++i];
		else if (!strcmp(argv[i], "--export") && i + 1 < argc)
			exp = argv[++i];
		else if (!strcmp(argv[i], "--classes"))
			classes = true;
		else if (!strcmp(argv[i], "--iphost"))
			iphost = true;
		else if (!strcmp(argv[i], "--names"))
			names = true;
		else if (!strcmp(argv[i], "--lan-mode") && i + 1 < argc)
			g_lan_mode = (u32)strtoul(argv[++i], NULL, 0);
		else if (!strcmp(argv[i], "--"))
			break;
		else {
			fprintf(stderr, "usage: omcid_mibdump --root DIR [--doc FILE] [--persona FILE] [--owner FILE] [--export FILE] "
				"[--classes] [--iphost] [--names] [--lan-mode N] [-- <omcid options>]\n");
			return 2;
		}
	}
	/* the daemon's parse (omcid_main.c): silently first, then the UCI start's words in front of the real ones */
	cargv[n++] = (char *)"omcid";
	for (int k = i + 1; k < argc && n < 63; k++)
		cargv[n++] = argv[k];
	if (omcid_opts_parse(&g_opts, n, cargv, NULL)) {
		fprintf(stderr, "omcid_mibdump: the options end the daemon (help / version / a bad value)\n");
		return 2;
	}
	/* the daemon's start (omcid_main.c main: lib_refresh, then the resolve): the library first */
	lib = omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR, lib_read, lib_list, NULL);
	io.omcc_argv = g_opts.omcc;   /*@ (W1334 part O6i: the command line's -o, THE RUN where it gives one) */
	omcid_cfg_resolve(&g_cfg, g_opts.given, &io);
	if (g_cfg.prof_sec[0] && !g_cfg.prof_found) {   /* the reader's own check: a custom profile DIR has, unread */
		char type[32];
		gpon_section_type(g_cfg.prof_sec, type, sizeof type);
		if (!strcmp(type, "profile")) {
			fprintf(stderr, "omcid_mibdump: the configuration has the custom profile '%s' but the resolver did not find it: "
				"this tool cannot read its section, so the dump would be of the model alone\n", g_cfg.prof_sec);
			return 2;
		}
	}
	if (g_cfg.from_uci) {
		static char *uargv[OMCID_CFG_ARGV_MAX + 64];
		int un = 0;
		uargv[un++] = (char *)"omcid";
		for (int k = 0; k < g_cfg.argc; k++)
			uargv[un++] = (char *)g_cfg.argv[k];
		for (int k = 1; k < n && un < (int)(sizeof uargv / sizeof uargv[0]); k++)
			uargv[un++] = cargv[k];
		if (omcid_opts_parse(&g_opts, un, uargv, NULL)) {
			printf("error the resolved options end the daemon (an invalid value)\n");
			return 1;
		}
	}
	fprintf(g_out, "library %d %u %u %s\n", lib->loaded ? 1 : 0, (unsigned)lib->ndev, (unsigned)lib->n,
		lib->error[0] ? lib->error : "-");
	{   /* the build's validator over the library this start loaded — the daemon's own
	    * omcid_library_check_tables, as `omcid --check-profile` calls it — where a landing meets it first (mibdump_persona.py
	    * by_name, gate_persona_installed.py --source clause B): `tables 1 -`, or `tables 0 <why>` */ /*@ W1334 part M15 (d) */
		char tw[OMCID_LIB_CHECK_WHY_MAX] = "";
		bool tok = lib->loaded && omcid_library_check_tables(lib, tw, sizeof tw);
		fprintf(g_out, "tables %d %s\n", tok ? 1 : 0, tw[0] ? tw : "-");
	}
	fprintf(g_out, "persona %s\n", g_cfg.prof.base && g_cfg.prof.base->name ? g_cfg.prof.base->name : "-");
	fprintf(g_out, "opts dbg=%d omcc=%u iop=0x%x lct=%u log=%s\n", g_opts.dbg_level, g_opts.omcc, g_opts.iop_mask,
		g_opts.lct_port, g_opts.log_path ? g_opts.log_path : "-");
	fprintf(g_out, "path %s\n", g_opts.mib_path ? g_opts.mib_path : "-");

	memset(&ctx, 0, sizeof ctx);
	ctx.onu_fd = ctx.onu_fd_nfc = ctx.optic_fd = ctx.optic_fd_nfc = -1;
	ctx.mib = &m;
	ctx.dev_issue = dev_onu;
	ctx.dev_issue_optic = dev_optic;
	ctx.dev_issue_fd = dev_issue;
	omcid_run_defaults(&ctx);
	omcid_omcc_set(&ctx, g_cfg.prof.omcc_run);   /*@ (the daemon's: THE RUN, W1334 part O6j) */
	ctx.iop_mask = g_opts.iop_mask;
	ctx.iop_by = (g_cfg.iop_src == OMCID_SRC_UCI || g_cfg.iop_src == OMCID_SRC_ARGV) ? OMCID_IOP_BY_OWNER
		   : (g_cfg.iop_src == OMCID_SRC_PERSONA) ? OMCID_IOP_BY_MODEL : OMCID_IOP_BY_NONE;   /*@ (the daemon's: W1457 UC) */
	ctx.run.lct_port = g_opts.lct_port;
	ctx.run.tmpl_load = tmpl_load;
	omcid_equip_hooks_set(NULL);
	omcid_olt_hooks_set(&g_olt_hooks);   /* the daemon's: before the first MIB build (omcid_main.c) */
	omcid_ident_set(g_cfg.from_uci ? &g_cfg.id : NULL);   /* the identity omcid sets, as the daemon */ /*@ TASKS #621 */
	omcid_profile_set(&g_cfg.prof);   /* the daemon's: the profile in force, before the first MIB build */ /*@ W1400 */
	rc = omci_api_init_seq(&ctx);
	if (rc == 0)
		rc = mib_init_ex(&ctx, &m);
	omcid_cfg_log(&g_cfg, say_line, NULL);
	if (g_olt_moved) {
		fprintf(stderr, "omcid_mibdump: the build stored an OLT record or asked to re-register (a build never identifies an OLT)\n");
		return 2;
	}
	if (rc || g_res.err) {
		fprintf(g_out, "error build rc %d line %u: %s\n", rc, g_res.err_line, g_res.msg);
		return 1;
	}
	for (u32 k = 0; k < m.nclass; k++)
		for (struct me *me = mib_me_next(&m, m.classes[k].class_id, NULL); me;
		     me = mib_me_next(&m, m.classes[k].class_id, me)) {
			fprintf(g_out, "me %u %u 0x%x ", me->class_id, me->instance, me->flags);
			for (u32 b = 0; b < OMCID_ME_DATA_MAX; b++)
				fprintf(g_out, "%02x", me->data[b]);
			fputc('\n', g_out);
		}
	for (u32 k = 0; classes && k < m.nclass; k++) {
		const struct me_class *c = m.classes[k].cls;
		const struct omcid_lib_class *lc = omcid_persona_lib_of(c);
		if (lc && &lc->cls == c)
			fprintf(g_out, "class %u model %u", (unsigned)c->class_id, (unsigned)c->nattr);
		else
			fprintf(g_out, "class %u omcid:%u %u", (unsigned)c->class_id, (unsigned)omcid_layout_of(c->class_id, c),
				(unsigned)c->nattr);
		for (u8 a = 0; a < c->nattr; a++)
			fprintf(g_out, " %u:%u:%u:%u", (unsigned)c->attrs[a].number, (unsigned)c->attrs[a].size,
				(unsigned)c->attrs[a].readable, (unsigned)c->attrs[a].writable);
		fprintf(g_out, " sbc=0x%04x tbl=0x%04x\n", (unsigned)c->sbc_mask, (unsigned)(c->tbl ? c->tbl->tbl_mask : 0u));
	}
	for (struct me *me = names ? omcid_mib_walk(&m, NULL) : NULL; me; me = omcid_mib_walk(&m, me)) {
		struct omcid_mer *r = omcid_mer_scratch();
		if (omcid_mer_collect(&ctx, &m, me->class_id, me->instance, 0, 0, false, r))
			continue;
		fprintf(g_out, "names %u %u %s", (unsigned)me->class_id, (unsigned)me->instance, r->name ? r->name : "");
		for (u8 a = 0; a < r->nattr; a++)
			fprintf(g_out, "|%u=%s", (unsigned)r->at[a].n, r->at[a].name ? r->at[a].name : "");
		fputc('\n', g_out);
	}
	if (iphost) {
		const struct me *ih = omcid_iphost_me(&m);
		if (ih)
			fprintf(g_out, "iphost %u\n", (unsigned)ih->instance);
		else
			fprintf(g_out, "iphost -\n");
	}
	{   /*@ W1440 S4c: the binding as built */
		u16 bc, bs, be;
		for (u32 k = 0; omcid_present_bound_at(k, &bc, &bs, &be); k++)
			fprintf(g_out, "bind %u %u %u\n", (unsigned)bc, (unsigned)bs, (unsigned)be);
		for (u32 k = 0; omcid_present_at(k); k++) {
			const struct omcid_present_ent *e = omcid_present_at(k);
			if (e->kind == OMCID_PRESENT_SHOWN &&   /* (a SHOWN entry of a QoS class is the binding's: S3 never makes one) */
			    (e->me.class_id == 262 || e->me.class_id == 277 || e->me.class_id == 278))
				fprintf(g_out, "bind %u %u -\n", (unsigned)e->me.class_id, (unsigned)e->me.instance);
		}
	}
	(void)upload(&ctx, &m);
	if (doc || pdoc || odoc) {
		/*@ W1408, W1419 P1: the daemon's composition of its three documents (omcid_config.h omcid_doc_render), each into its
		 * own bound */
		static char buf[OMNG_PERSONA_DOC_MAX > OMNG_OWNER_DOC_MAX ? OMNG_PERSONA_DOC_MAX : OMNG_OWNER_DOC_MAX];
		static struct omcid_api_env env = { .facts_detect = doc_detect };   /* the daemon's (omcid_main.c) */
		struct omcid_doc_state st = { .loaded = 1, .mes = g_res.created, .mib = &m };
		struct omcid_doc_env e = { .pid = 1, .facts = doc_facts, .facts_u = &m };
		const char *path[OMCID_DOC__N] = { doc, pdoc, odoc };
		const u32 cap[OMCID_DOC__N] = { OMNG_OMCID_DOC_MAX, OMNG_PERSONA_DOC_MAX, OMNG_OWNER_DOC_MAX };
		omcid_api_set_env(&env);
		for (u32 k = 0; k < OMCID_DOC__N; k++) {
			strbuf sb;
			FILE *f;
			if (!path[k])
				continue;
			sb_init(&sb, buf, cap[k]);
			omcid_doc_render(&sb, (enum omcid_doc_kind)k, &g_cfg, &g_opts, &st, &e);
			f = sb.overflow ? NULL : fopen(path[k], "wb");
			if (!f || fwrite(buf, 1, sb.len, f) != sb.len) {
				fprintf(stderr, "omcid_mibdump: cannot write %s%s\n", path[k], sb.overflow ? " (over its bound)" : "");
				if (f)
					fclose(f);
				return 2;
			}
			fclose(f);
		}
	}
	if (exp) {
		/*@ W1189: the export of the profile this start resolved (omcid_profile_export: `ubus call omcid profile_export`) —
		 * port_scoping/scripts/profile_fields_check.py clause E reads it */
		static char xbuf[262144];
		char why[200] = "";
		strbuf sb;
		FILE *f;
		sb_init(&sb, xbuf, sizeof xbuf);
		if (omcid_profile_export(&g_cfg, &sb, why, sizeof why) != 0) {
			fprintf(stderr, "omcid_mibdump: no export: %s\n", why);
			return 2;
		}
		f = fopen(exp, "wb");
		if (!f || fwrite(xbuf, 1, sb.len, f) != sb.len) {
			fprintf(stderr, "omcid_mibdump: cannot write %s\n", exp);
			if (f)
				fclose(f);
			return 2;
		}
		fclose(f);
	}
	return 0;
}
