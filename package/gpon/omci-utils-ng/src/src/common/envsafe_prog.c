/* SPDX-License-Identifier: GPL-2.0-only */
/* envsafe_prog.c — the env-safety layer of omng_env.c (omng_uenv_setvars, omng_env_boot_check) run on ONE request from the
 * command line, inside src/common/envsafe_test.py's chroot (a FILE-backed env, /etc/fw_env.config naming it). Built with
 * -DOMNG_ENVSAFE_TEST_HOOKS ($OMNG_ENVSAFE_FILE_BASE = the file's pretend absolute flash offset); the file is opened as a NOR
 * (BOOLEAN-flag) pair, as mtd1 is. Never shipped.
 *   envsafe_prog check [FLAG]            omng_env_boot_check(FLAG or the default flag, "envsafe") -> "verdict=<name>"
 *   envsafe_prog set NAME=VALUE ...      open (writer) + omng_uenv_setvars -> "rc=<n> written=<0|1> why=<text>"
 *   envsafe_prog preinit TMPCFG          omng_uenv_preinit_cfg(TMPCFG) -> "cfg=<path|none>" (the test reads the file)
 * An empty VALUE deletes. */
#include "omng_env.h"
#include "str/str.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc >= 2 && str_eq(argv[1], "check")) {
		int v = omng_env_boot_check(argc >= 3 ? argv[2] : NULL, "envsafe");
		dprintf(1, "verdict=%s\n", omng_envsafe_name(v));
		return 0;
	}
	if (argc >= 2 && str_eq(argv[1], "set")) {
		static char nb[8][64];
		const char *n[8], *v[8];
		u32 k = 0;
		for (int i = 2; i < argc && k < 8; i++) {
			const char *eq = strchr(argv[i], '=');
			if (!eq) continue;
			strlcpy(nb[k], argv[i], MIN(sizeof nb[k], (size_t)(eq - argv[i] + 1)));
			n[k] = nb[k];
			v[k] = eq + 1;
			k++;
		}
		struct omng_uenv x = { .mem = NULL };
		int r = omng_uenv_open(&x, NULL, NULL, UENV_FORCE_BOOLEAN, true, OMNG_UENV_RT_LOCK, "envsafe");
		bool wr = false;
		char why[200] = "";
		if (!r) r = omng_uenv_setvars(&x, n, v, k, &wr, why, sizeof why);
		omng_uenv_release(&x);
		dprintf(1, "rc=%d written=%d why=%s\n", r, wr ? 1 : 0, why);
		return 0;
	}
	if (argc == 3 && str_eq(argv[1], "preinit")) {
		const char *c = omng_uenv_preinit_cfg(argv[2]);
		dprintf(1, "cfg=%s\n", c ? c : "none");
		return 0;
	}
	dprintf(2, "usage: envsafe_prog check [FLAG] | set NAME=VALUE ... | preinit TMPCFG\n");
	return 3;
}
