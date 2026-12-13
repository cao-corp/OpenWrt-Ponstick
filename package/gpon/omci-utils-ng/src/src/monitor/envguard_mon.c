/* SPDX-License-Identifier: GPL-2.0-only */
/*@ envguard_mon.c — W523: monitor's env writer (monitor.c env_set: reads the env, runs omng_env.h 7. with its own switch — W1368
 * — then runs the INSTALLED program as `/usr/libexec/omci-ng/monitor --env-write NAME VALUE …` for what changes, which writes
 * through omng_env.h's write sequence) run on ONE batch from the command line, inside src/common/envguard_test.py's chroot,
 * which holds THIS program at the monitor's path. Test build (MONITOR_MTD_WRITE=0), linked with src/common/envtest_wrap.c.
 *   envguard_mon NAME=VALUE [NAME=VALUE ...]      the batch through env_set (an empty VALUE deletes); a batch naming a variable
 *                                                 outside the monitor's table (MON_ENV) cannot be formed by the monitor, so it
 *                                                 goes to the one place it can reach: the --env-write interface (in process)
 *   envguard_mon --restore                        the LOS restore's env batch (monitor.c restore_env)
 *   envguard_mon --env-write NAME VALUE ...       the child (monitor.c env_write_child); each start appends its argv to
 *                                                 /tmp/envw_children.log first (the test sees whether a child was started)
 * Prints "rc=<the writer's return> env_failures=<n> env_writes=<n>" (rc: env_set's / restore_env's; for an --env-write
 * batch the number of variables when the child wrote or found nothing to write, else -1). */
#define main monitor_main_unused
#include "monitor.c"
#include "base/base.h"
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#undef main
int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc > 1 && !strcmp(argv[1], "--env-write")) {
		int fd = open("/tmp/envw_children.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
		if (fd >= 0) {
			for (int i = 1; i < argc; i++) dprintf(fd, "%s%s", i > 1 ? " " : "", argv[i]);
			dprintf(fd, "\n");
			close(fd);
		}
		return env_write_child(argc - 2, argv + 2);
	}
	M.tick_ms = 1000;                 /* the monitor's main sets its clock before any env write (now_s: last_env_write) */
	M.t0 = mono_ms();
	int r;
	if (argc > 1 && !strcmp(argv[1], "--restore")) {
		r = restore_env();
	} else {
		static char buf[8][128];
		const char *v[8];
		char *pairs[16];
		u8 ev[8];
		u32 k = 0;
		bool outside = false;
		for (int i = 1; i < argc && k < 8; i++) {
			const char *eq = strchr(argv[i], '=');
			if (!eq) continue;
			strlcpy(buf[k], argv[i], MIN(sizeof buf[k], (size_t)(eq - argv[i] + 1)));
			int row = mon_env_row(buf[k]);
			outside |= row < 0;
			ev[k] = row < 0 ? 0 : (u8)row;
			pairs[2 * k] = buf[k];
			pairs[2 * k + 1] = (char *)(eq + 1);
			v[k] = eq + 1;
			k++;
		}
		if (outside) r = env_write_child((int)(2 * k), pairs) == 0 ? (int)k : -1;
		else r = env_set(ev, v, k, NULL);
	}
	dprintf(1, "rc=%d env_failures=%u env_writes=%u\n", r, (unsigned)M.env_failures, (unsigned)M.env_writes);
	return 0;
}
