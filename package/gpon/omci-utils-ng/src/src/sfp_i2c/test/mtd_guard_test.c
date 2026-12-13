/* SPDX-License-Identifier: GPL-2.0-only */
/*@ mtd_guard_test.c — W487 F2 / W488 F18 regression: sfp_i2c's MTD guard compiled exactly as the SHIPPED build
 * (SFP_I2C_MTD_WRITE=1), exercised from wherever mtd_guard_test.sh starts this binary (a user-namespace chroot with a FAKE
 * /proc/mtd). Since W1363 the guard is a step of omng_env.c's write sequence (omng_uenv_write), run here with sfp_env.c's own
 * parameters (sfp_wr: the switch, "(deleted)" accepted) on a fabricated env: one copy at /dev/mtd1 (a character device), in
 * memory, a batch that changes it. Nothing is opened for writing — past the guard the write itself refuses a char device the
 * env was not opened for (uenv difference 5), and /dev/mtd1 does not exist in the chroot. Prints one line:
 * "<argv0> guard=<0 = the guard let the write through, -1 = it refused>". */
#include "sfp_env.c"
#include <string.h>
#include <stdio.h>
int main(int argc, char **argv, char **envp)
{
	(void)argc; (void)envp;
	static u8 img[256], work[256];
	memcpy(img + 4, "a=1\0\0", 5);
	g_x.e.img[0] = img;
	g_x.e.work = work;
	g_x.e.envsize = sizeof img;
	g_x.e.redundant = false;
	g_x.e.current = 0;
	g_x.locked = true;
	strlcpy(g_env.cfg.dev[0].path, "/dev/mtd1", sizeof g_env.cfg.dev[0].path);
	g_env.cfg.dev[0].is_chr = true;
	g_env.cfg.ndev = 1;
	const char *n[1] = { "a" }, *v[1] = { "2" };
	struct omng_uenv_wr w = sfp_wr(NULL, NULL);
	(void)omng_uenv_write(&g_x, n, v, 1, &w);
	dprintf(1, "%s guard=%d\n", argv[0], w.step == OMNG_UENV_WR_MTD ? -1 : 0);
	return 0;
}
