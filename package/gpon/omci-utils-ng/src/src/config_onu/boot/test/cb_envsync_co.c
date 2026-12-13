/* SPDX-License-Identifier: GPL-2.0-only */
/*@ cb_envsync_co.c — #CLONE-DELTA(native bring-up) D-6 (TASKS #657 step B, W888): config_onu's env writer (co_sys.c;
 * CONFIG_ONU_MTD_WRITE=0, CONFIG_ONU_SANDBOX: a FILE-backed env only) run on ONE batch, inside cb_envsync_test.py's chroot:
 *   cb_envsync_co sync|plain NAME=VALUE …     sync = co_env_set_sync (the boot's `fw_setenv nDyingGaspEnable 0`, uboot-tools'
 *                                             rule: also write when the two copies differ), plain = co_env_set
 *   cb_envsync_co estop-boot                  TASKS #632 (b): the boot's O7 latch read (co_estop_boot: the file, else the env
 *                                             variable moved into it once) — prints "estop=<0|1>"
 *   cb_envsync_co estop-store 0|1             omcid's write of the latch (omng_estop_store, the daemon's hook) — "rc=<return>"
 * Prints "rc=<return>" (or "estop=…"). The driver compares the env file and /etc/omci-ng before/after. */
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
	if (argc < 2) return 2;
	if (str_eq(argv[1], "estop-boot")) {
		dprintf(1, "estop=%s\n", co_estop_boot());
		return 0;
	}
	if (str_eq(argv[1], "estop-store")) {
		if (argc < 3) return 2;
		dprintf(1, "rc=%d\n", omng_estop_store(str_eq(argv[2], "1")));
		return 0;
	}
	for (int i = 2; i < argc && k < 8; i++) {
		const char *eq = strchr(argv[i], '=');
		if (!eq) continue;
		strlcpy(buf[k], argv[i], MIN(sizeof buf[k], (size_t)(eq - argv[i] + 1)));
		n[k] = buf[k];
		v[k] = eq + 1;
		k++;
	}
	int r = str_eq(argv[1], "sync") ? co_env_set_sync(n, v, k) : co_env_set(n, v, k);
	dprintf(1, "rc=%d\n", r);
	return 0;
}
