/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ocal_sim.c — TEST ONLY (never shipped): the fake /dev/optic0 behind `ocal_test`, the OURS side of
 * omci-utils-ng/tools/vendor_exec_diff's ocal controls (TASKS #589, W793). ocal_test = the applet objects + this file
 * linked with -Wl,--wrap=ioctl, so every byte above ioctl (the server loop, the dispatch, the sscanf, the reply
 * format) is the applet code and only the driver call is faked.
 *
 * It MUST produce byte-identical /out/ioctl.log records to the VENDOR side's shim (tools/vendor_exec_diff/fakedev.c),
 * because the recorded stream is compared across sides (seq-stripped). Record lines mirror fakedev.c (dname "optic"):
 *   CLI arm  (req 0x2000c864): "<seq> optic cli verb=<verb> text=[<p_data>]\n"; reply from /fix/cli/optic.<verb>.txt.
 *   typed arm (any OPTIC-family magic 200..220): "<seq> optic req=0x<hex> size=<n> len=<x.length>[ in=<hex>]\n"; the
 *     reply (READ directions only) and x.error come from tests/fakedev_reply.h: /fix/ior/<reqhex>.seq (the k-th call gets
 *     reply k mod N, W835) or .bin; /fix/force/<reqhex> = "<err>" (every call) or "<err>@<N>" (the N-th call only, W843).
 * ⚠ Unlike optic_sim.c, GPON is recognised by the IOC MAGIC (not IOC_SIZE != 0): ocal issues several _IO (size-0)
 * ioctls (dcdc_apd_enable/disable, optic_drv_init, the tia_gain apply) that fakedev records by fd — this records them
 * by magic so they are NOT passed to the real syscall. Every ioctl our code makes is an OPTIC-family ioctl.
 */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include "../../tests/wrap_musl.h"            /*@ the fakes below wrap musl's functions (TASKS #608 (2), W833) */
#include "../../tests/fakedev_reply.h"         /*@ .seq / .bin replies + fix/force "<err>[@N]" (shared with optic/top, W843) */

#define IOC_SIZE(r)  (((r) >> 16) & 0x1fffu)
#define IOC_ISWRITE(r) ((((r) >> 29) & 4u) != 0u)
#define IOC_ISREAD(r)  ((((r) >> 29) & 2u) != 0u)
#define IOC_MAGIC(r) (((r) >> 8) & 0xffu)


static u32 g_seq;

static void append(const char *path, const char *s, u32 n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) { io_write_all(fd, s, n); close(fd); }
}

