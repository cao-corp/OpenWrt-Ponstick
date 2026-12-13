/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sfp_io_fake.c — SANDBOX BUILD ONLY (build/mips/sfp_i2c.sbx). Routes the device seam into W472's fakedev.c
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
#include <stdlib.h>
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

/* the handover as a record line, no process (the sandbox has no config_onu) */ /*@ W922 */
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


/*@ the stats view of the device model: a file a scenario writes (W652's sbx_diff rows), absent by default */
/*@ the stats view: a scenario's planted file (vpe1_stats) exactly as planted (what that driver says: every planted view carries
 * the `loaded` line our driver always prints); nothing planted = our driver's view as far as the model knows it, the `loaded` line
 * alone (fakedev's loaded.bin, set as the driver sets it — W1298 §9). A planted view that cannot be read stays unreadable. */
static long fk_chip_lines(char *buf, u32 cap, long n);   /* the fake chip's two stats lines (below) */ /*@ TASKS #893 b */
long sio_read_vpe1_stats(char *buf, u32 cap)
{
	long n = io_read_file("/cfg/w472/state/vpe1_stats", buf, cap);
	if (n != -ENOENT) return n < 0 ? n : fk_chip_lines(buf, cap, n);
	u8 fl[2] = { 0, 0 };
	int fd = open("/cfg/w472/state/loaded.bin", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) { if (read(fd, fl, 2) < 0) fl[0] = fl[1] = 0; close(fd); }
	int k = snprintf(buf, cap, "loaded: %d %d\n", fl[0] ? 1 : 0, fl[1] ? 1 : 0);
	return k > 0 && (u32)k < cap ? fk_chip_lines(buf, cap, k) : 0;
}
long sio_read_chip_a0(u8 *buf, u32 cap) { return io_read_file("/cfg/w472/state/chip_a0", (char *)buf, cap); }   /*@ W1291 */

/*@ ------------------------------------------------------------------ THE FAKE CHIP (TASKS #893 b; the #893 wave's CONTRACT.md)
 * A file-backed 256-byte chip with the driver's behaviour as the contract states it, written by its OWN rules (nothing here comes
 * from the code under test). Files under /cfg/w472/state/ (a scenario plants them):
 *   chip_a0      the chip = the driver's copy (the census's read). A write changes it page by page, as the driver's read-back
 *                would replace the copy.
 *   chip_rw      present = the driver has the write (the proc file is 0600); absent = it has not (0400).
 *   chip_next    one line, consumed by the next write: "refused <word>" (nothing put on the bus), "failed <word> [N]" (N of the
 *                differing pages written, then the error; without N: `verify` every page but the last, `nak` and `unchanged`
 *                none, any other word the first page; `unread`: the pages go to chip_hold and chip_a0 is emptied — the module has
 *                no copy until it starts again — and its stats say `host_a0_read: no` (chip_noread) — a test's next start puts chip_hold back
 *                and removes chip_noread), "tear <N> <16 hex digits>" (the first N
 *                differing pages written, the next one left holding those 8 bytes, then the process ends: a cut inside a page's
 *                write cycle), "power <N>" (the first N differing
 *                pages written, then the process ends at once, as a power cut would leave it — the stats go back to "never", as
 *                after a reboot). No file = the write succeeds when the rules allow it.
 *   chip_stats   the two stats lines the fake keeps (chip_wp / chip_write), appended to the stats view while chip_rw is present.
 *   chip_log     one line per write call (the test reads it): what the copy was, which bytes differed, the outcome, and the
 *                journal file /etc/omci-ng/chip_a0.journal as it lay at the moment of the call (checked by the fake's own
 *                reading of the contract's format: magic, length, CRC, before == the copy, target == the image written).
 * The rules: exactly 256 bytes; a copy of 256 bytes with 03 04 at 0-1 (else no_chip — never judged by its checksums); while the
 * copy's checksums are wrong, REPAIR: the target may change any byte of 16-95; otherwise the target keeps 03 04, changes only bytes
 * 20-35 37-39 40-55 56-59 68-83 84-91 63 95 (or byte 255 alone), both checksums right, at most 10 pages of 8 — else target. */
#include "crc32/crc32.h"
#include <sys/stat.h>
#define FK "/cfg/w472/state/"

static bool fk_exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

