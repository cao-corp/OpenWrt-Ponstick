/* SPDX-License-Identifier: GPL-2.0-only */
/*@ si_host.c — slot_inspect's PURE core on the host (ASan + UBSan), for slot_inspect_test.py.
 *
 *   si_host <image> [--slot N] [--size BYTES] [--deadline-reads N]
 *       inspect the file as a slot (--size: pretend the device is that long = a truncated slot; --deadline-reads: the
 *       clock passes the deadline after N reads = the timeout path); prints the document (cost numbers 0)
 *   si_host <image> --fuzz SEED COUNT LO HI
 *       COUNT runs, each on a copy of the image with 1..8 random bytes changed in [LO, HI) (xorshift, repeatable) and,
 *       every 4th run, the device cut at a random length: every run must end with a rendered, parseable-shaped document
 *       (the sanitizers abort on any memory error). Prints "fuzz: N runs, M with errors, K distinct error codes".
 *   si_host <image> [--cache] --crc-list LIST [--split K]   (--cache: through slot_verify's whole-extent decode cache, W840)
 *       open the image's rootfs and read EVERY path named in LIST (one per line) through the file-system reader: prints
 *       "<crc32 hex> <size> <path>" or "ABSENT <path>" / "ERROR <codes> <path>" — the test compares it with the host's own
 *       extraction (fsck.erofs --extract / unsquashfs) of the same image, file by file. --split K: each file is read again
 *       in K parts (si_fs_cat_range) and "SPLIT-MISMATCH <path>" printed unless the parts equal the whole
 * rc 0 ok · 1 a check failed · 2 usage / I/O. */
#include "si.h"
#include "omng_status.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "str/str.h"
#include "crc32/crc32.h"
#include <errno.h>
#include <unistd.h>

struct img {
	const u8 *p;
	u64 len;
	u64 reads, deadline_reads;
};

static u64 fake_now;

static long img_pread(void *ctx, void *buf, u32 n, u64 off)
{
	struct img *m = ctx;
	m->reads++;
	if (m->deadline_reads && m->reads > m->deadline_reads) fake_now = 1000000;
	if (off >= m->len) return 0;
	u64 k = MIN((u64)n, m->len - off);
	memcpy(buf, m->p + off, (size_t)k);
	return (long)k;
}

static u64 now_ms(void)
{
	return fake_now;
}

static u8 *mem_block;
static u8 *g_cache;          /*@ --cache: slot_verify's whole-extent decode cache (si.h si_mem.cache), W840 */
static u32 g_cache_cap;

static int run(struct img *m, u64 size, s32 slot, bool print, bool errors_line)
{
	struct si_mem mem = { mem_block, mem_block + SI_IN_CAP, mem_block + SI_IN_CAP + SI_OUT_CAP,
	                      mem_block + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP,
	                      mem_block + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP,
	                      (char *)mem_block + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP + SI_ARENA_CAP, NULL, 0 };
	static struct si s;
	fake_now = 0;
	m->reads = 0;
	struct si_io io = { img_pread, m, size, now_ms, m->deadline_reads ? 1000 : 0 };
	si_init(&s, &io, &mem);
	si_inspect(&s);
	struct si_cost c = { slot, "test.img", 0, 0, -1, 1, 0, 0 };
	strbuf sb;
	sb_init(&sb, mem.json, SI_JSON_CAP);
	si_render(&s, &c, &sb);
	if (!sb_ok(&sb)) {
		fprintf(stderr, "si_host: document overflow\n");
		return -1;
	}
	if (sb.len < 2 || sb.buf[0] != '{' || sb.buf[sb.len - 1] != '\n') {
		fprintf(stderr, "si_host: bad document shape\n");
		return -1;
	}
	if (print) fwrite(sb.buf, 1, sb.len, stdout);
	if (errors_line) {
		for (u32 i = 0; i < s.nerr; i++) printf("%s%s", i ? " " : "", s.err[i]);
		printf("\n");
	}
	return (int)s.nerr;
}

struct crcsink {
	u32 crc;
	u64 n;
};

static int crc_sink(void *ctx, const u8 *p, u32 n)
{
	struct crcsink *c = ctx;
	c->crc = crc32_ieee(c->crc, p, n);
	c->n += n;
	return 0;
}

