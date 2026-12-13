/* SPDX-License-Identifier: GPL-2.0-only */
/* envsafe_test.c — host unit test (ASan/UBSan) of omng_envsafe.h's PURE verdict: every verdict on constructed redundant and
 * single env images, the U-Boot 2011.12 vs fw_env selection table, env_offs parsing, the mtd path parser. The device glue
 * (omng_env.c) is exercised on the MIPS build by envsafe_test.py. Prints one line per case; exit 0 all pass, 1 a failure. */
#include <stdio.h>
#include <string.h>
#include "omng_envsafe.h"
#include "uenv/uenv.h"

#define ES 0x1000u
static u8 A[ES], B[ES];
static int fails, n;

static void mk(u8 *img, bool red, u8 flag, const char *vars)   /* vars: "a=1\nb=2" -> NUL-separated, sealed */
{
	u32 hdr = red ? 5 : 4, o = hdr;
	memset(img, 0, ES);
	for (const char *p = vars; *p; p++) img[o++] = *p == '\n' ? 0 : (u8)*p;
	img[o++] = 0;
	img[o] = 0;
	uenv_seal(img, ES, red, flag);
}

static void expect(const char *name, int got, int want, const char *why)
{
	n++;
	if (got != want) fails++;
	printf("%-44s %s (got %s, want %s) %s\n", name, got == want ? "PASS" : "FAIL", omng_envsafe_name(got), omng_envsafe_name(want), why);
}

static int run(const u8 *a, const u8 *b, int fw, const struct omng_envsafe_geo *g, char *why)
{
	return omng_envsafe_check(a, b, ES, fw, true, g, why, 200);
}

