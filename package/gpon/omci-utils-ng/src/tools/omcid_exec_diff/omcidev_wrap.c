/* SPDX-License-Identifier: GPL-2.0-only */
/* omcidev_wrap.c - TEST ONLY: the fake GPON device for OUR omcid in the fidelity harness (TASKS #375 phase 2).
 *
 * OUR omcid is a STATIC musl program whose device I/O goes through the rt runtime's raw wrappers, so the DT_NEEDED
 * injection that reaches stock2's omcid (omcidev.c) cannot reach it. This file is linked into a SECOND build of the
 * daemon (tools/omcid_exec_diff/xdiff.mk: the same sources and flags as build/mips/omcid + this file) with
 *
 *   -Wl,--wrap=open     record which fd is /dev/onu0, /dev/optic0, /dev/sfp_eeprom* (core_fd_opened)
 *   -Wl,--wrap=close    forget it
 *   -Wl,--wrap=ioctl    a GPON fd -> core_ioctl (THE DRIVER MODEL, omcidev_core.h - the same code stock2's omcid
 *                          meets through omcidev.c); any other fd (the ifreq socket ioctls of omcid_sys_uni.c) -> the
 *                          real ioctl
 *   -Wl,--wrap=io_poll_one a single-fd wait: an onu fd is readable ONLY while its FIFO holds a released frame
 *                          (core_fd_readable), an optic/sfp fd never; any other fd -> the real io_poll_one
 *   -Wl,--wrap=poll     the daemon loop's wait (omcid_main.c: poll on the onu event fd, the optic event fd and the
 *                          MCC's "exc" socket, 2026-10-14): the GPON fds answered as above, the other fds by the real
 *                          poll in <= 20 ms slices until the caller's timeout (the select() front of omcidev.c does the
 *                          same for stock2); a set without a GPON fd -> the real poll unchanged
 *
 * These four are every device syscall of the daemon (DATA, 2026-10-14, re-aimed at musl's names W833: `grep -n "open\|ioctl\|poll\|socket"
 * src/omcid/` - dev_ctl/open_pair in omcid_api.c, the poll in omcid_main.c; omcid_sys_uni.c's ioctl is on a
 * socket; the SFP EEPROM hook of omcid_equip.h is not installed in the daemon). A new device path added to the daemon
 * must be added here (the runner's startup check prints every fd ours opened).
 *
 * MEMORY: the driver reads a 12-byte exchange header {s32 error; u32 length; void *p_data} at arg and copies payloads
 * through p_data. Whatever OUR daemon passes is interpreted that way - so a daemon that passes its payload where the
 * header belongs hands the model arbitrary words as length and pointer, exactly as it would hand the 7.5.1 driver. Every
 * user-memory access therefore goes through a pipe (write() from the address = copy_from_user, read() into it =
 * copy_to_user): an unmapped address is -EFAULT from the kernel/qemu instead of a crash of the harness, and the arm
 * records FAULT - the driver itself ignores the result of its copies (omcidev_core.h). INFERENCE: the real __copy_user
 * copies up to the faulting byte; here a faulting copy copies nothing.
 */
#include "base/base.h"
#include "str/str.h"
#include "mono/mono.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>

static int g_pipe[2] = { -1, -1 };
static unsigned char g_drain[4096];

static int pipe_ready(void)
{
	if (g_pipe[0] >= 0) return 0;
	return pipe2(g_pipe, O_CLOEXEC) < 0 ? -1 : 0;
}

/* user -> kernel: dst is ours (always valid), src is the daemon's address */
static int ucopy_in(void *dst, const void *src, unsigned int n)
{
	if (!n) return 0;
	if (pipe_ready() < 0) return -14;
	long w = write(g_pipe[1], src, n);
	if (w < 0) w = -errno;       /* EFAULT when src is not readable */
	if (w != (long)n) { if (w > 0) read(g_pipe[0], g_drain, (size_t)w); return -14; }
	return read(g_pipe[0], dst, n) == (long)n ? 0 : -14;
}

/* kernel -> user: src is ours, dst is the daemon's address */
static int ucopy_out(void *dst, const void *src, unsigned int n)
{
	if (!n) return 0;
	if (pipe_ready() < 0) return -14;
	if (write(g_pipe[1], src, n) != (long)n) return -14;
	long r = read(g_pipe[0], dst, n);
	if (r < 0) r = -errno;        /* EFAULT when dst is not writable: the bytes stay in the pipe */
	if (r == (long)n) return 0;
	unsigned int left = r > 0 ? n - (unsigned int)r : n;
	while (left) {
		long d = read(g_pipe[0], g_drain, left < sizeof g_drain ? left : sizeof g_drain);
		if (d < 0) d = -errno;
		if (d <= 0) break;
		left -= (unsigned int)d;
	}
	return -14;
}

#define UCOPY_IN(kdst, usrc, n) ucopy_in((kdst), (usrc), (n))
#define UCOPY_OUT(udst, ksrc, n) ucopy_out((udst), (ksrc), (n))
#include "omcidev_core.h"
#include "../../tests/wrap_musl.h"            /* the fakes below wrap musl's functions (TASKS #608 (2), W833) */

