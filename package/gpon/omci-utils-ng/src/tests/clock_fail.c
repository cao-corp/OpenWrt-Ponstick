/* SPDX-License-Identifier: GPL-2.0-only */
/* clock_fail.c — REVIEW_RT_ENV F7 regression: with clock_gettime failing (tests/clock_inject.h compiled into lib/mono/mono.c),
 * every bounded wait of the runtime must still end, with its timeout error. Elapsed time is measured with the REAL
 * clock through the C library's clock_gettime in THIS file (compiled without the injection). Run from a scratch directory (it
 * creates ./clock_fail.lock and ./clock_fail.fifo and removes them).
 * exit 0 = all bounded; 1 = a wait did not end in time or returned the wrong error; 2 = BROKEN PROBE. */
#include "base/base.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "evloop/evloop.h"
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <time.h>

static int n_fail;
static u64 real_ms(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
	return (u64)t.tv_sec * 1000u + (u64)t.tv_nsec / 1000000u;
}
#define EXPECT(cond, ...) do { if (cond) dprintf(1, "  ok    " __VA_ARGS__); else { n_fail++; dprintf(1, "  FAIL  " __VA_ARGS__); } } while (0)

static void t_timer(void *ctx, int id) { (void)ctx; (void)id; }

int main(int argc, char **argv, char **envp)
{
	(void)argc; (void)argv; (void)envp;
	/*@ the injection is inside lib/mono/mono.c's clock (TASKS #608 (2) W833: rt_sys.c's clock_gettime wrapper is gone): it must answer
	 * ENOSYS, latched, while this file's own clock_gettime reads the real one */
	u64 a = mono_ms(), b = mono_ms();
	int cr = mono_error();
	u64 t0 = real_ms();
	if (cr != -ENOSYS || t0 == 0) {
		dprintf(1, "clock_fail: BROKEN PROBE (injected clock error %d, real clock %u)\n", cr, (u32)t0);
		return 2;
	}
	EXPECT(b > a + 0xffffffffu && mono_error() == -ENOSYS, "failing reads advance past any u32 timeout; error latched (%d)\n", mono_error());

	/* 1. the lock wait (env: 10 s, uci: 5 s) */
	int fa = open("clock_fail.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	int fb = open("clock_fail.lock", O_RDWR | O_CLOEXEC, 0);
	flock(fa, LOCK_EX);
	t0 = real_ms();
	int r = io_flock_timeout(fb, LOCK_EX, 10000);
	u64 dt = real_ms() - t0;
	EXPECT(r == -ETIMEDOUT && dt < 2000, "io_flock_timeout(held, 10 s) -> %d after %u ms\n", r, (u32)dt);
	close(fa);
	close(fb);
	unlink("clock_fail.lock");

	/* 2. poll with a deadline on a silent FIFO */
	unlink("clock_fail.fifo");
	if (mkfifo("clock_fail.fifo", 0600) == 0) {
		int rd = open("clock_fail.fifo", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		int wr = open("clock_fail.fifo", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
		t0 = real_ms();
		r = io_poll_one(rd, POLLIN, mono_ms() + 10000);
		dt = real_ms() - t0;
		EXPECT(r == 0 && dt < 2000, "io_poll_one(silent writer, deadline now+10 s) -> %d after %u ms\n", r, (u32)dt);
		if (wr >= 0) close(wr);
		if (rd >= 0) close(rd);
		unlink("clock_fail.fifo");
	} else {
		n_fail++;
		dprintf(1, "  FAIL  mkfifo\n");
	}

	/* 3. a child that never exits: proc_wait must still TERM it and reap */
	const char *argv_sleep[] = { "/bin/sleep", "30", NULL };
	int pid = proc_spawn(argv_sleep, NULL, NULL, NULL);
	if (pid > 0) {
		t0 = real_ms();
		r = proc_wait(pid, 10000);
		dt = real_ms() - t0;
		EXPECT(r == -ETIMEDOUT && dt < 3000, "proc_wait(sleep 30, 10 s) -> %d after %u ms (child reaped)\n", r, (u32)dt);
	} else {
		dprintf(1, "  skip  proc_wait: no /bin/sleep (%d)\n", pid);
	}

	/* 4. the event loop refuses to run timers without a clock */
	struct evloop l;
	evloop_init(&l);
	evloop_timer(&l, 100, 100, t_timer, NULL);
	t0 = real_ms();
	r = evloop_run(&l);
	dt = real_ms() - t0;
	EXPECT(r == -ENOSYS && dt < 2000, "evloop_run -> %d after %u ms (no busy loop, no silent stall)\n", r, (u32)dt);

	dprintf(1, "clock_fail: %s\n", n_fail ? "FAILED" : "every bounded wait stays bounded with a failing clock");
	return n_fail ? 1 : 0;
}
