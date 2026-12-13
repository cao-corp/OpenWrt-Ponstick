/* SPDX-License-Identifier: GPL-2.0-only */
/* host_sys_shim.c — TEST ONLY: the few lib/io and lib/slog functions lib/proc and the EEPROM seam call, for a NATIVE host
 * build of those files (lib/io/io.c asserts MIPS's ioctl numbering and is MIPS-only). Same contracts as io.h / slog.h.
 * Why native and not qemu: a child's signal mask and ignored set are what these tests measure, and qemu-user emulates the
 * guest mask — across an exec it starts the new guest from the host mask, so an inherited mask would not be seen.
 * slog keeps its last line in host_shim_log (a test reads what was logged). Used by tests/proc_host_test.c and
 * src/sfp_i2c/test/sio_spawn_test.c. */
#define _GNU_SOURCE
#include "base/base.h"
#include "mono/mono.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* LeakSanitizer's leak check while a tracer is attached. Both tests' CHILD is the test binary itself (sanitised, as the
 * parent), and lib/proc starts every child with ITS OWN environment (proc.c default_envp: PATH only — the product's rule), so
 * the ASAN_OPTIONS=detect_leaks=0 the suite's traced run gives the parent (suite_stamp.py run_rows: LSan "does not work under
 * ptrace") never reaches the child: under strace -f each child that exited 0 died in LSan's check ("LeakSanitizer has
 * encountered a fatal error", exit 1) and its "exited 0" check failed — test-proc-host and test-sfp_i2c-spawn passed only
 * untraced. LSan asks this hook first (CheckForLeaks): the check is skipped only while /proc/self/status names a tracer, so the
 * untraced run (the row's verdict) keeps leak detection in parent and child alike. No allocation: it runs inside LSan. */ /*@ W1029 */
int __lsan_is_turned_off(void);
int __lsan_is_turned_off(void)
{
	char st[4096];
	int fd = open("/proc/self/status", O_RDONLY | O_CLOEXEC);
	ssize_t n;
	const char *t;
	if (fd < 0)
		return 0;
	n = read(fd, st, sizeof st - 1);
	close(fd);
	if (n <= 0)
		return 0;
	st[n] = 0;
	t = strstr(st, "TracerPid:");
	if (!t)
		return 0;
	t += strlen("TracerPid:");
	while (*t == ' ' || *t == '\t')
		t++;
	return *t != '0';
}

char host_shim_log[256];
void slog(int pri, const char *fmt, ...)
{
	va_list ap;
	(void)pri;
	va_start(ap, fmt);
	vsnprintf(host_shim_log, sizeof host_shim_log, fmt, ap);
	va_end(ap);
}
int io_poll_one(int fd, short events, u64 deadline_ms)
{
	struct pollfd p = { fd, events, 0 };
	for (;;) {
		u64 now = mono_ms();
		int to = deadline_ms == ~(u64)0 ? -1 : deadline_ms > now ? (int)(deadline_ms - now) : 0;
		int r = poll(&p, 1, to);
		if (r < 0 && errno == EINTR) continue;
		return r < 0 ? -errno : r == 0 ? 0 : p.revents;
	}
}
long io_write_all(int fd, const void *buf, size_t n) { return write(fd, buf, n); }
long io_read_file(const char *path, char *buf, size_t cap) { (void)path; (void)buf; (void)cap; return -ENOENT; }
