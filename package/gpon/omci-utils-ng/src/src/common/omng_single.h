/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_single.h — one running copy of a daemon applet (W855): monitor (ocal until W933: its server is a module of omci_ngd, whose
 * own lock keeps it single).
 *
 * WHY (2026-10-22, a tester on r659): `monitor --help` started a SECOND monitor beside procd's (both acting on O5 / LOS, the
 * exiting one re-enabling an LCT port the other had disabled) and `ocal --help` a second pipe server on the same FIFOs. The
 * argument parsing fixes the help; this fixes the class: a second start is refused, whatever its arguments.
 *
 * HOW: an flock(LOCK_EX | LOCK_NB) on a file under /var/run, kept open for the life of the process (O_CLOEXEC: a child the
 * daemon starts — a detached reboot helper — never inherits it). The kernel drops the lock when the holder dies, however it
 * dies (SIGKILL, crash), so a stale file never blocks a restart: no pidfile guess. The holder's pid is written into the file
 * for the refusal message only; the lock, not the pid, decides.
 * If the lock file cannot be created at all (no /var/run), the daemon runs unguarded and says so: refusing to start the
 * watchdog because of a missing directory would be worse than the duplicate it guards against. */
#ifndef OMNG_SINGLE_H
#define OMNG_SINGLE_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define OMNG_SINGLE_DIR "/var/run/omci-ng"

/* Returns the held lock's fd (>= 0, keep it open), -1 when ANOTHER copy holds it (a message is printed on stderr naming its
 * pid when known), or -2 when the lock could not be taken for another reason (the caller runs unguarded; *why says what). */
static inline int omng_single_take(const char *prog, const char *path, const char **why)
{
	*why = NULL;
	(void)mkdir(OMNG_SINGLE_DIR, 0755);
	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
	if (fd < 0) { *why = strerror(errno); return -2; }
	if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
		char b[16];
		int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
		if (ftruncate(fd, 0) == 0 && n > 0) (void)!pwrite(fd, b, (size_t)n, 0);
		return fd;
	}
	int e = errno;
	if (e != EWOULDBLOCK) { close(fd); *why = strerror(e); return -2; }
	char b[16] = { 0 };
	ssize_t n = pread(fd, b, sizeof b - 1, 0);
	close(fd);
	int pid = 0;
	for (ssize_t i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++) pid = pid * 10 + (b[i] - '0');
	if (pid > 0)
		dprintf(2, "%s: another %s is already running (pid %d); this one exits\n", prog, prog, pid);
	else
		dprintf(2, "%s: another %s is already running; this one exits\n", prog, prog);
	return -1;
}

#endif
