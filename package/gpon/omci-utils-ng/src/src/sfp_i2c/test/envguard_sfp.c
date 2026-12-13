/* SPDX-License-Identifier: GPL-2.0-only */
/*@ envguard_sfp.c — W523: sfp_i2c's env writer (sfp_env.c env_update, compiled with SFP_I2C_MTD_WRITE=0: a FILE-backed
 * env only) run on ONE batch from the command line, inside src/common/envguard_test.py's chroot:
 *   envguard_sfp NAME=VALUE [NAME=VALUE ...]      (an empty VALUE deletes, as sfp_i2c's -g batch does)
 * Prints "rc=<env_set's return>". The driver compares the env file before/after. */
#include "sfp_env.c"
#include "base/base.h"
#include <string.h>
#include <stdio.h>
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	static char buf[8][128];
	const char *n[8], *v[8];
	u32 k = 0;
	for (int i = 1; i < argc && k < 8; i++) {
		const char *eq = strchr(argv[i], '=');
		if (!eq) continue;
		strlcpy(buf[k], argv[i], MIN(sizeof buf[k], (size_t)(eq - argv[i] + 1)));
		n[k] = buf[k];
		v[k] = eq + 1;
		k++;
	}
	int r = env_set(n, v, k, "envguard_sfp", 0);
	dprintf(1, "rc=%d\n", r);
	return 0;
}