static int fake_ioctl(int fd, u32 req, void *arg)
{
	u32 m = IOC_MAGIC(req);
	bool gpon = (req == GPON_FIO_OPTIC_CLI) || (m >= 0xc8u && m <= 0xdcu);
	if (!gpon)
		return WM_REAL_IOCTL(fd, req, arg);        /* not an OPTIC-family ioctl: pass through */

	struct gpon_exchange *x = arg;
	strbuf sb;
	char rec[1200];
	u32 seq = g_seq++;
	char *p = x ? x->p_data : 0;
	u32 xlen = x ? x->length : 0;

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
		if (n < 0) { memcpy(out, "errorcode=-1 ", 14); n = 13; } else out[n] = 0;
		if (p) memcpy(p, out, (u32)n + 1);
		if (x) { x->length = (u32)n + 1; x->error = 0; }
		return 0;
	}

	/* typed arm */
	u32 size = IOC_SIZE(req);
	sb_init(&sb, rec, sizeof rec);
	sb_printf(&sb, "%u optic req=0x%x size=%u len=%u", seq, req, size, xlen);
	if (IOC_ISWRITE(req) && p) {
		u32 lim = size;
		if (xlen && xlen < lim) lim = xlen;
		if (lim > 512) lim = 512;
		sb_puts(&sb, " in=");
		for (u32 i = 0; i < lim; i++)
			sb_printf(&sb, "%x", (unsigned char)p[i]);   /* fakedev apph: per-byte hex, no zero-pad */
	}
	sb_putc(&sb, '\n');
	append("/out/ioctl.log", sb.buf, sb.len);
	if (req == 0x800ac905u && p && size == 10 && access("/fix/tblset", F_OK) == 0) {
		/* goi_table_set's out-of-band rows, dumped as fakedev.c tblset_dump does */ /*@ W845 */
		const u8 *b = (const u8 *)p;
		u32 type = (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
		u32 count = (u32)b[4] << 8 | b[5];
		const u8 *rows = (const u8 *)(uintptr_t)((u32)b[6] << 24 | (u32)b[7] << 16 | (u32)b[8] << 8 | b[9]);
		u32 n = count > 4096 ? 0 : count * (type == 3 ? 16u : 6u);
		sb_init(&sb, rec, sizeof rec);
		sb_printf(&sb, "S %u %u ", type, count);
		for (u32 i = 0; i < n && rows; i++) {
			sb_printf(&sb, "%02x", rows[i]);
			if (sb.len > 500) { append("/out/tableset.log", sb.buf, sb.len); sb_init(&sb, rec, sizeof rec); }
		}
		sb_putc(&sb, '\n');
		append("/out/tableset.log", sb.buf, sb.len);
	}

	fdr_epoch();
	fdr_reply(req, p, size, IOC_ISREAD(req));
	if (x) {
		s32 e;
		x->error = fdr_force(req, &e) ? e : 0;
	}
	return 0;
}

WM_WRAP_IOCTL(fake_ioctl)

/*@ the harness's /bin/sh (tools/vendor_exec_diff/shstub.c), which the VENDOR's popen() reaches: OUR side cannot start a
 * process under qemu-user (musl's posix_spawn clones CLONE_VM|CLONE_VFORK, which qemu refuses), so its spawn is answered
 * here the way the stub answers: a "/bin/sh -c <cmd>" logs its arguments to /out/stublog and answers /fix/sh.stdout.<n>
 * (n counted in /fix/sh.n) or /fix/sh.stdout (if any) with exit 0 (W845: ocal_calibration_data_version_set's image_version_get). Any other program: not started,
 * as before. */
long __real_proc_capture(const char *const argv[], char *buf, size_t cap, int timeout_ms, int *status);
long __wrap_proc_capture(const char *const argv[], char *buf, size_t cap, int timeout_ms, int *status);
long __wrap_proc_capture(const char *const argv[], char *buf, size_t cap, int timeout_ms, int *status)
{
	(void)timeout_ms;
	if (!argv || !argv[0] || strcmp(argv[0], "/bin/sh") != 0 || cap == 0)
		return -ENOENT;
	char rec[1200];
	strbuf sb;
	sb_init(&sb, rec, sizeof rec);
	for (int i = 1; argv[i]; i++) { sb_putc(&sb, '['); sb_puts(&sb, argv[i]); sb_putc(&sb, ']'); }
	sb_putc(&sb, '\n');
	append("/out/stublog", sb.buf, sb.len);
	char nb[16], path[48];
	long k = io_read_file("/fix/sh.n", nb, sizeof nb - 1);
	nb[k > 0 ? k : 0] = 0;
	u32 seq = 0;
	for (const char *q = nb; *q >= '0' && *q <= '9'; q++) seq = seq * 10 + (u32)(*q - '0');
	sb_init(&sb, nb, sizeof nb);
	sb_printf(&sb, "%u", seq + 1);
	(void)io_replace_file("/fix/sh.n", sb.buf, sb.len, 0644);
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "/fix/sh.stdout.%u", seq);
	long n = io_read_file(path, buf, cap - 1);
	if (n < 0) n = io_read_file("/fix/sh.stdout", buf, cap - 1);
	if (n < 0) n = 0;
	buf[n] = 0;
	if (status) *status = 0;
	return n;
}