static long fk_chip_lines(char *buf, u32 cap, long n)
{
	/* looked at once per process: a scenario plants chip_rw before the run, and the idle rows price every syscall of a pass
	 * (sbx_diff chk_idle) — the real driver's view costs no extra call for these lines */
	static int rw = -1;
	if (rw < 0) rw = fk_exists(FK "chip_rw");
	if (!rw) return n;
	char t[256];
	long k = io_read_file(FK "chip_stats", t, sizeof t);
	if (k <= 0) k = snprintf(t, sizeof t, "chip_wp: on\nchip_write: never - pages 0 polls 0 retries 0 lost 0 away 0 at_us 0\n");
	if (fk_exists(FK "chip_noread"))                              /* no read-back: the driver's census says it holds no copy */
		k += snprintf(t + k, sizeof t - (size_t)k, "host_a0_read: no\n");
	if (n + k + 1 > (long)cap) return n;
	if (n && buf[n - 1] != '\n') buf[n++] = '\n';
	memcpy(buf + n, t, (size_t)k);
	buf[n + k] = 0;
	return n + k;
}

static bool fk_allowed(u32 i)
{
	return (i >= 20 && i <= 35) || (i >= 37 && i <= 39) || (i >= 40 && i <= 55) || (i >= 56 && i <= 59) ||
	       (i >= 68 && i <= 83) || (i >= 84 && i <= 91) || i == 63 || i == 95;
}
static u8 fk_sum(const u8 *b, u32 from, u32 to) { u8 s = 0; for (u32 i = from; i <= to; i++) s = (u8)(s + b[i]); return s; }

static int fk_errno(const char *w)
{
	if (!strcmp(w, "target")) return EINVAL;
	if (!strcmp(w, "no_chip")) return ENODEV;
	if (!strcmp(w, "second_device")) return ENXIO;
	if (!strcmp(w, "engine") || !strcmp(w, "router_unlocked") || !strcmp(w, "in_progress")) return EBUSY;
	if (!strcmp(w, "bus_busy")) return EAGAIN;
	return EIO;                                       /* wp_control, not_ready, nak, unchanged, verify — and any other word */
}

static void fk_put(const char *path, const char *text, bool append)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | (append ? O_APPEND : O_TRUNC), 0644);
	if (fd < 0) return;
	if (io_write_all(fd, text, strlen(text)) >= 0) fsync(fd);
	close(fd);
}
static void fk_stats(const char *state, const char *reason, u32 pages)
{
	char t[200];
	snprintf(t, sizeof t, "chip_wp: on\nchip_write: %s %s pages %u polls %u retries 0 lost 0 away 0 at_us %llu\n", state, reason,
		 pages, pages * 3u, !strcmp(state, "never") ? 0ull : (unsigned long long)mono_ms() * 1000ull);
	fk_put(FK "chip_stats", t, false);
}
static void fk_store_to(const char *path, const u8 *chip)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) return;
	if (io_write_all(fd, chip, 256) >= 0) fsync(fd);
	close(fd);
}
/* the journal as the contract describes it, read by the fake itself: absent · bad · whole,b=<copy|other>,t=<img|copy|other>
 * (b: its image before against the chip now; t: its target against the image being written, else against the chip now) */
static void fk_store(const u8 *chip) { fk_store_to(FK "chip_a0", chip); }
static const char *fk_journal(const u8 *copy, const u8 *target)
{
	static char out[40];
	u8 j[600];
	long n = io_read_file("/etc/omci-ng/chip_a0.journal", (char *)j, sizeof j);
	if (n == -ENOENT) return "absent";
	if (n != 524 || memcmp(j, "SFPCJRN1", 8)) return "bad";
	u32 crc = (u32)j[520] << 24 | (u32)j[521] << 16 | (u32)j[522] << 8 | j[523];
	if (crc != crc32_ieee(0, j, 520)) return "bad";
	snprintf(out, sizeof out, "whole,b=%s,t=%s", !memcmp(j + 8, copy, 256) ? "copy" : "other",
		 !memcmp(j + 264, target, 256) ? "img" : !memcmp(j + 264, copy, 256) ? "copy" : "other");
	return out;
}

