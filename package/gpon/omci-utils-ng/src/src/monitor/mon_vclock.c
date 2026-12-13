/* SPDX-License-Identifier: GPL-2.0-only */
/*@ mon_vclock.c — TEST ONLY (never shipped): the monitor sandbox's VIRTUAL CLOCK (W817, 2026-10-18).
 *
 * WHY. The sandbox (sbx/) ran every scenario on the host's real clock at 100 ms per monitor second: the player applied its
 * timeline at real instants counted from BEFORE the monitor started, and every program the monitor ran (a stub under qemu)
 * took real time. On a loaded host the monitor's start-up alone could outlast 4 monitor-s, so `tx_held`'s "TX off at 4 s"
 * landed before the first tick (DATA, W817: 2 of 3 runs under 32 burners + 48 lanes; W808 §5 saw the class first). Here
 * time is the player's: the scenario's timeline advances by its own events, never by the host's scheduler.
 *
 * HOW. Linked into monitor_sim and mon_vsleep (never into omng / the shipped monitor) with tool.mk's MON_VCLOCK_WRAP:
 *   --wrap=__clock_gettime64 --wrap=__nanosleep_time64 --wrap=poll --wrap=timerfd_create --wrap=__timerfd_settime64
 * (musl on 32-bit MIPS has a 64-bit time_t: <time.h> REDIRECTS clock_gettime/nanosleep/timerfd_settime to those *time64
 * symbols — wrapping the plain names wraps nothing, measured W817; the gate test-monitor-gates checks every __wrap_* is
 * linked into monitor_sim, which --gc-sections would drop if no call reached it), so every call the runtime makes to musl
 * for time (lib/mono, lib/io, lib/proc, lib/evloop: mono_ms, mono_sleep_ms, poll, io_poll_one, proc_wait, proc_capture,
 * evloop_run, mono_timerfd_arm_ms) lands here; the monitor's own objects are the shipped ones, byte for byte. With /cfg/w476/vc/now ABSENT (stock2's sbs leg, a --real run) each call goes straight to musl.
 * With it PRESENT the process lives on the virtual clock V (ms), kept by sbx/player.py:
 *   · CLOCK_MONOTONIC / _RAW / _COARSE / BOOTTIME read V; CLOCK_REALTIME / _COARSE read epoch + V (vc/now = "V epoch").
 *   · A blocking wait PARKS: poll() with a timeout and nanosleep() write vc/p.<pid> = "<seq> <deadline ms|-1> <nfds> <fd>…"
 *     (a rename: the player reads the old or the new one; the fds are diagnostics), ring vc/bell (a FIFO the player waits on), then block on the
 *     caller's fds + this process's wake FIFO vc/f.<pid>. A real fd event (a child's pipe, a pidfd, the signal self-pipe)
 *     ends the park at once with V unchanged; a byte on the FIFO means the player moved V (to this deadline at least) or asks
 *     the process to look again (a child of it died: if the process watches that child, its fd is ready now — otherwise it
 *     parks again and the player knows the death is not watched). The registration is removed before anything else runs.
 *   · The player moves V only while EVERY process of the sandbox is parked here (the same registration before and after
 *     its walk of the process tree), or waits in the kernel for a child (do_wait: a stub shell waiting for mon_vsleep), or
 *     is a fully exited zombie (its pidfd readable) its parked parent does not watch — so a program the
 *     monitor runs (a stub, the real fw_setenv) takes NO virtual time, and a host scheduler delay none either. A program
 *     that must take time (a slow fw_setenv, a late ubus) sleeps on V through mon_vsleep.
 *   · timerfd: an eventfd that this file fills with one expiration count per period crossed, so monitor.c's tfd_cb path
 *     (the one the unit runs) is the one exercised.
 * A failure to set the clock up (no FIFO, no registration) aborts the process with a "mon_vclock: BROKEN" line on stderr:
 * never a silent fallback to the real clock in the middle of a run. Protocol counterpart: sbx/player.py (Vclock).
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/types.h>

#if !_REDIR_TIME64
#error "mon_vclock.c wraps musl's time64 symbols (32-bit target with a 64-bit time_t)"
#endif

#define VC_DIR "/cfg/w476/vc"
#define VC_INF UINT64_MAX
#define VC_MAXFD 64
#define VC_TIMERS 4

int __real___clock_gettime64(clockid_t c, struct timespec *ts);
int __wrap___clock_gettime64(clockid_t c, struct timespec *ts);
int __real___nanosleep_time64(const struct timespec *req, struct timespec *rem);
int __wrap___nanosleep_time64(const struct timespec *req, struct timespec *rem);
int __real_poll(struct pollfd *fds, nfds_t n, int timeout);
int __wrap_poll(struct pollfd *fds, nfds_t n, int timeout);
int __real_timerfd_create(int clk, int flags);
int __wrap_timerfd_create(int clk, int flags);
int __real___timerfd_settime64(int fd, int flags, const struct itimerspec *nv, struct itimerspec *ov);
int __wrap___timerfd_settime64(int fd, int flags, const struct itimerspec *nv, struct itimerspec *ov);

static struct {
	int pid;                                /* the process this state is for: a fork starts over (V is kept) */
	int on;                                 /* -1 not yet known, 0 real clock, 1 virtual */
	uint64_t v, epoch;                      /* V (ms) and CLOCK_REALTIME - V (ms) */
	int wake;                               /* this process's wake FIFO, O_RDWR (never EOF), -1 = not open */
	unsigned seq;                           /* registrations written by this process */
	struct { int used, fd, armed; uint64_t next, period; } t[VC_TIMERS];
} VC = { .on = -1, .wake = -1 };

