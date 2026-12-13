/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_fwver.c — the End's version reader 2 (omcid_fwver.c: a cramfs's /etc/sys.cfg SWVER; TASKS #622 follow-up
 * 2026-10-17, OMCID-FIX(swdl cramfs version)) on SYNTHETIC images built here — both byte orders, bare, inside a container,
 * mkcramfs-padded, one or several blocks, stored and real (dynamic-Huffman) zlib — and on every way the OLT's bytes can be
 * wrong: truncated at every length, malformed superblock / inode / directory / block pointer / zlib, over the bounds, a
 * failing reader, and a seeded byte-flip fuzz (under ASan/UBSan on the host). Every check is named "fwver:" (the mutants of
 * test/cli_mutants.py name that group). The end-to-end download through ME 7: test/omcid_test_swdl.c ("swdl reader").
 */
#include "omcid_test.h"
#include "omcid_fwver.h"
#include "omcid_test_fwver.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>

const char fwt_cfg_default[] = "#Customer\nCUSTOMER=CIG\n \n#sw version\nSWVER=" FWT_SWVER "\n \n#sw real build version\n"
			       "SWBUILDVER=R4.2.151.013\n \nPRJ = FT\n";

/* ================================================================================ the builder */
static void p32(u8 *p, bool big, u32 v)
{
	if (big) {
		p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
	} else {
		p[3] = (u8)(v >> 24); p[2] = (u8)(v >> 16); p[1] = (u8)(v >> 8); p[0] = (u8)v;
	}
}

/* a cramfs inode: GCC's bit-field order — from the LSB on a little-endian image, from the MSB on a big-endian one */
static void put_ino(u8 *p, bool big, u32 mode, u32 size, u32 nlen, u32 off)
{
	if (big) {
		p32(p, true, mode << 16);
		p32(p + 4, true, size << 8);
		p32(p + 8, true, (nlen / 4u) << 26 | (off >> 2));
	} else {
		p32(p, false, mode);
		p32(p + 4, false, size);
		p32(p + 8, false, (off >> 2) << 6 | (nlen / 4u));
	}
}

static u32 adl(const u8 *p, u32 n)
{
	u32 a = 1, b = 0;
	for (u32 i = 0; i < n; i++) {
		a = (a + p[i]) % 65521u;
		b = (b + a) % 65521u;
	}
	return b << 16 | a;
}

/* one entry (inode + NUL-padded name); returns its length */
static u32 put_ent(u8 *p, bool big, const char *name, u32 mode, u32 size, u32 off)
{
	u32 l = (u32)strlen(name), nl = (l + 3u) & ~3u;
	put_ino(p, big, mode, size, nl, off);
	memcpy(p + 12, name, l);
	return 12u + nl;
}

#define M_DIR 0x41edu
#define M_REG 0x81a4u
#define M_LNK 0xa1ffu

u32 fwt_build(u8 *out, u32 cap, const struct fwt_opt *o, u32 *cfg_ino, u32 *cfg_tab)
{
	const char *cfg = o->cfg ? o->cfg : fwt_cfg_default;
	u32 F = o->prefix, S = F + (o->pad ? 512u : 0u), R = S + 76u, E, D, nb, pos, cl, etc_size, files = 0, dlen, end;
	cl = o->zblk ? o->zplain : (o->cfglen ? o->cfglen : (u32)strlen(cfg));
	nb = o->zblk ? 1u : (cl + 4095u) / 4096u;
	etc_size = o->decoys * 16u + 20u + 20u;
	/* sys.cfg's data: the table, every block (stored: 2 + 5 + its bytes + 4) */
	dlen = nb * 4u + (o->zblk ? o->zlen : cl + nb * 11u);
	if (o->cfg_first) {                                 /* root, gap, sys.cfg's data, gap, /etc's entries */
		D = R + 32u + o->gap;
		E = (D + dlen + o->gap + 3u) & ~3u;
		end = E + etc_size;
	} else {                                            /* root, /etc's entries, gap, sys.cfg's data (mkcramfs's order) */
		E = R + 32u;
		D = E + etc_size + o->gap;
		end = D + dlen;
	}
	if ((u64)end + 4u > cap)
		return 0;
	memset(out, 0, cap);
	for (u32 i = 0; i < F; i++)
		out[i] = (u8)('T' + i % 5u);                 /* a container header: never the magic */
	for (u32 i = 0; i < o->gap; i++)                    /* another file's data: never the magic */
		out[(o->cfg_first ? R + 32u : E + etc_size) + i] = (u8)(0x80u + i % 61u);
	/* the root: "bin" (an empty directory), then "etc" */
	pos = R;
	pos += put_ent(out + pos, o->big, "bin", M_DIR, 0, 0);
	pos += put_ent(out + pos, o->big, o->no_etc ? "usr" : "etc", M_DIR, etc_size, E - F);
	files += 2;
	/* /etc: decoys, "passwd", then "sys.cfg" */
	pos = E;
	for (u32 i = 0; i < o->decoys; i++) {
		char nm[5];
		snprintf(nm, sizeof nm, "d%03u", i % 1000u);
		pos += put_ent(out + pos, o->big, nm, M_REG, 0, 0);
		files++;
	}
	pos += put_ent(out + pos, o->big, "passwd", M_REG, 0, 0);
	if (cfg_ino)
		*cfg_ino = pos;
	pos += put_ent(out + pos, o->big, "sys.cfg", o->cfg_mode ? o->cfg_mode : M_REG, cl, D - F);
	files += 2;
	/* sys.cfg's data: the block-pointer table, then each block's zlib stream */
	if (cfg_tab)
		*cfg_tab = D;
	pos = D + nb * 4u;
	for (u32 b = 0; b < nb; b++) {
		if (o->zblk) {
			memcpy(out + pos, o->zblk, o->zlen);
			pos += o->zlen;
		} else {
			u32 k = cl - b * 4096u < 4096u ? cl - b * 4096u : 4096u;
			const u8 *src = (const u8 *)cfg + b * 4096u;
			out[pos++] = 0x78; out[pos++] = 0x01;      /* CM 8, 32 KiB window, check bits: 0x7801 % 31 == 0 */
			out[pos++] = 0x01;                         /* BFINAL, stored */
			out[pos++] = (u8)k; out[pos++] = (u8)(k >> 8);
			out[pos++] = (u8)~k; out[pos++] = (u8)(~k >> 8);
			memcpy(out + pos, src, k);
			pos += k;
			p32(out + pos, true, adl(src, k));
			pos += 4;
		}
		p32(out + D + 4u * b, o->big, pos - F);
	}
	pos = (pos + 3u) & ~3u;
	if (o->cfg_first)
		pos = (end + 3u) & ~3u;
	/* the superblock */
	p32(out + S, o->big, 0x28cd3d45u);
	p32(out + S + 4, o->big, pos - F);
	p32(out + S + 8, o->big, 0x3u);                     /* FSID_VERSION_2 | SORTED_DIRS */
	memcpy(out + S + 16, "Compressed ROMFS", 16);
	p32(out + S + 44, o->big, files + 1u);
	memcpy(out + S + 48, "Compressed", 10);
	put_ino(out + S + 64, o->big, M_DIR, 32, 0, R - F);
	return pos;
}

