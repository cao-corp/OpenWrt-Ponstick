/* SPDX-License-Identifier: GPL-2.0-only */
/*@ cc_host.c — TASKS #572 (W747): co_cred.c (PURE) driven from the command line, for cc_test.py (host ASan/UBSan build).
 * A TEST tool: it prints digests on purpose (cc_test.py holds them to python's hmac); nothing on the unit does.
 *
 *   cc_host digest SALTHEX WHICH FORM VALHEX      the HMAC co_cred_digest computes (hex)
 *   cc_host serial TEXT                           "wire <16 hex>" or "text"
 *   cc_host ploam ENVVALUE                        "<npw form> <20 hex> default=<0|1>" (co_npassword_bytes + the default test)
 *   cc_host parse FILE                            "ok" + the record rendered again, or "bad"
 *   cc_host cmp PREV|- SALTHEX SRC VDEF SAVED I0 I1 I2 I3
 *        PREV a record file (or - = none; "bad:<file>" = unreadable), the 4 inputs as "-" (not set) or FORM:VALHEX;
 *        prints the log line, the section JSON and the new record, one per line block
 * rc 0, 2 usage. */
#include "co_cred.h"
#include "co_pure.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "str/str.h"
#include "sha256/sha256.h"

static int unhex(const char *h, u8 *out, u32 cap)
{
	size_t n = strlen(h);
	if (n % 2 || n / 2 > cap) return -1;
	for (size_t i = 0; i < n / 2; i++) {
		unsigned v;
		if (sscanf(h + 2 * i, "%2x", &v) != 1) return -1;
		out[i] = (u8)v;
	}
	return (int)(n / 2);
}

static void phex(const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++) printf("%02x", b[i]);
}

static char *slurp(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	static char buf[4096];
	*len = fread(buf, 1, sizeof buf - 1, f);
	fclose(f);
	buf[*len] = 0;
	return buf;
}

int main(int argc, char **argv)
{
	if (argc < 2) return 2;
	static char out[8192];
	strbuf sb;
	sb_init(&sb, out, sizeof out);
	if (!strcmp(argv[1], "digest") && argc == 6) {
		u8 salt[CO_CRED_SALT], v[1024], d[SHA256_LEN];
		int n = unhex(argv[5], v, sizeof v);
		if (unhex(argv[2], salt, sizeof salt) != CO_CRED_SALT || n < 0) return 2;
		co_cred_digest(salt, atoi(argv[3]), (u8)atoi(argv[4]), v, (u32)n, d);
		phex(d, SHA256_LEN);
		printf("\n");
		return 0;
	}
	if (!strcmp(argv[1], "serial") && argc == 3) {
		u8 w[8];
		if (co_cred_serial_wire(argv[2], w) == 8) { printf("wire "); phex(w, 8); printf("\n"); }
		else printf("text\n");
		return 0;
	}
	if (!strcmp(argv[1], "ploam") && argc == 3) {
		u8 b[CO_PLOAM_LEN];
		int f = co_npassword_bytes(argv[2], b, NULL);
		printf("%d ", f);
		phex(b, CO_PLOAM_LEN);
		printf(" default=%d\n", f > CO_NPW_EMPTY && co_cred_ploam_is_default(b));
		return 0;
	}
	if (!strcmp(argv[1], "parse") && argc == 3) {
		size_t len;
		char *t = slurp(argv[2], &len);
		struct co_cred_rec r;
		if (!t || co_cred_parse(t, len, &r)) { printf("bad\n"); return 0; }
		co_cred_render(&r, &sb);
		printf("ok\n%s", out);
		return 0;
	}
	if (!strcmp(argv[1], "cmp") && argc == 11) {
		struct co_cred_rec prev, cur;
		struct co_cred_in in;
		struct co_cred_cmp c;
		static u8 vals[CO_CRED_N][1024];
		bool have = false, unreadable = false;
		if (strcmp(argv[2], "-")) {
			const char *p = argv[2];
			if (!strncmp(p, "bad:", 4)) { unreadable = true; p += 4; }
			size_t len;
			char *t = slurp(p, &len);
			have = !unreadable && t && co_cred_parse(t, len, &prev) == 0;
			if (!have && !unreadable) unreadable = t != NULL;
		}
		memset(&cur, 0, sizeof cur);
		memset(&in, 0, sizeof in);
		if (have) memcpy(cur.salt, prev.salt, CO_CRED_SALT);
		else if (unhex(argv[3], cur.salt, CO_CRED_SALT) != CO_CRED_SALT) return 2;
		in.ploam_src = (s8)atoi(argv[4]);
		in.vendor_default = (s8)atoi(argv[5]);
		for (int i = 0; i < CO_CRED_N; i++) {
			const char *a = argv[7 + i];
			if (!strcmp(a, "-")) continue;
			if (a[0] < '0' || a[0] > '1' || a[1] != ':') return 2;
			int n = unhex(a + 2, vals[i], sizeof vals[i]);
			if (n <= 0) return 2;
			in.form[i] = (u8)(a[0] - '0');
			in.v[i] = vals[i];
			in.n[i] = (u32)n;
		}
		co_cred_fill(&cur, &in);
		co_cred_compare(have ? &prev : NULL, &cur, &in, &c);
		if (!have && unreadable) c.state = CC_ST_PREV_UNREADABLE;
		c.saved = atoi(argv[6]) != 0;
		co_cred_line(&c, &sb);
		sb_putc(&sb, '\n');
		co_cred_section(&c, &sb);
		sb_putc(&sb, '\n');
		co_cred_render(&cur, &sb);
		if (!sb_ok(&sb)) return 3;
		fputs(out, stdout);
		return 0;
	}
	if (!strcmp(argv[1], "unknown") && argc == 3) {     /* the ENV_UNREADABLE / NO_SALT renderings */
		struct co_cred_cmp c;
		co_cred_unknown(&c, (u8)atoi(argv[2]));
		co_cred_line(&c, &sb);
		sb_putc(&sb, '\n');
		co_cred_section(&c, &sb);
		sb_putc(&sb, '\n');
		fputs(out, stdout);
		return 0;
	}
	return 2;
}
