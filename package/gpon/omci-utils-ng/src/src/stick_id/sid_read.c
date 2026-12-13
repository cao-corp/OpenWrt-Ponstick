/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sid_read.c — the stick's board and maker inputs read from the unit (sid_read.h). Moved out of stick_id.c by W1244 so sfp_i2c reads
 * them the same way (one reader); the code is stick_id.c's, with the tree's root passed in. */
#include "sid_read.h"
#include "ui.h"
#include "mtd/mtd.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#define SID_CHUNK (64u << 10)

static bool path(char *out, u32 cap, const char *root, const char *p)
{
	strbuf sb;
	sb_init(&sb, out, cap);
	sb_puts(&sb, root);
	sb_puts(&sb, p);
	return sb_ok(&sb);
}

long sid_read_small(const char *root, const char *p, char *buf, u32 cap)
{
	char full[256];
	if (!path(full, sizeof full, root, p)) return -1;
	long n = io_read_file(full, buf, cap);   /* it keeps the terminator byte itself: cap - 1 here cut a 256-byte chip_a0 read */
	return n < 0 ? -1 : n;                  /* into a 255-byte one, -EFBIG — the chip's A0h never read on a unit */ /*@ W1298 §9 */
}

void sid_uboot_dev(const char *root, char *out, u32 cap)
{
	static char mtd[4096];
	long n = sid_read_small(root, "/proc/mtd", mtd, sizeof mtd);
	u32 idx = 0;
	if (n > 0) {
		struct mtd_row r[32];
		u32 k = mtd_rows(mtd, (size_t)n, r, ARRAY_LEN(r));
		int i = k <= ARRAY_LEN(r) ? mtd_row_find(r, k, "uboot") : -1;   /* one row named so (lib/mtd), else mtd0 */
		if (i >= 0) idx = r[i].idx;
	}
	char p[32];
	strbuf sb;
	sb_init(&sb, p, sizeof p);
	sb_printf(&sb, "/dev/mtd%u", idx);
	path(out, cap, root, p);
}

void sid_read_uboot(struct sid_in *in, u8 *m, const char *dev, char *rel, u32 rel_cap)
{
	static struct ui u;
	int fd = open(dev, O_RDONLY | O_CLOEXEC | O_LARGEFILE, 0);
	in->uboot_dev = dev;
	if (fd < 0) { in->errs[in->nerrs++] = "uboot_open_failed"; return; }
	s64 sz = lseek(fd, 0, SEEK_END);          /* an mtd char device answers its size (mtdchar_lseek) */
	u32 got = 0;
	const char *fail = NULL;
	if (sz <= 0) fail = "uboot_empty";
	else if ((u64)sz > SID_UBOOT_CAP) fail = "uboot_too_big";
	else
		while (got < (u64)sz) {
			u32 n = (u32)MIN((u64)SID_CHUNK, (u64)sz - got);
			if (io_pread_full(fd, m + got, n, (s64)got) != (long)n) { fail = "uboot_read_failed"; break; }
			got += n;
		}
	close(fd);
	if (fail) { in->errs[in->nerrs++] = fail; return; }
	ui_init(&u, m, got, (u64)sz);
	ui_inspect(&u);
	in->uboot_read = true;
	in->uboot_bytes = got;
	memcpy(in->uboot_sha256, u.d_whole.sha256, 32);
	if (u.nbanners && u.banners[0].release.len && u.banners[0].release.len < rel_cap) {
		memcpy(rel, u.buf + u.banners[0].release.off, u.banners[0].release.len);
		rel[u.banners[0].release.len] = 0;
		in->uboot_release = rel;
	}
}

void sid_read_cmdline(struct sid_in *in, const char *root, char *cmd, u32 cap)
{
	long n = sid_read_small(root, "/proc/cmdline", cmd, cap);
	if (n >= 0) { in->cmdline = cmd; in->cmdline_len = (u32)n; }
	else in->errs[in->nerrs++] = "cmdline_unreadable";
}

void sid_read_env(struct sid_in *in, struct omng_uenv *x, const char *cfg, const char *lock, struct sid_kv *kv)
{
	int r = omng_uenv_open(x, cfg, lock, 0, false, OMNG_UENV_RT_LOCK, NULL);
	if (r) {
		in->errs[in->nerrs++] = "env_unreadable";
		return;
	}
	const u8 *data = x->e.img[x->e.current] + (x->e.redundant ? 5 : 4);
	u32 dlen = x->e.envsize - (x->e.redundant ? 5 : 4);
	for (const char *e = uenv_next(data, dlen, NULL); e; e = uenv_next(data, dlen, e)) {
		if (in->nenv == SID_MAX_ENV) { in->env_cut = true; break; }
		const char *q = strchr(e, '=');
		if (!q || q == e) continue;
		kv[in->nenv].k = e;
		kv[in->nenv].kl = (u32)(q - e);
		kv[in->nenv].v = q + 1;
		kv[in->nenv].vl = (u32)strlen(q + 1);
		in->nenv++;
	}
	in->env = kv;
	in->env_readable = true;
	omng_uenv_unlock(x);                     /* the images stay mapped (a snapshot) until the caller's release */
}