int main(void)
{
	char why[200];
	struct omng_envsafe_geo g[2] = { { true, 0x40000 }, { true, 0x80000 } }, gu[2] = { { false, 0 }, { false, 0 } };
	const char *base = "bootcmd=run flash_flash\ncommitted_image=1\nenv_offs=0x40000\nenv_offs_redund=0x80000";
	const char *older = "bootcmd=run flash_flash\ncommitted_image=0\nenv_offs=0x40000\nenv_offs_redund=0x80000";

	/* canonical pairs, both valid, different data: both rules agree */
	mk(A, true, 1, base); mk(B, true, 0, older);
	expect("canonical (1,0) -> copy 0", run(A, B, uenv_select(A, B, ES, UENV_FLAG_BOOLEAN, NULL), g, why), OMNG_ENVSAFE_OK, why);
	mk(A, true, 0, older); mk(B, true, 1, base);
	expect("canonical (0,1) -> copy 1", run(A, B, uenv_select(A, B, ES, UENV_FLAG_BOOLEAN, NULL), g, why), OMNG_ENVSAFE_OK, why);
	/* non-canonical, different data: U-Boot copy 1, fw_env copy 0 */
	u8 pairs[][2] = { { 1, 1 }, { 0, 0 }, { 2, 3 }, { 3, 2 }, { 0xff, 0xff }, { 0xff, 0 }, { 5, 0 } };
	for (u32 i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
		mk(A, true, pairs[i][0], older); mk(B, true, pairs[i][1], base);
		int fw = uenv_select(A, B, ES, UENV_FLAG_BOOLEAN, NULL), ub = uenv_select_uboot(A, B, ES);
		char nm[64];
		snprintf(nm, sizeof nm, "flags (%u,%u) differ: fw %d uboot %d", pairs[i][0], pairs[i][1], fw, ub);
		expect(nm, run(A, B, fw, g, why), fw == ub ? OMNG_ENVSAFE_OK : OMNG_ENVSAFE_DISAGREE, why);
	}
	/* the same non-canonical pair with IDENTICAL data: which copy is edited does not matter */
	mk(A, true, 1, base); mk(B, true, 1, base);
	expect("flags (1,1) identical data", run(A, B, 0, g, why), OMNG_ENVSAFE_OK, why);
	/* one copy bad: both rules take the good one */
	mk(A, true, 1, base); mk(B, true, 0, older); B[100] ^= 1;
	expect("copy 1 bad CRC", run(A, B, 0, g, why), OMNG_ENVSAFE_OK, why);
	/* nothing valid */
	expect("no valid copy (fw_sel -1)", run(A, B, -1, g, why), OMNG_ENVSAFE_UNREADABLE, why);
	/* geometry */
	mk(A, true, 1, base); mk(B, true, 0, base);
	expect("env_offs match, offsets unknown", run(A, B, 0, gu, why), OMNG_ENVSAFE_OK, why);
	struct omng_envsafe_geo g2[2] = { { true, 0x40000 }, { true, 0x60000 } };
	expect("env_offs_redund 0x80000 vs config 0x60000", run(A, B, 0, g2, why), OMNG_ENVSAFE_GEOMETRY, why);
	struct omng_envsafe_geo g3[2] = { { true, 0x50000 }, { true, 0x80000 } };
	expect("env_offs 0x40000 vs config 0x50000", run(A, B, 0, g3, why), OMNG_ENVSAFE_GEOMETRY, why);
	mk(A, true, 1, "bootcmd=x\nenv_offs=0x40000"); mk(B, true, 0, "bootcmd=x\nenv_offs=0x40000");
	expect("env_offs only, config redundant", run(A, B, 0, g, why), OMNG_ENVSAFE_GEOMETRY, why);
	mk(A, true, 1, "bootcmd=x\nenv_offs=0x4000z\nenv_offs_redund=0x80000"); mk(B, true, 0, "bootcmd=x");
	expect("env_offs not a number", run(A, B, 0, g, why), OMNG_ENVSAFE_GEOMETRY, why);
	mk(A, true, 1, "bootcmd=x\nenv_offs=40000\nenv_offs_redund=80000"); mk(B, true, 0, "bootcmd=x");
	expect("env_offs without 0x (U-Boot hex)", run(A, B, 0, g, why), OMNG_ENVSAFE_OK, why);
	mk(A, true, 1, "bootcmd=x"); mk(B, true, 0, "bootcmd=x");
	expect("no env_offs at all (another U-Boot)", run(A, B, 0, g, why), OMNG_ENVSAFE_OK, why);
	/* single-copy config */
	mk(A, false, 0, "bootcmd=x\nenv_offs=0x40000\nenv_offs_redund=0x80000");
	expect("single config, U-Boot keeps two copies", run(A, NULL, 0, g, why), OMNG_ENVSAFE_GEOMETRY, why);
	/*@ a valid single copy is written like the pair: with U-Boot's own env_offs matching, without one, and the T&W
	 * board's shape (env_offs=0x60000 = the uboot_env partition's flash offset, W1305 §2.2) */
	mk(A, false, 0, "bootcmd=x\nenv_offs=0x40000");
	expect("single config, single U-Boot copy", run(A, NULL, 0, g, why), OMNG_ENVSAFE_OK, why);
	mk(A, false, 0, "bootcmd=x");
	expect("single config, no env_offs", run(A, NULL, 0, gu, why), OMNG_ENVSAFE_OK, why);
	struct omng_envsafe_geo gt[2] = { { true, 0x60000 }, { false, 0 } };
	mk(A, false, 0, "bootcmd=tw_boot\nactive_image=B\nenv_offs=0x60000");
	expect("single config, T&W one copy at 0x60000", run(A, NULL, 0, gt, why), OMNG_ENVSAFE_OK, why);
	expect("single config, env_offs 0x60000 vs config 0x40000", run(A, NULL, 0, g, why), OMNG_ENVSAFE_GEOMETRY, why);
	expect("single config, fw_sel 1 is impossible", run(A, NULL, 1, g, why), OMNG_ENVSAFE_UNREADABLE, why);
	expect("single config, no valid copy", run(A, NULL, -1, g, why), OMNG_ENVSAFE_UNREADABLE, why);
	/* an INCREMENTAL pair (NAND/UBI/file): U-Boot 2011.12's NOR rule does not apply, the counters decide for both */
	mk(A, true, 2, older); mk(B, true, 3, base);
	expect("flags (2,3) on a non-NOR pair", omng_envsafe_check(A, B, ES, 1, false, g, why, 200), OMNG_ENVSAFE_OK, why);
	/* the mtd path parser */
	u32 ix = 99;
	n++; if (!(omng_envsafe_mtd_index("/dev/mtd1", &ix) && ix == 1)) { fails++; printf("mtd_index /dev/mtd1 FAIL\n"); }
	n++; if (omng_envsafe_mtd_index("/dev/mtdblock1", &ix) || omng_envsafe_mtd_index("/dev/mtd", &ix) ||
		 omng_envsafe_mtd_index("/dev/mtd1ro", &ix) || omng_envsafe_mtd_index("/dev/mtd 1", &ix) ||
		 omng_envsafe_mtd_index("/dev/mt", &ix)) { fails++; printf("mtd_index rejects FAIL\n"); }
	printf("envsafe_test: %d cases, %d FAIL\n", n, fails);
	return fails ? 1 : 0;
}
