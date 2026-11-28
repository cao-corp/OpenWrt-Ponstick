/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_io_fake.c — SANDBOX BUILD ONLY (build/mips/sfp_i2c.sbx). Routes the device seam into W472's fakedev.c
 * (port_scoping/omci_utils/sandbox_w472/fakedev.c, linked into the .sbx UNCHANGED): the stock ELF reaches that
 * device model through its libc symbols (open/ioctl/select/kill interposed as a DT_NEEDED), ours through this
 * adapter — so both binaries are measured on ONE model of our mod_sfp_i2c ABI, the same canned optic/onu replies
 * and the same kill(1, …) block. Differences to keep in mind when reading a diff:
 *   · poll -> select: device fds go to fakedev's select (which sleeps <= 1 s when nothing is ready), other fds
 *     (the signal self-pipe) are polled for real, before and after;
 *   · fakedev logs every select, and fd numbers differ between the two binaries — the differential normalises
 *     both (test/sbx_diff.py).
 * Never link this into the shipped binary (tool.mk builds it only into sfp_i2c.sbx; check-sfp_i2c asserts it). */
#include "sfp_io.h"

#include <errno.h>
#include "io/io.h"
#include "mono/mono.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
/* fakedev.c's entry points carry the libc names (it is an LD_PRELOAD shim for the stock ELF); its object is linked into the .sbx
 * with those renamed to fdv_* (tool.mk objcopy --redefine-sym), so it never shadows musl's for the rest of the program, and it sets
 * errno through musl's __errno_location like any libc caller. */
int fdv_open(const char *path, int flags, int mode);
int fdv_close(int fd);
int fdv_ioctl(int fd, unsigned long req, void *arg);
int fdv_kill(int pid, int sig);
struct tv { long s, us; };
int fdv_select(int nfds, u32 *rd, u32 *wr, u32 *ex, struct tv *to);
#define g_errno errno

#define MAXDEV 16
static int devfd[MAXDEV];
static u32 ndev;
static bool is_dev(int fd) { for (u32 i = 0; i < ndev; i++) if (devfd[i] == fd) return true; return false; }

int sio_open(const char *path)
{
	int fd = fdv_open(path, 2 /* O_RDWR */, 0644);
	if (fd < 0) return -g_errno;
	if (ndev < MAXDEV) devfd[ndev++] = fd;
	return fd;
}
int sio_close(int fd)
{
	for (u32 i = 0; i < ndev; i++) if (devfd[i] == fd) { devfd[i] = devfd[--ndev]; break; }
	return fdv_close(fd) < 0 ? -g_errno : 0;
}
int sio_ioctl(int fd, u32 req, void *arg) { return fdv_ioctl(fd, req, arg) < 0 ? -g_errno : 0; }
/* the reboot request as stock makes it (kill(1, SIGTERM)): fakedev logs it and BLOCKS it, so stock and ours compare as one
 * request; the production sequence (omng_reboot_start) is tested by `make test-reboot` */
int sio_reboot(const char *why) { (void)why; return fdv_kill(1, SIGTERM) < 0 ? -g_errno : 0; }

int sio_poll(struct pollfd *fds, u32 n, int timeout_ms)
{
	struct pollfd other[8];
	u32 no = 0, rd[8] = { 0 };
	int maxfd = -1, ready = 0;
	for (u32 i = 0; i < n; i++) {
		fds[i].revents = 0;
		if (is_dev(fds[i].fd)) {
			if (fds[i].events & POLLIN) { rd[fds[i].fd >> 5] |= 1u << (fds[i].fd & 31); if (fds[i].fd > maxfd) maxfd = fds[i].fd; }
		} else if (no < 8) other[no++] = fds[i];
	}
	int r = 0;                                   /* the non-device fds are polled ONCE, after the select: a pending
	                                                * signal still ends fakedev's <= 1 s sleep (EINTR), and one real
	                                                * poll per wait is what the production build issues too */
	struct tv to = { 0, 0 };
	if (timeout_ms != 0) { to.s = timeout_ms < 0 ? 1 : timeout_ms / 1000; to.us = timeout_ms < 0 ? 0 : (timeout_ms % 1000) * 1000; }
	if (maxfd >= 0) {
		int s = fdv_select(maxfd + 1, rd, 0, 0, &to);
		if (s < 0) { rd[0] = rd[1] = 0; if (g_errno != EINTR) return -g_errno; }
	} else if (r == 0 && timeout_ms != 0) {
		r = poll(other, no, timeout_ms);
		if (r < 0) return -errno;
	}
	if (no && r == 0 && (r = poll(other, no, 0)) < 0) r = -errno;
	for (u32 i = 0, k = 0; i < n; i++) {
		if (is_dev(fds[i].fd)) {
			if (rd[fds[i].fd >> 5] >> (fds[i].fd & 31) & 1) { fds[i].revents = POLLIN; ready++; }
		} else if (k < no) {
			fds[i].revents = other[k++].revents;
			if (fds[i].revents) ready++;
		}
	}
	return ready;
}

/* W922: the handover as a record line, no process (the sandbox has no config_onu) */
int sio_handover(const char *fields, int wait_ms)
{
	(void)wait_ms;
	int fd = open("/var/run/omci-ng/sfp_i2c.handover", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd < 0) return -errno;
	long r = io_write_all(fd, fields, strlen(fields));
	if (r >= 0) r = io_write_all(fd, "\n", 1);
	close(fd);
	return r < 0 ? (int)r : 0;
}

void sio_reap(void) {}   /* no process is started here */


/* the stats view of the device model: a file a scenario writes (W652's sbx_diff rows), absent by default */
/* the stats view: a scenario's planted file (vpe1_stats) exactly as planted (what that driver says: every planted view carries
 * the `loaded` line our driver always prints); nothing planted = our driver's view as far as the model knows it, the `loaded` line
 * alone (fakedev's loaded.bin, set as the driver sets it — W1298 §9). A planted view that cannot be read stays unreadable. */
long sio_read_vpe1_stats(char *buf, u32 cap)
{
	long n = io_read_file("/cfg/w472/state/vpe1_stats", buf, cap);
	if (n != -ENOENT) return n;
	u8 fl[2] = { 0, 0 };
	int fd = open("/cfg/w472/state/loaded.bin", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) { if (read(fd, fl, 2) < 0) fl[0] = fl[1] = 0; close(fd); }
	int k = snprintf(buf, cap, "loaded: %d %d\n", fl[0] ? 1 : 0, fl[1] ? 1 : 0);
	return k > 0 && (u32)k < cap ? k : 0;
}
long sio_read_chip_a0(u8 *buf, u32 cap) { return io_read_file("/cfg/w472/state/chip_a0", (char *)buf, cap); }   /* W1291 */

int sio_write_file(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	long r = io_write_all(fd, text, strlen(text));
	close(fd);
	return r < 0 ? (int)r : 0;
}