/* the runner refuses an --ours ELF without this string (an uninstrumented daemon would talk to regular files) */
static const char omcidev_wrap_marker[] = "omcidev_wrap: TASKS #375 phase-2 instrumented omcid";
static int g_marked;

int __real_io_poll_one(int fd, short events, u64 deadline_ms);
int __wrap_io_poll_one(int fd, short events, u64 deadline_ms);

static int fake_open(const char *path, int flags, int mode)
{
	int fd;
	fd = WM_REAL_OPEN(path, flags, mode);
	if (fd >= 0) {
		if (core_dev_of_path(path) && !__atomic_exchange_n(&g_marked, 1, __ATOMIC_RELAXED)) {
			char rec[160]; int rn = 0;     /* provenance: which front wrote this log (and keeps the marker linked) */
			appu(rec, &rn, sizeof rec, next_seq()); app(rec, &rn, sizeof rec, " BACKEND ");
			app(rec, &rn, sizeof rec, omcidev_wrap_marker); app(rec, &rn, sizeof rec, "\n");
			writeall("/out/ioctl.log", rec, rn);
		}
		core_fd_opened(fd, path, (flags & O_NONBLOCK) != 0);
	}
	return fd;
}

static int fake_close(int fd)
{
	core_fd_closed(fd);
	return WM_REAL_CLOSE(fd);
}

/* THE EXPECTED-DIFFERENCE LEDGER'S MUTANTS (phase 3, --ours-mutant; never present unless the runner writes
 * /fix/ours_mutant): a deliberate change of OUR daemon's driver traffic that the ledgered comparison must still FAIL on.
 *   testmode         before ours's first onu call, issue FIO_ONU_TEST_MODE_SET "omci_download_enable=1" — since TASKS
 *                    #622 ours issues stock2's row itself, so this is a SECOND, out-of-place call: a NEW difference
 *   drop:<hex req>   the first call with that request id never reaches the model and is not logged (answered rc 0,
 *                    the header untouched): a NEW difference */
static int g_mut_read, g_mut_kind, g_mut_done;
static u32 g_mut_req;

static void mutant_load(void)
{
	char b[64];
	sl n = rd("/fix/ours_mutant", b, (int)sizeof b - 1);
	g_mut_read = 1;
	if (n <= 0) return;
	b[n] = 0;
	if (b[0] == 't') { g_mut_kind = 1; return; }
	if (b[0] == 'd' && n > 5) {
		u32 v = 0;
		for (int i = 5; i < n; i++) {
			char c = b[i];
			int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
			if (c == 'x' || c == 'X') { v = 0; continue; }
			if (d < 0) break;
			v = v << 4 | (u32)d;
		}
		g_mut_kind = 2;
		g_mut_req = v;
	}
}

static int fake_ioctl(int fd, u32 req, void *arg)
{
	if (!core_dev(fd))
		return WM_REAL_IOCTL(fd, req, arg);
	if (!g_mut_read)
		mutant_load();
	if (g_mut_kind == 1 && !__atomic_exchange_n(&g_mut_done, 1, __ATOMIC_RELAXED) && core_dev(fd) == DEV_ONU) {
		static char tm[32] = "omci_download_enable=1";
		struct { s32 error; u32 length; void *p; } h = { 0, sizeof tm, tm };
		core_ioctl(fd, 0x8020010bu, &h);
	}
	if (g_mut_kind == 2 && req == g_mut_req && !__atomic_exchange_n(&g_mut_done, 1, __ATOMIC_RELAXED))
		return 0;
	return core_ioctl(fd, req, arg);           /* rt convention: 0 or -errno, as the kernel's */
}

int __wrap_io_poll_one(int fd, short events, u64 deadline_ms)
{
	int dev = core_dev(fd);
	if (!dev)
		return __real_io_poll_one(fd, events, deadline_ms);
	{
		char desc[48], tb[32]; int dn = 0, tn = 0;
		appu(desc, &dn, sizeof desc, (u32)fd); app(desc, &dn, sizeof desc, ":"); app(desc, &dn, sizeof desc, dev_names[dev]);
		if (!(events & POLLIN)) app(desc, &dn, sizeof desc, "(not-read)");
		if (deadline_ms == ~(u64)0) app(tb, &tn, sizeof tb, "inf");
		else { appu(tb, &tn, sizeof tb, (u32)(deadline_ms / 1000u)); app(tb, &tn, sizeof tb, "(deadline-ms)"); }
		core_log_wait(desc, tb);
	}
	for (;;) {
		if ((events & POLLIN) && core_fd_readable(fd))
			return POLLIN;
		if (deadline_ms != ~(u64)0 && mono_ms() >= deadline_ms)
			return 0;
		sleep_ms(20);
	}
}

