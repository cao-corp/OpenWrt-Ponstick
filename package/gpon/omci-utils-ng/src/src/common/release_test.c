/* SPDX-License-Identifier: GPL-2.0-only */
/*@ release_test.c — omng_release.c, the release files' one reader (host ASan/UBSan + MIPS under qemu: make test-common-release).
 *   release_test                 the parser's cases below, then the three files as the image ships them (fixtures/)
 *   release_test --get FILE KEY  (MIPS) print KEY's value from FILE (rc 0), or nothing and rc 1 when it is absent — the reader the
 *                                writer's round trip (port_scoping/scripts/release_syntax_check.py) reads back through
 */
#include "omng_release.h"
#include <stdio.h>
#include <string.h>


static int fails, checks;

static void want(const char *text, const char *key, bool ok, const char *val)
{
	char out[64];
	bool r = omng_release_parse(text, strlen(text), key, out, sizeof out);
	checks++;
	if (r != ok || strcmp(out, ok ? val : "")) {
		fails++;
		printf("FAIL %s in [%s]: got %d '%s', want %d '%s'\n", key, text, r, out, ok, ok ? val : "");
	}
}

int main(int argc, char **argv)
{
#if defined(__mips__)
	if (argc == 4 && !strcmp(argv[1], "--get")) {
		char v[OMNG_RELEASE_MAX];
		if (!omng_release_get(argv[2], argv[3], v, sizeof v)) return 1;
		fputs(v, stdout);
		return 0;
	}
#endif
	if (argc != 1 && argc != 2) {
		fprintf(stderr, "usage: release_test [FIXTURE_DIR] | --get FILE KEY\n");
		return 2;
	}
	/* the three quoting forms */
	want("A=\"x y\"\n", "A", true, "x y");
	want("A='x y'\n", "A", true, "x y");
	want("A=r684\n", "A", true, "r684");
	want("A=https://github.com/x/y-z.git\n", "A", true, "https://github.com/x/y-z.git");
	want("A=\n", "A", true, "");
	want("A=\"\"\n", "A", true, "");
	want("A=''\n", "A", true, "");
	/* escapes in double quotes: ", \, $, ` lose the backslash; any other keeps it (the shell's rule) */
	want("A=\"a\\\"b\"\n", "A", true, "a\"b");
	want("A=\"a\\\\b\"\n", "A", true, "a\\b");
	want("A=\"a\\$b\\`c\"\n", "A", true, "a$b`c");
	want("A=\"a\\nb\"\n", "A", true, "a\\nb");
	want("A='a\\\"b'\n", "A", true, "a\\\"b");
	/* malformed: absent, never a guess */
	want("A=x y\n", "A", false, "");                  /* the old unquoted form with a blank */
	want("A=Final_v2021 / 2026\n", "A", false, "");
	want("A=\"x\n", "A", false, "");                  /* no closing quote */
	want("A=\"x\"y\n", "A", false, "");               /* something after it */
	want("A='x'y\n", "A", false, "");
	want("A='x\n", "A", false, "");
	want("A=\"a$b\"\n", "A", false, "");              /* an unescaped expansion */
	want("A=\"a`b`\"\n", "A", false, "");
	want("A=a;b\n", "A", false, "");
	want("A=\"x\" \n", "A", false, "");
	want("A=x\\\n", "A", false, "");
	want("A=\"x\\\"\n", "A", false, "");              /* the closing quote escaped */
	/* keys */
	want("AB=1\nA=2\n", "A", true, "2");
	want("A=1\nAB=2\n", "AB", true, "2");
	want("B=1\n", "A", false, "");
	want(" A=1\n", "A", false, "");
	want("A =1\n", "A", false, "");
	want("# A=1\n", "A", false, "");
	want("\n\nA=1", "A", true, "1");                  /* no final newline */
	want("A=1\nA=\"2 3\"\n", "A", true, "2 3");       /* the last assignment counts */
	want("A=\"2 3\"\nA=4 5\n", "A", false, "");       /* … and a malformed last one makes it absent */
	want("A=0123456789012345678901234567890123456789012345678901234567890123\n", "A", false, "");   /* does not fit 64 */
	want("A=012345678901234567890123456789012345678901234567890123456789012\n", "A", true,
	     "012345678901234567890123456789012345678901234567890123456789012");
	/* the files as the image ships them (the MIPS build: omng_release_get is the programs') */
#if defined(__mips__)
	if (argc == 2) {
		static const struct { const char *file, *key, *val; } F[] = {
			{ "peterpon_release", "PETERPON_IOP_VERSION", "Final_v2021_12_28_c2 / 2026.08.14" },
			{ "peterpon_release", "PETERPON_REVISION", "r684" },
			{ "peterpon_release", "PETERPON_BUILD_DATE", "" },
			{ "openwrt_release", "DISTRIB_DESCRIPTION", "Peter-Pon r683 (OpenWrt SNAPSHOT r0-baf6e531)" },
			{ "openwrt_release", "DISTRIB_REVISION", "r0-baf6e531" },
			{ "os-release", "PRETTY_NAME", "Peter-Pon r683 (OpenWrt SNAPSHOT)" },
			{ "os-release", "NAME", "OpenWrt" },
		};
		for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
			char path[512], v[256];
			snprintf(path, sizeof path, "%s/%s", argv[1], F[i].file);
			bool r = omng_release_get(path, F[i].key, v, sizeof v);
			checks++;
			if (!r || strcmp(v, F[i].val)) {
				fails++;
				printf("FAIL %s %s: got %d '%s', want '%s'\n", F[i].file, F[i].key, r, v, F[i].val);
			}
		}
		char v[8];
		checks++;
		if (omng_release_get("/nonexistent/release", "A", v, sizeof v) || v[0]) {
			fails++;
			printf("FAIL a missing file is not absent\n");
		}
	}
#endif
	printf("release_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
