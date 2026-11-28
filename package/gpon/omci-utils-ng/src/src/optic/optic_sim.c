/* SPDX-License-Identifier: GPL-2.0-only */
/* optic_sim.c — TEST ONLY (never shipped): the fake /dev/optic0 behind `optic_cli_test`, the OURS side of
 * omci-utils-ng/tools/vendor_exec_diff's optic controls (TASKS #589, W792 §5). optic_cli_test = optic_cli.o +
 * optic_cal.o + this file linked with -Wl,--wrap=ioctl, so every byte above ioctl (the argv join, the exchange,
 * the exit-code rule, the version/usage/mode printing) is the SHIPPED applet code and only the driver call is faked.
 *
 * It MUST produce byte-identical records and replies to the VENDOR side's shim (tools/vendor_exec_diff/fakedev.c),
 * because the recorded /out/ioctl.log is compared across sides (axis 1, "primary"). The record lines and the fixture
 * layout mirror fakedev.c exactly (dname "optic"):
 *   CLI arm  (req 0x2000c864): "<seq> optic cli verb=<verb> text=[<p_data>]\n"; reply from /fix/cli/optic.<verb>.txt
 *     (missing → "errorcode=-1 "), copied over p_data, x.length = n+1, x.error = 0.
 *   typed arm (_IOR/_IOW/_IOWR): "<seq> optic req=0x<hex> size=<n> len=<x.length>[ in=<hex>]\n"; the reply (READ
 *     directions only: IOC_SIZE bytes from /fix/ior/<reqhex>.seq or .bin) and x.error (/fix/force/<reqhex> = "<err>" or
 *     "<err>@<N>") come from tests/fakedev_reply.h, shared with ocal_sim.c / top_sim.c (W843).
 * <seq> is a per-process counter from 0, exactly as fakedev's g_seq. Any non-GPON ioctl falls through to the real
 * syscall. Fixed mode only (the optic CLI/-v/-t paths do not fuzz).
 * RV3: also linked -Wl,--wrap=rename — /fix/reset_in_write kills the program at its rename (a reset inside config_save's
 * replacement of goi_table_laser_ref.csv); without the fixture the rename is the real one.
 */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include "../../tests/wrap_musl.h"            /* the fakes below wrap musl's functions (TASKS #608 (2), W833) */
#include "../../tests/fakedev_reply.h"         /* .seq / .bin replies + fix/force "<err>[@N]" (shared with ocal, W843) */

#define IOC_SIZE(r)  (((r) >> 16) & 0x1fffu)
#define IOC_ISWRITE(r) ((((r) >> 29) & 4u) != 0u)
#define IOC_ISREAD(r)  ((((r) >> 29) & 2u) != 0u)
#define TABLE_SET 0x800ac905u
#define TABLE_GET 0xc00bc906u


static u32 g_seq;

static void append(const char *path, const char *s, u32 n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) {
		io_write_all(fd, s, n);
		close(fd);
	}
}

/* big-endian reads from the 10/11-byte table payload (must match optic_shim.c) */
static u32 sim_be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u16 sim_be16(const u8 *p) { return (u16)((u32)p[0] << 8 | p[1]); }
static int sim_rowsize(u32 type) { return type == 3 ? 16 : 6; }

