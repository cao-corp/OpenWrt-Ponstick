/* SPDX-License-Identifier: GPL-2.0-only */
/* gexdump_sim.c — TEST ONLY (never shipped): the OURS side of omci-utils-ng/tools/vendor_exec_diff's gexdump
 * controls. gexdump_cli_test = gexdump.o + this file, linked with
 * -Wl,--wrap=ioctl (fake the GPON device: record + answer, byte-identical to gexdump_shim.c)
 * -Wl,--wrap=gx_socket_open,--wrap=gx_if_flags,--wrap=gx_if_setflags,--wrap=gx_if_index,--wrap=gx_if_bind,
 * -Wl,--wrap=gx_capture_wait,--wrap=gx_capture_recv,--wrap=gx_capture_send,--wrap=gx_system,
 * -Wl,--wrap=gx_time_now,--wrap=gx_localtime (fake the AF_PACKET layer + clock)
 * so every byte of gexdump.c above those seams (option parse, capability, the ex_cfg apply/restore ioctl stream,
 * the exception-header decode, the robust restore + signal handler) is the SHIPPED applet code, and only the
 * driver call + the network/clock are faked. It reads the SAME /fix files and hardcodes the SAME clock constants
 * as gexdump_shim.c (the vendor side), so both sides agree.
 *
 * The GPON record line (axis 1 "primary", /out/ioctl.log) mirrors gexdump_shim.c / fakedev.c exactly:
 * "<seq> onu req=0x<hex> size=<n> len=<x.length>[ in=<hex>]\n" (per-byte %x, no zero-pad, <=512 bytes)
 */ /*@ TASKS #589, W761 §11.2 */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "../../tests/wrap_musl.h"            /*@ the fakes below wrap musl's functions (TASKS #608 (2), W833) */

#define IOC_SIZE(r)  (((r) >> 16) & 0x1fffu)
#define IOC_ISWRITE(r) ((((r) >> 29) & 4u) != 0u)

/*@ MUST match gexdump_shim.c: 2022-03-21 15:23:21 UTC and its tm. */
#define GX_FAKE_SEC 1647876201L
static const int GX_TM[9] = { 21, 23, 15, 21, 2, 122, 1, 79, 0 };

#define IFF_UP 1
#define IFF_RUNNING 0x40


static u32 g_seq;

static void append(const char *path, const char *s, u32 n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) { io_write_all(fd, s, n); close(fd); }
}

/* --- the GPON device (gexdump uses only typed _IOR/_IOW/_IOWR ioctls; no CLI arm) --- */
static int fake_ioctl(int fd, u32 req, void *arg)
{
	struct gpon_exchange *x = arg;
	strbuf sb;
	char rec[1200];
	u32 size = IOC_SIZE(req);

	if (size == 0)
		return WM_REAL_IOCTL(fd, req, arg);    /* not one of ours (no typed size): pass through */

	u32 seq = g_seq++;
	char *p = x->p_data;

	sb_init(&sb, rec, sizeof rec);
	sb_printf(&sb, "%u onu req=0x%x size=%u len=%u", seq, req, size, x->length);
	if (IOC_ISWRITE(req) && p) {
		/* _IOW (dir==4): record the whole payload; _IOWR GET (dir==6): only the 4-byte index (the rest are
		 * driver-written output fields, uninitialised on input). Mirrors gexdump_shim.c. */
		u32 lim = (((req >> 29) & 7u) == 6u) ? 4 : size;
		if (x->length && x->length < lim) lim = x->length;
		if (lim > 512) lim = 512;
		sb_puts(&sb, " in=");
		for (u32 i = 0; i < lim; i++)
			sb_printf(&sb, "%02x", (unsigned char)p[i]);
	}
	sb_putc(&sb, '\n');
	append("/out/ioctl.log", sb.buf, sb.len);

	if (p && size) {
		char path[160], buf[4096];
		sb_init(&sb, path, sizeof path);
		sb_printf(&sb, "/fix/ior/%x.bin", req);
		long n = io_read_file(path, buf, sizeof buf);
		if (n < 0) n = 0;
		for (u32 i = 0; i < size; i++)
			p[i] = (i < (u32)n) ? buf[i] : 0;
	}
	{
		char path[160], fb[32];
		sb_init(&sb, path, sizeof path);
		sb_printf(&sb, "/fix/force/%x", req);
		long n = io_read_file(path, fb, sizeof fb - 1);
		if (n > 0) {
			fb[n] = 0;
			int i = 0, neg = 0;
			long e = 0;
			if (fb[0] == '-') { neg = 1; i = 1; }
			while (fb[i] >= '0' && fb[i] <= '9') e = e * 10 + (fb[i++] - '0');
			x->error = (s32)(neg ? -e : e);
			return 0;
		}
	}
	x->error = 0;
	return 0;
}