static void die(const char *what)
{
	char b[160];
	int n = snprintf(b, sizeof b, "mon_vclock: BROKEN: %s (pid %d, errno %d)\n", what, (int)getpid(), errno);
	if (n > 0) { ssize_t w = write(2, b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1); (void)w; }
	abort();
}

/* vc/now = "V epoch\n", written by the player (rename) before it wakes anyone */
static void read_now(void)
{
	char b[64];
	int fd = open(VC_DIR "/now", O_RDONLY | O_CLOEXEC);
	if (fd < 0) die("cannot open " VC_DIR "/now");
	ssize_t n = read(fd, b, sizeof b - 1);
	close(fd);
	if (n <= 0) die("empty " VC_DIR "/now");
	b[n] = 0;
	char *e;
	unsigned long long v = strtoull(b, &e, 10), ep = strtoull(e, NULL, 10);
	if (e == b) die("unparsable " VC_DIR "/now");
	if (v < VC.v) die("the virtual clock went backwards");
	VC.v = v;
	VC.epoch = ep;
}

static int vc_on(void)
{
	int pid = (int)getpid();
	if (VC.pid == pid) return VC.on;
	if (VC.on < 0) {                        /* this image's first call */
		VC.on = access(VC_DIR "/now", F_OK) == 0;
		if (VC.on) read_now();
	}
	/* a fork (fork: omng_reboot_start's detached process): V is the parent's — it cannot move while the parent runs;
	 * the wake FIFO and the timers were the parent's (detach() closes every fd anyway), so they are not this process's */
	VC.pid = pid;
	VC.wake = -1;
	VC.seq = 0;
	memset(VC.t, 0, sizeof VC.t);
	return VC.on;
}

static uint64_t ts_ms(const struct timespec *t) { return (uint64_t)t->tv_sec * 1000u + ((uint64_t)t->tv_nsec + 999999u) / 1000000u; }

/* every armed timer whose expiry V has reached: its eventfd counts the expirations (a timerfd read returns the count) */
static void timers_fire(void)
{
	for (int i = 0; i < VC_TIMERS; i++) {
		if (!VC.t[i].used || !VC.t[i].armed || VC.v < VC.t[i].next) continue;
		uint64_t c = VC.t[i].period ? (VC.v - VC.t[i].next) / VC.t[i].period + 1 : 1;
		if (write(VC.t[i].fd, &c, sizeof c) != (ssize_t)sizeof c) die("timer eventfd write");
		if (VC.t[i].period) VC.t[i].next += c * VC.t[i].period;
		else VC.t[i].armed = 0;
	}
}

static uint64_t timers_next(void)
{
	uint64_t n = VC_INF;
	for (int i = 0; i < VC_TIMERS; i++)
		if (VC.t[i].used && VC.t[i].armed && VC.t[i].next < n) n = VC.t[i].next;
	return n;
}

static void drain(int fd)
{
	char b[64];
	while (read(fd, b, sizeof b) > 0) {}
}

/* Park until a real fd event, a signal (-EINTR) or the player's byte (0: V re-read, the caller decides). */
static int park(uint64_t dl, const struct pollfd *fds, nfds_t n)
{
	char p[64], reg[64], tmp[72], line[192];
	if (n > VC_MAXFD) die("too many fds to park on");
	if (VC.wake < 0) {
		snprintf(p, sizeof p, VC_DIR "/f.%d", VC.pid);
		unlink(p);                                      /* a dead process's FIFO with a recycled pid */
		if (mkfifo(p, 0600) != 0) die("mkfifo wake");
		VC.wake = open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (VC.wake < 0) die("open wake");
	}
	drain(VC.wake);
	snprintf(reg, sizeof reg, VC_DIR "/p.%d", VC.pid);
	snprintf(tmp, sizeof tmp, VC_DIR "/.p.%d.t", VC.pid);
	int ln = snprintf(line, sizeof line, "%u %lld %u", ++VC.seq, dl == VC_INF ? -1LL : (long long)dl, (unsigned)n);
	for (nfds_t i = 0; i < n && ln < (int)sizeof line - 16; i++)     /* the fds parked on: diagnostics only (VCDEBUG) */
		ln += snprintf(line + ln, sizeof line - (size_t)ln, " %d", fds[i].fd);
	line[ln++] = '\n';
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0 || write(fd, line, (size_t)ln) != ln) die("write registration");
	close(fd);
	if (rename(tmp, reg) != 0) die("rename registration");
	fd = open(VC_DIR "/bell", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) die("open bell");
	if (write(fd, "p", 1) != 1 && errno != EAGAIN) die("ring bell");   /* EAGAIN: 64 KiB of rings unread — one is enough */
	close(fd);
	struct pollfd set[VC_MAXFD + 1];
	if (n) memcpy(set, fds, n * sizeof *fds);
	set[n].fd = VC.wake;
	set[n].events = POLLIN;
	set[n].revents = 0;
	int r = __real_poll(set, n + 1, -1);
	int e = errno;
	unlink(reg);                                        /* running again: before anything else happens */
	read_now();
	if (r < 0) return -e;
	if (set[n].revents) drain(VC.wake);
	return 0;
}

