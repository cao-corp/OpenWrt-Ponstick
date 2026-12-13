/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sid_host.c — TEST ONLY: `omng stick_id`'s PURE core (sid_core.c + uboot_inspect's ui_core.c) on the host with ASan/UBSan.
 *
 *   sid_host --root DIR [--uboot FILE] [--env-text FILE] [--json]     the applet's inputs as stick_id.c reads them under
 *            --root (the env only as text): the same document / summary, cost fields aside
 *   sid_host ... --uboot-sha HEX                                        W1183: the partition's sha256 AS GIVEN (64 hex) instead
 *            of the file's — a board whose U-Boot bytes are not in the tree (the G-010S-A's: a tester's private dump), its
 *            release banner still read from --uboot's bytes. The verdict logic is what is tested; the applet never takes it
 *   sid_host --fuzz N --root DIR [--uboot FILE] --env-text FILE         N rounds of byte mutations of every text input
 *            (env, cmdline, mod_sfp_i2c's stats view, the chip's A0h); each round renders both outputs (the sanitizers abort on a memory
 *            error); prints "fuzz ok N"
 */
#include "sid.h"
#include "ui.h"
#include "omng_status.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *slurp(const char *root, const char *p, u32 *len)
{
	char full[512];
	snprintf(full, sizeof full, "%s%s", root ? root : "", p);
	FILE *f = fopen(full, "rb");
	if (!f) return NULL;
	char *b = malloc(1 << 20);
	size_t n = fread(b, 1, (1 << 20) - 1, f);
	fclose(f);
	b[n] = 0;
	*len = (u32)n;
	return b;
}

static struct ui g_u;
static struct sid_kv g_kv[SID_MAX_ENV];
static char g_rel[64];

