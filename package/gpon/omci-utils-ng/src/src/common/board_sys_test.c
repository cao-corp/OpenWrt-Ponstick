/* SPDX-License-Identifier: GPL-2.0-only */
/* board_sys_test.c — TEST ONLY: the board fact's SYSTEM reader, omng_board_get() (omng_board_sys.c: the "uboot" row of
 * /proc/mtd, that /dev/mtdN read whole, its sha256 / banner), as the bring-up runs it: a MIPS build (lib/io is big-endian MIPS
 * only) under qemu. board_test.py's `sys` clause runs it inside a bwrap sandbox whose /proc/mtd and /dev/mtdN are a fake
 * unit's — a G-010S-A as our image sees it after the layout conversion (the 7424k/8192k map), before it (Nokia's map), and an
 * MA5671A — so what is proven is the code the bring-up runs, not a re-statement of its rule. BOARD_ENV_VER = the env `ver` its
 * env reader answers (unset: none). Prints "<row id> <basis> <asc0_off> <npins>" and exits 0. */ /*@ W1183 */
#include "omng_board.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool env_ver(const char *name, char *out, size_t cap)
{
	const char *v = getenv("BOARD_ENV_VER");
	if (!v || strcmp(name, "ver")) return false;
	snprintf(out, cap, "%s", v);
	return true;
}

int main(void)
{
	const char *basis = "?";
	const struct omng_board_row *r = omng_board_get(env_ver, &basis);
	printf("%s %s %s %u\n", r->id, basis, r->asc0_off ? r->asc0_off : "-", (unsigned)r->npins);
	return 0;
}
