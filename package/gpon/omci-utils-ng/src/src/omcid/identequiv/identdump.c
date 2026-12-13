/* SPDX-License-Identifier: GPL-2.0-only */
/*@ identdump.c — the host half of `make test-ident-matrix` (TASKS #621 Step 3; ident_matrix.py drives it).
 *
 *   omcid_identdump --root DIR [--rules DIR] [--rules-settings FILE] [-- <omcid options>]
 *
 * WHAT THE OLT RECEIVES as the ONU's identity, end to end, from ONE build of omcid's PURE code and lib_hook's own answer-rule
 * code: omcid's start (the SAME option parse, configuration resolve, template loader + transform stage, init sequence as the
 * daemon — mibdump.c's), with the equipment group's EEPROM / env hooks and ME 7's /proc/mtd hook on fixtures, then Get
 * requests on the identity MEs and a whole baseline MIB upload through msg_handle; every answer is put in the exchange
 * omci_tx hands the driver (a 4-byte length word + the 44 message bytes) and — with --rules, on r657's tree only — through the
 * answer rules: the byte bank its in-process library applied (rl_compile_x + omrl_apply_x). This tree has no rules engine
 * (TASKS #672, W975: deleted with the policy stage) — --rules is accepted there and ignored: omcid's answer is the one sent — rl_load of the rules directory against the root's
 * /etc/config/gpon either way: product image, no OLT identity, no OLT-pushed image. It prints one line per answer:
 *   get <class> <instance> <mask> <the 40 message bytes after the rules, hex>
 *   upload <n> <the 40 message bytes after the rules, hex>       (n = -1: the MIB upload's answer)
 * Built against r657's tree (the identity from config_onu's EEPROM, omcid.sh 7b and the shipped rules) and against this one
 * (the identity from UCI, the rules without it), the two outputs are compared by ident_matrix.py.
 * DIR: etc/config/gpon (+ tmp/.uci/gpon), w532/env (fw_printenv's lines), etc/mibs/<name>.ini, eeprom/a2.bin (the A2 page
 * set the driver holds, 640 bytes; absent = zeros). The ONU-G / ONU2-G / ME 6 inits read A2[512..535] through the SAME
 * EEPROM call stock2 makes (omci_api_sfp_eeprom_get -> the sfp hook).
 * rc 0 printed · 1 the build failed (printed as `error …`) · 2 usage / unreadable input / the rules do not load.
 * LIMITS: baseline frames only (the rules engine never touched an extended one — a knowing difference, W797); no OLT
 * identity, no OLT-pushed ME 7 image (omcid_test t_swdl_ident_presented covers the hold); the LOID pair is what each tree's
 * omcid reads (r657's: the env fixture; ours: the configured pair first, D37 — W804), the env fixture being what that side's
 * config_onu + `sfp_i2c -g` leave (ident_matrix.py's CRED MODEL). UCI is read with ucf (libuci's model), as mibdump.c. */
#include "omcid.h"
#include "omcid_config.h"
#include "omcid_equip.h"
#include "omcid_misc.h"
#include "omcid_swimage.h"
#if __has_include("rules_int.h")   /*@ r657: the rules module (TASKS #672 deleted it from this tree) */
#include "rules_int.h"
#include "ngd.h"
#define IDD_RULES 1
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
/*@ Built against TWO trees (ident_matrix.py): this one (lib/) and the BASE, r657 (IDENT_BASE_REV), whose runtime is rt/ (before
 * TASKS #608 (2), W833). The few runtime names this file uses go through idd_* so both compile; nothing else differs. */
#if __has_include("rt_uci.h")
#include "rt_uci.h"
typedef rt_arena idd_arena;
typedef rt_sb idd_sb;
typedef rt_uci_pkg idd_pkg;
#define idd_arena_init rt_arena_init
#define idd_sb_init rt_sb_init
#define idd_ucf_init rt_uci_init
#define idd_ucf_parse rt_uci_parse
#define idd_ucf_apply_delta rt_uci_apply_delta
#define idd_ucf_get_joined rt_uci_get_joined
#define IDD_ARRAY_LEN RT_ARRAY_SIZE
#else
#include "str/str.h"
#include "arena/arena.h"
#include "ucf/ucf.h"
typedef struct arena idd_arena;
typedef strbuf idd_sb;
typedef ucf_pkg idd_pkg;
#define idd_arena_init arena_init
#define idd_sb_init sb_init
#define idd_ucf_init ucf_init
#define idd_ucf_parse ucf_parse
#define idd_ucf_apply_delta ucf_apply_delta
#define idd_ucf_get_joined ucf_get_joined
#define IDD_ARRAY_LEN ARRAY_LEN
#endif