/* ================================================================================ a reader over memory */
static struct {
	const u8 *p;
	u32 n;
	u32 calls;
	u32 fail_after;      /* 0: never; else the call number that fails */
	bool short_read;
} M;

static long mrd(void *u, u32 off, u8 *buf, u32 n)
{
	u32 k;
	(void)u;
	M.calls++;
	if (M.fail_after && M.calls >= M.fail_after)
		return -5;
	if (off >= M.n)
		return 0;
	k = M.n - off < n ? M.n - off : n;
	if (M.short_read && k > 1u)
		k--;
	memcpy(buf, M.p + off, k);
	return (long)k;
}

/* ================================================================================ the STREAM
 * Every image run() reads with the copy reader is also fed to the stream reader (omcid_fwver_stream_*), in the chunkings below
 * — a baseline section (31), a driver window (32 x 31), and (g_schunks 3) single bytes — and the two results must be EQUAL,
 * field by field: the stream is the same reader over held bytes, so on mkcramfs's layout no image may read differently. */ /*@ W850 */
static struct omcid_fwver_stream g_s;
static u32 g_scmp, g_sdiff, g_schunks = 2;
static char g_sfirst[120];
static const u32 SCHUNK[] = { 31u, 992u, 1u };

static bool fw_eq(const struct omcid_fwver *a, const struct omcid_fwver *b)
{
	return a->format == b->format && a->source == b->source && a->why == b->why && a->cramfs == b->cramfs &&
	       a->big_endian == b->big_endian && a->offset == b->offset && a->fs_size == b->fs_size && a->files == b->files &&
	       memcmp(a->version, b->version, sizeof a->version) == 0;
}

/* the stream over img's n bytes, fed `chunk` at a time; its result */
static bool stream_run(const u8 *img, u32 n, u32 chunk, struct omcid_fwver *r)
{
	omcid_fwver_stream_init(&g_s, n);
	for (u32 o = 0; o < n;) {
		u32 k = n - o < chunk ? n - o : chunk;
		omcid_fwver_stream_feed(&g_s, img + o, k);
		o += k;
	}
	return omcid_fwver_stream_result(&g_s, r);
}

static bool run(const u8 *img, u32 n, struct omcid_fwver *r)
{
	bool ok;
	memset(&M, 0, sizeof M);
	M.p = img;
	M.n = n;
	ok = omcid_fwver_cramfs(mrd, NULL, n, r);
	for (u32 c = 0; c < g_schunks; c++) {
		struct omcid_fwver q;
		bool sok = stream_run(img, n, SCHUNK[c], &q);
		g_scmp++;
		if (sok != ok || !fw_eq(&q, r)) {
			if (!g_sdiff++)
				snprintf(g_sfirst, sizeof g_sfirst, "%u bytes, chunk %u: copy %d why %u, stream %d why %u", n, SCHUNK[c],
					 ok, r->why, sok, q.why);
		}
	}
	return ok;
}

static void stream_expect(const char *group, u32 min)
{
	char n[260];
	snprintf(n, sizeof n, "fwver: stream == copy over every image of %s (%u comparisons, at least %u)%s%s", group, g_scmp, min,
		 g_sdiff ? " — first difference: " : "", g_sdiff ? g_sfirst : "");
	expect(g_sdiff == 0 && g_scmp >= min, n);
	g_scmp = g_sdiff = 0;
}

static bool ver_is(const struct omcid_fwver *r, const char *v)
{
	u8 w[OMCID_FWVER_LEN];
	memset(w, 0, sizeof w);
	memcpy(w, v, strlen(v));
	return memcmp(r->version, w, sizeof w) == 0;
}

static u8 g_b[96 * 1024];
static u8 g_c[96 * 1024];

/* a real zlib stream (python3 zlib.compress(text, 9) — a DYNAMIC-Huffman block) of a 3,691-byte sys.cfg: 6 header lines,
 * 60 pairs "# option N: the behaviour of feature 7N" / "OPT_NNN = value_N%5", then "#sw version", "SWVER=3FE49717AOCK38",
 * " ", "PRJ = FT", each ending in \n */
