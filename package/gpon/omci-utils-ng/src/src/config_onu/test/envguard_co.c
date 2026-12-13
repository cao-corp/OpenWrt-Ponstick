/* SPDX-License-Identifier: GPL-2.0-only */
/*@ envguard_co.c — W523: config_onu's env writer (co_sys.c co_env_set; CONFIG_ONU_MTD_WRITE=0, CONFIG_ONU_SANDBOX: a
 * FILE-backed env only, no /dev/onu0) run on ONE batch from the command line, inside src/common/envguard_test.py's chroot:
 *   envguard_co [pw-clear] NAME=VALUE [NAME=VALUE ...]       (an empty VALUE deletes)
 * pw-clear (W1036): co_env_set_pw_clear — the envguard's exception armed (the PLOAM password's removal).
 * Prints "rc=<the writer's return>". The driver compares the env file before/after. */
#include "co_sys.c"
#include "base/base.h"
#include <string.h>
#include <stdio.h>
int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	static char buf[8][128];
	const char *n[8], *v[8];
	u32 k = 0;
	co_log_init();
	for (int i = 1; i < argc && k < 8; i++) {
		const char *eq = strchr(argv[i], '=');
		if (!eq) continue;
		strlcpy(buf[k], argv[i], MIN(sizeof buf[k], (size_t)(eq - argv[i] + 1)));
		n[k] = buf[k];
		v[k] = eq + 1;
		k++;
	}
	int r = argc > 1 && !strcmp(argv[1], "pw-clear") ? co_env_set_pw_clear(n, v, k, 0, NULL) : co_env_set(n, v, k);
	dprintf(1, "rc=%d\n", r);
	return 0;
}
