/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gbx_dev.c — TEST ONLY (never shipped): the fake /dev/onu0 + /dev/optic0 of tools/gpon_boot_xdiff.py (W889, TASKS #657 step B,
 * W884 §5.3 "L2"). Linked with -Wl,--wrap=open,--wrap=close,--wrap=ioctl into THREE programs built from the shipped sources
 * (tools/gpon_boot_xdiff/gbx.mk): `onu` (src/onu_cli), `optic` (src/optic) and `config_onu` (src/config_onu, MTD switch 0, NOT the
 * sandbox build: its driver CLI is the shipped gpon_cli on its own fds). ONE recorder for all three, so a driver word the
 * reference's shell sends through the `onu` program and the same word the native `config_onu boot` sends in process are ONE
 * record format by construction — every byte above ioctl() is the shipped code of the program that sends it.
 *
 * Only fds opened on /dev/onu0 or /dev/optic0 are faked (open is wrapped to learn them); every other ioctl is the real one.
 * Every faked ioctl appends ONE line to /out/ioctl.log (O_APPEND: the processes of a boot run one after another, so the
 * file's order IS the boot's order):
 *   onu|optic cli [<the exact text, trailing space included>]           FIO_ONU_CLI / FIO_OPTIC_CLI
 *   optic tblset type=<t> count=<n> rows=<every row byte, 2 hex each>    the out-of-band table SET (0x800ac905)
 *   optic tblget type=<t> flag=<f> count=<n>                             the table GET (0xc00bc906: zeros back)
 *   onu|optic req=0x<8 hex> size=<IOC size> len=<x.length>[ in=<every payload byte up to min(size, len), 2 hex each>]
 * followed by "\t# <program>" (the sender: compared by nobody, printed for the reader).
 * Replies (both sides read the same fixture dir) are tests/fakedev_reply.h's rules — the ONE implementation of the /fix protocol
 * (W919; this file had a copy with another missing-file default): a CLI from /fix/cli/<dev>.<verb>.txt, else /fix/cli/default.txt
 * (the tool's FIX writes "errorcode=0 "), else "errorcode=-1 "; a typed READ from /fix/ior/<reqhex>.bin (zeros past it);
 * x.error = /fix/force/<reqhex> if present, else 0. The header's per-process counters (`.seq`, `<err>@<N>`, /fix/epoch) are NOT
 * for this tool: the reference sends each word from its own process, the native side from one, so a counted reply would differ
 * by construction — gpon_boot_xdiff.py refuses a FIX that holds one. */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include "../../tests/wrap_musl.h"
#include "../../tests/fakedev_reply.h"

#define IOC_SIZE(r)  (((r) >> 16) & 0x1fffu)
#define IOC_ISWRITE(r) ((((r) >> 29) & 4u) != 0u)
#define IOC_ISREAD(r)  ((((r) >> 29) & 2u) != 0u)
#define TABLE_SET 0x800ac905u
#define TABLE_GET 0xc00bc906u

extern char *program_invocation_short_name;

enum { K_NONE, K_ONU, K_OPTIC };
#define MAXFD 256
static u8 g_kind[MAXFD];

static void rec_line(strbuf *sb)
{
	sb_printf(sb, "\t# %s\n", program_invocation_short_name ? program_invocation_short_name : "?");
	int fd = WM_REAL_OPEN("/out/ioctl.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) {
		io_write_all(fd, sb->buf, sb->len);
		WM_REAL_CLOSE(fd);
	}
}

static void hexbytes(strbuf *sb, const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++)
		sb_printf(sb, "%02x", p[i]);
}

static int fake_open(const char *p, int fl, int mode)
{
	int fd = WM_REAL_OPEN(p, fl, mode);
	if (fd >= 0 && fd < MAXFD)
		g_kind[fd] = !strcmp(p, GPON_ONU_DEV) ? K_ONU : !strcmp(p, GPON_OPTIC_DEV) ? K_OPTIC : K_NONE;
	return fd;
}
WM_WRAP_OPEN(fake_open)

static int fake_close(int fd)
{
	if (fd >= 0 && fd < MAXFD) g_kind[fd] = K_NONE;
	return WM_REAL_CLOSE(fd);
}
WM_WRAP_CLOSE(fake_close)

static int fake_ioctl(int fd, u32 req, void *arg)
{
	int k = (fd >= 0 && fd < MAXFD) ? g_kind[fd] : K_NONE;
	if (k == K_NONE)
		return WM_REAL_IOCTL(fd, req, arg);
	const char *dn = k == K_ONU ? "onu" : "optic";
	struct gpon_exchange *x = arg;
	char *p = x ? x->p_data : NULL;
	static char line[24 * 1024];
	strbuf sb;
	sb_init(&sb, line, sizeof line);

	if (req == GPON_FIO_ONU_CLI || req == GPON_FIO_OPTIC_CLI) {
		static char out[8192];
		sb_printf(&sb, "%s cli%s [%s]", dn, req == (k == K_ONU ? GPON_FIO_ONU_CLI : GPON_FIO_OPTIC_CLI) ? "" : " WRONG-DEV",
			  p ? p : "");
		rec_line(&sb);
		u32 n = fdr_cli(dn, p, out, sizeof out);
		if (p) memcpy(p, out, n + 1);
		x->length = (u32)n + 1;
		x->error = 0;
		return 0;
	}
	if (req == TABLE_SET && p && k == K_OPTIC) {
		const u8 *pp = (const u8 *)p;
		u32 type = (u32)pp[0] << 24 | (u32)pp[1] << 16 | (u32)pp[2] << 8 | pp[3];
		u32 count = (u32)pp[4] << 8 | pp[5];
		uintptr_t ptr = (uintptr_t)((u32)pp[6] << 24 | (u32)pp[7] << 16 | (u32)pp[8] << 8 | pp[9]);
		u32 total = count * (type == 3 ? 16u : 6u);
		sb_printf(&sb, "optic tblset type=%u count=%u rows=", type, count);
		if (total <= 8000) hexbytes(&sb, (const u8 *)ptr, total);
		else sb_puts(&sb, "TOO-LONG");
		rec_line(&sb);
		x->error = 0;
		return 0;
	}
	if (req == TABLE_GET && p && k == K_OPTIC) {
		const u8 *pp = (const u8 *)p;
		u32 type = (u32)pp[0] << 24 | (u32)pp[1] << 16 | (u32)pp[2] << 8 | pp[3];
		u32 count = (u32)pp[5] << 8 | pp[6];
		uintptr_t ptr = (uintptr_t)((u32)pp[7] << 24 | (u32)pp[8] << 16 | (u32)pp[9] << 8 | pp[10]);
		u32 total = count * (type == 3 ? 16u : 6u);
		sb_printf(&sb, "optic tblget type=%u flag=%u count=%u", type, pp[4], count);
		rec_line(&sb);
		memset((void *)ptr, 0, total);
		x->length = total;
		x->error = 0;
		return 0;
	}
	u32 size = IOC_SIZE(req);
	sb_printf(&sb, "%s req=0x%08x size=%u len=%u", dn, req, size, x ? x->length : 0);
	if (IOC_ISWRITE(req) && p && size) {
		u32 lim = size;
		if (x->length && x->length < lim) lim = x->length;
		sb_puts(&sb, " in=");
		hexbytes(&sb, (const u8 *)p, lim);
	}
	rec_line(&sb);
	fdr_reply(req, p, size, IOC_ISREAD(req));
	if (x) {
		s32 e = 0;
		x->error = fdr_force(req, &e) ? e : 0;
	}
	return 0;
}
WM_WRAP_IOCTL(fake_ioctl)