static const u8 ZCFG[] = {
	0x78,0xda,0x7d,0xd7,0xcb,0x4a,0x5c,0x41,0x14,0x85,0xe1,0xf9,0x79,0x8a,0x02,0xe7,0x52,0xfb,0x52,0xe7,0x12,0x70,0x90,0x74,
	0x34,0x98,0x0b,0x8a,0x97,0x64,0x28,0x2d,0x39,0xa2,0x60,0xd2,0xa1,0xed,0x36,0xaf,0x9f,0x16,0x16,0xdd,0x04,0x16,0x6b,0x5e,
	0xff,0x64,0xf3,0x51,0xbb,0xea,0x68,0xb1,0x7d,0xd9,0xac,0x7e,0xcd,0xeb,0x6e,0x71,0x7b,0x7d,0x73,0xf1,0xed,0xf4,0xea,0x64,
	0x71,0xfe,0xa9,0x2b,0xdd,0xd1,0xcb,0xdf,0xb2,0x9e,0x97,0xcf,0xe5,0x7e,0xfb,0xf4,0xfc,0xb3,0xbc,0xce,0xeb,0x97,0xa7,0xd5,
	0xef,0xee,0xfa,0xc7,0x87,0xdb,0xf3,0xaf,0x1f,0xbf,0xef,0xce,0x5d,0xe5,0xb1,0x1f,0x5b,0xb3,0xe3,0x6a,0xf1,0x16,0x94,0xd5,
	0x9f,0xcd,0xee,0x48,0xa9,0xef,0xca,0xe6,0x71,0x2e,0xf7,0xf3,0xe3,0xf2,0xf5,0x69,0xb5,0x5d,0x97,0xd5,0x43,0x79,0x98,0x97,
	0x9b,0xed,0x7a,0x2e,0xb5,0xbb,0xb8,0xbc,0xb9,0xab,0xb5,0x96,0x93,0xf2,0xba,0x7c,0xde,0xce,0x77,0xf5,0x10,0x9a,0x08,0x07,
	0x84,0xb6,0x0f,0xed,0x10,0xba,0x08,0x2d,0x51,0xfa,0xbe,0xf4,0x43,0x19,0xa2,0x74,0x43,0x19,0xfb,0x32,0x0e,0x65,0xaa,0x72,
	0x44,0x99,0xfb,0x32,0x0f,0x65,0x13,0x65,0x34,0x94,0x8d,0x0d,0xa8,0x17,0x65,0x3a,0xca,0x9e,0x4d,0x68,0x50,0xe5,0x84,0x72,
	0x60,0x13,0x1a,0x45,0xd9,0x7a,0x94,0x23,0x9b,0xd0,0x24,0xca,0x3e,0x50,0x4e,0x6c,0x42,0xa6,0x08,0x0d,0x30,0x64,0xdc,0x90,
	0x44,0x04,0x45,0x46,0x15,0x99,0x62,0x34,0x82,0x91,0x51,0x46,0xa6,0x1c,0x4d,0x70,0x64,0xd4,0x91,0x29,0x48,0x13,0x20,0x19,
	0x85,0x64,0x4a,0x92,0x55,0x50,0x32,0x4a,0xc9,0x94,0x25,0x33,0x60,0x32,0x8a,0xc9,0x06,0xd9,0x82,0x93,0x51,0x4e,0xa6,0x3c,
	0x99,0x03,0x94,0x51,0x50,0xa6,0x44,0x59,0x80,0x94,0x51,0x52,0x5e,0xe5,0x1d,0x01,0x53,0x4e,0x4d,0xb9,0xc9,0x16,0xa8,0x9c,
	0x5f,0x4d,0xf2,0x6e,0x6a,0x50,0xe5,0x54,0x95,0x2b,0x55,0xd6,0x83,0x95,0x53,0x56,0x9e,0xb2,0x85,0x2b,0xa7,0xae,0x5c,0xba,
	0x1a,0xe0,0xca,0xa9,0x2b,0x97,0xae,0x46,0xb8,0x72,0xea,0xca,0xa5,0xab,0x11,0xae,0x9c,0xba,0x72,0xe9,0x6a,0x82,0x2b,0xa7,
	0xae,0x5c,0xb9,0xf2,0x0a,0x57,0x4e,0x5d,0x45,0x95,0x1b,0x04,0xae,0x82,0xba,0x0a,0x93,0x2d,0x5c,0x05,0x75,0x15,0xca,0x95,
	0x3b,0x5c,0x05,0x5f,0x7a,0x72,0xeb,0x05,0x5c,0x05,0x75,0x15,0x72,0xef,0x05,0x5c,0x05,0x75,0x15,0xca,0x95,0x27,0x5c,0x05,
	0x75,0x15,0xca,0x95,0x37,0xb8,0x0a,0xea,0x2a,0x06,0xd9,0xc2,0x55,0x50,0x57,0xa1,0x5c,0x79,0x0f,0x57,0x41,0x5d,0x85,0x74,
	0x35,0xc0,0x55,0x50,0x57,0x29,0x5d,0x8d,0x70,0x95,0xd4,0x55,0x4a,0x57,0x23,0x5c,0x25,0x75,0x95,0xd2,0xd5,0x04,0x57,0x49,
	0x5d,0xa5,0x72,0x15,0x15,0xae,0x92,0x3f,0xa7,0x52,0xb6,0x70,0x95,0xd4,0x55,0xca,0x17,0x95,0xc1,0x55,0x52,0x57,0xa9,0x5c,
	0x85,0xc3,0x55,0x52,0x57,0x39,0xc8,0x16,0xae,0x92,0xba,0x4a,0xe5,0x2a,0x02,0xae,0x92,0xba,0x4a,0xe5,0x2a,0x12,0xae,0x92,
	0xba,0x6a,0x55,0xbe,0x3e,0xe1,0xaa,0x51,0x57,0xcd,0x64,0x0b,0x57,0x8d,0xba,0x6a,0xca,0x55,0xf4,0x70,0xd5,0xa8,0xab,0x26,
	0x5d,0x0d,0x70,0xd5,0xa8,0xab,0x26,0x5d,0x0d,0x70,0xd5,0xf8,0x43,0x5d,0xba,0x1a,0xe1,0xaa,0x51,0x57,0x4d,0xba,0x9a,0xe0,
	0xaa,0x51,0x57,0x4d,0xba,0x9a,0xe0,0xaa,0x51,0x57,0x4d,0xb9,0xca,0x0a,0x57,0x8d,0xba,0x6a,0xca,0x55,0x1a,0x5c,0xb5,0xff,
	0x5c,0xed,0x7e,0x89,0x87,0xaf,0xe1,0xdb,0xaf,0x30,0xce,0x4e,0x73,0x1a,0x6c,0x78,0x7f,0xb1,0xf8,0xb2,0x5b,0x07,0xa5,0xbb,
	0xbc,0xfa,0xbc,0x0b,0xce,0x6e,0xba,0x7f,0xf4,0x78,0x82,0xa0
};
#define ZCFG_PLAIN 3691u