static int fake_poll(struct pollfd *fds, u32 n, int timeout_ms)
{
	struct pollfd other[16];   /* the daemon loop's set: 5 + the image stream's listener and readers (omcid_main.c, W1451 FWC) */
	u32 no = 0, ndev = 0;
	u64 deadline = timeout_ms < 0 ? ~(u64)0 : mono_ms() + (u64)timeout_ms;
	char desc[96]; int dn = 0;
	for (u32 i = 0; i < n; i++) {
		if (core_dev(fds[i].fd)) {
			if (dn) app(desc, &dn, sizeof desc, ",");
			appu(desc, &dn, sizeof desc, (u32)fds[i].fd); app(desc, &dn, sizeof desc, ":");
			app(desc, &dn, sizeof desc, dev_names[core_dev(fds[i].fd)]);
			ndev++;
		} else if (no < sizeof other / sizeof other[0]) {
			other[no++] = fds[i];
		}
	}
	if (!ndev || n > sizeof other / sizeof other[0])
		return WM_REAL_POLL(fds, n, timeout_ms);
	{
		char tb[32]; int tn = 0;
		if (timeout_ms < 0) app(tb, &tn, sizeof tb, "inf");
		else { appu(tb, &tn, sizeof tb, (u32)timeout_ms); app(tb, &tn, sizeof tb, "(ms)"); }
		core_log_wait(desc, tb);
	}
	for (;;) {
		int ready = 0, r;
		u32 k = 0;
		u64 now;
		int slice;
		for (u32 i = 0; i < n; i++) {
			fds[i].revents = 0;
			if (core_dev(fds[i].fd) && (fds[i].events & POLLIN) && core_fd_readable(fds[i].fd)) {
				fds[i].revents = POLLIN;
				ready++;
			}
		}
		now = mono_ms();
		{
			u64 rem = deadline == ~(u64)0 ? 20u : (deadline > now ? deadline - now : 0u);
			slice = ready ? 0 : (int)(rem > 20u ? 20u : rem);
		}
		for (u32 i = 0; i < no; i++)
			other[i].revents = 0;
		r = no ? WM_REAL_POLL(other, no, slice) : 0;
		if (r < 0 && r != -EINTR)
			return r;
		if (!no && slice > 0)
			sleep_ms((u32)slice);
		for (u32 i = 0; i < n; i++) {
			if (core_dev(fds[i].fd))
				continue;
			fds[i].revents = other[k++].revents;
			if (fds[i].revents)
				ready++;
		}
		if (ready)
			return ready;
		if (deadline != ~(u64)0 && mono_ms() >= deadline)
			return 0;
	}
}

/* TASKS #632 N2.0 (DESIGN_N2_POLICY_STAGE.md §3.1 item 3): -Wl,--wrap=omcid_cli_request (xdiff.mk) — every
 * command-pipe request OUR omcid serves, and its reply, appended to /out/cli.log as two records sharing the driver log's seq
 * counter (so a request's ioctls in /out/ioctl.log fall between its REQ and REP seq):
 *     <seq> CLI REQ <len> <request hex>\n      <seq> CLI REP <len> <reply hex>\n
 * Hex, so a request or reply holding a newline or any byte stays one line. The call itself is unchanged. The one caller is the
 * ubus method `cli` (omcid_ubusapi.c m_cli; until W914 omcid_sys_cli.c, the FIFO pipe server); the other API methods call the
 * typed cores, never this function, and are not logged here. */
struct omci_ctx;
struct mib;
void __real_omcid_cli_request(struct omci_ctx *ctx, struct mib *mib, char *req, u32 len, strbuf *out);
void __wrap_omcid_cli_request(struct omci_ctx *ctx, struct mib *mib, char *req, u32 len, strbuf *out);

static void cli_rec(const char *what, const char *b, u32 n)
{
	static char rec[2 * 65536 + 64];      /* hex of up to 64 KiB; a longer reply is cut here (its len field says so) */
	static const char hx[] = "0123456789abcdef";
	int rn = 0;
	u32 k;
	appu(rec, &rn, 64, next_seq());
	app(rec, &rn, 64, " CLI ");
	app(rec, &rn, 64, what);
	app(rec, &rn, 64, " ");
	appu(rec, &rn, 64, n);
	app(rec, &rn, 64, " ");
	for (k = 0; k < n && rn + 3 < (int)sizeof rec; k++) {
		rec[rn++] = hx[(unsigned char)b[k] >> 4];
		rec[rn++] = hx[(unsigned char)b[k] & 15];
	}
	rec[rn++] = '\n';
	writeall("/out/cli.log", rec, rn);
}

void __wrap_omcid_cli_request(struct omci_ctx *ctx, struct mib *mib, char *req, u32 len, strbuf *out)
{
	u32 from = out ? out->len : 0;
	cli_rec("REQ", req, len);
	__real_omcid_cli_request(ctx, mib, req, len, out);
	if (out)
		cli_rec("REP", out->buf + from, out->len - from);
}

WM_WRAP_IOCTL(fake_ioctl)
WM_WRAP_OPEN(fake_open)
WM_WRAP_CLOSE(fake_close)
WM_WRAP_POLL(fake_poll)