static int hexval(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/*@ a capture's fw_printenv text (name=value lines) as the env: the host core's input only — the unit's applet reads the env
 * through the env layer (W1352 moved this here from sid_core.c). Lines without '=' or with an empty name are skipped;
 * returns the count (<= cap), *cut when more were there */
static u32 sid_env_parse_text(const char *text, u32 len, struct sid_kv *kv, u32 cap, bool *cut)
{
	u32 n = 0, i = 0;
	*cut = false;
	while (i < len) {
		u32 s = i;
		while (i < len && text[i] != '\n') i++;
		u32 e = i;
		if (i < len) i++;
		if (e > s && text[e - 1] == '\r') e--;
		u32 q = s;
		while (q < e && text[q] != '=') q++;
		if (q == e || q == s) continue;                        /* no '=' or an empty name */
		if (n == cap) { *cut = true; break; }
		kv[n].k = text + s;
		kv[n].kl = q - s;
		kv[n].v = text + q + 1;
		kv[n].vl = e - q - 1;
		n++;
	}
	return n;
}

static void load(struct sid_in *in, const char *root, const char *uboot, const char *envf, char **bufs, const char *sha)
{
	memset(in, 0, sizeof *in);
	u32 n = 0;
	char *ub = slurp("", uboot, &n);
	in->uboot_dev = uboot;
	if (ub && n) {
		ui_init(&g_u, (const u8 *)ub, n, n);
		ui_inspect(&g_u);
		in->uboot_read = true;
		in->uboot_bytes = n;
		memcpy(in->uboot_sha256, g_u.d_whole.sha256, 32);
		for (u32 i = 0; sha && i < 32; i++)
			in->uboot_sha256[i] = (u8)(hexval(sha[2 * i]) << 4 | hexval(sha[2 * i + 1]));
		if (g_u.nbanners && g_u.banners[0].release.len && g_u.banners[0].release.len < sizeof g_rel) {
			memcpy(g_rel, ub + g_u.banners[0].release.off, g_u.banners[0].release.len);
			g_rel[g_u.banners[0].release.len] = 0;
			in->uboot_release = g_rel;
		}
	} else
		in->errs[in->nerrs++] = ub ? "uboot_empty" : "uboot_open_failed";
	bufs[0] = ub;
	if ((bufs[1] = slurp(root, "/proc/cmdline", &n))) { in->cmdline = bufs[1]; in->cmdline_len = n; }
	else in->errs[in->nerrs++] = "cmdline_unreadable";
	/* mod_sfp_i2c's census of the router's bus (its stats view) and the chip's A0h it read */ /*@ W1291 */
	if ((bufs[2] = slurp(root, "/proc/driver/sfp_i2c/stats", &n)) && n) { in->sfp_stats = bufs[2]; in->sfp_stats_len = n; }
	if ((bufs[3] = slurp(root, "/proc/driver/sfp_i2c/chip_a0", &n)) && n) { in->chip_a0 = (const u8 *)bufs[3]; in->chip_a0_len = n; }
	if (envf && (bufs[6] = slurp("", envf, &n))) {
		in->nenv = sid_env_parse_text(bufs[6], n, g_kv, SID_MAX_ENV, &in->env_cut);
		in->env = g_kv;
		in->env_readable = true;
	} else {
		bufs[6] = NULL;
		in->errs[in->nerrs++] = "env_unreadable";
	}
}

static void mutate(char *b, u32 n, unsigned *seed)
{
	if (!b || !n) return;
	u32 k = 1 + (u32)(rand_r(seed) % 8);
	for (u32 i = 0; i < k; i++) {
		u32 at = (u32)rand_r(seed) % n;
		switch (rand_r(seed) % 4) {
		case 0: b[at] = (char)(rand_r(seed) & 0xff); break;
		case 1: b[at] = '='; break;
		case 2: b[at] = '\n'; break;
		default: b[at] = 0; break;
		}
	}
}

int main(int argc, char **argv)
{
	const char *root = "", *uboot = "/nonexistent", *envf = NULL, *sha = NULL;
	bool json = false;
	long fuzz = -1;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--root") && i + 1 < argc) root = argv[++i];
		else if (!strcmp(argv[i], "--uboot") && i + 1 < argc) uboot = argv[++i];
		else if (!strcmp(argv[i], "--env-text") && i + 1 < argc) envf = argv[++i];
		else if (!strcmp(argv[i], "--uboot-sha") && i + 1 < argc) {
			sha = argv[++i];
			bool ok = strlen(sha) == 64;
			for (u32 k = 0; ok && k < 64; k++) ok = hexval(sha[k]) >= 0;
			if (!ok) { fprintf(stderr, "sid_host: --uboot-sha needs 64 lowercase hex\n"); return 2; }
		} else if (!strcmp(argv[i], "--json")) json = true;
		else if (!strcmp(argv[i], "--fuzz") && i + 1 < argc) fuzz = atol(argv[++i]);
		else { fprintf(stderr, "sid_host: bad argument %s\n", argv[i]); return 2; }
	}
	static struct sid_in in;
	static struct sid_out o;
	static char out[SID_JSON_CAP];
	char *bufs[7] = { 0 };
	load(&in, root, uboot, envf, bufs, sha);
	struct sid_cost c = { 0, 1, 0, 0 };
	if (fuzz < 0) {
		sid_eval(&in, &o);
		strbuf sb;
		sb_init(&sb, out, sizeof out);
		if (json) sid_render_json(&in, &o, &c, &sb);
		else sid_render_text(&in, &o, &sb);
		if (!sb_ok(&sb)) { fprintf(stderr, "sid_host: overflow\n"); return 1; }
		fwrite(sb.buf, 1, sb.len, stdout);
		return 0;
	}
	unsigned seed = 1;
	static struct sid_in mi;
	for (long r = 0; r < fuzz; r++) {
		char *mb[7] = { 0 };
		u32 n;
		/* fresh copies of every text input, mutated */
		mi = in;
		const char *srcs[5] = { in.cmdline, in.sfp_stats, (const char *)in.chip_a0, NULL, bufs[6] };
		u32 lens[5] = { in.cmdline_len, in.sfp_stats_len, in.chip_a0_len, 0, bufs[6] ? (u32)strlen(bufs[6]) : 0 };
		for (int k = 0; k < 5; k++) {
			if (!srcs[k]) continue;
			n = lens[k];
			mb[k] = malloc(n + 1);
			memcpy(mb[k], srcs[k], n);
			mb[k][n] = 0;
			mutate(mb[k], n, &seed);
		}
		if (mb[0]) mi.cmdline = mb[0];
		if (mb[1]) mi.sfp_stats = mb[1];
		if (mb[2]) mi.chip_a0 = (const u8 *)mb[2];
		static struct sid_kv kv[SID_MAX_ENV];
		if (mb[4]) { mi.nenv = sid_env_parse_text(mb[4], lens[4], kv, SID_MAX_ENV, &mi.env_cut); mi.env = kv; }
		sid_eval(&mi, &o);
		strbuf sb;
		sb_init(&sb, out, sizeof out);
		sid_render_json(&mi, &o, &c, &sb);
		sb_init(&sb, out, sizeof out);
		sid_render_text(&mi, &o, &sb);
		for (int k = 0; k < 5; k++) free(mb[k]);
	}
	printf("fuzz ok %ld\n", fuzz);
	for (int k = 0; k < 7; k++) free(bufs[k]);
	return 0;
}