static u32 build_cfg(const struct fwt_opt *base, const char *cfg, struct omcid_fwver *r, bool *ok)
{
	struct fwt_opt o = *base;
	u32 n;
	o.cfg = cfg;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	*ok = n && run(g_b, n, r);
	return n;
}

/* ================================================================================ the good images */
static void t_fwver_good(void)
{
	struct fwt_opt o;
	struct omcid_fwver r;
	u32 n;
	bool ok;
	char big[12000];
	g_schunks = 3;
	g_scmp = g_sdiff = 0;
	memset(&o, 0, sizeof o);
	o.big = true;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(n && ok && ver_is(&r, FWT_SWVER) && r.format == OMCID_FWVER_FMT_CRAMFS && r.source == OMCID_FWVER_SRC_CRAMFS_SYSCFG &&
	       r.why == 0 && r.cramfs && r.big_endian && r.offset == 0 && r.fs_size == n && r.files == 5,
	       "fwver: a big-endian cramfs at 0 (the tester's kind): SWVER read, superblock reported");
	o.big = false;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(ok && ver_is(&r, FWT_SWVER) && !r.big_endian && r.offset == 0, "fwver: a little-endian cramfs at 0");
	o.big = true;
	o.prefix = 512;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(ok && ver_is(&r, FWT_SWVER) && r.offset == 512 && r.fs_size == n - 512u, "fwver: inside a container (a 512-byte tar header)");
	o.big = false;
	o.prefix = 64;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(ok && ver_is(&r, FWT_SWVER) && r.offset == 64, "fwver: inside a container (a 64-byte uImage-style header), little-endian");
	o.prefix = 4092;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(ok && r.offset == 4092, "fwver: the last 4-aligned offset of the first 4 KiB is looked at");
	o.prefix = 4096;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(!ok && r.format == OMCID_FWVER_FMT_UNKNOWN && r.why == OMCID_FWVER_WHY_NO_FORMAT,
	       "fwver: a superblock past the first 4 KiB is not looked for (no_known_format)");
	memset(&o, 0, sizeof o);
	o.big = true;
	o.pad = true;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(ok && ver_is(&r, FWT_SWVER) && r.offset == 512, "fwver: mkcramfs -p (the superblock at 512, offsets from the pad's start)");
	o.prefix = 1024;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(ok && ver_is(&r, FWT_SWVER) && r.offset == 1536, "fwver: a padded cramfs inside a container");
	/* several blocks: the SWVER line across the 4 KiB boundary, then on the third block */
	{
		u32 l = 0;
		while (l < 4085u) {
			memcpy(big + l, "# filler\n", 9);
			l += 9;
		}
		strlcpy(big + l, "SWVER=" FWT_SWVER "\nX=1\n", sizeof big - l);
		memset(&o, 0, sizeof o);
		o.big = true;
		n = build_cfg(&o, big, &r, &ok);
		expect(ok && ver_is(&r, FWT_SWVER), "fwver: two blocks, the SWVER line across the 4 KiB boundary");
		l = 0;
		while (l < 9000u) {
			memcpy(big + l, "# filler\n", 9);
			l += 9;
		}
		strlcpy(big + l, "SWVER=3FE49717AOCK39\n", sizeof big - l);
		o.big = false;
		n = build_cfg(&o, big, &r, &ok);
		expect(n && ok && ver_is(&r, "3FE49717AOCK39"), "fwver: three blocks, SWVER on the third (little-endian)");
	}
	/* a real compressed block (dynamic Huffman) */
	memset(&o, 0, sizeof o);
	o.big = true;
	o.zblk = ZCFG;
	o.zlen = sizeof ZCFG;
	o.zplain = ZCFG_PLAIN;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	expect(ok && ver_is(&r, FWT_SWVER), "fwver: a real zlib block (dynamic Huffman, python zlib level 9) inflated");
	/* the line's forms */
	memset(&o, 0, sizeof o);
	o.big = true;
	(void)build_cfg(&o, "  SWVER = 3FE1\r\n", &r, &ok);
	expect(ok && ver_is(&r, "3FE1"), "fwver: `  SWVER = v` with CR LF");
	(void)build_cfg(&o, "SWVER=\"ABC-1.2_x\"\n", &r, &ok);
	expect(ok && ver_is(&r, "ABC-1.2_x"), "fwver: a quoted value");
	(void)build_cfg(&o, "#SWVER=WRONG\n# SWVER=WRONG2\nSWVER=RIGHT\n", &r, &ok);
	expect(ok && ver_is(&r, "RIGHT"), "fwver: a commented SWVER line is not the version");
	(void)build_cfg(&o, "A=1\nSWVER=LAST", &r, &ok);
	expect(ok && ver_is(&r, "LAST"), "fwver: the last line without a newline");
	(void)build_cfg(&o, "SWVER=V1 # the release\n", &r, &ok);
	expect(ok && ver_is(&r, "V1"), "fwver: a trailing comment");
	(void)build_cfg(&o, "SWVERX=NO\nSWVER=\nSWVER=a/b\nSWVER=14CHARSEXACTLY\n", &r, &ok);
	expect(ok && ver_is(&r, "14CHARSEXACTLY"), "fwver: SWVERX, an empty value and a stray character are not versions; 14 characters fit");
	expect(omcid_fwver_format_name(OMCID_FWVER_FMT_CRAMFS) && str_eq(omcid_fwver_format_name(OMCID_FWVER_FMT_CRAMFS), "cramfs") &&
	       str_eq(omcid_fwver_source_name(OMCID_FWVER_SRC_CRAMFS_SYSCFG), "cramfs_sys_cfg") &&
	       str_eq(omcid_fwver_why_name(OMCID_FWVER_WHY_LIMIT), "limit") && !omcid_fwver_why_name(0) &&
	       !omcid_fwver_why_name(200) && omcid_fwver_why_text(200)[0] == 0, "fwver: the words");
	expect(str_eq(omcid_fwver_why_name(OMCID_FWVER_WHY_PASSED), "stream_passed") &&
	       omcid_fwver_why_text(OMCID_FWVER_WHY_PASSED)[0] != 0, "fwver: the stream's word");
	stream_expect("the good images", 3u * 15u);
}