static int fake_ioctl(int fd, u32 req, void *arg)
{
	struct gpon_exchange *x = arg;
	strbuf sb;
	char rec[1200];
	u32 seq = g_seq++;

	if (req != GPON_FIO_OPTIC_CLI && IOC_SIZE(req) == 0)
		return WM_REAL_IOCTL(fd, req, arg);   /* not one of ours (no typed size): pass through */

	char *p = x->p_data;

	/* the two out-of-band table ioctls (must byte-match optic_shim.c) */
	if (req == TABLE_SET && p) {
		const u8 *pp = (const u8 *)p;
		u32 type = sim_be32(pp + 0), count = sim_be16(pp + 4);
		u32 ptr = (u32)pp[6] << 24 | (u32)pp[7] << 16 | (u32)pp[8] << 8 | pp[9];
		int rs = sim_rowsize(type);
		sb_init(&sb, rec, sizeof rec);
		sb_printf(&sb, "%u optic req=0x%x size=%u len=%u tbl=%u/%u\n", seq, req, IOC_SIZE(req), x->length, type, count);
		append("/out/ioctl.log", sb.buf, sb.len);
		sb_init(&sb, rec, sizeof rec);
		sb_printf(&sb, "S %u %u ", type, count);
		append("/out/tableset.log", sb.buf, sb.len);
		const u8 *rows = (const u8 *)(uintptr_t)ptr;
		char hx[2]; u32 total = count * (u32)rs;
		for (u32 i = 0; i < total; i++) {
			hx[0] = "0123456789abcdef"[(rows[i] >> 4) & 0xf];
			hx[1] = "0123456789abcdef"[rows[i] & 0xf];
			append("/out/tableset.log", hx, 2);
		}
		append("/out/tableset.log", "\n", 1);
		/* a forced error (fix/force/800ac905, "<err>[@N]") as fakedev.c answers the vendor's table sends (W859) */
		fdr_epoch();
		s32 e;
		x->error = fdr_force(req, &e) ? e : 0;
		return 0;
	}
	if (req == TABLE_GET && p) {
		const u8 *pp = (const u8 *)p;
		u32 type = sim_be32(pp + 0); unsigned flag = pp[4]; u32 count = sim_be16(pp + 5);
		u32 ptr = (u32)pp[7] << 24 | (u32)pp[8] << 16 | (u32)pp[9] << 8 | pp[10];
		int rs = sim_rowsize(type);
		sb_init(&sb, rec, sizeof rec);
		sb_printf(&sb, "%u optic req=0x%x size=%u len=%u tblget=%u/%u/%u\n", seq, req, IOC_SIZE(req), x->length,
		             type, flag, count);
		append("/out/ioctl.log", sb.buf, sb.len);
		sb_init(&sb, rec, sizeof rec);
		sb_printf(&sb, "G %u %u %u\n", type, flag, count);
		append("/out/tableset.log", sb.buf, sb.len);
		char path[64], buf[8192];
		sb_init(&sb, path, sizeof path);
		sb_printf(&sb, "/fix/tblget/%u.bin", type);
		long n = io_read_file(path, buf, sizeof buf);
		if (n < 0) n = 0;
		u8 *dst = (u8 *)(uintptr_t)ptr;
		u32 total = count * (u32)rs;
		for (u32 i = 0; i < total; i++) dst[i] = (i < (u32)n) ? (u8)buf[i] : 0;
		x->length = total;
		x->error = 0;
		return 0;
	}

	if (req == GPON_FIO_OPTIC_CLI) {
		char verb[64];
		u32 v = 0;
		while (p && p[v] && p[v] != ' ' && v < sizeof verb - 1) { verb[v] = p[v]; v++; }
		verb[v] = 0;

		sb_init(&sb, rec, sizeof rec);
		sb_printf(&sb, "%u optic cli verb=%s text=[%s]\n", seq, verb, p ? p : "");
		append("/out/ioctl.log", sb.buf, sb.len);

		char path[160], out[4096];
		sb_init(&sb, path, sizeof path);
		sb_printf(&sb, "/fix/cli/optic.%s.txt", verb);
		long n = io_read_file(path, out, sizeof out - 1);
		if (n < 0) {
			memcpy(out, "errorcode=-1 ", 14);   /* 13 chars + NUL, as fakedev */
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
	sb_printf(&sb, "%u optic req=0x%x size=%u len=%u", seq, req, size, x->length);
	if (IOC_ISWRITE(req) && p) {
		u32 lim = size;
		if (x->length && x->length < lim) lim = x->length;
		if (lim > 512) lim = 512;
		sb_puts(&sb, " in=");
		for (u32 i = 0; i < lim; i++)
			sb_printf(&sb, "%x", (unsigned char)p[i]);   /* match fakedev's apph: no zero-pad */
	}
	sb_putc(&sb, '\n');
	append("/out/ioctl.log", sb.buf, sb.len);

	/* config_apply's SET structs also go to /out/setbytes.log ZERO-PADDED (2 chars/byte) — the exec-diff needs
	 * unambiguous bytes to cross-check against omng goi_decode's wire values; the /out/ioctl.log hex above matches
	 * fakedev's (non-zero-padded) form for the shared CLI axes, so this is additive. Written for every typed WRITE. */
	if (IOC_ISWRITE(req) && p && size) {
		char rec2[1200];
		strbuf sb2;
		sb_init(&sb2, rec2, sizeof rec2);
		sb_printf(&sb2, "%x ", req);
		u32 lim = size > 300 ? 300 : size;
		for (u32 i = 0; i < lim; i++)
			sb_printf(&sb2, "%02x", (unsigned char)p[i]);
		sb_putc(&sb2, '\n');
		append("/out/setbytes.log", sb2.buf, sb2.len);
	}

	fdr_epoch();
	fdr_reply(req, p, size, IOC_ISREAD(req));
	s32 e;
	x->error = fdr_force(req, &e) ? e : 0;
	return 0;
}

WM_WRAP_IOCTL(fake_ioctl)

/* RV3: a RESET INSIDE config_save's write of goi_table_laser_ref.csv. With /fix/reset_in_write present, the writer is
 * killed (SIGKILL: nothing of its own runs after it) where a power cut or a watchdog reset would land at the latest —
 * every byte written and flushed, the replacement not yet made: the rename (linked -Wl,--wrap=rename; without the fixture the
 * real rename). cases/optic.py control_config_save_atomic then requires the OLD file whole and the new text beside it. */
static bool reset_in_write(void) { return access("/fix/reset_in_write", F_OK) == 0; }

static int fake_rename(const char *a, const char *b)
{
	if (reset_in_write()) kill(getpid(), SIGKILL);
	return WM_REAL_RENAME(a, b);
}
WM_WRAP_RENAME(fake_rename)

#ifdef OPTIC_SIM_INPLACE
/* optic_cli_test_mut4 (linked -Wl,--wrap=io_replace_file): the IN-PLACE write config_save used before RV3 — the file opened
 * with O_TRUNC and written over — with the reset landing inside it (after half the bytes). The save-atomic control MUST catch
 * it: the file it leaves is cut. */
int __wrap_io_replace_file(const char *path, const void *data, size_t n, int mode);
int __wrap_io_replace_file(const char *path, const void *data, size_t n, int mode)
{
	(void)mode;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) return -errno;
	io_write_all(fd, data, n / 2);
	if (reset_in_write()) kill(getpid(), SIGKILL);
	io_write_all(fd, (const char *)data + n / 2, n - n / 2);
	close(fd);
	return 0;
}
#endif
