/* SPDX-License-Identifier: GPL-2.0-only */
/* top_sim.c — TEST ONLY (never shipped): the shared fake-device recorder behind gtop_cli_test / otop_cli_test, the
 * OURS side of omci-utils-ng/tools/vendor_exec_diff for the top tools. Included by
 * src/gtop/gtop_sim.c and src/otop/otop_sim.c, each #defining TOP_SIM_DNAME ("onu"/"optic") before the include; the
 * applet objects are linked with -Wl,--wrap=ioctl, so every byte above ioctl is the SHIPPED applet code and only
 * the driver call is faked.
 *
 * It MUST write /out/ioctl.log byte-identically to tools/vendor_exec_diff/fakedev.c (axis 1 is compared across sides).
 * The top tools use NO CLI arm; only the typed (_IOR/_IOWR) arm:
 * record "<seq> <dname> req=0x<hex> size=<n> len=<x.length>[ in=<hex>]\n"; the reply (READ directions: IOC_SIZE
 * bytes from /fix/ior/<reqhex>.seq or.bin, zero past EOF / missing) and x.error (/fix/force/<reqhex> = "<err>" or
 * "<err>@<N>") come from tests/fakedev_reply.h, shared with ocal_sim.c / optic_sim.c.
 * <seq> is a per-process counter from 0, exactly as fakedev's g_seq. Any ioctl with no typed size (_IO, termios) falls
 * through to the real syscall. Fixed mode only (the ported proc-group / -h / -v paths issue CAPABILITY_GET /
 * SCE_STATUS_GET whose zero-filled reply they ignore). */ /*@ TASKS #589, W761 §11.2; W843 */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <fcntl.h>
#include <unistd.h>
#include "top.h"
#include "../../tests/wrap_musl.h"            /*@ the fakes below wrap musl's functions (TASKS #608 (2), W833) */
#include "../../tests/fakedev_reply.h"         /*@ .seq / .bin replies + fix/force "<err>[@N]" (shared with ocal, W843) */

#ifndef TOP_SIM_DNAME
#error "top_sim.c requires TOP_SIM_DNAME (\"onu\" or \"optic\")"
#endif

#define IOC_SIZE(r)    (((r) >> 16) & 0x1fffu)
#define IOC_ISWRITE(r) ((((r) >> 29) & 4u) != 0u)
#define IOC_ISREAD(r)  ((((r) >> 29) & 2u) != 0u)


static u32 g_seq;

static void top_sim_append(const char *path, const char *s, u32 n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) {
		io_write_all(fd, s, n);
		close(fd);
	}
}

static int fake_ioctl(int fd, u32 req, void *arg)
{
	struct gpon_exchange *x = arg;
	u32 size = IOC_SIZE(req);
	if (size == 0)
		return WM_REAL_IOCTL(fd, req, arg);   /* non-typed (TCGETS/TCSETS 0x540d/0x540e etc.): pass through */
	/* TIOCGWINSZ (0x40087468) is _IOR-encoded with size 8, so it would otherwise be mistaken for a GPON fetch.
	 * The interactive tty UI issues it on stdin; fakedev.c passes it to the real syscall (not a device fd), so we
	 * must too — the window size then comes from the real pty, matching the vendor side. */ /*@ W761 §12.5 */
	if (req == 0x40087468u)
		return WM_REAL_IOCTL(fd, req, arg);

	strbuf sb;
	char rec[1200];
	u32 seq = g_seq++;
	char *p = x->p_data;

	sb_init(&sb, rec, sizeof rec);
	sb_printf(&sb, "%u " TOP_SIM_DNAME " req=0x%x size=%u len=%u", seq, req, size, x->length);
	if (IOC_ISWRITE(req) && p) {
		u32 lim = size;
		if (x->length && x->length < lim)
			lim = x->length;
		if (lim > 512)
			lim = 512;
		sb_puts(&sb, " in=");
		for (u32 i = 0; i < lim; i++)
			sb_printf(&sb, "%x", (unsigned char)p[i]);  /* match fakedev apph: no zero-pad */
	}
	sb_putc(&sb, '\n');
	top_sim_append("/out/ioctl.log", sb.buf, sb.len);

	fdr_epoch();
	fdr_reply(req, p, size, IOC_ISREAD(req));
	s32 e;
	x->error = fdr_force(req, &e) ? e : 0;
	return 0;
}

WM_WRAP_IOCTL(fake_ioctl)