static const char *g_root = "";
static FILE *g_out;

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

#ifdef IDD_RULES
static long slurp_abs(const char *path, char *buf, u32 cap)
{
	FILE *f = fopen(path, "rb");
	size_t n;
	if (!f)
		return -1;
	n = fread(buf, 1, cap - 1, f);
	fclose(f);
	buf[n] = 0;
	return (long)n;
}
#endif

/* ----------------------------------------------------------------------------- the inputs (as mibdump.c) */
static long io_uci_get(void *user, const char *path, char *out, u32 cap)
{
	static char file[65536], delta[16384], arena_mem[1 << 18];
	char pk[64], frel[96];
	const char *dot1, *dot2;
	idd_arena a;
	idd_pkg p;
	idd_sb sb;
	long n;
	int rc;
	(void)user;
	/*@ "pkg.sec.opt" -> the option; "pkg.sec" -> the section's TYPE, as `uci get` and the daemon's glue answer it (this tree's
	 * omcid finds the custom profile section by its type, omcid_config.c — W1334 §5.6; mibdump.c's getter, the same rule; r657's
	 * omcid never asks for a type). W1334 part T18: until then a type query answered "absent", so no custom profile was ever
	 * found here and the matrix could not state the card identity where this tree reads it */
	dot1 = strchr(path, '.');
	dot2 = dot1 ? strchr(dot1 + 1, '.') : NULL;
	if (!dot2)
		dot2 = dot1 ? dot1 + strlen(dot1) : NULL;
	if (!dot1 || (size_t)(dot1 - path) >= sizeof pk)
		return -1;
	memcpy(pk, path, (size_t)(dot1 - path));
	pk[dot1 - path] = 0;
	idd_arena_init(&a, arena_mem, sizeof arena_mem);
	if (idd_ucf_init(&p, &a, pk))
		return -1;
	snprintf(frel, sizeof frel, "etc/config/%s", pk);
	n = slurp(frel, file, sizeof file);
	if (n >= 0 && idd_ucf_parse(&p, file, (u32)n))
		return -1;
	snprintf(frel, sizeof frel, "tmp/.uci/%s", pk);
	n = slurp(frel, delta, sizeof delta);
	if (n > 0) {
		u32 ap = 0, sk = 0;
		(void)idd_ucf_apply_delta(&p, delta, (u32)n, &ap, &sk);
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
		idd_sb_init(&sb, out, cap);
		rc = idd_ucf_get_joined(&p, sec, *dot2 ? opt : NULL, &sb);
	}
	if (rc < 0) {
		out[0] = 0;
		return -1;
	}
	return (long)sb.len;
}

/* fw_printenv over w532/env: the first "name=" line; nothing / an empty value -> absent; at most 64 characters */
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

/* ----------------------------------------------------------------------------- the equipment / misc / ME 7 hooks */
static u8 g_a2[640];
/* the Lantiq EEPROM GET (0xc2845301, 644 B: {count BE16, start BE16, data}) on the A2 fixture; dev 0 (A0) reads zeros */
static int h_sfp(void *user, u32 dev, u32 cmd, void *payload, u32 size)
{
	u8 *p = payload;
	u32 cnt, start;
	(void)user;
	(void)cmd;
	if (size < 4)
		return -1;
	cnt = (u32)p[0] << 8 | p[1];
	start = (u32)p[2] << 8 | p[3];
	if (start + cnt > 640u || cnt + 4u > size)
		return -1;
	if (dev == 1)
		memcpy(p + 4, g_a2 + start, cnt);
	else
		memset(p + 4, 0, cnt);
	return 0;
}

static int h_misc_env(const char *name, char *out, u32 len)
{
	return io_env_get(NULL, name, out, len);
}