/* --- the AF_PACKET layer + clock: DEFINE the gx_* seams (gexdump.c omits them under -DGX_TEST_SEAMS, so these
 *     bind as a cross-object reference). Match gexdump_shim.c byte-for-byte. Prototypes mirror gexdump.c. --- */
int  gx_socket_open(void);
int  gx_if_flags(int sfd, const char *ifname, int *flags);
int  gx_if_setflags(int sfd, const char *ifname, int flags);
int  gx_if_index(int sfd, const char *ifname, int *idx);
int  gx_if_bind(int sfd, int ifindex);
long gx_capture_wait(int sfd);
long gx_capture_recv(int sfd, void *buf, u32 cap);
long gx_capture_send(int sfd, const void *buf, u32 n);
int  gx_system(const char *cmd);
long gx_time_now(void);
void gx_localtime(long t, int tm[9]);

int  gx_socket_open(void) { return open("/dev/null", O_RDONLY | O_CLOEXEC); }
/* dbg's state, modelled (ours-only cases): UP|RUNNING unless /fix/dbg_down exists; `ifconfig dbg up` (gx_system)
 * brings it up; every flags write is recorded as the last state in /dbg_flags (decimal; outside /out and /tmp, so the vendor-compared files axis is unchanged) */ /*@ W855 */
static int g_dbg = -1;
static void dbg_init(void)
{
	char b[4];
	if (g_dbg < 0) g_dbg = io_read_file("/fix/dbg_down", b, sizeof b) >= 0 ? 0 : (IFF_UP | IFF_RUNNING);
}
int  gx_if_flags(int sfd, const char *ifname, int *flags) { (void)sfd; (void)ifname; dbg_init(); *flags = g_dbg; return 0; }
int  gx_if_setflags(int sfd, const char *ifname, int flags)
{
	char b[24];
	int n;
	(void)sfd; (void)ifname;
	g_dbg = flags;
	n = snprintf(b, sizeof b, "%d\n", flags);
	io_replace_file("/dbg_flags", b, (size_t)n, 0644);
	return 0;
}
int  gx_if_index(int sfd, const char *ifname, int *idx) { (void)sfd; (void)ifname; *idx = 1; return 0; }
int  gx_if_bind(int sfd, int ifindex) { (void)sfd; (void)ifindex; return 0; }

long gx_capture_wait(int sfd)
{
	(void)sfd;
	char b[8]; long k = io_read_file("/fix/select", b, sizeof b - 1);
	if (k > 0 && b[0] == '1') return 1;
	return 0;
}
long gx_capture_recv(int sfd, void *buf, u32 cap)
{
	(void)sfd;
	char tmp[2048]; long k = io_read_file("/fix/pkt.bin", tmp, sizeof tmp);
	if (k < 0) k = 0;
	if ((u32)k > cap) k = cap;
	memcpy(buf, tmp, (u32)k);
	return k;
}
long gx_capture_send(int sfd, const void *buf, u32 n) { (void)sfd; (void)buf; return (long)n; }
int  gx_system(const char *cmd)
{
	char rec[600]; strbuf sb; sb_init(&sb, rec, sizeof rec);
	sb_printf(&sb, "[system][%s]\n", cmd ? cmd : "");
	append("/out/stublog", sb.buf, sb.len);
	if (cmd && !strcmp(cmd, "ifconfig dbg up")) { dbg_init(); g_dbg |= IFF_UP | IFF_RUNNING; }
	return 0;
}
long gx_time_now(void) { return GX_FAKE_SEC; }
void gx_localtime(long t, int tm[9]) { (void)t; for (int i = 0; i < 9; i++) tm[i] = GX_TM[i]; }

WM_WRAP_IOCTL(fake_ioctl)