/* ================================================================================ the bad images */
static void patch32(u32 at, bool big, u32 v) { p32(g_b + at, big, v); }

static void t_fwver_bad(void)
{
	struct fwt_opt o;
	struct omcid_fwver r;
	u32 n, ino, tab;
	bool ok;
	char line[300];
	g_schunks = 3;
	g_scmp = g_sdiff = 0;
	memset(&o, 0, sizeof o);
	o.big = true;
#define FRESH() (n = fwt_build(g_b, sizeof g_b, &o, &ino, &tab))
#define WHY(w, name) do { ok = run(g_b, n, &r); expect(!ok && r.why == (w) && r.source == 0, name); } while (0)
	(void)build_cfg(&o, "A=1\nB=2\n", &r, &ok);
	expect(!ok && r.why == OMCID_FWVER_WHY_NO_SWVER && r.format == OMCID_FWVER_FMT_CRAMFS, "fwver: no SWVER line -> no_swver");
	(void)build_cfg(&o, "#SWVER=3FE49717AOCK38\n", &r, &ok);
	expect(!ok && r.why == OMCID_FWVER_WHY_NO_SWVER, "fwver: only a commented SWVER -> no_swver");
	(void)build_cfg(&o, "SWVER=3FE49717AOCK38X\nSWVER=SHORT\n", &r, &ok);
	expect(!ok && r.why == OMCID_FWVER_WHY_SWVER_LONG, "fwver: 15 characters -> swver_too_long (the FIRST line decides)");
	memset(line, 'A', sizeof line);
	memcpy(line, "SWVER=", 6);
	line[sizeof line - 2] = '\n';
	line[sizeof line - 1] = 0;
	(void)build_cfg(&o, line, &r, &ok);
	expect(!ok && r.why == OMCID_FWVER_WHY_SWVER_LONG, "fwver: a 300-character SWVER line -> swver_too_long");
	(void)build_cfg(&o, "", &r, &ok);
	expect(!ok && r.why == OMCID_FWVER_WHY_NO_SWVER, "fwver: an empty sys.cfg -> no_swver");
	o.no_etc = true;
	FRESH();
	WHY(OMCID_FWVER_WHY_NO_SYSCFG, "fwver: no /etc -> no_sys_cfg");
	o.no_etc = false;
	o.cfg_mode = M_LNK;
	FRESH();
	WHY(OMCID_FWVER_WHY_NO_SYSCFG, "fwver: /etc/sys.cfg a symlink -> not followed (no_sys_cfg)");
	o.cfg_mode = 0;
	o.decoys = OMCID_FWVER_DIR_MAX + 10u;
	FRESH();
	WHY(OMCID_FWVER_WHY_LIMIT, "fwver: more /etc entries than the bound before sys.cfg -> limit");
	o.decoys = 100;
	FRESH();
	ok = run(g_b, n, &r);
	expect(ok, "fwver: 100 entries before sys.cfg are walked");
	o.decoys = 0;
	/* the superblock */
	FRESH();
	patch32(8, true, 0x803u);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: EXT_BLOCK_POINTERS (0x800) refused -> cramfs_malformed");
	FRESH();
	patch32(8, true, 0x10003u);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: an unknown flag refused -> cramfs_malformed");
	FRESH();
	patch32(4, true, 40);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a superblock size under 76 -> cramfs_malformed");
	FRESH();
	patch32(4, true, 120);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: an offset past the superblock's size -> cramfs_malformed");
	FRESH();
	patch32(4, true, tab + 8u);                              /* the filesystem ends inside sys.cfg's first block */
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a block past the superblock's size -> cramfs_malformed (not read)");
	FRESH();
	put_ino(g_b + 64, true, M_REG, 32, 0, 76);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a root that is not a directory -> cramfs_malformed");
	FRESH();
	g_b[20] ^= 0x20;
	WHY(OMCID_FWVER_WHY_NO_FORMAT, "fwver: the magic without the signature is not a cramfs -> no_known_format");
	/* directory entries */
	FRESH();
	put_ino(g_b + 76 + 16, true, M_DIR, 0xffffffu, 4, 108);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a directory reaching past the filesystem -> cramfs_malformed");
	FRESH();
	put_ino(g_b + 108, true, M_REG, 0, 252, 0);                 /* /etc's first entry: a name past the directory */
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a name longer than its directory -> cramfs_malformed");
	FRESH();
	put_ino(g_b + 108, true, M_REG, 0, 0, 0);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a 0-length name -> cramfs_malformed");
	/* sys.cfg's inode and blocks */
	FRESH();
	put_ino(g_b + ino, true, M_REG, OMCID_FWVER_CFG_MAX + 1u, 8, tab);
	WHY(OMCID_FWVER_WHY_SYSCFG_BAD, "fwver: a sys.cfg over 128 KiB -> sys_cfg_unreadable (before any block is read)");
	FRESH();
	put_ino(g_b + ino, true, M_REG, (u32)strlen(fwt_cfg_default) + 50u, 8, tab);
	WHY(OMCID_FWVER_WHY_SYSCFG_BAD, "fwver: a block inflating to less than the inode's size -> sys_cfg_unreadable");
	FRESH();
	put_ino(g_b + ino, true, M_REG, 10, 8, tab);
	WHY(OMCID_FWVER_WHY_SYSCFG_BAD, "fwver: a block inflating to more than the inode's size -> sys_cfg_unreadable");
	FRESH();
	patch32(tab, true, tab - 1u);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a block pointer before its block's start -> cramfs_malformed");
	FRESH();
	patch32(tab, true, tab + 4u + OMCID_FWVER_COMP_MAX + 1u);
	WHY(OMCID_FWVER_WHY_CRAMFS_BAD, "fwver: a compressed block over 8 KiB -> cramfs_malformed");
	FRESH();
	g_b[tab + 4] = 0x79;
	WHY(OMCID_FWVER_WHY_SYSCFG_BAD, "fwver: a block without a zlib header -> sys_cfg_unreadable");
	FRESH();
	g_b[tab + 5] |= 0x20;
	WHY(OMCID_FWVER_WHY_SYSCFG_BAD, "fwver: a zlib preset dictionary -> sys_cfg_unreadable");
	FRESH();
	g_b[(tab + 4u + 7u + (u32)strlen(fwt_cfg_default)) + 3u] ^= 1u;
	WHY(OMCID_FWVER_WHY_SYSCFG_BAD, "fwver: a wrong Adler-32 -> sys_cfg_unreadable");
	FRESH();
	g_b[tab + 6] = 0x07;                                     /* BTYPE 3 */
	WHY(OMCID_FWVER_WHY_SYSCFG_BAD, "fwver: an invalid deflate block -> sys_cfg_unreadable");
	/* the reader */
	FRESH();
	memset(&M, 0, sizeof M);
	M.p = g_b; M.n = n; M.fail_after = 1;
	ok = omcid_fwver_cramfs(mrd, NULL, n, &r);
	expect(!ok && r.why == OMCID_FWVER_WHY_READ_ERROR && r.format == OMCID_FWVER_FMT_UNKNOWN, "fwver: the reader fails at once -> read_error");
	o.decoys = 400;                                          /* /etc past the first 4 KiB the scan cached */
	FRESH();
	o.decoys = 0;
	memset(&M, 0, sizeof M);
	M.p = g_b; M.n = n; M.fail_after = 2;
	ok = omcid_fwver_cramfs(mrd, NULL, n, &r);
	expect(!ok && r.why == OMCID_FWVER_WHY_READ_ERROR && r.format == OMCID_FWVER_FMT_CRAMFS,
	       "fwver: the reader fails after the superblock -> read_error, a cramfs");
	FRESH();
	memset(&M, 0, sizeof M);
	M.p = g_b; M.n = n; M.short_read = true;
	ok = omcid_fwver_cramfs(mrd, NULL, n, &r);
	expect(!ok && r.why == OMCID_FWVER_WHY_READ_ERROR, "fwver: a short read inside the image -> read_error");
	ok = omcid_fwver_cramfs(NULL, NULL, n, &r);
	expect(!ok && r.why == OMCID_FWVER_WHY_NOT_KEPT && r.format == OMCID_FWVER_FMT_UNKNOWN, "fwver: no reader -> not_kept");
	ok = run(g_b, 3, &r);
	expect(!ok && r.why == OMCID_FWVER_WHY_NO_FORMAT, "fwver: a 3-byte image -> no_known_format");
	ok = run(g_b, 0, &r);
	expect(!ok && r.why == OMCID_FWVER_WHY_NO_FORMAT, "fwver: an empty image -> no_known_format");
	stream_expect("the bad images", 3u * 25u);
#undef FRESH
#undef WHY
}