/* image 0 runs (the bench's "linux" = image0 partition naming) */
static long h_mtd(void *user, char *buf, u32 cap)
{
	static const char mtd[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\n"
				  "mtd1: 00080000 00010000 \"uboot_env\"\nmtd2: 00740000 00010000 \"linux\"\n"
				  "mtd3: 00500000 00010000 \"rootfs\"\nmtd4: 00100000 00010000 \"rootfs_data\"\n"
				  "mtd5: 00800000 00010000 \"image1\"\n";
	(void)user;
	if (cap < sizeof mtd)
		return -1;
	memcpy(buf, mtd, sizeof mtd);
	return (long)(sizeof mtd - 1u);
}

/* ----------------------------------------------------------------------------- the device (mibdump.c's fixtures, silent) */
static int dev_issue(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	(void)ctx;
	(void)fd;
	if (data && size && ((cmd >> 29) & 2u)) {
		u32 *w = (u32 *)data;
		u8 *b = (u8 *)data;
		memset(data, 0, size);
		if (cmd == OMCID_IOC_GPE_CAPABILITY_GET && size >= 28) {
			w[0] = 256; w[1] = 256; w[2] = 1; w[3] = 0; w[4] = 88; w[5] = 2594; w[6] = 4;
		} else if (cmd == OMCID_IOC_ONU_PORTMAP_GET && size >= 9) {
			b[0] = 8;
			for (u8 i = 0; i < 8; i++)
				b[1 + i] = i;
		}
	}
	return 0;
}
static int dev_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return dev_issue(ctx, OMCID_FD_ONU, cmd, data, size); }
static int dev_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return dev_issue(ctx, OMCID_FD_OPTIC, cmd, data, size); }

/* ----------------------------------------------------------------------------- the build */
static struct omcid_opts g_opts;
static struct omcid_cfg g_cfg;
static char g_tmpl[65536];
static struct omcid_mibfile_res g_res;

static int tmpl_load(struct omci_ctx *ctx, struct mib *mib)
{
	long n = slurp(g_opts.mib_path ? g_opts.mib_path : "/etc/mib.ini", g_tmpl, sizeof g_tmpl);
	if (n < 0) {
		fprintf(g_out, "error Can't open config file %s\n", g_opts.mib_path ? g_opts.mib_path : "/etc/mib.ini");
		return -1;
	}
	return omcid_mibfile_load_x(ctx, mib, g_tmpl, (u32)n, &g_res, g_cfg.from_uci ? &g_cfg.xf : NULL);
}

/* ----------------------------------------------------------------------------- the rules (as omci_ngd compiles them) */
#ifdef IDD_RULES                     /* r657: the bank */
static u8 amem[1u << 20] __attribute__((aligned(8)));
static struct rl_set S;
static struct rl_diags DG;
static struct rl_src SRC[4];
static struct omrl_bank BK;
static struct omrl_x XB;
static struct rl_compiled CI;
static char rtext[2][70000], gtext[65536], stext[16384];
static struct ngd_gpon_text GT;
static bool g_rules;

static int rules_setup(const char *dir, const char *settings_file)
{
	static const char *const names[2] = { "00-answers.rules", "10-vlan.rules" };
	struct rl_env e;
	idd_arena a;
	long n, sn = 0;
	char p[600];
	memset(SRC, 0, sizeof SRC);
	for (u32 i = 0; i < 2; i++) {
		snprintf(p, sizeof p, "%s/%s", dir, names[i]);
		n = slurp_abs(p, rtext[i], sizeof rtext[i]);
		if (n <= 0) {
			fprintf(stderr, "omcid_identdump: cannot read %s\n", p);
			return -1;
		}
		strlcpy(SRC[i].name, names[i], sizeof SRC[i].name);
		SRC[i].origin = RL_ORIGIN_SHIPPED;
		SRC[i].text = rtext[i];
		SRC[i].len = (u32)n;
	}
	if (settings_file && (sn = slurp_abs(settings_file, stext, sizeof stext)) < 0) {
		fprintf(stderr, "omcid_identdump: cannot read %s\n", settings_file);
		return -1;
	}
	rl_diags_init(&DG);
	idd_arena_init(&a, amem, sizeof amem);
	if (rl_load(&S, &a, &DG, SRC, 2, sn > 0 ? stext : NULL, sn > 0 ? (u32)sn : 0) || !S.loaded) {
		fprintf(stderr, "omcid_identdump: the rules do not load\n");
		return -1;
	}
	n = slurp("etc/config/gpon", gtext, sizeof gtext);
	memset(&e, 0, sizeof e);
	GT.buf = gtext;
	GT.len = n > 0 ? (size_t)n : 0;
	e.product = RL_PRODUCT_IMAGE;
	e.ctx = &GT;
	e.uci = ngd_env_uci;
	e.uci_raw = ngd_env_uci_raw;
	e.uci_classes = ngd_env_classes;
	if (rl_compile_x(&S, &e, &BK, &XB, &CI) != 0) {
		fprintf(stderr, "omcid_identdump: the rules do not compile: %s\n", CI.error);
		return -1;
	}
	g_rules = true;
	return 0;
}
#else                                /* this tree: no rules engine — omcid's answer is what the OLT gets */
static int rules_setup(const char *dir, const char *settings_file)
{
	(void)dir;
	(void)settings_file;
	return 0;
}
#endif