int __wrap___clock_gettime64(clockid_t c, struct timespec *ts)
{
	if (!vc_on()) return __real___clock_gettime64(c, ts);
	uint64_t ms;
	switch (c) {
	case CLOCK_MONOTONIC: case CLOCK_MONOTONIC_RAW: case CLOCK_MONOTONIC_COARSE: case CLOCK_BOOTTIME: ms = VC.v; break;
	case CLOCK_REALTIME: case CLOCK_REALTIME_COARSE: ms = VC.epoch + VC.v; break;
	default: return __real___clock_gettime64(c, ts);
	}
	ts->tv_sec = (time_t)(ms / 1000u);
	ts->tv_nsec = (long)(ms % 1000u) * 1000000L;
	return 0;
}

int __wrap___nanosleep_time64(const struct timespec *req, struct timespec *rem)
{
	if (!vc_on()) return __real___nanosleep_time64(req, rem);
	if (req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec >= 1000000000L) { errno = EINVAL; return -1; }
	uint64_t dl = VC.v + ts_ms(req);
	while (VC.v < dl) {
		int p = park(dl, NULL, 0);
		if (p < 0) {
			if (rem) {
				uint64_t left = dl > VC.v ? dl - VC.v : 0;
				rem->tv_sec = (time_t)(left / 1000u);
				rem->tv_nsec = (long)(left % 1000u) * 1000000L;
			}
			errno = -p;
			return -1;
		}
	}
	return 0;
}

int __wrap_poll(struct pollfd *fds, nfds_t n, int timeout)
{
	if (!vc_on()) return __real_poll(fds, n, timeout);
	uint64_t dl = timeout < 0 ? VC_INF : VC.v + (uint64_t)timeout;
	for (;;) {
		timers_fire();
		int r = __real_poll(fds, n, 0);
		if (r != 0 || timeout == 0 || VC.v >= dl) return r;
		uint64_t w = timers_next();
		int p = park(w < dl ? w : dl, fds, n);
		if (p < 0) { errno = -p; return -1; }
	}
}

int __wrap_timerfd_create(int clk, int flags)
{
	if (!vc_on()) return __real_timerfd_create(clk, flags);
	if (clk != CLOCK_MONOTONIC && clk != CLOCK_BOOTTIME) die("timerfd on a clock this sandbox does not model");
	for (int i = 0; i < VC_TIMERS; i++) {
		if (VC.t[i].used) continue;
		int fd = eventfd(0, (flags & TFD_NONBLOCK ? EFD_NONBLOCK : 0) | (flags & TFD_CLOEXEC ? EFD_CLOEXEC : 0));
		if (fd < 0) return -1;
		VC.t[i].used = 1;
		VC.t[i].fd = fd;
		VC.t[i].armed = 0;
		return fd;
	}
	errno = EMFILE;
	return -1;
}

int __wrap___timerfd_settime64(int fd, int flags, const struct itimerspec *nv, struct itimerspec *ov)
{
	int i;
	if (!vc_on()) return __real___timerfd_settime64(fd, flags, nv, ov);
	for (i = 0; i < VC_TIMERS && !(VC.t[i].used && VC.t[i].fd == fd); i++) {}
	if (i == VC_TIMERS) return __real___timerfd_settime64(fd, flags, nv, ov);
	if (ov) {
		uint64_t left = VC.t[i].armed && VC.t[i].next > VC.v ? VC.t[i].next - VC.v : 0, per = VC.t[i].period;
		ov->it_value.tv_sec = (time_t)(left / 1000u); ov->it_value.tv_nsec = (long)(left % 1000u) * 1000000L;
		ov->it_interval.tv_sec = (time_t)(per / 1000u); ov->it_interval.tv_nsec = (long)(per % 1000u) * 1000000L;
	}
	struct pollfd q = { fd, POLLIN, 0 };                /* a settime resets the expiration count, as the kernel's does */
	uint64_t junk;
	if (__real_poll(&q, 1, 0) > 0 && read(fd, &junk, sizeof junk) < 0) die("timer eventfd reset");
	uint64_t first = ts_ms(&nv->it_value);
	VC.t[i].period = ts_ms(&nv->it_interval);
	VC.t[i].armed = first != 0;
	VC.t[i].next = flags & TFD_TIMER_ABSTIME ? first : VC.v + first;
	return 0;
}
