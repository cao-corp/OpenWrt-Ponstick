/* SPDX-License-Identifier: GPL-2.0-only */
/* onu_sim.c — TEST ONLY (never shipped): the fake /dev/onu0 behind `onu_cli_test`, the OURS side of
 * omci-utils-ng/tools/vendor_exec_diff's onu controls. onu_cli_test = onu_cli.o +
 * this file linked with -Wl,--wrap=ioctl, so every byte above ioctl (the argv join, the exchange, the
 * exit-code rule, the version/usage printing) is the SHIPPED applet code and only the driver call is faked.
 *
 * It MUST produce byte-identical records and replies to the VENDOR side's shim (tools/vendor_exec_diff/
 * fakedev.c), because the recorded /out/ioctl.log is compared across sides (axis 1, "primary"). The record
 * lines and the fixture layout below mirror fakedev.c exactly:
 * CLI arm (req 0x200001ff): "<seq> onu cli verb=<verb> text=[<p_data>]\n"; reply from /fix/cli/onu.<verb>.txt
 * (missing → "errorcode=-1 "), copied over p_data, x.length = n+1, x.error = 0.
 * typed arm (_IOR/_IOW/_IOWR): "<seq> onu req=0x<hex> size=<n> len=<x.length>[ in=<hex>]\n"; reply = IOC_SIZE
 * bytes from /fix/ior/<reqhex>.bin into p_data; x.error forced from /fix/force/<reqhex> if present.
 * <seq> is a per-process counter from 0 (one GPON ioctl per onu CLI / -v run), exactly as fakedev's g_seq.
 * Any non-GPON ioctl falls through to the real syscall. Fixed mode only (the onu CLI/-v paths do not fuzz).
 */ /*@ TASKS #589, W761 §11.2 */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "../../tests/wrap_musl.h"            /*@ the fakes below wrap musl's functions (TASKS #608 (2), W833) */

#define IOC_SIZE(r)  (((r) >> 16) & 0x1fffu)
#define IOC_ISWRITE(r) ((((r) >> 29) & 4u) != 0u)


static u32 g_seq;

static void append(const char *path, const char *s, u32 n)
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
	strbuf sb;
	char rec[1200];
	u32 seq = g_seq++;

	if (req != GPON_FIO_ONU_CLI && IOC_SIZE(req) == 0)
		return WM_REAL_IOCTL(fd, req, arg);   /* not one of ours (no typed size): pass through */

	char *p = x->p_data;

	if (req == GPON_FIO_ONU_CLI) {
		char verb[64];
		u32 v = 0;
		while (p && p[v] && p[v] != ' ' && v < sizeof verb - 1) { verb[v] = p[v]; v++; }
		verb[v] = 0;

		sb_init(&sb, rec, sizeof rec);
		sb_printf(&sb, "%u onu cli verb=%s text=[%s]\n", seq, verb, p ? p : "");
		append("/out/ioctl.log", sb.buf, sb.len);

		char path[160], out[4096];
		sb_init(&sb, path, sizeof path);
		sb_printf(&sb, "/fix/cli/onu.%s.txt", verb);
		long n = io_read_file(path, out, sizeof out - 1);
		if (n < 0) {
			memcpy(out, "errorcode=-1 ", 14);  /* 13 chars + NUL, as fakedev */
			n = 13;
		} else {
			out[n] = 0;
		}
		if (p) memcpy(p, out, (u32)n + 1);
		x->length = (u32)n + 1;
		x->error = 0;
		return 0;
	}

	/* typed arm */
	u32 size = IOC_SIZE(req);
	sb_init(&sb, rec, sizeof rec);
	sb_printf(&sb, "%u onu req=0x%x size=%u len=%u", seq, req, size, x->length);
	if (IOC_ISWRITE(req) && p) {
		u32 lim = size;
		if (x->length && x->length < lim) lim = x->length;
		if (lim > 512) lim = 512;
		sb_puts(&sb, " in=");
		for (u32 i = 0; i < lim; i++)
			sb_printf(&sb, "%x", (unsigned char)p[i]);  /* match fakedev's apph: no zero-pad */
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

WM_WRAP_IOCTL(fake_ioctl)