/* one answer through the rules' per-message path (r657: the library's omrl_apply_x; this tree: none), then printed */
static void emit(const char *what, const u8 *rsp, int n)
{
	u8 ex[4 + OMCI_FRAME_MAX];
	u32 wl;
	if (n <= 0) {
		fprintf(g_out, "%s none\n", what);
		return;
	}
	wl = omci_tx_wire_len(rsp, (u32)n);
	ex[0] = (u8)(wl >> 24);
	ex[1] = (u8)(wl >> 16);
	ex[2] = (u8)(wl >> 8);
	ex[3] = (u8)wl;
	memcpy(ex + 4, rsp, wl);
#ifdef IDD_RULES
	{
		u8 *m;
		if (g_rules && (m = omrl_eligible(ex, 4u + wl)) != NULL) {
			u32 out = 0;
			(void)omrl_apply_x(m, &BK, &XB, &out);
		}
	}
#endif
	fprintf(g_out, "%s ", what);
	for (u32 k = 0; k < 40u && k < wl; k++)
		fprintf(g_out, "%02x", ex[4 + k]);
	fputc('\n', g_out);
}

static void get(struct omci_ctx *ctx, struct mib *m, u16 cls, u16 inst, u16 mask)
{
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[2];
	char what[64];
	int n;
	c[0] = (u8)(mask >> 8);
	c[1] = (u8)mask;
	(void)omci_frame_baseline(req, 0x2000, OMCI_ACT_GET | OMCI_MT_AR, cls, inst, c, 2);
	n = msg_handle(ctx, m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	snprintf(what, sizeof what, "get %u %u 0x%04x", cls, inst, mask);
	emit(what, rsp, n);
}

static void upload(struct omci_ctx *ctx, struct mib *m)
{
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	char what[32];
	int n;
	u32 cnt;
	(void)omci_frame_baseline(req, 0x10, OMCI_ACT_MIB_UPLOAD | OMCI_MT_AR, 2, 0, NULL, 0);
	n = msg_handle(ctx, m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	emit("upload -1", rsp, n);
	if (n <= 0 || omci_parse(rsp, (u32)n, &r) != 0)
		return;
	cnt = (u32)r.content[0] << 8 | r.content[1];
	for (u32 i = 0; i < cnt; i++) {
		c[0] = (u8)(i >> 8);
		c[1] = (u8)i;
		(void)omci_frame_baseline(req, (u16)(0x100 + i), OMCI_ACT_MIB_UPLOAD_NEXT | OMCI_MT_AR, 2, 0, c, 2);
		n = msg_handle(ctx, m, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
		snprintf(what, sizeof what, "upload %u", i);
		emit(what, rsp, n);
	}
}

int main(int argc, char **argv)
{
	static struct mib m;
	static struct omci_ctx ctx;
	static char *cargv[64];
	/*@ THE TWO TREES' configuration readers (W1334 part O9c: the base build broke on O6i / O6j's members): r657's struct
	 * omcid_cfg_io has neither the netifd hook (W1035) nor the command line's -o (O6i) */
#ifdef IDD_RULES
	static struct omcid_cfg_io io = { NULL, io_uci_get, io_env_get, io_is_file };
#else
	static struct omcid_cfg_io io = { NULL, io_uci_get, io_env_get, io_is_file, NULL, 0 };   /*@ no netifd (W1035) */
#endif
	struct omcid_equip_hooks eh;
	struct omcid_swimage_hooks sh;
	const char *rules = NULL, *settings = NULL;
	int i, n = 0, rc;
	g_out = stdout;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--root") && i + 1 < argc)
			g_root = argv[++i];
		else if (!strcmp(argv[i], "--rules") && i + 1 < argc)
			rules = argv[++i];
		else if (!strcmp(argv[i], "--rules-settings") && i + 1 < argc)
			settings = argv[++i];
		else if (!strcmp(argv[i], "--"))
			break;
		else {
			fprintf(stderr, "usage: omcid_identdump --root DIR [--rules DIR] [--rules-settings FILE] [-- <omcid options>]\n");
			return 2;
		}
	}
	{
		long a2 = slurp("eeprom/a2.bin", (char *)g_tmpl, sizeof g_tmpl);
		memset(g_a2, 0, sizeof g_a2);
		if (a2 > 0)
			memcpy(g_a2, g_tmpl, (size_t)a2 < sizeof g_a2 ? (size_t)a2 : sizeof g_a2);
	}
	cargv[n++] = (char *)"omcid";
	for (int k = i + 1; k < argc && n < 63; k++)
		cargv[n++] = argv[k];
	if (omcid_opts_parse(&g_opts, n, cargv, NULL)) {
		fprintf(stderr, "omcid_identdump: the options end the daemon (help / version / a bad value)\n");
		return 2;
	}
#ifndef IDD_RULES
	io.omcc_argv = g_opts.omcc;   /*@ (W1334 part O6i: the command line's -o, THE RUN where it gives one) */
#endif
	omcid_cfg_resolve(&g_cfg, g_opts.given, &io);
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
	if (rules && rules_setup(rules, settings) != 0)
		return 2;

	memset(&ctx, 0, sizeof ctx);
	ctx.onu_fd = ctx.onu_fd_nfc = ctx.optic_fd = ctx.optic_fd_nfc = -1;
	ctx.mib = &m;
	ctx.dev_issue = dev_onu;
	ctx.dev_issue_optic = dev_optic;
	ctx.dev_issue_fd = dev_issue;
	omcid_run_defaults(&ctx);
#ifdef IDD_RULES
	omcid_omcc_set(&ctx, g_opts.omcc);   /* (r657's daemon: the -o of the options its configuration resolved) */
#else
	omcid_omcc_set(&ctx, g_cfg.prof.omcc_run);   /*@ (the daemon's: THE RUN, W1334 part O6j) */
#endif
	ctx.iop_mask = g_opts.iop_mask;
#ifdef OMCID_CTX_IOP_BY   /*@ (this tree: who stated the mask, as the daemon sets it — W1457 UC; the r657 base has no such member) */
	ctx.iop_by = (g_cfg.iop_src == OMCID_SRC_UCI || g_cfg.iop_src == OMCID_SRC_ARGV) ? OMCID_IOP_BY_OWNER
		   : (g_cfg.iop_src == OMCID_SRC_PERSONA) ? OMCID_IOP_BY_MODEL : OMCID_IOP_BY_NONE;
#endif
	ctx.run.lct_port = g_opts.lct_port;
	ctx.run.tmpl_load = tmpl_load;
	memset(&eh, 0, sizeof eh);
	eh.sfp_ioctl = h_sfp;
	eh.env_get = io_env_get;
	omcid_equip_hooks_set(&eh);
	omcid_misc_set_uboot_get(h_misc_env);
	memset(&sh, 0, sizeof sh);
	sh.proc_mtd = h_mtd;
	omcid_swimage_hooks_set(&sh);
#ifndef IDD_RULES   /*@ this tree (no rules module): TASKS #621, the identity omcid sets, as the daemon. W1334 part O5c: the test
		    * read OMCID_ID_VENDOR_DEFAULT, which left with ident_field — the rules module is the one thing r657 has and this
		    * tree has not (above) */
	omcid_ident_set(g_cfg.from_uci ? &g_cfg.id : NULL);
#endif
	rc = omci_api_init_seq(&ctx);
	if (rc == 0)
		rc = mib_init_ex(&ctx, &m);
	if (rc || g_res.err) {
		fprintf(g_out, "error build rc %d line %u: %s\n", rc, g_res.err_line, g_res.msg);
		return 1;
	}
	/* the identity MEs, attribute by attribute and together (a Get answers up to 25 value bytes) */
	{
		static const u16 onug[] = { 0x8000, 0x4000, 0xc000, 0x1000, 0xf000, 0xd000, 0xff80, 0x0040, 0x0020 };
		static const u16 onu2g[] = { 0x8000, 0xf800 };
		static const u16 cp[] = { 0x1000, 0x0800, 0x0080, 0x1800, 0x0880, 0xff80 };
		static const u16 sw[] = { 0x8000, 0xf000 };
		for (u32 k = 0; k < IDD_ARRAY_LEN(onug); k++)
			get(&ctx, &m, 256, 0, onug[k]);
		for (u32 k = 0; k < IDD_ARRAY_LEN(onu2g); k++)
			get(&ctx, &m, 257, 0, onu2g[k]);
		for (struct me *me = mib_me_next(&m, 6, NULL); me; me = mib_me_next(&m, 6, me))
			for (u32 k = 0; k < IDD_ARRAY_LEN(cp); k++)
				get(&ctx, &m, 6, me->instance, cp[k]);
		for (u16 inst = 0; inst < 2; inst++)
			for (u32 k = 0; k < IDD_ARRAY_LEN(sw); k++)
				get(&ctx, &m, 7, inst, sw[k]);
		get(&ctx, &m, 65530, 0, 0x6000);
	}
	upload(&ctx, &m);
	return 0;
}
