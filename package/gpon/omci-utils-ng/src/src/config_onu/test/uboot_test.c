/* SPDX-License-Identifier: GPL-2.0-only */
/*@ uboot_test.c — co_uboot.c (the U-Boot page's model, TASKS #497) on the SHARED vectors test/uboot_vectors.json, converted by
 * test/uboot_vec.py into a line file. Built twice by tool.mk: host x86_64 with ASan+UBSan (-DRT_HOST_TEST) and static MIPS
 * under qemu (QEMU_CPU=34Kf). The browser's copy of the rules (gpon_uboot.js) runs the SAME JSON in
 * port_scoping/scripts/luci_uboot_check.py — the two must give the same parse, diff, expand and findings.
 * Per case: parse(env) (when the vector pins it) · compose(env, draft) = the expected diff (set equality, values exact) ·
 * expand(env + diff, slot) = the expected text · validate(env, env + diff, facts) = the expected sorted findings.
 * Plus: the batch-file parser and the allow-list, the base hash (pinned by an independent Python zlib.crc32), and the slot
 * checker on synthetic partition images (one per rejection reason, in luci.gpon check_image's order). W735: the sf section —
 * cu_sf_compose per case (refused with its reason, or the exact diff, which must then add no validation error, and which
 * composed AGAIN on its own result must change nothing: a second application is a no-op); mode "defaults" (W1453 BD) runs
 * cu_defaults_compose(fast) — W735's batch + bootdelay 3 -> 1 — under the same three checks. W1186: the "uboot_hex" section —
 * cu_uboot_hex, U-Boot's own reading of max_kernel_size / ram_addr, on every row (the browser's parseHex runs the same rows).
 * usage: uboot_test <cases.txt from uboot_vec.py>          rc 0 all pass · 1 a failure · 2 unreadable input
 */
#include "co_uboot.h"
#include "../../common/omng_board.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#ifdef HOST_TEST
#include <stdio.h>
#define OUT(...) printf(__VA_ARGS__)
#else
#define OUT(...) dprintf(1, __VA_ARGS__)
#endif

static int g_pass, g_fail;
static const char *g_case = "";
#define CHECK(cond, ...)                                                                                         \
	do {                                                                                                     \
		if (cond) g_pass++;                                                                              \
		else {                                                                                           \
			g_fail++;                                                                                \
			OUT("FAIL [%s] ", g_case);                                                               \
			OUT(__VA_ARGS__);                                                                        \
			OUT("\n");                                                                               \
		}                                                                                                \
	} while (0)

