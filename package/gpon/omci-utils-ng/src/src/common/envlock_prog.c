/* SPDX-License-Identifier: GPL-2.0-only */
/*@ envlock_prog.c — omng_env.c's bounded lock wait (lock_take: silent for OMNG_UENV_LOCK_NOTICE_MS, then a notice naming the
 * holder, a warning when the bound runs out) run once from the command line, inside src/common/envlock_test.py's box (a
 * FILE-backed env, /etc/fw_env.config naming it; the host's /proc, so /proc/locks names the test's holder). TASKS #732, W1147.
 * Never shipped.
 *   envlock_prog read LOCK_MS NAME   open the env as a reader with a LOCK_MS-bounded wait (tag "envlock") -> stdout
 *                                    "rc=<n> ms=<waited> value=<NAME's value, or - when absent>"; the log lines on stderr */
#include "omng_env.h"
#include "str/str.h"
#include "parse/parse.h"
#include "slog/slog.h"
#include "uenv/uenv.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static u64 now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (u64)t.tv_sec * 1000u + (u64)t.tv_nsec / 1000000u;
}

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	u32 ms;
	(void)envp;
	if (argc != 4 || !str_eq(argv[1], "read") || parse_u32_full(argv[2], 10, &ms)) {
		dprintf(2, "usage: envlock_prog read LOCK_MS NAME\n");
		return 3;
	}
	slog_open("envlock", SLOG_STDERR, LOG_DAEMON);
	struct omng_uenv x = { .mem = NULL, .lockfd = -1 };
	u64 t0 = now_ms();
	int r = omng_uenv_open(&x, NULL, NULL, UENV_FORCE_BOOLEAN, false, ms, "envlock");
	u64 t1 = now_ms();
	const char *v = r == 0 ? uenv_getvar(&x.e, argv[3]) : NULL;
	dprintf(1, "rc=%d ms=%llu value=%s\n", r, (unsigned long long)(t1 - t0), v ? v : "-");
	omng_uenv_release(&x);
	return 0;
}