/* ================================================================================ truncation and fuzz */
static u32 g_rng = 0x2545f491u;
static u32 rnd(void)
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}

static bool sane(const struct omcid_fwver *r, bool ok)
{
	if (!ok)
		return r->source == 0 && r->why >= OMCID_FWVER_WHY_NOT_KEPT && r->why <= OMCID_FWVER_WHY_LIMIT &&
		       (r->format == OMCID_FWVER_FMT_CRAMFS || r->format == OMCID_FWVER_FMT_UNKNOWN);
	if (r->format != OMCID_FWVER_FMT_CRAMFS || r->source != OMCID_FWVER_SRC_CRAMFS_SYSCFG || r->why || !r->version[0])
		return false;
	for (u32 i = 0, end = 0; i < OMCID_FWVER_LEN; i++) {
		char c = (char)r->version[i];
		if (!c) {
			end = 1;
			continue;
		}
		if (end || !((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '_' ||
			     c == '-'))
			return false;
	}
	return true;
}

static void t_fwver_truncated_fuzz(void)
{
	struct fwt_opt o;
	struct omcid_fwver r;
	u32 n, nt = 0, nok = 0, bad = 0, budget = 0;
	bool ok;
	g_schunks = 1;                                           /* (one chunking: 4,500 cuts + 8,000 fuzzed images) */
	g_scmp = g_sdiff = 0;
	memset(&o, 0, sizeof o);
	o.big = true;
	o.zblk = ZCFG;
	o.zlen = sizeof ZCFG;
	o.zplain = ZCFG_PLAIN;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	/* the tester's case: the OLT's image cut short — at every length */
	for (u32 cut = 0; cut < n; cut++) {
		ok = run(g_b, cut, &r);
		if (!ok && r.why == OMCID_FWVER_WHY_TRUNCATED)
			nt++;
		if (ok)
			nok++;
		if (!(ok ? ver_is(&r, FWT_SWVER) : (r.why == OMCID_FWVER_WHY_NO_FORMAT || r.why == OMCID_FWVER_WHY_TRUNCATED)))
			bad++;
	}
	expect(bad == 0 && nt > 0 && nok < 4u, "fwver: cut at every length short of the end -> truncated (or no_known_format "
	       "before the superblock), never a crash, never a wrong version (only the alignment padding may go)");
	/* the superblock's size larger than the image: what the tester's PARTIAL push looks like */
	patch32(4, true, n * 2u);
	ok = run(g_b, n, &r);
	expect(ok && r.fs_size == n * 2u, "fwver: a superblock size past the image's end, sys.cfg inside it -> read");
	/* byte flips in a good image, both orders; random images that carry a valid superblock head */
	for (u32 it = 0; it < 6000u; it++) {
		u32 flips = 1u + rnd() % 4u;
		o.big = (it & 1u) != 0;
		o.zblk = (it & 2u) ? ZCFG : NULL;
		o.prefix = (it & 4u) ? 64u : 0u;
		n = fwt_build(g_c, sizeof g_c, &o, NULL, NULL);
		for (u32 f = 0; f < flips; f++)
			g_c[rnd() % n] ^= (u8)(1u << (rnd() % 8u));
		ok = run(g_c, n, &r);
		if (!sane(&r, ok))
			bad++;
		budget += M.calls;
	}
	for (u32 it = 0; it < 2000u; it++) {
		n = 76u + rnd() % 4000u;
		for (u32 i = 0; i < n; i++)
			g_c[i] = (u8)rnd();
		p32(g_c, (it & 1u) != 0, 0x28cd3d45u);
		memcpy(g_c + 16, "Compressed ROMFS", 16);
		if (it & 2u)
			p32(g_c + 8, (it & 1u) != 0, 0x3u);
		ok = run(g_c, n, &r);
		if (!sane(&r, ok))
			bad++;
	}
	expect(bad == 0, "fwver: 8000 fuzzed images (flips + random bodies) -> a sane result every time (ASan/UBSan on the host)");
	expect(budget > 0, "fwver: the fuzz reached the reader");
	stream_expect("the cuts and the fuzz", 8000u);
	g_schunks = 2;
}

/* ================================================================================ the stream past its head
 * Images whose /etc and sys.cfg lie past the OMCID_FWVER_HEAD bytes the stream always holds: what it holds as ranges, when it
 * re-runs, the bounds of its window, and the one layout it cannot read (a backward reference past the head). Every check is
 * named "fwver: stream" (cli_mutants.py group FV). */ /*@ W850 */
static void t_fwver_stream(void)
{
	struct fwt_opt o;
	struct omcid_fwver r, q;
	u32 n;
	bool ok, sok, all = true;
	char nm[200];
	g_schunks = 3;
	g_scmp = g_sdiff = 0;
	expect(sizeof(struct omcid_fwver_stream) <= OMCID_FWVER_HEAD + OMCID_FWVER_ARENA + 1024u &&
	       OMCID_FWVER_HEAD + OMCID_FWVER_ARENA <= 48u * 1024u,
	       "fwver: stream — the window is at most 48 KiB + 1 KiB, whatever the image's size");
	/* mkcramfs's order with sys.cfg's data 40 KiB in: the version, the ranges it held, the re-runs */
	memset(&o, 0, sizeof o);
	o.big = true;
	o.zblk = ZCFG;
	o.zlen = sizeof ZCFG;
	o.zplain = ZCFG_PLAIN;
	o.gap = 40000u;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	sok = stream_run(g_b, n, 992u, &q);
	expect(n > 40000u && ok && sok && ver_is(&q, FWT_SWVER) && fw_eq(&q, &r) && g_s.runs >= 3u && g_s.nr == 2u &&
	       g_s.used == 4u + sizeof ZCFG,
	       "fwver: stream — sys.cfg 40 KiB in (a real zlib block): read; held its table and its block (4 + the block's bytes), "
	       "nothing else, in >= 3 runs");
	/* every chunking from one byte to a whole window, and a feed in one piece */
	for (u32 c = 1; c <= 8208u; c = c < 64u ? c + 1u : c * 3u) {
		sok = stream_run(g_b, n, c, &q);
		if (!sok || !fw_eq(&q, &r))
			all = false;
	}
	sok = stream_run(g_b, n, n, &q);
	expect(all && sok && fw_eq(&q, &r), "fwver: stream — the same version whatever the bytes per feed (1..8208, the whole image)");
	/* /etc's entries straddle the head's end (1,100 decoys: 17,640 bytes from offset 108): held from the head + the stream */
	o.decoys = 1100u;
	o.gap = 20000u;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	sok = stream_run(g_b, n, 992u, &q);
	expect(ok && sok && fw_eq(&q, &r) && g_s.nr == 3u, "fwver: stream — /etc across the head's end, sys.cfg 36 KiB in: read "
	       "(the directory held as one range)");
	sok = stream_run(g_b, n, 8208u, &q);
	expect(sok && fw_eq(&q, &r), "fwver: stream — the same in 8 KiB windows (the feed is cut at the byte a run waits for)");
	/* /etc larger than the window (2,100 decoys, ~34 KB past the head): the window's bound, not a crash — the copy reads it */
	o.decoys = 2100u;
	o.gap = 0;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	g_schunks = 0;
	ok = run(g_b, n, &r);
	sok = stream_run(g_b, n, 992u, &q);
	expect(ok && !sok && q.why == OMCID_FWVER_WHY_LIMIT && q.format == OMCID_FWVER_FMT_CRAMFS && q.source == 0 &&
	       g_s.used <= OMCID_FWVER_ARENA && g_s.nr <= OMCID_FWVER_RANGES,
	       "fwver: stream — an /etc past the head larger than the window -> limit (the copy reads it); the window never overflows");
	/* a backward reference past the head (sys.cfg's data at 20 KiB, /etc's entries after it): gone by -> stream_passed */
	memset(&o, 0, sizeof o);
	o.big = false;
	o.gap = 20000u;
	o.cfg_first = true;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	sok = stream_run(g_b, n, 31u, &q);
	expect(n && ok && ver_is(&r, FWT_SWVER) && !sok && q.why == OMCID_FWVER_WHY_PASSED && q.format == OMCID_FWVER_FMT_CRAMFS,
	       "fwver: stream — sys.cfg's data before the directory naming it, past the head -> stream_passed (the copy reads it)");
	/* the same backward layout INSIDE the head: read (the head holds everything already fed) */
	o.gap = 3000u;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	ok = run(g_b, n, &r);
	sok = stream_run(g_b, n, 31u, &q);
	expect(n < OMCID_FWVER_HEAD && ok && sok && fw_eq(&q, &r), "fwver: stream — a backward reference inside the head -> read");
	g_schunks = 3;
	/* fewer bytes fed than declared: the result is truncated (a cramfs) or no_known_format, and never a version */
	memset(&o, 0, sizeof o);
	o.big = true;
	o.gap = 30000u;
	n = fwt_build(g_b, sizeof g_b, &o, NULL, NULL);
	omcid_fwver_stream_init(&g_s, n);
	omcid_fwver_stream_feed(&g_s, g_b, n - 100u);
	sok = omcid_fwver_stream_result(&g_s, &q);
	expect(!sok && q.why == OMCID_FWVER_WHY_TRUNCATED && q.format == OMCID_FWVER_FMT_CRAMFS,
	       "fwver: stream — the End before the bytes the reader waits for -> truncated");
	omcid_fwver_stream_init(&g_s, n);
	omcid_fwver_stream_feed(&g_s, g_b, 1000u);
	sok = omcid_fwver_stream_result(&g_s, &q);
	expect(!sok && q.why == OMCID_FWVER_WHY_NO_FORMAT && g_s.runs == 0u,
	       "fwver: stream — the End before the head -> no_known_format, the reader never ran");
	/* bytes past the declared size are not the image's; a feed after the version changes nothing */
	omcid_fwver_stream_init(&g_s, n);
	omcid_fwver_stream_feed(&g_s, g_b, n);
	{
		u32 runs = g_s.runs, pos = g_s.pos;
		omcid_fwver_stream_feed(&g_s, g_b, 5000u);
		sok = omcid_fwver_stream_result(&g_s, &q);
		expect(sok && ver_is(&q, FWT_SWVER) && g_s.runs == runs && g_s.pos == pos,
		       "fwver: stream — bytes past the declared size or after the version: ignored");
	}
	omcid_fwver_stream_init(&g_s, 0);
	expect(!omcid_fwver_stream_result(&g_s, &q) && q.why == OMCID_FWVER_WHY_NO_FORMAT, "fwver: stream — an empty image -> no_known_format");
	/* the gap / backward layouts under random flips: the stream equals the copy, or (backward past the head) reports
	 * stream_passed / limit — never a different version, never past its window */
	{
		u32 bad = 0, diff = 0;
		static u8 img[96 * 1024];
		for (u32 it = 0; it < 600u; it++) {
			memset(&o, 0, sizeof o);
			o.big = (it & 1u) != 0;
			o.gap = 17000u + rnd() % 30000u;
			o.cfg_first = (it % 5u) == 4u;
			o.decoys = rnd() % 300u;
			o.zblk = (it & 2u) ? ZCFG : NULL;
			o.zlen = sizeof ZCFG;
			o.zplain = ZCFG_PLAIN;
			n = fwt_build(img, sizeof img, &o, NULL, NULL);
			for (u32 f = rnd() % 3u; f; f--)
				img[rnd() % n] ^= (u8)(1u << (rnd() % 8u));
			g_schunks = 0;
			ok = run(img, n, &r);
			sok = stream_run(img, n, 1u + rnd() % 2000u, &q);
			if (g_s.used > OMCID_FWVER_ARENA || g_s.nr > OMCID_FWVER_RANGES || (sok && !sane(&q, sok)))
				bad++;
			if (!(sok == ok && fw_eq(&q, &r)) &&
			    !(!sok && (q.why == OMCID_FWVER_WHY_PASSED || q.why == OMCID_FWVER_WHY_LIMIT)))
				diff++;
		}
		snprintf(nm, sizeof nm, "fwver: stream — 600 flipped images past the head: equal to the copy or passed / limit, the "
			 "window never over its bounds (%u bad, %u different)", bad, diff);
		expect(bad == 0 && diff == 0, nm);
	}
	g_schunks = 2;
	stream_expect("the stream's own images", 3u);
}

OMCID_UTEST(t_fwver_good);
OMCID_UTEST(t_fwver_bad);
OMCID_UTEST(t_fwver_truncated_fuzz);
OMCID_UTEST(t_fwver_stream);