static int crc_list(struct img *m, const char *list, u32 split)
{
	struct si_mem mem = { mem_block, mem_block + SI_IN_CAP, mem_block + SI_IN_CAP + SI_OUT_CAP,
	                      mem_block + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP,
	                      mem_block + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP,
	                      (char *)mem_block + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP + SI_ARENA_CAP, g_cache, g_cache_cap };
	static struct si s;
	struct si_io io = { img_pread, m, m->len, NULL, 0 };
	si_init(&s, &io, &mem);
	si_uimage(&s);
	void *fs;
	const struct si_fsops *ops;
	if (si_rootfs(&s, &fs, &ops) < 0) {
		fprintf(stderr, "si_host: no rootfs\n");
		return 1;
	}
	FILE *f = fopen(list, "r");
	if (!f) return 2;
	char line[1024];
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\n")] = 0;
		if (!line[0]) continue;
		struct crcsink c = { 0, 0 };
		u32 e0 = s.nerr;
		int r = si_fs_cat(&s, ops, fs, line, crc_sink, &c);
		if (r == -ENOENT || r == -EISDIR) printf("ABSENT %s\n", line);
		else if (r < 0) {
			printf("ERROR");
			for (u32 i = e0; i < s.nerr; i++) printf(" %s", s.err[i]);
			printf(" %s\n", line);
			s.nerr = e0;
		} else {
			printf("%08x %llu %s\n", c.crc, (unsigned long long)c.n, line);
			if (split > 1 && c.n) {                  /* the same file in `split` parts: the readers' skip paths */
				u32 crc = 0;
				bool ok = true;
				for (u32 k = 0; k < split && ok; k++) {
					u64 a = c.n * k / split, b = c.n * (k + 1) / split;
					struct crcsink part = { crc, 0 };
					r = si_fs_cat_range(&s, ops, fs, line, a, b - a, crc_sink, &part);
					ok = r == 0 && part.n == b - a;
					crc = part.crc;
				}
				if (!ok || crc != c.crc) printf("SPLIT-MISMATCH %s\n", line);
			}
		}
	}
	fclose(f);
	return 0;
}

static u64 xs(u64 *st)
{
	u64 x = *st;
	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	return *st = x;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: si_host <image> [--slot N] [--size B] [--deadline-reads N] | --fuzz SEED N LO HI\n");
		return 2;
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) {
		perror(argv[1]);
		return 2;
	}
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	u8 *data = malloc((size_t)len + 1);
	if (!data || fread(data, 1, (size_t)len, f) != (size_t)len) {
		fprintf(stderr, "si_host: read failed\n");
		return 2;
	}
	fclose(f);
	mem_block = malloc(SI_MEM_TOTAL);
	if (!mem_block) return 2;
	memset(mem_block, 0xA5, SI_MEM_TOTAL);           /* stale memory must never leak into a result */
	struct img m = { data, (u64)len, 0, 0 };
	s32 slot = -1;
	u64 size = (u64)len;
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--slot") && i + 1 < argc) slot = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--size") && i + 1 < argc) size = strtoull(argv[++i], NULL, 0);
		else if (!strcmp(argv[i], "--deadline-reads") && i + 1 < argc) m.deadline_reads = strtoull(argv[++i], NULL, 0);
		else if (!strcmp(argv[i], "--cache")) {
			g_cache_cap = 4u << 20;
			g_cache = malloc(g_cache_cap);
			if (!g_cache) return 2;
			memset(g_cache, 0xA5, g_cache_cap);
		}
		else if (!strcmp(argv[i], "--crc-list") && i + 1 < argc) {
			u32 split = (i + 3 < argc && !strcmp(argv[i + 2], "--split")) ? (u32)atoi(argv[i + 3]) : 1;
			int r = crc_list(&m, argv[i + 1], split);
			fflush(stdout);
			free(data);
			free(mem_block);
			return r;
		}
		else if (!strcmp(argv[i], "--fuzz") && i + 4 < argc) {
			u64 seed = strtoull(argv[i + 1], NULL, 0) | 1u, n = strtoull(argv[i + 2], NULL, 0);
			u64 lo = strtoull(argv[i + 3], NULL, 0), hi = strtoull(argv[i + 4], NULL, 0);
			if (hi > (u64)len) hi = (u64)len;
			if (lo >= hi) return 2;
			u8 *copy = malloc((size_t)len);
			if (!copy) return 2;
			u64 witherr = 0;
			for (u64 k = 0; k < n; k++) {
				memcpy(copy, data, (size_t)len);
				u32 nb = (u32)(xs(&seed) % 8u) + 1u;
				for (u32 j = 0; j < nb; j++) {
					u64 at = lo + xs(&seed) % (hi - lo);
					u64 r = xs(&seed);
					copy[at] = (r & 3u) == 0 ? 0xFF : (r & 3u) == 1 ? 0x00 : (u8)(r >> 8);
				}
				struct img fm = { copy, (u64)len, 0, 0 };
				u64 fsz = (k % 4u == 3u) ? lo + xs(&seed) % (hi - lo) : (u64)len;
				int r = run(&fm, fsz, slot, false, false);
				if (r < 0) {
					fprintf(stderr, "si_host: fuzz run %llu failed\n", (unsigned long long)k);
					return 1;
				}
				if (r > 0) witherr++;
			}
			printf("fuzz: %llu runs, %llu with errors\n", (unsigned long long)n, (unsigned long long)witherr);
			free(copy);
			free(data);
			free(mem_block);
			return 0;
		} else {
			fprintf(stderr, "si_host: bad argument %s\n", argv[i]);
			return 2;
		}
	}
	int r = run(&m, size, slot, true, false);
	fflush(stdout);
	free(data);
	free(mem_block);
	return r < 0 ? 1 : 0;
}