static long slurp(const char *path, void *buf, size_t cap)
{
#ifdef HOST_TEST
	FILE *f = fopen(path, "rb");
	if (!f) return -2;
	size_t n = fread(buf, 1, cap, f);
	int more = fgetc(f) != EOF;
	fclose(f);
	return more ? -27 : (long)n;
#else
	int fd = open(path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	long n = io_read_full(fd, buf, cap);
	char x;
	if (n == (long)cap && read(fd, &x, 1) > 0) n = -EFBIG;
	close(fd);
	return n;
#endif
}

static void unesc(char *s)
{
	char *w = s;
	for (char *r = s; *r; r++) {
		if (*r == '\\' && r[1]) {
			r++;
			*w++ = *r == 'n' ? '\n' : *r;
		} else {
			*w++ = *r;
		}
	}
	*w = 0;
}

/* ---------------------------------------------------------------------------------------------- a flat env */
#define NENV 96
struct flat { u32 n; const char *k[NENV], *v[NENV]; };
static const char *flat_get(const void *ctx, const char *name)
{
	const struct flat *f = ctx;
	for (u32 i = 0; i < f->n; i++)
		if (str_eq(f->k[i], name)) return f->v[i];
	return NULL;
}
static void flat_add(struct flat *f, char *kv)
{
	char *eq = strchr(kv, '=');
	if (!eq || f->n == NENV) return;
	*eq = 0;
	unesc(eq + 1);
	f->k[f->n] = kv;
	f->v[f->n++] = eq + 1;
}

/* space-separated tokens after a prefix -> cu_tokens (in place) */
static void toks(char *s, struct cu_tokens *t)
{
	t->n = 0;
	for (char *p = s; *p && t->n < CU_MAXTOK;) {
		while (*p == ' ') p++;
		if (!*p) break;
		char *b = p;
		while (*p && *p != ' ') p++;
		t->t[t->n] = b;
		t->len[t->n++] = (u16)(p - b);
	}
}
static bool toks_eq(const struct cu_tokens *a, const struct cu_tokens *b)
{
	if (a->n != b->n) return false;
	for (u32 i = 0; i < a->n; i++)
		if (a->len[i] != b->len[i] || memcmp(a->t[i], b->t[i], a->len[i])) return false;
	return true;
}

/* ---------------------------------------------------------------------------------------------- one case */
struct kase {
	struct flat env;
	struct cu_facts f;
	struct cu_draft d;
	bool xp_flash, xp_misc, xp_addip;
	int xflash_ok, xmisc_ok, xaddip[2];
	struct cu_tokens xflash, xmisc;
	u32 nxd; const char *xd_name[CU_MAXCH], *xd_val[CU_MAXCH];
	u32 nxf; const char *xf[CU_MAXF];
	u32 nxe; int xe_slot[2]; const char *xe[2];
	bool has_xconsole; int xconsole;        /*@ W1435 UH: the case's console fact (the page's input) */
};
static struct kase K;

static int fcmp(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static void sort_strs(const char **v, u32 n)
{
	for (u32 i = 1; i < n; i++)          /* insertion sort: no qsort in the MIPS runtime */
		for (u32 j = i; j > 0 && fcmp(&v[j - 1], &v[j]) > 0; j--) {
			const char *t = v[j];
			v[j] = v[j - 1];
			v[j - 1] = t;
		}
}

/* a finding's level as a word, for this test's messages (the product prints its own words: co_uboot_cmd.c) */
static const char *cu_level_name(u8 level)
{
	static const char *const n[] = { "info", "caution", "danger", "error" };
	return level < 4 ? n[level] : "?";
}

static void run_case(void)
{
	struct cu_env env = { flat_get, &K.env };
	/* parse */
	struct cu_parsed p;
	cu_parse(&env, &p);
	if (K.xp_flash) CHECK(p.flash_ok == K.xflash_ok && toks_eq(&p.flash, &K.xflash), "parse flash");
	if (K.xp_misc) CHECK(p.misc_ok == K.xmisc_ok && toks_eq(&p.misc, &K.xmisc), "parse misc");
	if (K.xp_addip) CHECK(p.addip[0] == K.xaddip[0] && p.addip[1] == K.xaddip[1], "parse addip %d %d", p.addip[0], p.addip[1]);
	/* compose */
	static char buf[16384];
	struct cu_diff d;
	CHECK(cu_compose(&env, &K.d, &d, buf, sizeof buf) == 0, "compose returned an error");
	CHECK(d.n == K.nxd, "compose: %u names, expected %u", d.n, K.nxd);
	for (u32 i = 0; i < K.nxd; i++) {
		bool found = false;
		for (u32 j = 0; j < d.n; j++)
			if (str_eq(d.name[j], K.xd_name[i])) {
				found = true;
				CHECK(str_eq(d.value[j], K.xd_val[i]), "compose %s = '%s', expected '%s'", d.name[j], d.value[j] ? d.value[j] : "(delete)",
				      K.xd_val[i] ? K.xd_val[i] : "(delete)");
			}
		CHECK(found, "compose: %s missing", K.xd_name[i]);
	}
	/* the env after the batch */
	struct cu_overlay ov;
	struct cu_env nw;
	cu_overlay_init(&nw, &ov, &env, &d);
	for (u32 i = 0; i < K.nxe; i++) {
		static char line[CU_LINE_MAX];
		int l = cu_expand(&nw, K.xe_slot[i], line, sizeof line);
		CHECK(l >= 0 && str_eq(line, K.xe[i]), "expand %d:\n   got  '%s'\n   want '%s'", K.xe_slot[i], l >= 0 ? line : "(overflow)", K.xe[i]);
	}
	/*@ W1435 UH: the console fact the page's validator reads is the board's rule on this env's asc0 (omng_board_console) */
	if (K.has_xconsole) {
		int con = omng_board_console(K.f.board, cu_get(&env, "asc0"));
		CHECK(con == K.xconsole, "the case's console fact %d is not the board's rule (%d)", K.xconsole, con);
	}
	/* validate */
	static struct cu_findings fs;
	static char txt[CU_MAXF][80];
	const char *got[CU_MAXF];
	cu_validate(&env, &nw, &K.f, &fs);
	for (u32 i = 0; i < fs.n; i++) {
		snprintf(txt[i], sizeof txt[i], "%s %s%s%s", cu_level_name(fs.f[i].level), fs.f[i].code, fs.f[i].arg[0] ? ":" : "", fs.f[i].arg);
		got[i] = txt[i];
	}
	sort_strs(got, fs.n);
	sort_strs(K.xf, K.nxf);
	bool same = fs.n == K.nxf;
	for (u32 i = 0; same && i < fs.n; i++) same = str_eq(got[i], K.xf[i]);
	if (!same) {
		CHECK(false, "findings differ:");
		for (u32 i = 0; i < fs.n; i++) OUT("     got  %s\n", got[i]);
		for (u32 i = 0; i < K.nxf; i++) OUT("     want %s\n", K.xf[i]);
	} else {
		g_pass++;
	}
}

/* ---------------------------------------------------------------------------------------------- the slot checker */
static u8 g_img[0x100000 + 1];
static long mem_read(void *ctx, u32 off, void *buf, u32 n)
{
	u32 size = *(u32 *)ctx;
	if (off >= size) return 0;
	if (n > size - off) n = size - off;
	memcpy(buf, g_img + off, n);
	return n;
}

static void slotimg(char *rest)
{
	char *w[8];
	u32 n = 0;
	for (char *p = rest; *p && n < 8;) {
		while (*p == ' ') p++;
		w[n++] = p;
		if (n == 7) break;                  /* the name is the rest of the line */
		while (*p && *p != ' ') p++;
		if (*p) *p++ = 0;
	}
	if (n != 7) { CHECK(false, "slotimg line malformed"); return; }
	g_case = w[0];
	long len = slurp(w[0], g_img, sizeof g_img);
	CHECK(len > 0, "slot image unreadable");
	if (len <= 0) return;
	u32 size = (u32)len;
	struct cu_slotfact sf;
	cu_slot_check(mem_read, &size, size, &sf);
	/* w: path size ok kind kernel reason name */
	unesc(w[6]);
	const char *want_reason = str_eq(w[5], "-") ? "" : w[5], *want_name = str_eq(w[6], "-") ? "" : w[6];
	u32 kernel = 0, wsize = 0;
	for (const char *q = w[4]; *q; q++) kernel = kernel * 10 + (u32)(*q - '0');
	for (const char *q = w[1]; *q; q++) wsize = wsize * 10 + (u32)(*q - '0');
	CHECK(wsize == size, "image size %u, the line says %u", size, wsize);
	CHECK(sf.ok == (w[2][0] == '1'), "ok %d", sf.ok);
	CHECK(sf.kind == w[3][0], "kind %c want %c", sf.kind, w[3][0]);
	CHECK(sf.kernel == kernel, "kernel %u want %u", sf.kernel, kernel);
	CHECK(str_eq(sf.reason, want_reason), "reason '%s' want '%s'", sf.reason, want_reason);
	CHECK(str_eq(sf.name, want_name), "name '%s' want '%s'", sf.name, want_name);
}

/* ---------------------------------------------------------------------------------------------- /proc/mtd */
static void test_proc_mtd(void)
{
	g_case = "proc_mtd";
	int idx[2];
	u32 sz[2];
	static const char a[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
				"mtd2: 00740000 00010000 \"image0\"\nmtd3: 00800000 00010000 \"linux\"\nmtd4: 00300000 00010000 \"rootfs\"\n";
	cu_slots_from_proc_mtd(a, sizeof a - 1, idx, sz);
	CHECK(idx[0] == 2 && idx[1] == 3 && sz[0] == 0x740000 && sz[1] == 0x800000, "booting image1: %d %d", idx[0], idx[1]);
	static const char b[] = "mtd2: 00740000 00010000 \"linux\"\nmtd3: 00500000 00010000 \"rootfs\"\nmtd5: 00800000 00010000 \"image1\"\n";
	cu_slots_from_proc_mtd(b, sizeof b - 1, idx, sz);
	CHECK(idx[0] == 2 && idx[1] == 5, "booting image0: %d %d", idx[0], idx[1]);
	static const char c[] = "mtd2: 00800000 00010000 \"linux\"\n";
	cu_slots_from_proc_mtd(c, sizeof c - 1, idx, sz);
	CHECK(idx[0] == -1 && idx[1] == 2, "linux alone, by its length: %d %d", idx[0], idx[1]);
	static const char d[] = "mtd0: 00040000 00010000 \"uboot\"\n";
	cu_slots_from_proc_mtd(d, sizeof d - 1, idx, sz);
	CHECK(idx[0] == -1 && idx[1] == -1, "no slot");
	/* the single-slot layout — "linux" to the end of the flash: both slot definitions name it */ /*@ W950 */
	static const char e[] = "mtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\nmtd2: 00f40000 00010000 \"linux\"\n"
				"mtd3: 001f0000 00010000 \"kernel\"\nmtd5: 008b0000 00010000 \"rootfs_data\"\n";
	cu_slots_from_proc_mtd(e, sizeof e - 1, idx, sz);
	CHECK(idx[0] == 2 && idx[1] == 2 && sz[0] == 0xF40000 && sz[1] == 0xF40000, "single slot: %d %d", idx[0], idx[1]);
	/* a moved boundary (image1 at 9 MiB): by the names */ /*@ W950 */
	static const char g[] = "mtd2: 00840000 00010000 \"linux\"\nmtd6: 00700000 00010000 \"image1\"\n";
	cu_slots_from_proc_mtd(g, sizeof g - 1, idx, sz);
	CHECK(idx[0] == 2 && idx[1] == 6 && sz[0] == 0x840000 && sz[1] == 0x700000, "moved boundary: %d %d", idx[0], idx[1]);
}

/* ---------------------------------------------------------------------------------------------- sf */ /*@ W735 */
#define SF_DEFAULTS 100                         /*@ smode defaults: cu_defaults_compose (W1453 BD) */
static int compose_sf(const struct cu_env *e, int mode, struct cu_diff *d, char *buf, u32 cap, const char **w)
{
	return mode == SF_DEFAULTS ? cu_defaults_compose(e, CU_SF_FAST, d, buf, cap, w) : cu_sf_compose(e, mode, d, buf, cap, w);
}

static void run_sf(struct flat *env, struct cu_facts *f, int mode, int ok, const char *why, u32 nxd, const char **xn,
		   const char **xv)
{
	struct cu_env e = { flat_get, env };
	static char buf[4096], buf2[4096];
	struct cu_diff d, d2;
	const char *w = NULL;
	int r = compose_sf(&e, mode, &d, buf, sizeof buf, &w);
	CHECK((r == 0) == (ok == 1), "compose rc %d (%s), expected %s", r, w ? w : "", ok ? "ok" : "refused");
	if (r) {
		CHECK(w && why && strstr(w, why), "why '%s' lacks '%s'", w ? w : "", why ? why : "");
		return;
	}
	CHECK(d.n == nxd, "sf diff: %u names, expected %u", d.n, nxd);
	for (u32 i = 0; i < nxd; i++) {
		bool found = false;
		for (u32 j = 0; j < d.n; j++)
			if (str_eq(d.name[j], xn[i])) {
				found = true;
				CHECK(xv[i] ? d.value[j] && str_eq(d.value[j], xv[i]) : !d.value[j], "sf %s = '%s', expected '%s'", xn[i],
				      d.value[j] ? d.value[j] : "(delete)", xv[i] ? xv[i] : "(delete)");
			}
		CHECK(found, "sf diff: %s missing", xn[i]);
	}
	/* what the verb writes adds no validation error to the env it starts from */
	struct cu_overlay ov;
	struct cu_env nw;
	cu_overlay_init(&nw, &ov, &e, &d);
	static struct cu_findings fs, f0;
	cu_validate(&e, &nw, f, &fs);
	cu_validate(&e, &e, f, &f0);
	for (u32 i = 0; i < fs.n; i++) {
		if (fs.f[i].level != CU_ERROR && fs.f[i].level != CU_DANGER) continue;
		bool before = false;
		for (u32 j = 0; j < f0.n; j++)
			before |= f0.f[j].level == fs.f[i].level && str_eq(f0.f[j].code, fs.f[i].code) && str_eq(f0.f[j].arg, fs.f[i].arg);
		CHECK(before, "the composed batch adds %s %s%s%s", cu_level_name(fs.f[i].level), fs.f[i].code, fs.f[i].arg[0] ? ":" : "",
		      fs.f[i].arg);
	}
	/* applied twice = applied once */
	w = NULL;
	r = compose_sf(&nw, mode, &d2, buf2, sizeof buf2, &w);
	CHECK(r == 0 && d2.n == 0, "a second application: rc %d (%s), %u more names", r, w ? w : "", d2.n);
}

/* ---------------------------------------------------------------------------------------------- main */
static char g_text[4 << 20];

int main(int argc, char **argv
#ifndef HOST_TEST
	 , char **envp
#endif
);
int main(int argc, char **argv
#ifndef HOST_TEST
	 , char **envp
#endif
)
{
#ifndef HOST_TEST
	(void)envp;
#endif
	if (argc < 2) { OUT("usage: uboot_test <cases.txt>\n"); return 2; }
	long n = slurp(argv[1], g_text, sizeof g_text - 1);
	if (n <= 0) { OUT("uboot_test: cannot read %s\n", argv[1]); return 2; }
	g_text[n] = 0;
	u32 ncase = 0, nbatch = 0, nallow = 0, nbase = 0, nimg = 0, knowngood = 0, nsf = 0, nhex = 0;
	enum { NONE, CASE, BATCH, BASE, SF } st = NONE;
	static struct flat cenv;
	static struct cu_facts cf;
	u32 ncx = 0;
	int cmode = -1;
	int cok = -1;
	const char *cwhy = NULL, *cxn[CU_MAXCH], *cxv[CU_MAXCH];
	static struct flat benv;
	const char *bhash = NULL;
	char *btext = NULL;
	int bok = 0;
	const char *bitems[CU_MAXCH];
	u32 nbitems = 0;
	for (char *line = g_text; line && *line;) {
		char *nl = strchr(line, '\n');
		if (nl) *nl = 0;
		char *next = nl ? nl + 1 : NULL;
		if (str_startswith(line, "knowngood ")) {
			for (const char *q = line + 10; *q; q++) knowngood = knowngood * 10 + (u32)(*q - '0');
		} else if (str_startswith(line, "case ")) {
			memset(&K, 0, sizeof K);
			K.d.addip[0] = K.d.addip[1] = -1;
			g_case = line + 5;
			st = CASE;
		} else if (st == CASE && str_startswith(line, "env ")) {
			flat_add(&K.env, line + 4);
		} else if (st == CASE && str_startswith(line, "fact slot ")) {
			char *p = line + 10;
			int s = p[0] - '0';
			struct cu_slotfact *sf = &K.f.slot[s];
			u32 v[4] = { 0 };
			p += 2;
			for (int i = 0; i < 4; i++) {
				while (*p >= '0' && *p <= '9') v[i] = v[i] * 10 + (u32)(*p++ - '0');
				if (*p == ' ') p++;
			}
			sf->present = v[0];
			sf->ok = v[1];
			sf->size = v[2];
			sf->kernel = v[3];
			sf->kind = *p == '-' ? 0 : *p;
		} else if (st == CASE && str_startswith(line, "fact identical ")) {
			K.f.identical = line[15] == '-' ? -1 : line[15] - '0';
		} else if (st == CASE && str_startswith(line, "fact board ")) {
			K.f.board = omng_board_by_id(line + 11);
			CHECK(K.f.board != NULL, "no board row %s", line + 11);
		} else if (st == CASE && str_startswith(line, "fact console ")) {
			K.has_xconsole = true;
			K.xconsole = line[13] == '-' ? -1 : line[13] - '0';
		} else if (st == CASE && (str_eq(line, "dflash") || str_startswith(line, "dflash "))) {
			K.d.has_flash = true;
			toks(line + 6, &K.d.flash);
		} else if (st == CASE && (str_eq(line, "dmisc") || str_startswith(line, "dmisc "))) {
			K.d.has_misc = true;
			toks(line + 5, &K.d.misc);
		} else if (st == CASE && str_startswith(line, "daddip ")) {
			K.d.addip[line[7] - '0'] = line[9] - '0';
		} else if (st == CASE && str_startswith(line, "dset ")) {
			char *eq = strchr(line + 5, '=');
			*eq = 0;
			unesc(eq + 1);
			K.d.set_name[K.d.nset] = line + 5;
			K.d.set_value[K.d.nset++] = eq + 1;
		} else if (st == CASE && str_startswith(line, "ddel ")) {
			K.d.del[K.d.ndel++] = line + 5;
		} else if (st == CASE && str_startswith(line, "xparse flash ")) {
			K.xp_flash = true;
			K.xflash_ok = line[13] == '1';
			toks(line + 14, &K.xflash);
		} else if (st == CASE && str_startswith(line, "xparse misc ")) {
			K.xp_misc = true;
			K.xmisc_ok = line[12] == '1';
			toks(line + 13, &K.xmisc);
		} else if (st == CASE && str_startswith(line, "xparse addip ")) {
			K.xp_addip = true;
			char *p = line + 13;
			for (int i = 0; i < 2; i++) {
				bool neg = *p == '-';
				p += neg;
				K.xaddip[i] = (neg ? -1 : 1) * (*p - '0');
				p += 2;
			}
		} else if (st == CASE && str_startswith(line, "xdiff ")) {
			char *eq = strchr(line + 6, '=');
			*eq = 0;
			unesc(eq + 1);
			K.xd_name[K.nxd] = line + 6;
			K.xd_val[K.nxd++] = eq + 1;
		} else if (st == CASE && str_startswith(line, "xdiffdel ")) {
			K.xd_name[K.nxd] = line + 9;
			K.xd_val[K.nxd++] = NULL;
		} else if (st == CASE && str_startswith(line, "xfind ")) {
			K.xf[K.nxf++] = line + 6;
		} else if (st == CASE && str_startswith(line, "xexpand ")) {
			K.xe_slot[K.nxe] = line[8] - '0';
			unesc(line + 10);
			K.xe[K.nxe++] = line + 10;
		} else if (st == CASE && str_eq(line, "end")) {
			run_case();
			ncase++;
			st = NONE;
		} else if (str_startswith(line, "batch ")) {
			g_case = line + 6;
			st = BATCH;
			nbitems = 0;
		} else if (st == BATCH && str_startswith(line, "btext ")) {
			btext = line + 6;
			unesc(btext);
		} else if (st == BATCH && str_startswith(line, "bok ")) {
			bok = line[4] == '1';
		} else if (st == BATCH && str_startswith(line, "bitem ")) {
			unesc(line + 6);
			bitems[nbitems++] = line + 6;
		} else if (st == BATCH && str_eq(line, "end")) {
			static char copy[8192];
			struct cu_diff d;
			const char *why = NULL;
			strlcpy(copy, btext ? btext : "", sizeof copy);
			int r = cu_parse_batch(copy, &d, &why);
			CHECK((r == 0) == bok, "parse_batch rc %d (%s)", r, why ? why : "");
			if (!r && bok) {
				CHECK(d.n == nbitems, "batch items %u want %u", d.n, nbitems);
				for (u32 i = 0; i < d.n && i < nbitems; i++) {
					char it[1024];
					if (d.value[i]) snprintf(it, sizeof it, "%s=%s", d.name[i], d.value[i]);
					else strlcpy(it, d.name[i], sizeof it);
					CHECK(str_eq(it, bitems[i]), "item %u '%s' want '%s'", i, it, bitems[i]);
				}
			}
			nbatch++;
			st = NONE;
		} else if (str_startswith(line, "allow ")) {
			char *sp = strrchr(line, ' ');
			*sp = 0;
			const char *nm = str_eq(line + 6, "-") ? "" : line + 6;
			g_case = "allow";
			CHECK(cu_allowed(nm) == sp[1] - '0', "cu_allowed(%s) = %d want %c", nm, cu_allowed(nm), sp[1]);
			nallow++;
		} else if (str_startswith(line, "base ")) {
			st = BASE;
			benv.n = 0;
			char *sp = strchr(line + 5, ' ');
			*sp = 0;
			g_case = line + 5;
			bhash = sp + 1;
		} else if (st == BASE && str_startswith(line, "env ")) {
			flat_add(&benv, line + 4);
		} else if (st == BASE && str_eq(line, "endbase")) {
			struct cu_env be = { flat_get, &benv };
			char h[9];
			cu_base_hash(&be, h);
			CHECK(str_eq(h, bhash), "base hash %s want %s", h, bhash);
			nbase++;
			st = NONE;
		} else if (str_startswith(line, "sf ")) {
			cenv.n = 0;
			memset(&cf, 0, sizeof cf);
			cok = -1;
			cmode = -1;
			cwhy = NULL;
			ncx = 0;
			g_case = line + 3;
			st = SF;
		} else if (st == SF && str_startswith(line, "env ")) {
			flat_add(&cenv, line + 4);
		} else if (st == SF && str_startswith(line, "fact slot ")) {
			char *p = line + 10;
			int s = p[0] - '0';
			u32 v[4] = { 0 };
			p += 2;
			for (int i = 0; i < 4; i++) {
				while (*p >= '0' && *p <= '9') v[i] = v[i] * 10 + (u32)(*p++ - '0');
				if (*p == ' ') p++;
			}
			cf.slot[s].present = v[0];
			cf.slot[s].ok = v[1];
			cf.slot[s].size = v[2];
			cf.slot[s].kernel = v[3];
			cf.slot[s].kind = *p == '-' ? 0 : *p;
		} else if (st == SF && str_startswith(line, "fact identical ")) {
			cf.identical = line[15] == '-' ? -1 : line[15] - '0';
		} else if (st == SF && str_startswith(line, "smode ")) {
			const char *m = line + 6;
			cmode = str_eq(m, "fast") ? CU_SF_FAST : str_eq(m, "fast-only") ? CU_SF_FAST_ONLY : str_eq(m, "stock") ? CU_SF_STOCK :
				str_eq(m, "defaults") ? SF_DEFAULTS : 99;
		} else if (st == SF && str_startswith(line, "cok ")) {
			cok = line[4] == '1';
		} else if (st == SF && str_startswith(line, "cwhy ")) {
			unesc(line + 5);
			cwhy = line + 5;
		} else if (st == SF && str_startswith(line, "cdiff ")) {
			char *eq = strchr(line + 6, '=');
			*eq = 0;
			unesc(eq + 1);
			cxn[ncx] = line + 6;
			cxv[ncx++] = eq + 1;
		} else if (st == SF && str_startswith(line, "cdiffdel ")) {
			cxn[ncx] = line + 9;
			cxv[ncx++] = NULL;
		} else if (st == SF && str_eq(line, "end")) {
			run_sf(&cenv, &cf, cmode, cok, cwhy, ncx, cxn, cxv);
			nsf++;
			st = NONE;
		} else if (str_startswith(line, "hex ")) {
			char *sp = strchr(line + 4, ' ');
			if (!sp) { g_case = "hex"; CHECK(false, "hex line malformed"); line = next; continue; }
			*sp = 0;
			unesc(sp + 1);
			bool want = !str_eq(line + 4, "-");
			u64 wv = 0;
			for (const char *q = line + 4; want && *q; q++) wv = wv * 10 + (u64)(*q - '0');
			u32 v = 0xdeadbeefu;
			int r = cu_uboot_hex(sp + 1, &v);
			g_case = "uboot_hex";
			CHECK(want ? r == 0 && v == wv : r != 0, "cu_uboot_hex(\"%s\") = %d/0x%x, expected %s", sp + 1, r, v, line + 4);
			nhex++;
		} else if (str_startswith(line, "slotimg ")) {
			slotimg(line + 8);
			nimg++;
		}
		line = next;
	}
	g_case = "knowngood";
	CHECK(knowngood == CU_KNOWN_GOOD_LEN, "the vectors' known_good_len %u != CU_KNOWN_GOOD_LEN %u", knowngood, CU_KNOWN_GOOD_LEN);
	test_proc_mtd();
	/* an empty or truncated input must not read as a pass */
	g_case = "input";
	CHECK(ncase >= 40 && nbatch >= 5 && nallow >= 20 && nbase == 2 && nimg >= 10 && nsf >= 10 && nhex >= 10,
	      "too few records: %u cases %u batches %u allow %u base %u images %u sf %u hex (BROKEN INPUT)", ncase, nbatch, nallow, nbase,
	      nimg, nsf, nhex);
	OUT("uboot_test (%s): %u cases, %u batches, %u allow, %u base, %u slot images, %u sf cases, %u hex: %d pass / %d fail\n",
#ifdef HOST_TEST
	    "host x86_64",
#else
	    "MIPS o32 BE",
#endif
	    ncase, nbatch, nallow, nbase, nimg, nsf, nhex, g_pass, g_fail);
	return g_fail ? 1 : 0;
}
