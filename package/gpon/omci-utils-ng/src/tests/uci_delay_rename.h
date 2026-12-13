/* SPDX-License-Identifier: GPL-2.0-only */
/*@ uci_delay_rename.h — force-included ONLY into the test copy of rt/ucf.c that build/mips/uci_race_slow links
 * (REVIEW_RT_ENV U1 regression). Right before its rename — i.e. while it HOLDS the lock and a new file is about to
 * replace the path — the slow writer creates ./a_holds_lock (so tests/uci_race.sh starts the second writer at a
 * known point) and waits 800 ms: a slow flash, a big file or plain scheduling do the same on a unit.
 * (TASKS #608 (2), W833: the commit calls musl's rename; the C library's declaration is seen first, then the macro.) */
#include "base/base.h"
#include "mono/mono.h"
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
static inline int uci_race_slow_rename(const char *from, const char *to)
{
	int fd = open("a_holds_lock", O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	if (fd >= 0) close(fd);
	mono_sleep_ms(800);
	return rename(from, to);
}
#define rename uci_race_slow_rename