long sio_write_chip_a0(const u8 *img, u32 len)
{
	u8 copy[257], t[256];
	char next[64] = "", lg[1400], w1[16] = "", w2[24] = "", w3[24] = "";
	const char *state = "ok", *reason = "-", *jr;
	u32 pages = 0, diffp[32], nd = 0;
	int k = 0, rc;
	if (!fk_exists(FK "chip_rw")) return -EACCES;                /* a driver without the write: the file is 0400 */
	long cn = io_read_file(FK "chip_a0", (char *)copy, sizeof copy);
	long nn = io_read_file(FK "chip_next", next, sizeof next);
	if (nn > 0) unlink(FK "chip_next");
	sscanf(next, "%15s %23s %23s", w1, w2, w3);
	memset(t, 0, sizeof t);
	memcpy(t, img, len < 256 ? len : 256);
	jr = cn == 256 ? fk_journal(copy, t) : "no-copy";
	k = snprintf(lg, sizeof lg, "write len=%u journal=%s diff=", len, jr);
	if (len != 256) { state = "refused"; reason = "target"; goto out; }
	if (cn != 256 || copy[0] != 0x03 || copy[1] != 0x04) { state = "refused"; reason = "no_chip"; goto out; }
	bool only255 = true, any = false, bad = t[0] != 0x03 || t[1] != 0x04;
	for (u32 i = 0; i < 256; i++) {
		if (t[i] == copy[i]) continue;
		any = true;
		if (i != 255) only255 = false;
		if (k < (int)sizeof lg - 8) k += snprintf(lg + k, sizeof lg - (size_t)k, "%u,", i);
		if (!nd || diffp[nd - 1] != i / 8) diffp[nd++] = i / 8;
	}
	if (!any) k += snprintf(lg + k, sizeof lg - (size_t)k, "none");
	/* REPAIR (the contract's amendment 2 A): while the COPY's own checksums are wrong, any byte of 16-95 may change */
	bool repair = copy[63] != fk_sum(copy, 0, 62) || copy[95] != fk_sum(copy, 64, 94);
	if (!(only255 && any)) {
		for (u32 i = 0; i < 256; i++) if (t[i] != copy[i] && !(repair ? i >= 16 && i <= 95 : fk_allowed(i))) bad = true;
		if (t[63] != fk_sum(t, 0, 62) || t[95] != fk_sum(t, 64, 94)) bad = true;
	}
	if (nd > 10) bad = true;
	if (!strcmp(w1, "refused")) { state = "refused"; reason = w2; goto out; }
	if (bad) { state = "refused"; reason = "target"; goto out; }
	if (!any) goto out;                                           /* equal: success, no transaction */
	if (!strcmp(w1, "power")) {
		u32 np = (u32)strtoul(w2, NULL, 10);
		for (u32 p = 0; p < np && p < nd; p++) memcpy(copy + diffp[p] * 8, t + diffp[p] * 8, 8);
		fk_store(copy);
		snprintf(lg + k, sizeof lg - (size_t)k, " pages=%u outcome=power %u\n", nd, np);
		fk_put(FK "chip_log", lg, true);
		fk_stats("never", "-", 0);                               /* a reboot starts the driver afresh */
		_exit(137);                                              /* the power cut: nothing after this runs */
	}
	if (!strcmp(w1, "tear")) {                                  /* a cut INSIDE the next page's write cycle */
		u32 np = (u32)strtoul(w2, NULL, 10);
		for (u32 p = 0; p < np && p < nd; p++) memcpy(copy + diffp[p] * 8, t + diffp[p] * 8, 8);
		if (np < nd)
			for (u32 b = 0; b < 8 && w3[2 * b] && w3[2 * b + 1]; b++) {
				char hx[3] = { w3[2 * b], w3[2 * b + 1], 0 };
				copy[diffp[np] * 8 + b] = (u8)strtoul(hx, NULL, 16);
			}
		fk_store(copy);
		snprintf(lg + k, sizeof lg - (size_t)k, " pages=%u outcome=tear %u\n", nd, np);
		fk_put(FK "chip_log", lg, true);
		fk_stats("never", "-", 0);
		_exit(137);
	}
	if (!strcmp(w1, "failed")) {
		/* pages written before the failure: the third word, else verify every page but the last, nak and unchanged none (the
		 * chip refused, or took the bytes and kept what it held), the others the first page */
		u32 np = w3[0] ? (u32)strtoul(w3, NULL, 10) : !strcmp(w2, "verify") ? nd - 1 :
			 !strcmp(w2, "nak") || !strcmp(w2, "unchanged") ? 0 : 1;
		for (u32 p = 0; p < np && p < nd; p++) memcpy(copy + diffp[p] * 8, t + diffp[p] * 8, 8);
		if (!strcmp(w2, "unread")) {                             /* no read-back: the module has NO copy until it starts again */
			fk_store_to(FK "chip_hold", copy);                   /* the chip as it is (a test's next start puts it back) */
			fk_put(FK "chip_noread", "1\n", false);              /* `host_a0_read: no` until the module starts again */
			int fd = open(FK "chip_a0", O_WRONLY | O_TRUNC | O_CLOEXEC);
			if (fd >= 0) close(fd);
		} else fk_store(copy);
		state = "failed";
		reason = w2;
		pages = np;
		goto out;
	}
	fk_store(t);
	pages = nd;
out:
	rc = !strcmp(state, "ok") ? 256 : -fk_errno(reason);
	snprintf(lg + k, sizeof lg - (size_t)k, " pages=%u outcome=%s %s\n", nd, state, reason);
	fk_put(FK "chip_log", lg, true);
	fk_stats(state, reason, pages);
	return rc;
}

int sio_chip_a0_writable(void) { return fk_exists(FK "chip_rw") ? 1 : 0; }

int sio_write_file(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	long r = io_write_all(fd, text, strlen(text));
	close(fd);
	return r < 0 ? (int)r : 0;
}
