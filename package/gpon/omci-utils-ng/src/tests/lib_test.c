/* SPDX-License-Identifier: GPL-2.0-only */
/*@ lib_test.c — unit tests for omci-utils-ng's libraries (lib/).
 *
 * Built twice:
 *   · host (x86_64, -DRT_HOST_TEST, ASan+UBSan): the PURE tier only, plus DIFFERENTIAL tests against the host libc
 *     (printf family, strto*) and against a transliteration of U-Boot's fw_env_write (the model of record).
 *   · MIPS (static, libc-free, run under qemu-mips-static): the PURE tests again ON THE TARGET ISA/ENDIANNESS, plus
 *     every SYS module (files, locks, FIFOs, poll, timerfd, signals, spawn, event loop, syslog, UCI commit, U-Boot env
 *     write path on a SYNTHETIC file image with the unit's layout).
 * The spare's mtd1 dump is only READ, in place, by the env codec test (DECISIONS D12(4)); nothing copies it.
 * usage: lib_test <scratch-dir> <spare_mtd1_uboot_env.bin> <stock2 rootfs/etc>
 * ⛔ Values from the env dump and the stock2 configs are NEVER printed (they hold goi_config, serials, passwords):
 *    failures print names and offsets only.
 */
#include <sys/stat.h>
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "arena/arena.h"
#include "crc32/crc32.h"
#include "sha256/sha256.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "evloop/evloop.h"
#include "slog/slog.h"
#include "gpon/gpon.h"
#include "ucf/ucf.h"
#include "uenv/uenv.h"
#include "mtd/mtd.h"
#include "json/json.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <time.h>
#include <syslog.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <sys/timerfd.h>
#include "ucf/ucf.h"
#include "uenv/uenv.h"

#pragma GCC diagnostic ignored "-Wformat"
#pragma GCC diagnostic ignored "-Wformat-extra-args"
#pragma GCC diagnostic ignored "-Wformat-overflow"

#ifdef HOST_TEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <dirent.h>
#include <sys/stat.h>
#define T_PRINT(...) printf(__VA_ARGS__)
#else
#include <signal.h>
#include <sys/ioctl.h>
#include <mtd/mtd-user.h>
#define T_PRINT(...) dprintf(1, __VA_ARGS__)
#endif

static int n_pass, n_fail;
static const char *g_section = "";
/*@ the test's read-backs, composed from the library's API (W908: lib/ holds what a program calls) — a string option's
 * value (NULL if absent or a list), and the HMAC in one call */
static const char *ucf_get(const ucf_pkg *p, const char *sec, const char *opt)
{
	ucf_opt *o = ucf_find_opt(ucf_find_sec(p, sec), opt);
	return (o && !o->is_list) ? o->vals->v : NULL;
}
static void hmac_sha256(const void *key, size_t klen, const void *data, size_t n, u8 out[SHA256_LEN])
{
	struct hmac_sha256 m;
	hmac_sha256_init(&m, key, klen);
	hmac_sha256_update(&m, data, n);
	hmac_sha256_final(&m, out);
}

#define CHECK(cond, ...)                                                                                     \
	do {                                                                                                 \
		if (cond) n_pass++;                                                                          \
		else {                                                                                       \
			n_fail++;                                                                            \
			T_PRINT("FAIL [%s] %s:%d: ", g_section, __FILE__, __LINE__);                         \
			T_PRINT(__VA_ARGS__);                                                                \
			T_PRINT("\n");                                                                       \
		}                                                                                            \
	} while (0)
#define SECTION(name) (g_section = (name))

/* ---------------------------------------------------------------------------------------- platform shims */
static char g_scratch[200];
static u8 g_big[600 * 1024];          /* the 512 KiB env dump + slack */

static long t_read_file(const char *path, void *buf, size_t cap)
{
#ifdef HOST_TEST
	FILE *f = fopen(path, "rb");
	if (!f) return -ENOENT;
	size_t n = fread(buf, 1, cap, f);
	int more = fgetc(f) != EOF;
	fclose(f);
	return more ? -EFBIG : (long)n;
#else
	int fd = open(path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	long n = io_read_full(fd, buf, cap);
	char x;
	if (n == (long)cap && read(fd, &x, 1) > 0) n = -EFBIG;
	close(fd);
	return n;
#endif
}

static u32 g_rng = 0x12345678;
static u32 rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

/*@ n bytes that END exactly where readable memory ends, so reading one byte past them faults: an exact-size heap block
 * under ASan (host), the tail of a page whose successor is unmapped (MIPS/qemu). W487 F4/F8 regression. */
#ifdef HOST_TEST
static u8 *edge_buf(const void *src, size_t n) { u8 *p = malloc(n ? n : 1); memcpy(p, src, n); return p; }
static void edge_free(u8 *p) { free(p); }
#else
static u8 *g_edge_page;
static u8 *edge_buf(const void *src, size_t n)
{
	if (!g_edge_page) {
		void *m = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED) return NULL;
		munmap((u8 *)m + 4096, 4096);
		g_edge_page = m;
	}
	u8 *p = g_edge_page + 4096 - n;
	memcpy(p, src, n);
	return p;
}
static void edge_free(u8 *p) { (void)p; }
#endif

/* ======================================================================================== PURE: memory */
/*@ lib/gpon/cli_join.c — the vendor CLIs' argument join (gpon.h "the CLI text"; W917, #658 F-Q) against a model written out
 * here: each word + one space; "help" for no word; the running-total bound drops the first word that reaches it and every later
 * one; the bound clamped to the buffer */
/*@ lib/json jv_str — ONE READING OF AN ESCAPED CHARACTER (W1334 part M7 (a0)): every \uXXXX is its character's UTF-8 bytes
 * (U+0080-U+07FF two bytes, a surrogate pair one four-byte character); a lone surrogate or a cut escape is no string; raw bytes
 * are kept as they are. The same reading in common/omng_ubus.c (jv_esc_utf8) */
static void test_json(void)
{
	static const struct { const char *json, *want; } T[] = {
		{ "\"A\\u0041\"", "AA" },
		{ "\"Caf\\u00e9\"", "Caf\xc3\xa9" },
		{ "\"\\u00e7\\u00f1\\u00c3\"", "\xc3\xa7\xc3\xb1\xc3\x83" },
		{ "\"\\u0080\\u07ff\"", "\xc2\x80\xdf\xbf" },
		{ "\"\\u0800\\u2014\\uffff\"", "\xe0\xa0\x80\xe2\x80\x94\xef\xbf\xbf" },
		{ "\"\\ud83d\\ude00!\"", "\xf0\x9f\x98\x80!" },
		{ "\"\\udbff\\udfff\"", "\xf4\x8f\xbf\xbf" },
		{ "\"raw \xc3\xa7 \xe2\x80\x94\"", "raw \xc3\xa7 \xe2\x80\x94" },
		{ "\"\\ud800\"", NULL }, { "\"\\udc00x\"", NULL }, { "\"\\ud800\\u0041\"", NULL },
		{ "\"\\u00\"", NULL }, { "\"\\u00g9\"", NULL },
	};
	SECTION("json");
	for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
		char out[64];
		struct jv v = jv_at(T[i].json, T[i].json + strlen(T[i].json));
		bool ok = jv_str(v, out, sizeof out);
		CHECK(T[i].want ? ok && !strcmp(out, T[i].want) : !ok, "jv_str case %u (%s): %s", (unsigned)i, T[i].json,
		      ok ? "read" : "no string");
	}
	{
		char out[4];
		struct jv v = jv_at("\"ab\\u00e9\"", "\"ab\\u00e9\"" + 10);
		CHECK(!jv_str(v, out, sizeof out), "jv_str: a character that does not fit is no string (cap 4: ab + two bytes + NUL)");
	}
	/* jv_bytes — BYTES CARRIED AS CHARACTERS (sfp_daemon.c json_esc's form): every character below U+0100 its byte, escaped or
	 * spelt as itself; a NUL is a byte; a character at or above U+0100 is no byte string */
	{
		static const struct { const char *json; const char *want; long n; } B[] = {
			{ "\"ZQ\\u00e9A0\"", "ZQ\xe9" "A0", 5 },                  /* a byte 0x80-0xff, escaped */
			{ "\"ZQ\xc3\xa9" "A0\"", "ZQ\xe9" "A0", 5 },               /* the same byte spelt as the character itself */
			{ "\"a\\u0000b\\u00ff\"", "a\0b\xff", 4 },              /* a NUL inside, 0xff */
			{ "\"\\u0080\xc2\x80\"", "\x80\x80", 2 },
			{ "\"\\u0100\"", NULL, -1 }, { "\"\xe2\x80\x94\"", NULL, -1 }, { "\"\\ud83d\\ude00\"", NULL, -1 },
			{ "\"\\u00g0\"", NULL, -1 },
		};
		for (size_t i = 0; i < sizeof B / sizeof B[0]; i++) {
			u8 out[16];
			struct jv v = jv_at(B[i].json, B[i].json + strlen(B[i].json));
			long n = jv_bytes(v, out, sizeof out);
			CHECK(n == B[i].n && (n < 0 || !memcmp(out, B[i].want, (size_t)n)), "jv_bytes case %u: %ld bytes (want %ld)",
			      (unsigned)i, n, B[i].n);
		}
		u8 two[2];
		struct jv v = jv_at("\"abc\"", "\"abc\"" + 5);
		CHECK(jv_bytes(v, two, sizeof two) == -1, "jv_bytes: more bytes than cap is no byte string");
	}
	/*@ jv_s64 (W1433 AU4, APP-07): the whole s64 range at both ends, one past either refused; the WHOLE token — a JSON fraction /
	 * exponent cut, any other text refused. Until AU4 a bound 16 times too small refused from about 5.8e17 and "12abc" read 12 */
	{
		static const struct { const char *t; bool ok; s64 want; } S[] = {
			{ "0", true, 0 }, { "-0", true, 0 }, { "42", true, 42 }, { "-17", true, -17 },
			{ "576460752303423488", true, 576460752303423488LL },
			{ "922337203685477580", true, 922337203685477580LL },
			{ "9223372036854775807", true, INT64_MAX }, { "9223372036854775808", false, 0 },
			{ "-9223372036854775808", true, INT64_MIN }, { "-9223372036854775809", false, 0 },
			{ "99999999999999999999", false, 0 },
			{ "1.5", true, 1 }, { "-2.25e3", true, -2 }, { "3E+2", true, 3 },
			{ "12abc", false, 0 }, { "1.", false, 0 }, { "7e", false, 0 }, { "1.2.3", false, 0 }, { "5x", false, 0 },
			{ "-", false, 0 }, { "abc", false, 0 }, { "true", false, 0 },
		};
		for (size_t i = 0; i < sizeof S / sizeof S[0]; i++) {
			s64 x = 12345;
			struct jv v = { S[i].t, (u32)strlen(S[i].t) };
			bool ok = jv_s64(v, &x);
			CHECK(ok == S[i].ok && (!ok || x == S[i].want), "jv_s64 case %u (%s): %s %lld", (unsigned)i, S[i].t,
			      ok ? "read" : "refused", (long long)x);
		}
		s64 x = 0;
		CHECK(jv_get_s64(jv_at("{\"n\":9223372036854775807}", "{\"n\":9223372036854775807}" + 25), "n", -1) == INT64_MAX &&
		      !jv_s64((struct jv){ "", 0 }, &x), "jv_s64: INT64_MAX through a document; an empty value refused");
	}
}

static void test_cli_join(void)
{
	SECTION("cli join");
	static char buf[GPON_ONU_IO_BUF_SIZE];
	char *const w3[] = { (char *)"lanpcs", (char *)"0", (char *)"0x30" };
	u32 n = gpon_cli_args(buf, sizeof buf, GPON_ONU_CLI_DROP, 3, w3);
	CHECK(n == 14 && strcmp(buf, "lanpcs 0 0x30 ") == 0, "join: three words, a trailing space each (got %u [%s])", n, buf);
	n = gpon_cli_args(buf, sizeof buf, GPON_ONU_CLI_DROP, 0, w3);
	CHECK(n == 4 && strcmp(buf, "help") == 0, "join: no word is help with no space (got %u [%s])", n, buf);
	char *const empty[] = { (char *)"", (char *)"x" };
	n = gpon_cli_args(buf, sizeof buf, GPON_ONU_CLI_DROP, 2, empty);
	CHECK(n == 3 && strcmp(buf, " x ") == 0, "join: an empty word is a space (got %u [%s])", n, buf);
	/* the bound: words of 9 bytes count 10 each — with bound 35 the first three are kept (30 < 35), the 4th reaches 40 */
	struct gpon_join j;
	gpon_join_init(&j, buf, sizeof buf, 35);
	for (int i = 0; i < 6; i++)
		gpon_join_word(&j, "123456789", 9);
	CHECK(j.len == 30 && j.words == 6 && j.total == 60 && strlen(buf) == 30 && buf[29] == ' ',
	      "join: the bound drops the 4th word and every later one (len %u words %u total %u)", j.len, j.words, j.total);
	/* a short word after a dropped long one is dropped too (the total only grows) */
	gpon_join_init(&j, buf, sizeof buf, 12);
	gpon_join_word(&j, "ab", 2);
	gpon_join_word(&j, "0123456789", 10);
	gpon_join_word(&j, "c", 1);
	CHECK(j.len == 3 && strcmp(buf, "ab ") == 0, "join: no word after the bound (got [%s])", buf);
	/* the bound is clamped to the buffer (its NUL kept) */
	char small[8];
	gpon_join_init(&j, small, sizeof small, 1000);
	gpon_join_word(&j, "abc", 3);
	gpon_join_word(&j, "d", 1);
	gpon_join_word(&j, "e", 1);
	CHECK(j.bound == 7 && strcmp(small, "abc d ") == 0 && j.len == 6, "join: bound clamped to cap-1 (got [%s], bound %u)",
	      small, j.bound);
}

static void test_mem(void)
{
	SECTION("mem");
	static u8 a[160], b[160], c[160];
	for (int len = 0; len < 72; len++)
		for (int so = 0; so < 4; so++)
			for (int doff = 0; doff < 4; doff++) {
				for (int i = 0; i < 160; i++) { a[i] = (u8)(i * 7 + 1); b[i] = c[i] = 0xEE; }
				memcpy(b + doff, a + so, (size_t)len);
				for (int i = 0; i < len; i++) c[doff + i] = a[so + i];
				CHECK(memcmp(b, c, 160) == 0, "memcpy len %d so %d do %d", len, so, doff);
			}
	/* memmove both directions, overlapping */
	for (int len = 0; len < 64; len++)
		for (int shift = -9; shift <= 9; shift++) {
			for (int i = 0; i < 160; i++) b[i] = c[i] = (u8)i;
			int src = 40, dst = 40 + shift;
			memmove(b + dst, b + src, (size_t)len);
			u8 tmp[80];
			for (int i = 0; i < len; i++) tmp[i] = c[src + i];
			for (int i = 0; i < len; i++) c[dst + i] = tmp[i];
			CHECK(memcmp(b, c, 160) == 0, "memmove len %d shift %d", len, shift);
		}
	for (int len = 0; len < 70; len++)
		for (int off = 0; off < 4; off++) {
			for (int i = 0; i < 160; i++) b[i] = c[i] = 0x11;
			memset(b + off, 0xA5, (size_t)len);
			for (int i = 0; i < len; i++) c[off + i] = 0xA5;
			CHECK(memcmp(b, c, 160) == 0, "memset len %d off %d", len, off);
		}
	CHECK(memcmp("abc", "abd", 3) < 0 && memcmp("abd", "abc", 3) > 0 && memcmp("\x80", "\x01", 1) > 0, "memcmp sign/unsigned");
	/*@ memcmp: every length x both alignments x the position of the first difference (W487 P1 made the co-aligned
	 * mis-aligned case take the word path) */
	int mbad = 0;
	for (int len = 0; len < 48; len++)
		for (int oa = 0; oa < 4; oa++)
			for (int ob = 0; ob < 4; ob++)
				for (int dp = -1; dp < len; dp++) {
					for (int i = 0; i < 64; i++) b[i] = c[i] = (u8)(i * 13 + 5);
					memmove(c + ob, b + oa, (size_t)len);
					int want = 0;
					if (dp >= 0) { c[ob + dp] = (u8)(b[oa + dp] + (dp & 1 ? 1 : 0x7f)); want = b[oa + dp] < c[ob + dp] ? -1 : 1; }
					int got = memcmp(b + oa, c + ob, (size_t)len);
					if ((got < 0 ? -1 : got > 0) != want) mbad++;
				}
	CHECK(mbad == 0, "memcmp vs byte reference over lengths x alignments x difference positions: %d wrong", mbad);
	static char s[80];
	for (int off = 0; off < 4; off++)
		for (int len = 0; len < 40; len++) {
			memset(s, 'x', sizeof s);
			s[off + len] = 0;
			CHECK(strlen(s + off) == (size_t)len, "strlen off %d len %d", off, len);
		}
	CHECK(strcmp("a", "b") < 0 && strcmp("b", "a") > 0 && strcmp("ab", "ab") == 0 && strcmp("a", "ab") < 0, "strcmp");
	CHECK(strncmp("abcX", "abcY", 3) == 0 && strncmp("abcX", "abcY", 4) < 0, "strncmp");
	CHECK(strchr("hello", 'l') != NULL && *strchr("hello", 'l') == 'l' && strchr("hello", 0) && !strchr("hello", 'z'), "strchr");
	const char *hs = "a.b.c";
	CHECK(strrchr(hs, '.') == hs + 3, "strrchr");
	CHECK(strstr("foobarbaz", "bar") && strstr("foobarbaz", "bar")[3] == 'b' && !strstr("foo", "fooo"), "strstr");
	char d[8];
	CHECK(strlcpy(d, "0123456789", sizeof d) == 10 && strcmp(d, "0123456") == 0, "strlcpy truncates, returns srclen");
	strlcpy(d, "ab", sizeof d);
	CHECK(strlcat(d, "cdefghij", sizeof d) == 10 && strcmp(d, "abcdefg") == 0, "strlcat");
	CHECK(str_eq(NULL, NULL) && !str_eq("a", NULL) && str_startswith("prefix", "pre") && !str_startswith("pr", "pre"), "streq/startswith");
}

/* ======================================================================================== PURE: formatter */
static void test_fmt(void)
{
	SECTION("fmt");
	/*@ the formatter is musl's since W833 (rt_fmt.c deleted; port_scoping/scripts/fmt_spec_diff.py compared every spec the tree
	 * uses against it). What stays ours is sb_printf's latch: an append that does not fit leaves the buffer as it was. */
	char pbuf[12];
	strbuf ps;
	sb_init(&ps, pbuf, sizeof pbuf);
	sb_printf(&ps, "%s=%u", "ab", 42u);
	CHECK(sb_ok(&ps) && ps.len == 5 && strcmp(pbuf, "ab=42") == 0, "sb_printf appends");
	sb_printf(&ps, ",%05d", 7);
	CHECK(sb_ok(&ps) && ps.len == 11 && strcmp(pbuf, "ab=42,00007") == 0, "sb_printf fills to cap-1");
	sb_init(&ps, pbuf, sizeof pbuf);
	sb_puts(&ps, "xyz");
	sb_printf(&ps, "key=%s", "too-long");
	CHECK(!sb_ok(&ps) && ps.len == 3 && strcmp(pbuf, "xyz") == 0, "sb_printf all-or-nothing on overflow");
	sb_printf(&ps, "%d", 1);
	CHECK(!sb_ok(&ps) && ps.len == 3 && strcmp(pbuf, "xyz") == 0, "sb_printf stays latched");
	/* string builder */
	char sbuf[8];
	strbuf sb;
	sb_init(&sb, sbuf, sizeof sbuf);
	sb_puts(&sb, "abc");
	sb_printf(&sb, "%d", 1234);
	CHECK(sb_ok(&sb) && strcmp(sbuf, "abc1234") == 0, "sb fill to cap-1");
	sb_putc(&sb, 'x');
	CHECK(!sb_ok(&sb) && strcmp(sbuf, "abc1234") == 0, "sb overflow latches, keeps content");
	sb_puts(&sb, "y");
	CHECK(!sb_ok(&sb) && sb.len == 7, "sb stays latched");
	sb_init(&sb, sbuf, sizeof sbuf);
	sb_puts(&sb, "ab");
	sb_puts(&sb, "cdefghij");
	CHECK(!sb_ok(&sb) && strcmp(sbuf, "ab") == 0, "sb all-or-nothing append");
	char pb[64];
	sb_init(&sb, pb, sizeof pb);
	CHECK(sb_path_join(&sb, "/tmp/pipe", "omci_0_cmd") && strcmp(pb, "/tmp/pipe/omci_0_cmd") == 0, "path_join");
	CHECK(sb_path_join(&sb, "/etc/config/", "gpon") && strcmp(pb, "/etc/config/gpon") == 0, "path_join trailing slash");
	CHECK(!sb_path_join(&sb, "/etc/config", "../shadow"), "path_join refuses /");
	CHECK(!sb_path_join(&sb, "/etc/config", ".."), "path_join refuses ..");
	CHECK(!sb_path_join(&sb, "/etc/config", ""), "path_join refuses empty");
	CHECK(!sb_path_join(&sb, "/etc/config", "a/b"), "path_join refuses a/b");
}

/*@ r626 (W713 P5): the string builder's fast paths (sb_putc without a call to sb_putn, sb_putn without a memcpy call
 * up to 8 bytes, sb_putu / sb_putu64 without the formatter) against the pre-r626 definitions — sb_putc =
 * sb_putn(&c, 1), every sb_putn a memcpy, numbers through sb_printf: random operation sequences on random capacities,
 * overflow included. The bytes of the whole buffer, the length and the latch must agree after EVERY operation, so every
 * document built from them is byte-identical. */
static void ref_putn(strbuf *sb, const void *s, u32 n)
{
	if (sb->overflow) return;
	if (n > sb->cap - 1 - sb->len) { sb->overflow = true; return; }
	memcpy(sb->buf + sb->len, s, n);
	sb->len += n;
	sb->buf[sb->len] = 0;
}

static void test_sb_fast(void)
{
	SECTION("sb fast paths");
	char a[64], b[64], src[32], num[24];
	strbuf x, y;
	u32 bad = 0, ops = 0, ovf = 0;
	for (u32 round = 0; round < 4000; round++) {
		u32 cap = 1u + rnd() % 48u;
		memset(a, 0x5a, sizeof a);
		memset(b, 0x5a, sizeof b);
		sb_init(&x, a, cap);
		sb_init(&y, b, cap);
		for (u32 k = 0; k < 20; k++) {
			u32 op = rnd() % 5u, n = rnd() % 20u, v = rnd() >> (rnd() % 32u);
			u64 w = ((u64)rnd() << 32 | rnd()) >> (rnd() % 64u);
			for (u32 i = 0; i < sizeof src; i++) src[i] = (char)(1u + rnd() % 255u);
			switch (op) {
			case 0: sb_putc(&x, src[0]); ref_putn(&y, src, 1); break;
			case 1: sb_putn(&x, src, n); ref_putn(&y, src, n); break;
			case 2: src[n] = 0; sb_puts(&x, src); ref_putn(&y, src, n); break;
			case 3: sb_putu(&x, v); snprintf(num, sizeof num, "%u", v); ref_putn(&y, num, (u32)strlen(num)); break;
			default: sb_putu64(&x, w); snprintf(num, sizeof num, "%llu", (unsigned long long)w);
				 ref_putn(&y, num, (u32)strlen(num)); break;
			}
			ops++;
			if (x.len != y.len || x.overflow != y.overflow || memcmp(a, b, sizeof a)) bad++;
		}
		ovf += x.overflow;
	}
	CHECK(bad == 0 && ovf > 1000 && ops == 80000, "sb fast paths == the pre-r626 definitions: %u of %u operations differ (%u rounds "
	      "overflowed)", bad, ops, ovf);
	{
		char z[24];
		strbuf s;
		sb_init(&s, z, sizeof z);
		sb_putu(&s, 0);
		sb_putc(&s, ',');
		sb_putu(&s, 4294967295u);
		sb_putc(&s, ',');
		sb_putu64(&s, 4294967296ull);
		CHECK(sb_ok(&s) && strcmp(z, "0,4294967295,4294967296") == 0, "putu edges: %s", z);
		sb_init(&s, z, sizeof z);
		sb_putu64(&s, 18446744073709551615ull);
		CHECK(sb_ok(&s) && strcmp(z, "18446744073709551615") == 0, "putu64 max: %s", z);
	}
}

/* ======================================================================================== PURE: parse, arena, crc */
static void test_parse(void)
{
	SECTION("parse");
	u32 u; s32 s; u64 q; s64 sq; const char *e;
	CHECK(parse_u32("123", &e, 10, &u) == 0 && u == 123 && *e == 0, "u32 dec");
	CHECK(parse_u32("0x1F", NULL, 0, &u) == 0 && u == 31, "u32 auto hex");
	CHECK(parse_u32("017", NULL, 0, &u) == 0 && u == 15, "u32 auto octal");
	CHECK(parse_u32("0x1F", NULL, 16, &u) == 0 && u == 31, "u32 base16 with 0x");
	CHECK(parse_u32("10000", NULL, 16, &u) == 0 && u == 0x10000, "u32 base16 bare (fw_env %%lx)");
	CHECK(parse_u32("4294967295", NULL, 10, &u) == 0 && u == 0xffffffffu, "u32 max");
	CHECK(parse_u32("4294967296", NULL, 10, &u) == -ERANGE, "u32 overflow");
	CHECK(parse_u32("-1", NULL, 10, &u) == -EINVAL, "u32 refuses '-'");
	CHECK(parse_u32("", &e, 10, &u) == -EINVAL, "u32 empty");
	CHECK(parse_u32("  7x", &e, 10, &u) == 0 && u == 7 && *e == 'x', "u32 leading space, end ptr");
	CHECK(parse_s32("-2147483648", NULL, 10, &s) == 0 && s == (s32)0x80000000, "s32 min");
	CHECK(parse_s32("2147483648", NULL, 10, &s) == -ERANGE, "s32 overflow");
	CHECK(parse_s32("-2147483649", NULL, 10, &s) == -ERANGE, "s32 underflow");
	CHECK(parse_u64("18446744073709551615", NULL, 10, &q) == 0 && q == ~(u64)0, "u64 max");
	CHECK(parse_u64("18446744073709551616", NULL, 10, &q) == -ERANGE, "u64 overflow");
	CHECK(parse_s64("-9223372036854775808", NULL, 0, &sq) == 0 && sq == (s64)0x8000000000000000ull, "s64 min");
	CHECK(parse_u32_full("42\n", 10, &u) == 0 && u == 42, "full tolerates newline");
	CHECK(parse_u32_full("42abc", 10, &u) == -EINVAL, "full refuses trailing junk");
	u8 mac[6];
	CHECK(parse_mac("e2:11:22:33:44:0B", mac) == 0 && mac[0] == 0xe2 && mac[5] == 0x0b, "mac");
	CHECK(parse_mac("e2:11:22:33:44", mac) == -EINVAL && parse_mac("e2:11:22:33:44:0b:00", mac) == -EINVAL, "mac length");
	/*@ W487 F8: a string that ends early must not be read past its NUL (the edge buffer faults on the next byte) */
	static const char *short_macs[] = { "", "a", "aa:", "aa:b", "aa:bb:cc:dd:ee:", "aa:bb:cc:dd:ee:f" };
	int mfault = 0;
	for (unsigned i = 0; i < ARRAY_LEN(short_macs); i++) {
		u8 *eb = edge_buf(short_macs[i], strlen(short_macs[i]) + 1);
		if (!eb || parse_mac((const char *)eb, mac) != -EINVAL) mfault++;
		edge_free(eb);
	}
	CHECK(mfault == 0, "mac: short strings refused without reading past the terminator (%d wrong)", mfault);
	{
		u8 *eb = edge_buf("02:00:00:00:00:0f", 18);
		CHECK(eb && parse_mac((const char *)eb, mac) == 0 && mac[5] == 0x0f, "mac: a full MAC at the edge of memory");
		edge_free(eb);
	}
#ifdef HOST_TEST
	/* differential vs strtoull/strtoll for base 0/8/10/16 */
	static const char *in[] = { "0", "7", "08", "0x", "0x1g", "123abc", "  42", "+5", "-5", "0777", "0xFFFFFFFF",
				    "0x100000000", "99999999999999999999", "0X7f", "   -0x10", "1e3" };
	int bad = 0;
	for (unsigned i = 0; i < ARRAY_LEN(in); i++)
		for (int base = 0; base <= 16; base += (base == 0 ? 8 : base == 8 ? 2 : 6)) {
			char *le; const char *re;
			long long lv = strtoll(in[i], &le, base);
			s64 rv = 0;
			int rr = parse_s64(in[i], &re, base, &rv);
			bool lok = le != in[i] && !(lv == LLONG_MAX || lv == LLONG_MIN);
			if (lok != (rr == 0) || (lok && (rv != lv || re != le))) { bad++; T_PRINT("  strtoll diff \"%s\" base %d\n", in[i], base); }
		}
	CHECK(bad == 0, "parse differential vs strtoll: %d differ", bad);
#endif
	SECTION("arena");
	static u8 mem[64] __attribute__((aligned(8)));
	struct arena a;
	arena_init(&a, mem, sizeof mem);
	void *p1 = arena_alloc(&a, 3, 1), *p2 = arena_alloc(&a, 8, 8);
	CHECK(p1 == mem && p2 == mem + 8, "arena alignment");
	u32 m = arena_mark(&a);
	CHECK(arena_alloc(&a, 60, 1) == NULL && a.failed, "arena exhaustion latches");
	arena_rewind(&a, m);
	char *sd = arena_strdup(&a, "hello");
	CHECK(sd && strcmp(sd, "hello") == 0, "arena strdup after rewind");
	CHECK(arena_alloc(&a, 1, 3) == NULL, "arena refuses non-power-of-two align");
	CHECK(arena_alloc(&a, 0xfffffff0u, 1) == NULL, "arena size overflow guarded");

	SECTION("crc");
	CHECK(crc32_ieee(0, "123456789", 9) == 0xCBF43926u, "crc32 IEEE check value");
	CHECK(crc32_ieee(crc32_ieee(0, "1234", 4), "56789", 5) == 0xCBF43926u, "crc32 chaining");
	CHECK(crc32_ieee(0, "", 0) == 0, "crc32 empty");
	CHECK(crc32_aal5("123456789", 9) == 0xFC891918u, "crc32 AAL5/BZIP2 check value");
	/* both tables against a bitwise reference */
	int tb = 0;
	for (int len = 0; len < 64; len++) {
		u8 buf[64];
		for (int i = 0; i < len; i++) buf[i] = (u8)rnd();
		u32 c = 0xffffffffu, c2 = 0xffffffffu;
		for (int i = 0; i < len; i++) {
			c ^= buf[i];
			for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
			c2 ^= (u32)buf[i] << 24;
			for (int k = 0; k < 8; k++) c2 = (c2 << 1) ^ (0x04C11DB7u & (0u - (c2 >> 31)));
		}
		if (~c != crc32_ieee(0, buf, (size_t)len) || ~c2 != crc32_aal5(buf, (size_t)len)) tb++;
	}
	CHECK(tb == 0, "crc tables vs bitwise reference: %d mismatches", tb);
	/*@ r626 D3: slicing-by-4 reads aligned words — every length 0-64 at every start alignment 0-7, chained from a non-zero
	 * CRC and split at every point, against the bitwise reference */
	{
		static u8 big[96] __attribute__((aligned(8)));
		int sb = 0, sc = 0, nv = 0;
		for (u32 i = 0; i < sizeof big; i++) big[i] = (u8)rnd();
		for (int off = 0; off < 8; off++)
			for (int len = 0; len <= 64; len++) {
				u32 c = 0xffffffffu;
				for (int i = 0; i < len; i++) {
					c ^= big[off + i];
					for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
				}
				nv++;
				if (~c != crc32_ieee(0, big + off, (size_t)len)) sb++;
				for (int cut = 0; cut <= len; cut += 3)
					if (crc32_ieee(crc32_ieee(0, big + off, (size_t)cut), big + off + cut, (size_t)(len - cut)) != ~c) sc++;
			}
		CHECK(sb == 0 && sc == 0 && nv == 8 * 65, "crc32 slicing-by-4: %d vectors (len 0-64 x align 0-7), %d mismatches, %d "
		      "chained mismatches", nv, sb, sc);
		u8 ff[8];
		memset(ff, 0xff, sizeof ff);
		CHECK(crc32_ieee(0, ff, 8) == 0x2144df1cu && crc32_ieee(0xdeadbeefu, "123456789", 9) == crc32_ieee(crc32_ieee(0xdeadbeefu, "1234", 4), "56789", 5),
		      "crc32: 8 x 0xff = 0x2144df1c (zlib), chaining from a non-zero crc");
	}
}

/* ======================================================================================== PURE: UCI codec */
static u8 g_arena_mem[256 * 1024] __attribute__((aligned(8)));

static const char UCI_F1[] =
	"# comment line\n"
	"package gpon\n"
	"config onu 'onu'\n"
	"\toption nSerial 'HWTC00000000'\n"
	"\toption  empty ''\n"
	"\toption quoted \"a \\\"b\\\" c\"\n"
	"\toption multi 'x y'\n"
	"\tlist pins '1'\n"
	"\tlist pins \"2\"\n"
	"\toption asc 0 # trailing comment\n"
	"config pin\n"
	"\toption pin 5\n"
	"\n\n"
	"config pin\n"
	"\toption pin '37'\n"
	"c onu 'onu'\n"
	"\to extra v1; o extra2 v2\n"
	"config lan 'lct'\n"
	"\toption concat 'ab'\"cd\"ef\n"
	"\toption esc foo\\ bar\n"
	"\toption ml 'line1\nline2'\n"
	"\toption cont abc\\\ndef\n"
	"\toption apo 'it'\\''s'\n";

static const char UCI_F1_EXPORT[] =
	"\nconfig onu 'onu'\n"
	"\toption nSerial 'HWTC00000000'\n"
	"\toption quoted 'a \"b\" c'\n"
	"\toption multi 'x y'\n"
	"\tlist pins '1'\n"
	"\tlist pins '2'\n"
	"\toption asc '0'\n"
	"\toption extra 'v1'\n"
	"\toption extra2 'v2'\n"
	"\nconfig pin\n"
	"\toption pin '5'\n"
	"\nconfig pin\n"
	"\toption pin '37'\n"
	"\nconfig lan 'lct'\n"
	"\toption concat 'abcdef'\n"
	"\toption esc 'foo bar'\n"
	"\toption ml 'line1\nline2'\n"
	"\toption cont 'abcdef'\n"
	"\toption apo 'it'\\''s'\n"
	"\n";

static bool uci_parse_text(ucf_pkg *p, struct arena *a, const char *text)
{
	arena_init(a, g_arena_mem, sizeof g_arena_mem);
	if (ucf_init(p, a, "gpon")) return false;
	return ucf_parse(p, text, (u32)strlen(text)) == 0;
}

static void test_uci(const char *etc)
{
	SECTION("uci");
	struct arena a;
	ucf_pkg p;
	static char out[16384];
	strbuf o;
	bool ok = uci_parse_text(&p, &a, UCI_F1);
	CHECK(ok, "F1 parses (err %s line %d)", p.err ? p.err : "-", p.err_line);
	sb_init(&o, out, sizeof out);
	CHECK(ucf_export(&p, &o) == 0 && strcmp(out, UCI_F1_EXPORT) == 0, "F1 export byte-exact:\n%s", out);
	CHECK(str_eq(ucf_get(&p, "onu", "quoted"), "a \"b\" c"), "get quoted");
	CHECK(ucf_get(&p, "onu", "empty") == NULL, "option '' is not created");
	CHECK(ucf_get(&p, "onu", "pins") == NULL, "ucf_get returns NULL for a list");
	char jb[64];
	strbuf j;
	sb_init(&j, jb, sizeof jb);
	CHECK(ucf_get_joined(&p, "onu", "pins", &j) == 0 && strcmp(jb, "1 2") == 0, "uci get list joins with space");
	CHECK(ucf_get_joined(&p, "lct", NULL, &j) == 0 && strcmp(jb, "lan") == 0, "uci get section -> type");
	CHECK(ucf_get_joined(&p, "lct", "nope", &j) == -ENOENT, "absent option -> ENOENT");
	ucf_sec *s0 = ucf_find_sec(&p, "@pin[0]"), *s1 = ucf_find_sec(&p, "@pin[-1]");
	CHECK(s0 && str_eq(ucf_get(&p, "@pin[0]", "pin"), "5") && s1 && str_eq(ucf_get(&p, "@pin[-1]", "pin"), "37"), "@type[N] incl. negative");
	CHECK(ucf_find_sec(&p, "@[0]") && str_eq(ucf_find_sec(&p, "@[0]")->name, "onu"), "@[N] any type");
	CHECK(ucf_find_sec(&p, "@pin[2]") == NULL && ucf_find_sec(&p, "@pin[-3]") == NULL, "@type[N] out of range");
	/* anonymous names: cfg%02x%04x with n_section at add and djb(type): python djb2("pin") & 0xffff = 0x9d4c */
	CHECK(s0 && str_eq(s0->name, "cfg029d4c") && s1 && str_eq(s1->name, "cfg039d4c"), "anonymous autonames (%s %s)", s0 ? s0->name : "-", s1 ? s1->name : "-");
	CHECK(ucf_find_sec(&p, "cfg039d4c") == s1, "lookup by autoname");

	/* mutators */
	CHECK(ucf_set(&p, "onu", "asc", "0") == 0, "set same value = no change");
	CHECK(ucf_set(&p, "onu", "asc", "1") == 1 && str_eq(ucf_get(&p, "onu", "asc"), "1"), "set changes");
	CHECK(ucf_set(&p, "onu", "pins", "9") == 1 && str_eq(ucf_get(&p, "onu", "pins"), "9"), "set replaces a list by a string");
	CHECK(ucf_add_list(&p, "onu", "pins", "10") == 1, "add_list converts string to list");
	sb_init(&j, jb, sizeof jb);
	CHECK(ucf_get_joined(&p, "onu", "pins", &j) == 0 && strcmp(jb, "9 10") == 0, "old string became item 0 (%s)", jb);
	CHECK(ucf_del_list(&p, "onu", "pins", "9") == 1, "del_list");
	CHECK(ucf_set(&p, "onu", "asc", "") == 1 && ucf_get(&p, "onu", "asc") == NULL, "set '' deletes");
	CHECK(ucf_set(&p, "nosuch", "k", "v") == -ENOENT, "set on missing section");
	CHECK(ucf_set(&p, "newsec", NULL, "thing") == 1 && ucf_set(&p, "newsec", "k", "v") == 1, "create section");
	CHECK(ucf_set(&p, "bad-name", NULL, "thing") == -EINVAL, "invalid section name refused");
	CHECK(ucf_set(&p, "onu", "bad-opt", "v") == -EINVAL, "invalid option name refused");
	CHECK(ucf_set(&p, "onu", "x", "a\x01" "b") == -EINVAL, "control char refused");
	CHECK(ucf_set(&p, "onu", "q", "it's") == 1, "value with quote");
	/* N3: ucf_rename — the section becomes named where it stands; @type[N] and the options' order are kept */
	{
		ucf_sec *pin1 = ucf_find_sec(&p, "@pin[1]");
		const char *pin1o = pin1 && pin1->opts ? pin1->opts->name : NULL;
		CHECK(pin1 && pin1->anonymous && ucf_rename(&p, "@pin[1]", "pin_b") == 1 && ucf_find_sec(&p, "@pin[1]") == pin1 &&
		      ucf_find_sec(&p, "pin_b") == pin1 && !pin1->anonymous && pin1->opts && str_eq(pin1->opts->name, pin1o),
		      "rename: an anonymous section named in place (@pin[1] the same section, options kept)");
		CHECK(ucf_rename(&p, "pin_b", "pin_b") == 0, "rename: already so = no change");
		CHECK(ucf_rename(&p, "@pin[0]", "pin_b") == -EEXIST && ucf_find_sec(&p, "@pin[0]")->anonymous,
		      "rename: onto another section's name refused, nothing changed");
		CHECK(ucf_rename(&p, "@pin[0]", "bad-name") == -EINVAL && ucf_rename(&p, "nosuch", "x") == -ENOENT,
		      "rename: invalid name / missing section");
		sb_init(&o, out, sizeof out);
		ucf_export(&p, &o);
		CHECK(strstr(out, "\nconfig pin 'pin_b'\n") != NULL, "rename: exported as a named section");
	}
	sb_init(&o, out, sizeof out);
	ucf_export(&p, &o);
	CHECK(strstr(out, "\toption q 'it'\\''s'\n") != NULL, "quote escaped as '\\''");
	/* the export re-parses to the same model (fixed point) */
	{
		static char out2[16384];
		ucf_pkg p2;
		struct arena a2;
		static u8 m2[128 * 1024] __attribute__((aligned(8)));
		arena_init(&a2, m2, sizeof m2);
		ucf_init(&p2, &a2, "gpon");
		CHECK(ucf_parse(&p2, out, (u32)strlen(out)) == 0, "export re-parses");
		strbuf o2;
		sb_init(&o2, out2, sizeof out2);
		ucf_export(&p2, &o2);
		CHECK(strcmp(out, out2) == 0, "export is a fixed point");
	}

	/* parse errors (STRICT, like the uci CLI) */
	static const struct { const char *t; int line; const char *why; } bad[] = {
		{ "option x y\n", 1, "option before section" },
		{ "config pin 'a-b'\n", 1, "invalid section name" },
		{ "config a 'n'\n\nconfig b 'n'\n", 3, "redeclared with another type" },
		{ "config a\n\toption k v extra\n", 2, "too many arguments" },
		{ "config a\n\toption k 'unterminated\n", 3, "unterminated quote" },
		{ "config a\nfoo bar\n", 2, "invalid command" },
		{ "config\n", 1, "config without type" },
		{ "config a\n\toption bad-name v\n", 2, "invalid option name" },
	};
	for (unsigned i = 0; i < ARRAY_LEN(bad); i++) {
		bool r = uci_parse_text(&p, &a, bad[i].t);
		CHECK(!r && p.err_line == bad[i].line, "error case '%s': rejected=%d line %d (want %d) reason %s", bad[i].why, !r, p.err_line, bad[i].line, p.err ? p.err : "-");
	}
	CHECK(uci_parse_text(&p, &a, "config a 'n'\nconfig a 'n'\n\toption k v\n") && p.secs && !p.secs->next, "same-type redeclare merges");

	/* delta (libuci save-dir format) */
	static const char DELTA[] =
		"gpon.onu.asc='1'\n"
		"gpon.onu.newopt='hello world'\n"
		"-gpon.onu.multi\n"
		"gpon.newsec=thing\n"
		"gpon.newsec.k='v'\n"
		"|gpon.onu.pins='3'\n"
		"~gpon.onu.pins='1'\n"
		"@gpon.lct=lct2\n"
		"bogus line\n"
		"gpon.nonexist.k='v'\n"
		"gpon.onu.hash='a'#comment\n"
		"-gpon.onu.pins=0\n"
		"^gpon.newsec=0\n";
	uci_parse_text(&p, &a, UCI_F1);
	u32 app = 0, skp = 0;
	ucf_apply_delta(&p, DELTA, (u32)strlen(DELTA), &app, &skp);
	CHECK(app == 11 && skp == 2, "delta applied %u skipped %u (want 11/2)", app, skp);
	CHECK(str_eq(ucf_get(&p, "onu", "asc"), "1") && str_eq(ucf_get(&p, "onu", "newopt"), "hello world"), "delta change/add");
	CHECK(ucf_get(&p, "onu", "multi") == NULL, "delta remove");
	CHECK(ucf_find_sec(&p, "lct2") && !ucf_find_sec(&p, "lct"), "delta rename");
	CHECK(str_eq(ucf_get(&p, "onu", "hash"), "a"), "delta '#' ends the argument");
	sb_init(&j, jb, sizeof jb);
	CHECK(ucf_get_joined(&p, "onu", "pins", &j) == 0 && strcmp(jb, "3") == 0, "delta list add/del/index-remove (%s)", jb);
	CHECK(p.secs && str_eq(p.secs->name, "newsec"), "delta reorder to 0");

	/* every real stock2 /etc/config file: parse -> export -> parse -> export is a fixed point.
	 * Contents are NOT printed (secrets). */
#ifdef HOST_TEST
	char dir[512];
	snprintf(dir, sizeof dir, "%s/config", etc);
	DIR *dh = opendir(dir);
	int nfiles = 0, nok = 0;
	if (dh) {
		struct dirent *de;
		while ((de = readdir(dh))) {
			if (de->d_name[0] == '.') continue;
			char path[800];
			snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
			static char txt[256 * 1024];
			long n = t_read_file(path, txt, sizeof txt - 1);
			if (n < 0) continue;
			txt[n] = 0;
			nfiles++;
			arena_init(&a, g_arena_mem, sizeof g_arena_mem);
			if (ucf_init(&p, &a, ucf_valid_package(de->d_name) ? de->d_name : "x")) continue;
			if (ucf_parse(&p, txt, (u32)n)) { T_PRINT("  stock2 config %s: parse error line %d (%s)\n", de->d_name, p.err_line, p.err); continue; }
			static char e1[256 * 1024], e2[256 * 1024];
			strbuf s1b, s2b;
			sb_init(&s1b, e1, sizeof e1);
			ucf_export(&p, &s1b);
			arena_init(&a, g_arena_mem, sizeof g_arena_mem);
			ucf_init(&p, &a, "x");
			if (ucf_parse(&p, e1, s1b.len)) continue;
			sb_init(&s2b, e2, sizeof e2);
			ucf_export(&p, &s2b);
			if (strcmp(e1, e2) == 0) nok++;
			else T_PRINT("  stock2 config %s: export not a fixed point\n", de->d_name);
		}
		closedir(dh);
	}
	CHECK(nfiles > 0 && nok == nfiles, "stock2 /etc/config round trip: %d of %d files", nok, nfiles);
	T_PRINT("  stock2 /etc/config files parsed and round-tripped: %d/%d\n", nok, nfiles);
#else
	(void)etc;
#endif
}

/* ======================================================================================== PURE: U-Boot env codec */
/* REFERENCE MODEL: U-Boot tools/env/fw_env.c fw_env_write() (u-boot-2026.04, GPL-2.0+), the byte-moving core
 * transliterated for a differential test; permission checks reduced to serial#. */
static int ref_fw_env_write(char *data, int ENV_SIZE, const char *name, const char *value)
{
	int len;
	char *env, *nxt;
	char *oldval = NULL;
	int deleting, creating, overwriting;
	for (nxt = env = data; *env; env = nxt + 1) {
		for (nxt = env; *nxt; ++nxt)
			if (nxt >= &data[ENV_SIZE]) return -1;
		/* envmatch */
		const char *s1 = name; char *s2 = env;
		while (*s1 == *s2++) if (*s1++ == '=') { oldval = s2; break; }
		if (!oldval && *s1 == '\0' && *(s2 - 1) == '=') oldval = s2;
		if (oldval) break;
	}
	deleting = (oldval && !(value && strlen(value)));
	creating = (!oldval && (value && strlen(value)));
	overwriting = (oldval && (value && strlen(value) && strcmp(oldval, value)));
	if ((deleting || overwriting) && str_eq(name, "serial#")) return -2;
	if (!deleting && !creating && !overwriting) return 0;
	if (deleting || overwriting) {
		if (*++nxt == '\0') {
			*env = '\0';
		} else {
			for (;;) {
				*env = *nxt++;
				if ((*env == '\0') && (*nxt == '\0')) break;
				++env;
			}
		}
		*++env = '\0';
	}
	if (!value || !strlen(value)) return 1;
	for (env = data; *env || *(env + 1); ++env) ;
	if (env > data) ++env;
	len = (int)strlen(name) + 2;
	len += (int)strlen(value) + 1;
	if (len > (&data[ENV_SIZE] - env)) return -3;
	while ((*env = *name++) != '\0') env++;
	*env = '=';
	while ((*++env = *value++) != '\0') ;
	*++env = '\0';
	return 1;
}

static u8 g_envA[0x10000], g_envB[0x10000];
static const char *g_real_goi;           /* inside g_big (the spare dump, read in place); never printed, never written */

static void test_uenv_codec(const char *dump_path, const char *etc)
{
	SECTION("uenv-codec");
	struct uenv_cfg cfg;
	static const char CFG[] = "# MTD device name;Device offset;Env. size;Flash sector size\n# board: SFP\n"
				  "/dev/mtd1 0x0 0x10000 0x00010000\n/dev/mtd1 0x40000 0x10000 0x00010000\n";
	CHECK(uenv_parse_config(CFG, sizeof CFG - 1, &cfg) == 0 && cfg.ndev == 2 && str_eq(cfg.dev[0].path, "/dev/mtd1") &&
	      cfg.dev[0].offset == 0 && cfg.dev[1].offset == 0x40000 && cfg.dev[0].envsize == 0x10000 && cfg.dev[1].erasesize == 0x10000 &&
	      cfg.dev[0].sectors == 0, "stock2 fw_env.config layout");
	static const char CFG2[] = "  # not a comment in col 0 -> skipped (sscanf fails)\n/f 010 10000\nbad\n/g 0x20 200 20 2\n/h 0 1\n";
	CHECK(uenv_parse_config(CFG2, sizeof CFG2 - 1, &cfg) == 0 && cfg.ndev == 2 && cfg.dev[0].offset == 8 &&
	      cfg.dev[0].envsize == 0x10000 && cfg.dev[1].sectors == 2 && cfg.dev[1].erasesize == 0x20, "hex sizes, octal offset, 2-line cap");
	/* an env size of 0 (check_dev's erase-size fallback, then a divisor): the config is refused, on either line */
	static const char CFG0[] = "/dev/mtd1 0x0 0 0x10000\n", CFG0B[] = "/dev/mtd1 0x0 0x10000 0x10000\n/dev/mtd1 0x40000 0x0 0 1\n";
	CHECK(uenv_parse_config(CFG0, sizeof CFG0 - 1, &cfg) == -EINVAL && uenv_parse_config(CFG0B, sizeof CFG0B - 1, &cfg) == -EINVAL,
	      "an env size of 0 refused (a malformed line, never a zero divisor)");
	static const char CFG1[] = "/dev/mtd1 0x0 0x10000 0x10000 1\n";       /*@ the one-copy line files/lantiq writes (W1434 ZB) */
	CHECK(uenv_parse_config(CFG1, sizeof CFG1 - 1, &cfg) == 0 && cfg.ndev == 1 && cfg.dev[0].envsize == 0x10000 &&
	      cfg.dev[0].sectors == 1, "the one-copy line");
#ifdef HOST_TEST
	{
		char path[600];
		static char txt[1024];
		snprintf(path, sizeof path, "%s/fw_env.config", etc);
		long n = t_read_file(path, txt, sizeof txt - 1);
		CHECK(n > 0 && uenv_parse_config(txt, (u32)n, &cfg) == 0 && cfg.ndev == 2 && cfg.dev[1].offset == 0x40000, "the real stock2 /etc/fw_env.config");
	}
#else
	(void)etc;
#endif
	long n = t_read_file(dump_path, g_big, sizeof g_big);
	CHECK(n == 512 * 1024, "spare mtd1 dump readable (%ld bytes)", n);
	if (n != 512 * 1024) return;
	u8 *c0 = g_big, *c1 = g_big + 0x40000;
	struct uenv_info info;
	int cur = uenv_select(c0, c1, 0x10000, UENV_FLAG_BOOLEAN, &info);
	CHECK(info.crc_ok[0] && info.crc_ok[1] && info.flag[0] == 0 && info.flag[1] == 1 && cur == 1,
	      "spare dump: both CRCs good (big-endian), flags 0/1 -> copy 1 (crc %d/%d flags %u/%u cur %d)", info.crc_ok[0], info.crc_ok[1], info.flag[0], info.flag[1], cur);
	CHECK(uenv_select(c0, c1, 0x10000, UENV_FLAG_INCREMENTAL, NULL) == 1, "incremental on 0/1 -> copy 1");
	const u8 *data = c1 + 5;
	u32 dlen = 0x10000 - 5;
	int nvars = 0;
	for (const char *e = uenv_next(data, dlen, NULL); e; e = uenv_next(data, dlen, e)) nvars++;
	CHECK(nvars == 77, "77 variables (DATA: parse_env / TASKS_CLOSED #374), got %d", nvars);
	g_real_goi = uenv_get(data, dlen, "goi_config");     /*@ kept in memory ONLY, for the D2 proof in uenv-files */
	CHECK(uenv_get(data, dlen, "committed_image") && uenv_get(data, dlen, "goi_config") && !uenv_get(data, dlen, "serial#") &&
	      !uenv_get(data, dlen, ".flags") && !uenv_get(data, dlen, "committed_imag"), "get: exact-name match");
	/* selection rules */
	memcpy(g_envA, c1, 0x10000);
	memcpy(g_envB, c1, 0x10000);
	struct { u8 f0, f1; int bool_cur, inc_cur; } sel[] = {
		{ 1, 0, 0, 0 }, { 0, 1, 1, 1 }, { 1, 1, 0, 0 }, { 0xff, 0, 0, 1 }, { 0, 0xff, 1, 0 }, { 5, 7, 0, 1 }, { 255, 0, 0, 1 }, { 0, 255, 1, 0 },
	};
	int sbad = 0;
	for (unsigned i = 0; i < ARRAY_LEN(sel); i++) {
		uenv_seal(g_envA, 0x10000, true, sel[i].f0);
		uenv_seal(g_envB, 0x10000, true, sel[i].f1);
		if (uenv_select(g_envA, g_envB, 0x10000, UENV_FLAG_BOOLEAN, NULL) != sel[i].bool_cur) sbad++;
		if (uenv_select(g_envA, g_envB, 0x10000, UENV_FLAG_INCREMENTAL, NULL) != sel[i].inc_cur) sbad++;
	}
	CHECK(sbad == 0, "fw_env_open selection table: %d wrong", sbad);
	/* this unit's U-Boot 2011.12 rule (REVIEW_RT_ENV F1): (1,0) -> 0, every other both-good pair -> 1 */
	struct { u8 f0, f1; int ub; } usel[] = { { 1, 0, 0 }, { 0, 1, 1 }, { 1, 1, 1 }, { 0, 0, 1 }, { 0xff, 0, 1 }, { 0, 0xff, 1 }, { 0xff, 0xff, 1 } };
	int ubad = 0, disagree = 0;
	for (unsigned i = 0; i < ARRAY_LEN(usel); i++) {
		uenv_seal(g_envA, 0x10000, true, usel[i].f0);
		uenv_seal(g_envB, 0x10000, true, usel[i].f1);
		int ub = uenv_select_uboot(g_envA, g_envB, 0x10000);
		if (ub != usel[i].ub) ubad++;
		disagree += ub != uenv_select(g_envA, g_envB, 0x10000, UENV_FLAG_BOOLEAN, NULL);
	}
	CHECK(ubad == 0 && disagree == 4, "U-Boot 2011.12 selection table: %d wrong; disagrees with fw_env on %d of 7 pairs (want 4: (1,1) (0,0) (FF,0) (FF,FF))", ubad, disagree);
	g_envB[100] ^= 1;
	CHECK(uenv_select_uboot(g_envA, g_envB, 0x10000) == 0, "U-Boot: one bad CRC -> the good copy");
	g_envA[100] ^= 1;
	CHECK(uenv_select_uboot(g_envA, g_envB, 0x10000) == -EBADMSG, "U-Boot: both bad -> none");
	g_envA[100] ^= 1;
	g_envB[100] ^= 1;
	g_envB[100] ^= 1;
	CHECK(uenv_select(g_envA, g_envB, 0x10000, UENV_FLAG_BOOLEAN, NULL) == 0, "bad CRC on copy 1 -> copy 0");
	g_envA[100] ^= 1;
	CHECK(uenv_select(g_envA, g_envB, 0x10000, UENV_FLAG_BOOLEAN, NULL) == -EBADMSG, "both bad -> REFUSED (never a default env)");

	/* set: semantics + byte-for-byte differential vs the fw_env_write transliteration */
	memcpy(g_envA, c1 + 5, dlen);
	memcpy(g_envB, c1 + 5, dlen);
	bool ch;
	CHECK(uenv_set(g_envA, dlen, "rt_test_var", "1", &ch) == 0 && ch && str_eq(uenv_get(g_envA, dlen, "rt_test_var"), "1"), "create");
	CHECK(uenv_set(g_envA, dlen, "rt_test_var", "1", &ch) == 0 && !ch, "same value: no change");
	CHECK(uenv_set(g_envA, dlen, "serial#", "X", &ch) == 0 && ch, "serial# may be created");
	CHECK(uenv_set(g_envA, dlen, "serial#", "Y", &ch) == -EROFS && uenv_set(g_envA, dlen, "serial#", "", &ch) == -EROFS, "serial# write-once");
	CHECK(uenv_set(g_envA, dlen, "a=b", "1", &ch) == -EINVAL, "name with '=' refused");
	static u8 before[0x10000];
	static char huge[0x10000];
	memcpy(before, g_envA, dlen);
	memset(huge, 'Z', sizeof huge - 1);
	huge[sizeof huge - 1] = 0;
	CHECK(uenv_set(g_envA, dlen, "rt_test_var", huge, &ch) == -ENOSPC && memcmp(before, g_envA, dlen) == 0, "overflow refused, env untouched");
	/* differential: random op sequences on both models, compare every byte */
	memcpy(g_envA, c1 + 5, dlen);
	memcpy(g_envB, c1 + 5, dlen);
	static const char *names[] = { "rt_a", "rt_b", "rt_c", "committed_image", "bootdelay", "rt_long", "image1_is_valid" };
	static const char *vals[] = { "", "0", "1", "hello", "x y z", "0123456789abcdef0123456789abcdef", "2" };
	int ndiff = 0;
	for (int i = 0; i < 4000; i++) {
		const char *nm = names[rnd() % ARRAY_LEN(names)];
		const char *v = vals[rnd() % ARRAY_LEN(vals)];
		int rr = ref_fw_env_write((char *)g_envB, (int)dlen, nm, v);
		int r = uenv_set(g_envA, dlen, nm, v, &ch);
		if ((rr < 0) != (r < 0) || (rr >= 0 && (rr == 1) != ch) || memcmp(g_envA, g_envB, dlen)) {
			if (ndiff++ < 3) T_PRINT("  uenv diff at op %d name %s rc %d/%d\n", i, nm, r, rr);
			memcpy(g_envA, g_envB, dlen);
		}
	}
	CHECK(ndiff == 0, "uenv_set vs fw_env_write: %d of 4000 ops differ (byte-level)", ndiff);
	/*@ W487 F4: an area without a double-NUL terminator strictly inside it is refused ("environment not terminated"),
	 * never appended over, and its delete path never reads past the area (edge buffer) */
	{
		u8 junk[32];                                          /* "a=1\0" + 28 x 'J', no NUL after the J's */
		memset(junk, 'J', sizeof junk);
		memcpy(junk, "a=1", 4);
		u8 *eb = edge_buf(junk, sizeof junk);
		CHECK(eb && uenv_set(eb, sizeof junk, "b", "2", &ch) == -EBADMSG && !ch && !memcmp(eb, junk, sizeof junk),
		      "unterminated tail: set refused, area untouched");
		int ne = 0;
		for (const char *v = eb ? uenv_next(eb, sizeof junk, NULL) : NULL; v; v = uenv_next(eb, sizeof junk, v)) ne++;
		CHECK(eb && ne == 1 && uenv_get(eb, sizeof junk, "a"), "unterminated tail: iteration sees only the terminated entry (%d)", ne);
		edge_free(eb);
		eb = edge_buf("a=1\0b=2", 8);                     /* the last entry's NUL is the last byte: no terminator */
		CHECK(eb && uenv_set(eb, 8, "a", "", &ch) == -EBADMSG && !ch, "last NUL at the last byte: delete refused, no over-read");
		edge_free(eb);
		eb = edge_buf("a=1\0\0", 5);                      /* terminator at the last byte: valid, full */
		CHECK(eb && uenv_set(eb, 5, "a", "", &ch) == 0 && ch && eb[0] == 0 && eb[1] == 0, "terminator at the last byte: delete works");
		CHECK(eb && uenv_set(eb, 5, "b", "22", &ch) == -ENOSPC, "and a set that does not fit is ENOSPC");
		edge_free(eb);
		eb = edge_buf("\0", 1);
		CHECK(eb && uenv_set(eb, 1, "a", "1", &ch) == -ENOSPC, "1-byte empty env: ENOSPC, no over-read");
		edge_free(eb);
	}
	/* a changed variable moves to the end (fw_env delete-then-append) */
	uenv_set(g_envA, dlen, "bootdelay", "9", &ch);
	const char *last = NULL;
	for (const char *e = uenv_next(g_envA, dlen, NULL); e; e = uenv_next(g_envA, dlen, e)) last = e;
	CHECK(last && str_startswith(last, "bootdelay=9"), "changed variable moved to the end");
}

#ifndef HOST_TEST
/* ======================================================================================== SYS tests (MIPS/qemu) */
static char *spath(char *buf, const char *name)
{
	snprintf(buf, 256, "%s/%s", g_scratch, name);
	return buf;
}

static void test_files(void)
{
	SECTION("files");
	char p[256], q[256];
	int fd = open(spath(p, "f1"), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) fd = -errno;
	CHECK(fd >= 0, "open create (%d)", fd);
	CHECK(io_write_all(fd, "hello world", 11) == 11, "write_all");
	struct stat st;
	CHECK(fstat(fd, &st) == 0 && st.st_size == 11 && S_ISREG(st.st_mode) && (st.st_mode & 0777) == 0644, "fstat64 layout: size %lld mode %o", (long long)st.st_size, st.st_mode);
	char b[32];
	CHECK(io_pread_full(fd, b, 5, 6) == 5 && memcmp(b, "world", 5) == 0, "pread64 offset (hi/lo pair)");
	CHECK(io_pwrite_all(fd, "W", 1, 6) == 1, "pwrite64");
	s64 big = (s64)5 << 30;                         /* 5 GiB: proves the 64-bit _llseek path */
	CHECK(lseek(fd, big, SEEK_SET) == big, "_llseek beyond 4 GiB");
	CHECK(ftruncate(fd, 3) == 0 && fstat(fd, &st) == 0 && st.st_size == 3, "ftruncate64");
	CHECK(lseek(fd, 0, SEEK_END) == 3, "lseek END");
	close(fd);
	CHECK(io_replace_file(spath(p, "f2"), "abc", 3, 0600) == 0, "file_replace create");
	CHECK(io_replace_file(p, "defg", 4, -1) == 0 && stat(p, &st) == 0 && st.st_size == 4 && (st.st_mode & 0777) == 0600, "file_replace keeps mode");
	long n = io_read_file(p, b, sizeof b);
	CHECK(n == 4 && strcmp(b, "defg") == 0, "read_file");
	CHECK(io_read_file(p, b, 4) == -EFBIG, "read_file too big for buffer (needs room for NUL)");
	CHECK(io_read_file(p, b, 5) == 4, "read_file exact fit");
	CHECK(io_read_file(spath(q, "nope"), b, sizeof b) == -ENOENT, "ENOENT is MIPS 2");
	void *an = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(an != MAP_FAILED && ((u8 *)an)[100] == 0, "anonymous mmap (MAP_ANONYMOUS 0x800)");
	if (an != MAP_FAILED) { ((u8 *)an)[8000] = 1; munmap(an, 8192); }
	u64 t0 = mono_ms();
	mono_sleep_ms(30);
	u64 t1 = mono_ms();
	CHECK(t1 - t0 >= 29 && t1 - t0 < 500, "sleep 30 ms took %llu", (unsigned long long)(t1 - t0));
	CHECK((s64)time(NULL) > 1700000000, "CLOCK_REALTIME sane");
}

static void test_locks(void)
{
	SECTION("locks");
	char p[256];
	int a = open(spath(p, "lock"), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	int b = open(p, O_RDWR | O_CLOEXEC, 0);
	CHECK(a >= 0 && b >= 0, "open twice");
	CHECK(flock(a, LOCK_EX) == 0, "flock EX");
	CHECK(io_flock_timeout(b, LOCK_EX, 0) == -EWOULDBLOCK, "second OFD: EWOULDBLOCK");
	u64 t0 = mono_ms();
	CHECK(io_flock_timeout(b, LOCK_EX, 120) == -ETIMEDOUT, "bounded wait times out");
	u64 dt = mono_ms() - t0;
	CHECK(dt >= 110 && dt < 1000, "timeout honoured (%llu ms)", (unsigned long long)dt);
	flock(a, LOCK_UN);
	CHECK(io_flock_timeout(b, LOCK_SH, 100) == 0, "lock after release");
	close(a);
	close(b);
}

static int g_ticks, g_oneshot, g_fdcb;
static void tick_cb(void *ctx, int id) { struct evloop *l = ctx; if (++g_ticks == 3) evloop_stop(l); }
static void once_cb(void *ctx, int id) { g_oneshot++; }
static void fd_cb(void *ctx, int fd, short rev) { char b[8]; g_fdcb += (int)read(fd, b, sizeof b); }

static void test_poll_loop_signals(void)
{
	SECTION("poll/loop/signals");
	int pp[2];
	CHECK(pipe2(pp, O_CLOEXEC | O_NONBLOCK) == 0, "pipe2");
	u64 t0 = mono_ms();
	CHECK(io_poll_one(pp[0], POLLIN, t0 + 60) == 0, "poll times out");
	CHECK(mono_ms() - t0 >= 55, "poll waited");
	write(pp[1], "ab", 2);
	CHECK(io_poll_one(pp[0], POLLIN, t0 + 60) & POLLIN, "poll sees data");
	int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
	if (tfd < 0) tfd = -errno;
	if (tfd == -ENOSYS) T_PRINT("  timerfd: ENOSYS (optional)\n");
	else {
		CHECK(tfd >= 0, "timerfd_create (%d)", tfd);
		CHECK(mono_timerfd_arm_ms(tfd, 40, 0) == 0, "timerfd_settime (32-bit itimerspec)");
		CHECK(io_poll_one(tfd, POLLIN, mono_ms() + 1000) & POLLIN, "timerfd fires");
		u64 cnt = 0;
		CHECK(read(tfd, &cnt, 8) == 8 && cnt == 1, "timerfd count");
		close(tfd);
	}
	int sigs[] = { SIGUSR1, SIGHUP };
	CHECK(selfpipe_install(sigs, 2) == 0, "sigpipe install (MIPS sigaction layout)");
	kill(getpid(), SIGUSR1);
	kill(getpid(), SIGHUP);
	int s1 = 0, s2 = 0;
	for (int i = 0; i < 50 && !s2; i++) { int s = selfpipe_next(); if (s && !s1) s1 = s; else if (s) s2 = s; else mono_sleep_ms(2); }
	CHECK((s1 == SIGUSR1 && s2 == SIGHUP) || (s1 == SIGHUP && s2 == SIGUSR1), "signals delivered through the self-pipe (%d %d; USR1 is 16 on MIPS)", s1, s2);
	sigset_t cur;
	CHECK(sigprocmask(SIG_BLOCK, NULL, &cur) == 0 && !sigismember(&cur, SIGUSR1), "sigprocmask read (MIPS SIG_BLOCK=1)");
	{   /* the kernel really holds SA_RESTART (read back through the C library's sigaction) */
		struct sigaction rb;
		memset(&rb, 0, sizeof rb);
		int rr = sigaction(SIGUSR1, NULL, &rb);
		CHECK(rr == 0 && (u32)rb.sa_flags == SA_RESTART && rb.sa_handler != NULL, "installed flags read back 0x%x", (u32)rb.sa_flags);
		struct sigaction old;
		memset(&old, 0, sizeof old);
		CHECK(sigaction(SIGUSR1, &(struct sigaction){ .sa_handler = SIG_IGN }, &old) == 0 && old.sa_handler != NULL &&
		      old.sa_handler != SIG_IGN, "old handler returned");
		selfpipe_install(sigs, 1);
	}
	{   /* syscall restart: a blocking read interrupted by a SA_RESTART handler must resume */
		int cp[2];
		pipe2(cp, O_CLOEXEC);
		char pidarg[16];
		snprintf(pidarg, sizeof pidarg, "%d", getpid());
		const char *sav[] = { "/bin/sh", "-c", "sleep 1; kill -HUP $0; sleep 1; echo restarted", pidarg, NULL };
		struct proc_io io = { PROC_NULL, cp[1], PROC_INHERIT };
		int pid = proc_spawn(sav, NULL, &io, NULL);
		close(cp[1]);
		char rb[32];
		long rn = read(cp[0], rb, sizeof rb - 1);
		if (rn < 0) rn = -errno;
		int sig = selfpipe_next();
		proc_wait(pid, 5000);
		close(cp[0]);
		CHECK(rn == 10 && sig == SIGHUP, "read restarted after SIGHUP (read %ld, sig %d)", rn, sig);
	}

	struct evloop l;
	evloop_init(&l);
	g_ticks = g_oneshot = g_fdcb = 0;
	char dr[4];
	while (read(pp[0], dr, sizeof dr) > 0) ;
	evloop_add_fd(&l, pp[0], POLLIN, fd_cb, &l);
	evloop_timer(&l, 20, 20, tick_cb, &l);
	evloop_timer(&l, 5, 0, once_cb, &l);
	write(pp[1], "xyz", 3);
	t0 = mono_ms();
	CHECK(evloop_run(&l) == 0, "loop run");
	u64 el = mono_ms() - t0;
	CHECK(g_ticks == 3 && g_oneshot == 1 && g_fdcb == 3 && el >= 55 && el < 1000, "loop: 3 periodic ticks, 1 one-shot, fd cb (%d %d %d, %llu ms)", g_ticks, g_oneshot, g_fdcb, (unsigned long long)el);
	close(pp[0]);
	close(pp[1]);
}

static void test_spawn(void)
{
	SECTION("spawn");
	char out[256];
	int st = -1;
	const char *argv1[] = { "/bin/echo", "hello", "world", NULL };
	long n = proc_capture(argv1, out, sizeof out, 3000, &st);
	CHECK(n == 12 && strcmp(out, "hello world\n") == 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0, "argv exec + capture (%ld '%s' st %d)", n, out, st);
	const char *argv2[] = { "echo", "path", "search", NULL };
	n = proc_capture(argv2, out, sizeof out, 3000, &st);
	CHECK(n > 0 && str_startswith(out, "path search"), "bare name searched in PROC_PATH");
	const char *argv3[] = { "/nonexistent/prog", NULL };
	CHECK(proc_spawn(argv3, NULL, NULL, NULL) == -ENOENT, "exec failure REPORTED as -ENOENT, not exit 127");
	const char *argv4[] = { "/bin/sh", "-c", "exit 3", NULL };
	int pid = proc_spawn(argv4, NULL, NULL, NULL);
	st = proc_wait(pid, 3000);
	CHECK(pid > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 3, "exit status (%d)", st);
	const char *argv5[] = { "/bin/sleep", "10", NULL };
	u64 t0 = mono_ms();
	pid = proc_spawn(argv5, NULL, NULL, NULL);
	st = proc_wait(pid, 150);
	u64 dt = mono_ms() - t0;
	CHECK(pid > 0 && st == -ETIMEDOUT && dt < 2000, "timeout kills and reaps (%d, %llu ms)", st, (unsigned long long)dt);
	CHECK((kill(pid, 0) != 0 && errno == ESRCH), "no zombie left behind");
	/* the pidfd wait (no back-off sleeps) and the forced fallback (the pre-r626 loop) give the same
	 * answers: the exit status, the timeout + kill + reap.
	 * the pidfd property is "no back-off sleep while the CHILD RUNS", not "no sleep at all": under a
	 * ptracer (suite_stamp runs every row under strace) the pidfd reports the exit while the zombie is visible only to the
	 * tracer, and the back-off loop then waits for the tracer's reap — 1 sleep in the r674 controls, by the tracer's
	 * scheduling, not ours. Those sleeps are counted apart (proc_wait_backoff_sleeps_exited) and only they are allowed; the
	 * fallback never has a pidfd, so never any of them. */ /*@ D3 (r626, W715 P7); W1056 (TASKS #677) */
	const char *argv8[] = { "/bin/sh", "-c", "sleep 0.3; exit 4", NULL };
	for (int pass = 0; pass < 2; pass++) {
		bool pidfd = pass == 0;
		proc_wait_pidfd_set(pidfd);
		u32 s0 = proc_wait_backoff_sleeps(), x0 = proc_wait_backoff_sleeps_exited();
		t0 = mono_ms();
		pid = proc_spawn(argv8, NULL, NULL, NULL);
		st = proc_wait(pid, 5000);
		dt = mono_ms() - t0;
		u32 ns = proc_wait_backoff_sleeps() - s0, nx = proc_wait_backoff_sleeps_exited() - x0;
		CHECK(pid > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 4 && dt >= 250 && dt < 3000,
		      "%s: exit status 4 after ~300 ms (%d, %llu ms)", pidfd ? "pidfd" : "fallback", st, (unsigned long long)dt);
		CHECK(nx <= ns && (pidfd ? ns - nx == 0 : ns > 5 && nx == 0),
		      "%s: %u back-off sleeps while the child ran, %u after its exit (pidfd: none while it ran, after it only for a "
		      "tracer's reap; fallback: the 1-20 ms loop, never after an exit report)", pidfd ? "pidfd" : "fallback", ns - nx, nx);
		s0 = proc_wait_backoff_sleeps();
		x0 = proc_wait_backoff_sleeps_exited();
		t0 = mono_ms();
		pid = proc_spawn(argv5, NULL, NULL, NULL);
		st = proc_wait(pid, 150);
		dt = mono_ms() - t0;
		ns = proc_wait_backoff_sleeps() - s0;
		nx = proc_wait_backoff_sleeps_exited() - x0;
		CHECK(pid > 0 && st == -ETIMEDOUT && dt >= 140 && dt < 2000 && (kill(pid, 0) != 0 && errno == ESRCH),
		      "%s: timeout kills and reaps (%d, %llu ms)", pidfd ? "pidfd" : "fallback", st, (unsigned long long)dt);
		CHECK(nx == 0 && (pidfd ? ns == 0 : ns > 0), "%s: %u back-off sleeps in the timeout path (%u after an exit report)",
		      pidfd ? "pidfd" : "fallback", ns, nx);
		const char *argv9[] = { "/bin/sh", "-c", "trap '' TERM; sleep 2", NULL };
		t0 = mono_ms();
		pid = proc_spawn(argv9, NULL, NULL, NULL);
		mono_sleep_ms(100);                                      /* the shell has installed its trap */
		st = proc_wait(pid, 100);
		dt = mono_ms() - t0;
		CHECK(pid > 0 && st == -ETIMEDOUT && dt >= 600 && dt < 1900 && (kill(pid, 0) != 0 && errno == ESRCH),
		      "%s: a child ignoring SIGTERM is KILLed after the 500-ms grace and reaped (%llu ms)", pidfd ? "pidfd" : "fallback",
		      (unsigned long long)dt);
	}
	proc_wait_pidfd_set(true);
	const char *argv6[] = { "/bin/sh", "-c", "printf %s \"$PATH\"", NULL };
	n = proc_capture(argv6, out, sizeof out, 3000, &st);
	CHECK(n > 0 && str_eq(out, PROC_PATH), "child gets the minimal env, not ours (%s)", out);
	const char *argv7[] = { "/bin/sh", "-c", "head -c 5000 /dev/zero", NULL };
	n = proc_capture(argv7, out, 64, 3000, &st);
	CHECK(n == -ENOBUFS && WIFEXITED(st), "capture overflow reported, child drained and reaped");
	/*@ proc_capture_ex (W908 F-D: the one capture loop — config_onu's run_capture_err and omng_ubus.c's omng_ubus_call_ex are
	 * its callers now): the caller's environment, stderr merged / dropped, the cut reported (not an error), the spawn and the
	 * time-out told apart through *status */
	const char *envx[] = { "PATH=/bin", "W908=x", NULL };
	const char *argv10[] = { "/bin/sh", "-c", "printf %s \"$W908\"; echo err >&2", NULL };
	bool tr = true;
	st = -1;
	n = proc_capture_ex(argv10, envx, PROC_STDOUT, out, sizeof out, 3000, &st, &tr);
	CHECK(n == 5 && str_eq(out, "xerr\n") && !tr && WIFEXITED(st), "ex: envp + stderr into the pipe (%ld '%s')", n, out);
	n = proc_capture_ex(argv10, envx, PROC_NULL, out, sizeof out, 3000, &st, &tr);
	CHECK(n == 1 && str_eq(out, "x"), "ex: stderr dropped (%ld '%s')", n, out);
	n = proc_capture_ex(argv7, NULL, PROC_INHERIT, out, 64, 3000, &st, &tr);
	CHECK(n == 63 && tr && strlen(out) == 0 && WIFEXITED(st), "ex: a cut kept cap-1 bytes and said so (%ld)", n);
	st = 12345;
	n = proc_capture_ex(argv3, NULL, PROC_INHERIT, out, sizeof out, 3000, &st, &tr);
	CHECK(n == -ENOENT && st == 12345 && out[0] == 0, "ex: nothing ran -> -errno, *status untouched, buf empty");
	t0 = mono_ms();
	n = proc_capture_ex(argv5, NULL, PROC_INHERIT, out, sizeof out, 150, &st, &tr);
	dt = mono_ms() - t0;
	CHECK(n == -ETIMEDOUT && st == -ETIMEDOUT && dt < 2000, "ex: the deadline kills and reaps; *status says so (%ld)", n);
	CHECK(proc_capture_ex(argv1, NULL, PROC_INHERIT, out, 0, 3000, &st, &tr) == -EINVAL, "ex: cap 0 refused");
}

/* logd unreachable -> the line goes to /dev/kmsg ("<PRI>TAG[PID]: MSG", one write); logd listening -> never.
 * The kmsg path is a scratch REGULAR file (the code opens it O_APPEND); the real /dev/kmsg is never touched. */ /*@ #591 (W767) */
static long kmsg_read(const char *k, char *b, size_t cap)
{
	long n = io_read_file(k, b, cap - 1);
	b[n > 0 ? n : 0] = 0;
	return n;
}

static void test_syslog_kmsg(void)
{
	SECTION("syslog-kmsg");
	char p[256], k[256], f[256], b[8192], want[96];
	spath(p, "log2.sock");
	spath(k, "kmsg");
	unlink(p);
	int fd = open(k, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd >= 0) close(fd);
	slog_set_kmsg(k);
	slog_open("kt", SLOG_PID, LOG_DAEMON);
	int pid = getpid();

	/* logd up: the datagram goes to it and NOTHING to the fallback */
	int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	CHECK(s >= 0 && io_unix_bind(s, p) == 0, "kmsg: bind a fake /dev/log");
	slog_set_socket(p);
	slog(LOG_NOTICE, "up %d", 1);
	long n = recv(s, b, sizeof b - 1, MSG_DONTWAIT);
	if (n > 0) b[n] = 0;
	CHECK(n > 0 && strstr(b, "kt[") && strstr(b, "]: up 1"), "kmsg: logd listening gets the line ('%s')", n > 0 ? b : "");
	CHECK(kmsg_read(k, b, sizeof b) == 0, "kmsg: logd listening -> nothing in the fallback ('%s')", b);

	/* logd gone, its socket file left behind (ECONNREFUSED, also through a stale connected fd) */
	close(s);
	slog(LOG_NOTICE, "refused %d", 2);
	snprintf(want, sizeof want, "<29>kt[%d]: refused 2\n", pid);
	n = kmsg_read(k, b, sizeof b);
	CHECK(str_eq(b, want), "kmsg: stale socket -> '<PRI>TAG[PID]: MSG' in the fallback, no stamp ('%s')", b);

	/* no socket file at all (before logd's first start), a facility in the priority, newlines become spaces */
	unlink(p);
	slog_open("syslog", 0, LOG_USER);
	slog(LOG_USER | LOG_NOTICE, "[config_onu] Identity migration:\nline two\n");
	n = kmsg_read(k, b, sizeof b);
	CHECK(n > 0 && strstr(b, "\n<13>syslog: [config_onu] Identity migration: line two\n") && b[n - 1] == '\n',
	      "kmsg: no /dev/log -> user.notice line, inner newline a space, trailing one dropped ('%s')", b);

	/* a burst: every line lands (one open per line; nothing kept that a rate limit could hold) */
	fd = open(k, O_WRONLY | O_TRUNC | O_CLOEXEC, 0);
	if (fd >= 0) close(fd);
	for (int i = 0; i < 25; i++) slog(LOG_INFO, "burst %d", i);
	n = kmsg_read(k, b, sizeof b);
	int lines = 0;
	for (long i = 0; i < n; i++) lines += b[i] == '\n';
	CHECK(lines == 25 && strstr(b, "<14>syslog: burst 0\n") && strstr(b, "<14>syslog: burst 24\n"), "kmsg: 25-line burst, 25 lines (%d)", lines);

	/* a long line is cut to 992 bytes, newline included (3.10's LOG_LINE_MAX rejects a longer write whole) */
	fd = open(k, O_WRONLY | O_TRUNC | O_CLOEXEC, 0);
	if (fd >= 0) close(fd);
	static char longmsg[2000];
	memset(longmsg, 'K', sizeof longmsg - 1);
	slog(LOG_INFO, "%s", longmsg);
	n = kmsg_read(k, b, sizeof b);
	CHECK(n == 992 && b[991] == '\n' && str_startswith(b, "<14>syslog: KKK"), "kmsg: long line cut at 992 bytes (%ld)", n);

	/* logd back: the very next line goes to it again (the fallback is per line, never sticky) */
	fd = open(k, O_WRONLY | O_TRUNC | O_CLOEXEC, 0);
	if (fd >= 0) close(fd);
	s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	CHECK(s >= 0 && io_unix_bind(s, p) == 0, "kmsg: logd restarted");
	slog(LOG_INFO, "back");
	n = recv(s, b, sizeof b - 1, MSG_DONTWAIT);
	if (n > 0) b[n] = 0;
	CHECK(n > 0 && strstr(b, "syslog: back"), "kmsg: logd back -> the line goes to it ('%s')", n > 0 ? b : "");
	CHECK(kmsg_read(k, b, sizeof b) == 0, "kmsg: logd back -> nothing in the fallback ('%s')", b);
	close(s);
	unlink(p);

	/* never blocks: a fallback that is a FIFO nobody reads (a blocking open would hang here forever) */
	spath(f, "kmsg.fifo");
	unlink(f);
	CHECK(mkfifo(f, 0600) == 0, "kmsg: mkfifo");
	int c = fork();
	if (c < 0) c = -errno;
	if (c == 0) {
		slog_set_kmsg(f);
		slog(LOG_INFO, "nobody reads this");
		_exit(0);
	}
	int st = c > 0 ? proc_wait(c, 5000) : c;
	CHECK(st >= 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0, "kmsg: an unreadable fallback never blocks (status %d)", st);
	unlink(f);
	unlink(k);
}

/*@ TASKS #657 C6 (W933): a supervisor's MODULE thread (slog_thread) logs under its own tag on its own socket, and its console
 * (slog_cprintf) becomes one log line per '\n' — stdout at info, stderr at err, a partial line kept until its end — as procd made
 * of the old process's stdout / stderr; the main thread keeps the process's tag. */
static int st_sock;
static char st_got[8][160];
static int st_n;
static void st_recv(void)
{
	char b[1100];
	long n;
	while (st_n < 8 && (n = recv(st_sock, b, sizeof b - 1, MSG_DONTWAIT)) > 0) {
		b[n] = 0;
		const char *t = n > 20 ? b + 20 : b;          /* past "<PRI>Mmm dd hh:mm:ss " (<NN> is 4 bytes here) */
		snprintf(st_got[st_n++], sizeof st_got[0], "%.4s%s", b, t);
	}
}
static void *st_thread(void *arg)
{
	static struct slog_thread t = { .tag = "mod", .to_log = true };
	(void)arg;
	slog_thread(&t);
	slog_cprintf(1, "one\ntw");                     /* "one" now, "tw" waits for its end */
	slog_cprintf(1, "o\n");
	slog_cprintf(2, "bad %d\n", 7);
	slog(LOG_NOTICE, "said");
	return (void *)(long)(slog_console_logs() ? 1 : 0);
}
static void test_syslog_thread(void)
{
	SECTION("syslog-thread");
	char p[256];
	spath(p, "logt.sock");
	unlink(p);
	st_sock = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	CHECK(st_sock >= 0 && io_unix_bind(st_sock, p) == 0, "bind a fake /dev/log");
	slog_set_kmsg(0);
	slog_set_socket(p);
	slog_open("main", SLOG_PID, LOG_DAEMON);
	pthread_t th;
	void *rv = 0;
	CHECK(pthread_create(&th, 0, st_thread, 0) == 0 && pthread_join(th, &rv) == 0 && rv == (void *)1L, "a module thread ran");
	slog(LOG_INFO, "mainline");
	st_recv();
	char pid[32];
	snprintf(pid, sizeof pid, "[%d]: ", (int)getpid());
	char w0[64], w1[64], w2[64], w3[64], w4[64];
	snprintf(w0, sizeof w0, "<30>mod%sone", pid);
	snprintf(w1, sizeof w1, "<30>mod%stwo", pid);
	snprintf(w2, sizeof w2, "<27>mod%sbad 7", pid);
	snprintf(w3, sizeof w3, "<29>mod%ssaid", pid);
	snprintf(w4, sizeof w4, "<30>main%smainline", pid);
	CHECK(st_n == 5 && !strcmp(st_got[0], w0) && !strcmp(st_got[1], w1) && !strcmp(st_got[2], w2) && !strcmp(st_got[3], w3) &&
	      !strcmp(st_got[4], w4), "module console + log under its tag, main under its own (%d: '%s' '%s' '%s' '%s' '%s')", st_n,
	      st_got[0], st_got[1], st_got[2], st_got[3], st_got[4]);
	CHECK(!slog_console_logs(), "the main thread's console is fd 1 / 2");
	close(st_sock);
	unlink(p);
}

static void test_syslog(void)
{
	SECTION("syslog");
	char p[256];
	spath(p, "log.sock");
	unlink(p);
	int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	CHECK(s >= 0 && io_unix_bind(s, p) == 0, "bind a fake /dev/log (SOCK_DGRAM = 1 on MIPS)");
	slog_set_socket(p);
	slog_open("rt_test", SLOG_PID, LOG_DAEMON);
	slog(LOG_INFO, "hello %d", 42);
	char b[1100];
	long n = recv(s, b, sizeof b - 1, MSG_DONTWAIT);
	if (n > 0) b[n] = 0;
	/* "<30>Mmm dd hh:mm:ss rt_test[pid]: hello 42": after "<30>", byte 15 is ' ' (logd SYSLOG_PADDING) */
	CHECK(n > 0 && str_startswith(b, "<30>") && b[4 + 3] == ' ' && b[4 + 15] == ' ' && b[4 + 9] == ':' &&
	      str_startswith(b + 20, "rt_test[") && strstr(b, "]: hello 42") && b[n - 1] == '2', "RFC3164 line: '%s'", n > 0 ? b : "");
	CHECK(slog_logger("tag1", "daemon.err", "m") == 0, "logger API");
	n = recv(s, b, sizeof b - 1, MSG_DONTWAIT);
	if (n > 0) b[n] = 0;
	CHECK(n > 0 && str_startswith(b, "<27>") && strstr(b, " tag1: m"), "logger -t tag1 -p daemon.err, no [pid] in a pid-logging process ('%s')",
	      n > 0 ? b : "");
	slog(LOG_INFO, "after");            /* the process's own [pid] comes back after slog_logger */
	n = recv(s, b, sizeof b - 1, MSG_DONTWAIT);
	if (n > 0) b[n] = 0;
	CHECK(n > 0 && strstr(b, " rt_test[") && strstr(b, "]: after"), "slog_logger restores the tag and [pid] ('%s')", n > 0 ? b : "");
	int pri;
	CHECK(slog_parse_priority("user.notice", &pri) == 0 && pri == 13 && slog_parse_priority("local7.debug", &pri) == 0 && pri == 191 &&
	      slog_parse_priority("info", &pri) == 0 && pri == 14 && slog_parse_priority("bogus.x", &pri) < 0, "priority parsing");
	static char longmsg[3000];
	memset(longmsg, 'L', sizeof longmsg - 1);
	slog(LOG_INFO, "%s", longmsg);
	n = recv(s, b, sizeof b - 1, MSG_DONTWAIT);
	if (n < 0) n = -errno;
	CHECK(n == 1023, "line capped at 1023 bytes (logd LOG_LINE_SIZE) (%ld)", n);
	close(s);
	unlink(p);
	slog_set_kmsg(0);                         /* no fallback: a missing socket drops the line */
	slog_set_socket("/nonexistent/log");
	slog(LOG_INFO, "dropped");          /* must neither block nor crash */
	CHECK(1, "missing log socket is harmless");
	test_syslog_kmsg();
	slog_set_kmsg("/dev/kmsg");
	slog_set_socket("/dev/log");
}

/* N3: ucf_commit_edit probes */
struct edit_seen { char asc[16]; int calls; };
static int edit_probe(ucf_pkg *p, void *ctx)
{
	struct edit_seen *e = ctx;
	const ucf_opt *o = ucf_find_opt(ucf_find_sec(p, "onu"), "asc");
	strlcpy(e->asc, o && o->vals ? o->vals->v : "", sizeof e->asc);
	e->calls++;
	return ucf_set(p, "onu", "seen", e->asc);
}
static int edit_fail(ucf_pkg *p, void *ctx)
{
	(void)ctx;
	ucf_set(p, "onu", "asc", "99");
	return -E2BIG;
}

static void test_uci_files(void)
{
	SECTION("uci-files");
	char p[256], d[256];
	mkdir(spath(p, "etc"), 0755);
	mkdir(spath(p, "etc/config"), 0755);
	mkdir(spath(p, "uci"), 0755);
	struct ucf_dirs dirs = { spath(d, "etc/config"), NULL };
	char sd[256];
	dirs.savedir = spath(sd, "uci");
	spath(p, "etc/config/gpon");
	CHECK(io_replace_file(p, UCI_F1, sizeof UCI_F1 - 1, 0640) == 0, "fixture written");
	char dp[256];
	spath(dp, "uci/gpon");
	static const char DELTA[] = "gpon.onu.asc='5'\n|gpon.onu.pins='3'\n";
	CHECK(io_replace_file(dp, DELTA, sizeof DELTA - 1, 0600) == 0, "pending delta written");
	static char fb[16384];
	struct arena a;
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	ucf_pkg pk;
	CHECK(ucf_load(&pk, &a, "gpon", &dirs, fb, sizeof fb) == 0 && str_eq(ucf_get(&pk, "onu", "asc"), "5"), "load applies the pending delta (like `uci get`)");
	CHECK(ucf_load(&pk, &a, "../x", &dirs, fb, sizeof fb) == -EINVAL, "package name validated (no traversal)");
	struct ucf_op ops[] = { { UCF_SET, "onu", "asc", "7" }, { UCF_SET, "@pin[1]", "pin", "38" }, { UCF_DELETE, "lct", "ml", NULL } };
	bool changed = false;
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	int r = ucf_commit_ops("gpon", ops, 3, &dirs, &a, &changed);
	CHECK(r == 0 && changed, "commit_ops (%d)", r);
	static char txt[16384];
	long n = io_read_file(p, txt, sizeof txt);
	CHECK(n > 0 && str_startswith(txt, "\nconfig onu 'onu'\n") && strstr(txt, "\toption asc '7'\n") && strstr(txt, "\tlist pins '3'\n") &&
	      strstr(txt, "\toption pin '38'\n") && !strstr(txt, "line1"), "file rewritten canonically with delta + ops");
	struct stat st;
	CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0640, "mode preserved (%o)", st.st_mode & 0777);
	CHECK(stat(dp, &st) == 0 && st.st_size == 0, "delta merged and truncated");
	char out[64];
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	ucf_load(&pk, &a, "gpon", &dirs, fb, sizeof fb);
	CHECK(str_eq(ucf_get(&pk, "onu", "asc"), "7"), "reload sees commit");
	/* no-op transaction does not rewrite */
	stat(p, &st);
	u64 ino = st.st_ino;
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	struct ucf_op same[] = { { UCF_SET, "onu", "asc", "7" } };
	r = ucf_commit_ops("gpon", same, 1, &dirs, &a, &changed);
	stat(p, &st);
	CHECK(r == 0 && !changed && st.st_ino == ino, "unchanged value: file NOT rewritten (flash wear)");
	/* failing op: all-or-nothing */
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	struct ucf_op badop[] = { { UCF_SET, "onu", "asc", "8" }, { UCF_SET, "nosuch", "k", "v" } };
	r = ucf_commit_ops("gpon", badop, 2, &dirs, &a, &changed);
	stat(p, &st);
	CHECK(r == -ENOENT && !changed && st.st_ino == ino, "failed transaction writes nothing");
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	CHECK(ucf_commit_ops("nopkg", ops, 1, &dirs, &a, &changed) == -ENOENT, "missing package: ENOENT, no file created");
	/* N3: ucf_commit_edit — the change decided on the model read under the lock (a delta another writer left is in it) */
	{
		static const char D2[] = "gpon.onu.asc='6'\n";
		CHECK(io_replace_file(dp, D2, sizeof D2 - 1, 0600) == 0, "edit: a pending delta written");
		struct edit_seen es = { "", 0 };
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		r = ucf_commit_edit("gpon", edit_probe, &es, &dirs, &a, &changed);
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		ucf_load(&pk, &a, "gpon", &dirs, fb, sizeof fb);
		CHECK(r == 0 && changed && str_eq(es.asc, "6") && es.calls == 1 && str_eq(ucf_get(&pk, "onu", "seen"), "6"),
		      "edit: sees the delta, its change committed (%d, asc %s)", r, es.asc);
		stat(p, &st);
		ino = st.st_ino;
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		r = ucf_commit_edit("gpon", edit_fail, NULL, &dirs, &a, &changed);
		stat(p, &st);
		CHECK(r == -E2BIG && !changed && st.st_ino == ino, "edit: an edit that fails writes nothing (%d)", r);
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		r = ucf_commit_edit("gpon", edit_probe, &es, &dirs, &a, &changed);
		stat(p, &st);
		CHECK(r == 0 && !changed && st.st_ino == ino, "edit: no change = file not rewritten");
	}
	/*@ W1433 AU4 (APP-01): an arena that runs out while the pending delta is applied is -ENOMEM BEFORE anything is written —
	 * the file and the delta as they were, so the callers (co_sys.c, monitor.c: they grow on rc < 0) grow and retry. Until
	 * AU4 the line was taken for malformed and skipped, the commit wrote the file and truncated the delta: the change lost.
	 * The arena: what a no-delta commit uses + the delta's copy + 1 KiB (the export fits, the delta line's token does not). */
	{
		static char dl[3200];
		strbuf ds;
		sb_init(&ds, dl, sizeof dl);
		sb_puts(&ds, "gpon.onu.asc='");
		for (int i = 0; i < 2500; i++) sb_putc(&ds, 'B');
		sb_puts(&ds, "'\n");
		CHECK(sb_ok(&ds) && io_replace_file(dp, "", 0, 0600) == 0, "oom: the delta emptied");
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		r = ucf_commit_edit("gpon", NULL, NULL, &dirs, &a, &changed);
		u32 base = a.used;
		CHECK(r == 0 && !changed && base > 0, "oom: a no-delta commit's arena use measured (%d, %u)", r, base);
		CHECK(io_replace_file(dp, ds.buf, ds.len, 0600) == 0, "oom: a pending delta with a 2500-byte value written");
		stat(p, &st);
		ino = st.st_ino;
		arena_init(&a, g_arena_mem, base + ds.len + 1 + 1024);
		r = ucf_commit_edit("gpon", NULL, NULL, &dirs, &a, &changed);
		static char dback[3200];
		long dn = io_read_file(dp, dback, sizeof dback);
		stat(p, &st);
		CHECK(r == -ENOMEM && !changed && st.st_ino == ino && dn == (long)ds.len && !memcmp(dback, ds.buf, ds.len),
		      "oom: the arena too small for the delta: -ENOMEM, the file not rewritten, the delta kept (%d, delta %ld of %u)",
		      r, dn, ds.len);
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);           /* the callers' retry with a grown arena */
		r = ucf_commit_edit("gpon", NULL, NULL, &dirs, &a, &changed);
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		ucf_load(&pk, &a, "gpon", &dirs, fb, sizeof fb);
		const char *v = ucf_get(&pk, "onu", "asc");
		CHECK(r == 0 && changed && v && strlen(v) == 2500 && stat(dp, &st) == 0 && st.st_size == 0,
		      "oom: the retry with a grown arena commits the delta (%d)", r);
		/* a line malformed by its own text is still skipped, as uci does (the commit goes on with the rest) */
		static const char D4[] = "gpon.onu.asc='4'\ngpon.onu.x='unterminated\n";
		CHECK(io_replace_file(dp, D4, sizeof D4 - 1, 0600) == 0, "malformed: a delta whose last line is malformed");
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		r = ucf_commit_edit("gpon", NULL, NULL, &dirs, &a, &changed);
		arena_init(&a, g_arena_mem, sizeof g_arena_mem);
		ucf_load(&pk, &a, "gpon", &dirs, fb, sizeof fb);
		CHECK(r == 0 && changed && str_eq(ucf_get(&pk, "onu", "asc"), "4") && !ucf_get(&pk, "onu", "x") &&
		      stat(dp, &st) == 0 && st.st_size == 0, "malformed: the good line committed, the malformed one skipped (%d)", r);
	}
	(void)out;
	/* reader waits for the writer's lock (bounded) */
	int lfd = open(p, O_RDONLY | O_CLOEXEC, 0);
	flock(lfd, LOCK_EX);
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	struct ucf_op one[] = { { UCF_SET, "onu", "asc", "9" } };
	u64 t0 = mono_ms();
	r = ucf_commit_ops("gpon", one, 1, &dirs, &a, &changed);
	CHECK(r == -ETIMEDOUT && mono_ms() - t0 >= 4900, "commit waits for uci's lock, then gives up (bounded) (%d)", r);
	close(lfd);

	/* ucf_load_grow / ucf_grow — a package past every fixed buffer is read (the monitor's gpon
	 * reader; config_onu shares the bounds). The package `big`: one value of N bytes, then `option asc 'K'`. */ /*@ TASKS #574 (W727) */
	unlink(dp);
	u32 bigmax = UCF_FILE_MAX + 200u * 1024;
	char *bigf = mmap(NULL, bigmax, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK(bigf != MAP_FAILED, "big fixture mapped");
	if (bigf == MAP_FAILED) return;
	static const u32 sizes[] = { 1000, 70000, 300000, 1000000, UCF_FILE_MAX - 8192, UCF_FILE_MAX + 100000 };
	char bp[256];
	spath(bp, "etc/config/big");
	for (unsigned i = 0; i < ARRAY_LEN(sizes); i++) {
		strbuf fs;
		sb_init(&fs, bigf, bigmax);
		sb_puts(&fs, "config big 'pad'\n\toption v '");
		u32 head = fs.len;
		memset(bigf + head, 'A', sizes[i]);
		fs.len += sizes[i];
		sb_puts(&fs, "'\n\nconfig big 'onu'\n\toption asc 'K'\n");
		CHECK(sb_ok(&fs) && io_replace_file(bp, bigf, fs.len, 0600) == 0, "big fixture %u written", sizes[i]);
		struct ucf_big b = { 0 };
		struct arena ba;
		ucf_pkg bk;
		r = ucf_load_grow(&bk, &ba, "big", &dirs, &b);
		bool fits = fs.len + 1 < UCF_FILE_MAX;
		if (fits) {
			const char *v = ucf_get(&bk, "pad", "v");
			CHECK(r == 0 && str_eq(ucf_get(&bk, "onu", "asc"), "K") && v && strlen(v) == sizes[i] && b.file_cap > fs.len,
			      "load_grow reads a %u-byte package (%d, file buffer %u, arena %u)", fs.len, r, b.file_cap, b.arena_cap);
		} else {
			CHECK(r == -EFBIG && b.file_cap == UCF_FILE_MAX, "load_grow refuses a %u-byte package past UCF_FILE_MAX "
			      "with -EFBIG (%d)", fs.len, r);
		}
		ucf_big_free(&b);
		CHECK(!b.file && !b.arena && !b.file_cap && !b.arena_cap, "big_free releases both buffers");
		if (sizes[i] == 70000) {                       /* the instrument: the monitor's old fixed 64 KiB buffer fails here */
			static char fb64[64 * 1024];
			arena_init(&a, g_arena_mem, sizeof g_arena_mem);
			CHECK(ucf_load(&bk, &a, "big", &dirs, fb64, sizeof fb64) == -EFBIG, "control: a fixed 64 KiB buffer refuses "
			      "the same %u-byte package", fs.len);
		}
	}
	/* a parse error is returned as it is (no grow loop), a missing package too */
	CHECK(io_replace_file(bp, "config big 'x'\nbogus line\n", 26, 0600) == 0, "broken fixture written");
	{
		struct ucf_big b = { 0 };
		struct arena ba;
		ucf_pkg bk;
		r = ucf_load_grow(&bk, &ba, "big", &dirs, &b);
		CHECK(r == -EBADMSG && b.arena_cap == 128u * 1024, "parse error: -EBADMSG at once, the arena not grown (%d, %u)", r,
		      b.arena_cap);
		ucf_big_free(&b);
		r = ucf_load_grow(&bk, &ba, "nosuchpkg", &dirs, &b);
		CHECK(r == -ENOENT, "missing package: -ENOENT (%d)", r);
		ucf_big_free(&b);
	}
	/* ucf_grow: from nothing to `want`, doubling, capped, a static first buffer never unmapped */
	{
		static u8 st0[8192];
		void *m = st0;
		u32 cap = sizeof st0;
		CHECK(ucf_grow(&m, &cap, st0, 0, 64 * 1024) && m != st0 && cap == 16384, "grow doubles a static buffer (%u)", cap);
		CHECK(ucf_grow(&m, &cap, st0, 50000, 64 * 1024) && cap == 53248, "grow to want, page-rounded (%u)", cap);
		CHECK(ucf_grow(&m, &cap, st0, 0, 64 * 1024) && cap == 64 * 1024, "grow capped at max (%u)", cap);
		CHECK(!ucf_grow(&m, &cap, st0, 0, 64 * 1024) && cap == 64 * 1024, "at max: false, unchanged");
		munmap(m, cap);
		st0[0] = 1;                                     /* still mapped (never unmapped by grow) */
	}
	unlink(bp);
	munmap(bigf, bigmax);
}

static u8 g_ebuf0[0x10000], g_ebuf1[0x10000], g_ework[0x10000];
static u8 g_syn[512 * 1024];

/*@ A SYNTHETIC mtd1 with this unit's layout: copies at 0x0 and 0x40000 (64 KiB), flags 0/1 (copy 1 current, like the
 * spare's dump), 0xFF elsewhere. FAKE values only — DECISIONS D12(4): real unit data is only READ, in place, from
 * device_backup/ (the codec test); the write-path tests never copy it anywhere (REVIEW_RT_ENV D2). */
static void make_synthetic_mtd1(u8 *m)
{
	static const char *const vars[] = { "bootdelay=3", "committed_image=1", "image0_is_valid=1", "image1_is_valid=1",
					    "ethaddr=02:00:00:00:00:01", "ipaddr=192.168.1.10", "reboottry=0",
					    "nSerial=FAKE00000001", "nPassword=0x46 0x41 0x4b 0x45" };
	memset(m, 0xff, 512 * 1024);
	memset(m, 0, 0x10000);
	u8 *d = m + 5;
	for (unsigned i = 0; i < ARRAY_LEN(vars); i++) {
		size_t l = strlen(vars[i]) + 1;
		memcpy(d, vars[i], l);
		d += l;
	}
	static const char goi[] = "goi_config=begin-base64 644 goi_config@";
	memcpy(d, goi, sizeof goi - 1);
	d += sizeof goi - 1;
	memset(d, 'Q', 1200);
	d += 1200;
	memcpy(d, "@====@", 7);                             /* incl. the entry NUL; the next byte (0) terminates */
	memcpy(m + 0x40000, m, 0x10000);
	uenv_seal(m, 0x10000, true, 0);
	uenv_seal(m + 0x40000, 0x10000, true, 1);
}

static bool contains(const u8 *hay, size_t n, const u8 *needle, size_t k)
{
	for (size_t i = 0; k && i + k <= n; i++)
		if (hay[i] == needle[0] && !memcmp(hay + i, needle, k)) return true;
	return false;
}

static void test_uenv_files(void)
{
	SECTION("uenv-files");
	char img[256], cfgp[256], lockp[256];
	spath(img, "mtd1.bin");
	spath(cfgp, "fw_env.config");
	spath(lockp, "fw_printenv.lock");
	make_synthetic_mtd1(g_syn);
	CHECK(io_replace_file(img, g_syn, 512 * 1024, 0600) == 0, "synthetic mtd1 image written");
	char cfg[600];
	snprintf(cfg, sizeof cfg, "# test\n%s 0x0 0x10000 0x10000\n%s 0x40000 0x10000 0x10000\n", img, img);
	io_replace_file(cfgp, cfg, strlen(cfg), 0644);
	struct uenv e;
	int r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, UENV_FORCE_BOOLEAN);
	CHECK(r == 0 && e.current == 1 && e.scheme == UENV_FLAG_BOOLEAN, "open: copy 1 current (%d cur %d)", r, e.current);
	if (r) { unlink(img); return; }   /* synthetic: removed only to leave the scratch dir tidy */
	CHECK(uenv_getvar(&e, "committed_image") != NULL, "getvar");
	const char *nm[] = { "rt_test_var" }, *vl[] = { "42" };
	bool wr = false;
	r = uenv_setvars(&e, nm, vl, 1, &wr);
	CHECK(r == 0 && wr && e.current == 0, "set writes the OTHER copy (%d, cur %d)", r, e.current);
	uenv_close(&e);
	static u8 after[512 * 1024];
	int fd = open(img, O_RDONLY, 0);
	io_pread_full(fd, after, sizeof after, 0);
	close(fd);
	struct uenv_info info;
	int cur = uenv_select(after, after + 0x40000, 0x10000, UENV_FLAG_BOOLEAN, &info);
	CHECK(cur == 0 && info.crc_ok[0] && info.crc_ok[1] && info.flag[0] == 1 && info.flag[1] == 0, "result: new copy 0 flag 1 crc ok, old copy flag 0 (U-Boot picks 0)");
	int outside = 0;
	for (u32 i = 0; i < 512 * 1024; i++) {
		bool in0 = i < 0x10000, in1 = i >= 0x40000 && i < 0x50000;
		if (!in0 && !in1 && after[i] != g_syn[i]) outside++;
	}
	CHECK(outside == 0, "no byte outside the two env sectors changed (%d)", outside);
	int old_changed = 0;
	for (u32 i = 0x40000; i < 0x50000; i++)
		if (i != 0x40004 && after[i] != g_syn[i]) old_changed++;
	CHECK(old_changed == 0, "old copy: ONLY its flag byte changed (%d others)", old_changed);
	/* every variable of the old current copy is identical in the new one, plus exactly the test var */
	int missing = 0, extra = 0;
	for (const char *v = uenv_next(g_syn + 0x40005, 0x10000 - 5, NULL); v; v = uenv_next(g_syn + 0x40005, 0x10000 - 5, v)) {
		const char *eq = strchr(v, '=');
		char name[128];
		u32 l = (u32)(eq - v);
		if (l >= sizeof name) { missing++; continue; }
		memcpy(name, v, l);
		name[l] = 0;
		const char *nv = uenv_get(after + 5, 0x10000 - 5, name);
		if (!nv || !str_eq(nv, eq + 1)) missing++;
	}
	for (const char *v = uenv_next(after + 5, 0x10000 - 5, NULL); v; v = uenv_next(after + 5, 0x10000 - 5, v))
		if (!str_startswith(v, "rt_test_var=") ) extra += 0; else extra++;
	CHECK(missing == 0 && extra == 1, "variables preserved byte-for-byte (%d changed), test var added once", missing);
	/* reopen: same value again -> nothing written; SYNC_COPIES -> fw_env's rewrite */
	r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, UENV_FORCE_BOOLEAN);
	CHECK(r == 0 && e.current == 0 && str_eq(uenv_getvar(&e, "rt_test_var"), "42"), "reopen sees the new copy");
	r = uenv_setvars(&e, nm, vl, 1, &wr);
	CHECK(r == 0 && !wr, "unchanged value: NOT written (#395)");
	uenv_close(&e);
	r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, UENV_FORCE_BOOLEAN | UENV_SYNC_COPIES);
	r = r ? r : uenv_setvars(&e, nm, vl, 1, &wr);
	CHECK(r == 0 && wr && e.current == 1, "SYNC_COPIES reproduces fw_env's rewrite when the copies differ");
	uenv_close(&e);
	/* lock held by another OFD -> bounded failure */
	int lk = open(lockp, O_RDWR | O_CLOEXEC, 0);
	flock(lk, LOCK_EX);
	u64 t0 = mono_ms();
	r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, UENV_FORCE_BOOLEAN);
	CHECK(r == -ETIMEDOUT && mono_ms() - t0 >= 9900, "fw_printenv.lock honoured, bounded (%d)", r);
	close(lk);
	/* incremental scheme on plain files (fw_env's rule for MTD_ABSENT) */
	r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, 0);
	CHECK(r == 0 && e.scheme == UENV_FLAG_INCREMENTAL, "regular files -> INCREMENTAL");
	if (!r) {
		u8 f = e.img[e.current][4];
		int prev = e.current;
		const char *v2[] = { "43" };
		r = uenv_setvars(&e, nm, v2, 1, &wr);
		CHECK(r == 0 && wr && e.current == !prev && e.img[e.current][4] == (u8)(f + 1), "incremental: flag+1 on the other copy");
		uenv_close(&e);
	}
	/*@ W487 F6 (+ W494): two config lines on the SAME file whose erase spans intersect are READ like fw_printenv reads
	 * them, and never WRITTEN ("write the other copy" would erase the only one): setvars -> -EINVAL, file untouched.
	 * Adjacent spans are an ordinary redundant pair. */
	static u8 ovl_before[512 * 1024];
	fd = open(img, O_RDONLY, 0);
	io_pread_full(fd, ovl_before, sizeof ovl_before, 0);
	close(fd);
	static const char *const ovl_cfg[2] = { "%s 0x0 0x10000 0x10000\n%s 0x0 0x10000 0x10000\n",
						"%s 0x0 0x10000 0x8000 2\n%s 0x8000 0x10000 0x8000 2\n" };
	for (int k = 0; k < 2; k++) {
		snprintf(cfg, sizeof cfg, ovl_cfg[k], img, img);
		io_replace_file(cfgp, cfg, strlen(cfg), 0644);
		r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, UENV_FORCE_BOOLEAN);
		CHECK(r == 0 && e.overlap && uenv_getvar(&e, "rt_test_var"), "overlap %d: READ works like fw_printenv (%d)", k, r);
		if (r) continue;
		const char *v3[] = { "44" };
		wr = true;
		r = uenv_setvars(&e, nm, v3, 1, &wr);
		uenv_close(&e);
		fd = open(img, O_RDONLY, 0);
		io_pread_full(fd, after, sizeof after, 0);
		close(fd);
		CHECK(r == -EINVAL && !wr && !memcmp(after, ovl_before, sizeof after), "overlap %d: WRITE refused, file untouched (%d)", k, r);
	}
	snprintf(cfg, sizeof cfg, "%s 0x0 0x10000 0x8000 2\n%s 0x10000 0x10000 0x8000 2\n", img, img);
	io_replace_file(cfgp, cfg, strlen(cfg), 0644);
	r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, UENV_FORCE_BOOLEAN);
	CHECK(r == 0, "adjacent spans on one file are accepted (%d)", r);
	if (!r) uenv_close(&e);
	snprintf(cfg, sizeof cfg, "# test\n%s 0x0 0x10000 0x10000\n%s 0x40000 0x10000 0x10000\n", img, img);
	io_replace_file(cfgp, cfg, strlen(cfg), 0644);
	/*@ D12(4) / W487 D2: nothing of the real dump reached the scratch image (32 bytes of its goi_config as the probe;
	 * the probe itself is checked against the real dump, where it must be found) */
	fd = open(img, O_RDONLY, 0);
	io_pread_full(fd, after, sizeof after, 0);
	close(fd);
	if (g_real_goi && strlen(g_real_goi) >= 64) {
		const u8 *needle = (const u8 *)g_real_goi + 32;
		CHECK(contains(g_big, 512 * 1024, needle, 32) && !contains(after, sizeof after, needle, 32),
		      "no byte sequence of the real env reached the scratch image (D12(4))");
	} else {
		CHECK(0, "D2 probe: the real dump's goi_config was not loaded (BROKEN PROBE)");
	}
	/* both CRCs broken -> refuse */
	fd = open(img, O_RDWR, 0);
	u8 z = 0x55;
	io_pwrite_all(fd, &z, 1, 100);
	io_pwrite_all(fd, &z, 1, 0x40000 + 100);
	close(fd);
	r = uenv_open(&e, cfgp, lockp, g_ebuf0, g_ebuf1, g_ework, sizeof g_ebuf0, UENV_FORCE_BOOLEAN);
	CHECK(r == -EBADMSG, "both copies corrupt -> open refuses (no default env)");
	CHECK(unlink(img) == 0, "synthetic image removed");
}

static void test_gpon_absent(void)
{
	SECTION("gpon");
	int fd = gpon_open(GPON_ONU);
	if (fd >= 0) { T_PRINT("  /dev/onu0 present: skipping the absence check\n"); close(fd); return; }
	CHECK(fd == -ENOENT, "no /dev/onu0 here: ENOENT (%d)", fd);
	char buf[GPON_CLI_BUF];
	CHECK(gpon_cli(-1, GPON_ONU, "ploamsg", buf, 100) == -EINVAL, "cli refuses a short reply buffer");
	static char longcmd[GPON_ONU_IO_BUF_SIZE];
	memset(longcmd, 'a', sizeof longcmd - 1);
	CHECK(gpon_cli(-1, GPON_ONU, longcmd, buf, sizeof buf) == -E2BIG, "cli refuses a command the driver would ignore");
	CHECK(GPON_FIO_ONU_CLI == 0x200001ffu && GPON_FIO_OPTIC_CLI == 0x2000c864u && GPON_FIO_ONU_EVENT_FIFO == 0x400802c8u, "ioctl encodings");
}
/* io_random fills every byte (32 and 1000), two draws differ, n = 0 is fine */ /*@ TASKS #572 (W747) */
static void test_getrandom(void)
{
	static u8 a[1000], b[1000];
	memset(a, 0, sizeof a);
	memset(b, 0, sizeof b);
	CHECK(io_random(a, 32) == 0 && io_random(b, 32) == 0 && memcmp(a, b, 32) != 0, "getrandom: two 32-byte draws differ");
	CHECK(io_random(a, sizeof a) == 0, "getrandom 1000 bytes");
	u32 zero = 0;
	for (u32 i = 0; i < sizeof a; i++) zero += !a[i];
	CHECK(zero < 20, "getrandom 1000 bytes: %u zero bytes (about 4 expected)", zero);
	CHECK(io_random(a, 0) == 0, "getrandom 0 bytes");
}
#endif

/* SHA-256 (FIPS 180-2 B.1/B.2 + empty) and HMAC-SHA256 (RFC 4231 cases 1, 2, 3, 6, 7 — 6/7: a key longer
 * than the block), byte-at-a-time streaming = one call, and a sweep over every length 0..300 (both digests chained) whose
 * value python's hashlib/hmac computed */ /*@ TASKS #572 (W747); W747 §7 */
static void hexs(const u8 *b, u32 n, char *out)
{
	static const char hx[] = "0123456789abcdef";
	for (u32 i = 0; i < n; i++) { out[2 * i] = hx[b[i] >> 4]; out[2 * i + 1] = hx[b[i] & 15]; }
	out[2 * n] = 0;
}
static void test_sha256(void)
{
	static const struct { const char *m; const char *h; } S[] = {
		{ "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
		{ "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
		{ "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
		  "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
	};
	u8 d[SHA256_LEN];
	char h[65];
	for (u32 i = 0; i < sizeof S / sizeof S[0]; i++) {
		struct sha256 c;
		sha256_init(&c);
		sha256_update(&c, S[i].m, strlen(S[i].m));
		sha256_final(&c, d);
		hexs(d, 32, h);
		CHECK(strcmp(h, S[i].h) == 0, "sha256 FIPS vector %u: %s", i, h);
		sha256_init(&c);                              /* streaming, one byte at a time */
		for (size_t k = 0; k < strlen(S[i].m); k++) sha256_update(&c, S[i].m + k, 1);
		sha256_final(&c, d);
		hexs(d, 32, h);
		CHECK(strcmp(h, S[i].h) == 0, "sha256 FIPS vector %u byte by byte: %s", i, h);
	}
	static u8 k1[20], k3[20], k6[131], m3[50];
	memset(k1, 0x0b, sizeof k1);
	memset(k3, 0xaa, sizeof k3);
	memset(k6, 0xaa, sizeof k6);
	memset(m3, 0xdd, sizeof m3);
	static const char m7[] = "This is a test using a larger than block-size key and a larger than block-size data. The key needs to "
				 "be hashed before being used by the HMAC algorithm.";
	static const char m6[] = "Test Using Larger Than Block-Size Key - Hash Key First";
	const struct { const void *k; size_t kl; const void *m; size_t ml; const char *h; } H[] = {
		{ k1, 20, "Hi There", 8, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7" },
		{ "Jefe", 4, "what do ya want for nothing?", 28, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843" },
		{ k3, 20, m3, 50, "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe" },
		{ k6, 131, m6, sizeof m6 - 1, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54" },
		{ k6, 131, m7, sizeof m7 - 1, "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2" },
	};
	static const int rfc[] = { 1, 2, 3, 6, 7 };
	for (u32 i = 0; i < sizeof H / sizeof H[0]; i++) {
		hmac_sha256(H[i].k, H[i].kl, H[i].m, H[i].ml, d);
		hexs(d, 32, h);
		CHECK(strcmp(h, H[i].h) == 0, "hmac-sha256 RFC 4231 case %d: %s", rfc[i], h);
	}
	/* the sweep: SHA-256 of every length 0..300 and an HMAC of it with a key of length L % 150 (empty, short, block, longer) */
	struct sha256 acc;
	static u8 data[300], key[150];
	sha256_init(&acc);
	for (u32 L = 0; L <= 300; L++) {
		struct sha256 c;
		for (u32 i = 0; i < L; i++) data[i] = (u8)(i * 7 + L);
		for (u32 i = 0; i < L % 150; i++) key[i] = (u8)(i * 3 + 1);
		sha256_init(&c);
		sha256_update(&c, data, L);
		sha256_final(&c, d);
		sha256_update(&acc, d, 32);
		hmac_sha256(key, L % 150, data, L, d);
		sha256_update(&acc, d, 32);
	}
	sha256_final(&acc, d);
	hexs(d, 32, h);
	CHECK(strcmp(h, "e1be264ab71017323ccd4cde9f5375f62fe32721c3bad26db24b0695dd125065") == 0,
	      "sha256/hmac sweep over lengths 0..300 (hashlib): %s", h);
}

/*@ lib/mtd (W908, TASKS #658 F-E): the ONE /proc/mtd + mtdparts= parser of every program — the cases its six predecessors
 * pinned (flash_test, flash_health, unit_env, config_onu, stick_id, the MTD write guard), and the stricter rules (an
 * unprintable or too-long name is no row; a name on two rows is ambiguous; a second mtdparts= device needs the sflash id) */
static void test_mtd(void)
{
	SECTION("mtd");
	static const char T[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\n"
				"mtd1: 00080000 00010000 \"uboot_env\"\nmtd2: 00740000 00010000 \"linux\"\n"
				"mtd3: 001f0000 00010000 \"kernel\"\nmtd4: 00550000 00010000 \"rootfs\"\n"
				"mtd5: 000b0000 00010000 \"rootfs_data\"\nmtd6: 00800000 00010000 \"image1\"\n";
	struct mtd_row r[8];
	u32 n = mtd_rows(T, sizeof T - 1, r, 8);
	CHECK(n == 7 && r[0].idx == 0 && str_eq(r[0].name, "uboot") && r[6].idx == 6 && r[6].size == 0x800000 &&
	      r[6].erasesize == 0x10000 && r[6].offset == -1, "rows: the spare's table (%u)", n);
	CHECK(mtd_rows(T, sizeof T - 1, r, 3) == 7 && str_eq(r[2].name, "linux"), "rows: more than cap -> the count, cap stored");
	n = mtd_rows(T, sizeof T - 1, r, 8);
	CHECK(mtd_row_find(r, n, "rootfs_data") == 5 && mtd_row_find(r, n, "image0") == -1, "find: present / absent");
	CHECK(mtd_slot_by_names(r, n) == 0, "slot by names: linux + image1 -> 0 booted");
	static const char B1[] = "mtd1: 00080000 00010000 \"uboot_env\"\nmtd2: 00740000 00010000 \"image0\"\n"
				 "mtd3: 00800000 00010000 \"linux\"\nmtd6: 00080000 00010000 \"rootfs_data\"\n";
	n = mtd_rows(B1, sizeof B1 - 1, r, 8);
	CHECK(mtd_slot_by_names(r, n) == 1, "slot by names: linux + image0 -> 1 booted");
	static const char BX[] = "mtd1: 00080000 00010000 \"uboot_env\"\nmtd2: 00740000 00010000 \"image0\"\n"
				 "mtd3: 00800000 00010000 \"image1\"\n";
	n = mtd_rows(BX, sizeof BX - 1, r, 8);
	CHECK(mtd_slot_by_names(r, n) == -1 && mtd_slot_by_names(r, 0) == -1, "slot by names: no linux / empty -> -1");
	static const char DUP[] = "mtd2: 00740000 00010000 \"linux\"\nmtd5: 00800000 00010000 \"image1\"\n"
				  "mtd6: 00800000 00010000 \"image1\"\n";
	n = mtd_rows(DUP, sizeof DUP - 1, r, 8);
	CHECK(n == 3 && mtd_row_find(r, n, "image1") == -2 && mtd_slot_by_names(r, n) == -1, "a name on two rows: ambiguous");
	/* rows that are not rows */
	static const char BAD[] = "mtd: 00040000 00010000 \"a\"\nmtd1 00040000 00010000 \"b\"\nmtd2: 0004000g 00010000 \"c\"\n"
				  "mtd3: 00040000 00010000 \"d\tx\"\nmtd4: 00040000 00010000 \"e\nmtd5: 00040000 00010000 "
				  "\"0123456789012345678901234567890123\"\nmtd6: 100000000 00010000 \"f\"\n mtd7: 1 1 \"g\"\n"
				  "mtd8: 1 1 \"image 0\"\n";
	n = mtd_rows(BAD, sizeof BAD - 1, r, 8);
	CHECK(n == 1 && r[0].idx == 8 && str_eq(r[0].name, "image 0"), "rows: malformed / unprintable / too long / 33-bit / indented "
	      "lines skipped, a printable space kept (%u)", n);
	char nm[32];
	CHECK(mtd_name_of(T, sizeof T - 1, 1, nm, sizeof nm) && str_eq(nm, "uboot_env"), "name of mtd1");
	CHECK(!mtd_name_of(T, sizeof T - 1, 7, nm, sizeof nm), "name of an absent mtd");
	CHECK(!mtd_name_of(T, sizeof T - 1, 1, nm, 9), "name longer than the caller's buffer: no answer");
	static const char TWICE[] = "mtd1: 00080000 00010000 \"uboot_env\"\nmtd1: 00080000 00010000 \"other\"\n";
	CHECK(!mtd_name_of(TWICE, sizeof TWICE - 1, 1, nm, sizeof nm), "two rows for one mtdN: no answer");
	CHECK(mtd_name_of(T, 63, 0, nm, sizeof nm) && !mtd_name_of(T, 63, 1, nm, sizeof nm) && !mtd_name_of(T, 61, 0, nm, sizeof nm),
	      "name of: only `len` bytes are read");

	/* mtdparts= */
	size_t vl;
	static const char C2[] = "console=ttyLTQ0 mtdparts=a:1k(x) root=/dev/ram mtdparts=sflash:7424k@0xc0000(linux)\n";
	const char *v = mtdparts_value(C2, sizeof C2 - 1, &vl);
	CHECK(v && vl == 27 && !memcmp(v, "sflash:7424k@0xc0000(linux)", 27), "value: the last mtdparts= word");
	CHECK(!mtdparts_value("console=ttyLTQ0 root=/dev/ram\n", 30, &vl) && vl == 0, "value: absent");
	v = mtdparts_value("mtdparts=a:1k(x)\tmtdparts=", 26, &vl);
	CHECK(v && vl == 0, "value: a bare last word is empty");
	CHECK(!mtdparts_value("xmtdparts=a:1k(x)", 17, &vl), "value: the key starts a word");
	struct mtdparts_part p[8];
	static const char S0[] = "sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)";
	int k = mtdparts_parse(S0, sizeof S0 - 1, p, 8);
	CHECK(k == 4 && p[0].ro && p[0].size == 0x40000 && p[2].offset == 0xC0000 && str_eq(p[2].name, "linux") &&
	      p[3].offset == 0x800000 && p[3].size == 0x800000 && !p[3].ro, "parts: the spare's map");
	CHECK(mtdparts_find(p, k, "linux") == 2 && mtdparts_find(p, k, "image0") == -1, "parts: find");
	static const char HX[] = "sflash:0x40000(uboot)ro,0x80000(uboot_env),0x740000(linux),8M(image1)";
	k = mtdparts_parse(HX, sizeof HX - 1, p, 8);
	CHECK(k == 4 && p[2].offset == 0xC0000 && p[3].size == 0x800000, "parts: hex and M");
	static const char AT[] = "spi0.0:8192k@0x800000(linux)";
	k = mtdparts_parse(AT, sizeof AT - 1, p, 8);
	CHECK(k == 1 && p[0].offset == 0x800000, "parts: @offset on the only device, whatever its id");
	static const char REST[] = "sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),-(image1)";
	k = mtdparts_parse(REST, sizeof REST - 1, p, 8);
	CHECK(k == 4 && p[3].rest && p[3].size == 0 && p[3].offset == 0x800000, "parts: '-' is the rest");
	static const char LK[] = "sflash:256k(uboot)rolk,512k,-";
	k = mtdparts_parse(LK, sizeof LK - 1, p, 8);
	CHECK(k == 3 && p[0].ro && !p[1].name[0] && p[2].rest, "parts: ro + lk flags, nameless partitions");
	static const char TWO[] = "nand0:1m(a);sflash:256k(uboot),512k(env)";
	k = mtdparts_parse(TWO, sizeof TWO - 1, p, 8);
	CHECK(k == 2 && str_eq(p[1].name, "env"), "parts: the sflash device of two");
	static const char *const NOPE[] = {
		"sflash:256q(uboot)", "nand0:1m(a);nor0:1m(b)", "sflash:-(a),1m(b)", "sflash:1m(a)x", "sflash:", "sflash:1m(a",
		"noid", ":1m(a)", "sflash:1m(a),", "sflash:2000000000m(a)", "sflash:1m(a\001b)", "",
	};
	bool all = true;
	for (u32 i = 0; i < ARRAY_LEN(NOPE); i++) {
		int x = mtdparts_parse(NOPE[i], strlen(NOPE[i]), p, 8);
		if (x != -1) { all = false; T_PRINT("    mtdparts '%s' -> %d\n", NOPE[i], x); }
	}
	CHECK(all, "parts: unparsable values, no such device, a partition after the rest, garbage, an empty list -> -1");
	static const char NINE[] = "sflash:1k,1k,1k,1k,1k,1k,1k,1k,1k";
	struct mtdparts_part p9[9];
	CHECK(mtdparts_parse(NINE, sizeof NINE - 1, p, 8) == -1 && mtdparts_parse(NINE, sizeof NINE - 1, p9, 9) == 9,
	      "parts: more than cap -> -1");
	static const char DUPL[] = "sflash:1m(linux),1m(linux)";
	k = mtdparts_parse(DUPL, sizeof DUPL - 1, p, 8);
	CHECK(k == 2 && mtdparts_find(p, k, "linux") == -2, "parts: a name twice is ambiguous");
#ifndef HOST_TEST
	/* the o32 ABI spelled out once (lib/mtd) == the kernel's own header */
	CHECK(MTDIO_GETINFO == MEMGETINFO && MTDIO_ERASE == MEMERASE && MTDIO_LOCK == MEMLOCK && MTDIO_UNLOCK == MEMUNLOCK &&
	      MTDIO_ISLOCKED == MEMISLOCKED && MTDIO_NORFLASH == MTD_NORFLASH && MTDIO_NANDFLASH == MTD_NANDFLASH &&
	      MTDIO_DATAFLASH == MTD_DATAFLASH && MTDIO_UBIVOLUME == MTD_UBIVOLUME &&
	      sizeof(struct mtdio_info) == sizeof(struct mtd_info_user) &&
	      sizeof(struct mtdio_erase) == sizeof(struct erase_info_user), "o32 MTD ABI == <mtd/mtd-user.h>");
#endif
}

int main(int argc, char **argv
#ifndef HOST_TEST
	 , char **envp
#endif
)
{
	if (argc < 4) {
		T_PRINT("usage: lib_test <scratch-dir> <spare_mtd1_uboot_env.bin> <stock2 rootfs/etc>\n");
		return 2;
	}
	strlcpy(g_scratch, argv[1], sizeof g_scratch);
#ifdef HOST_TEST
	mkdir(g_scratch, 0755);
#else
	mkdir(g_scratch, 0755);
	(void)envp;
#endif
	test_mem();
	test_fmt();
	test_sb_fast();
	test_parse();
	test_uci(argv[3]);
	test_uenv_codec(argv[2], argv[3]);
	test_sha256();
	test_mtd();
	test_cli_join();
	test_json();
#ifndef HOST_TEST
	test_getrandom();
	test_files();
	test_locks();
	test_poll_loop_signals();
	test_spawn();
	test_syslog();
	test_syslog_thread();
	test_uci_files();
	test_uenv_files();
	test_gpon_absent();
#endif
	T_PRINT("lib_test (%s): %d passed, %d failed\n",
#ifdef HOST_TEST
		"host x86_64",
#else
		"MIPS o32 BE",
#endif
		n_pass, n_fail);
	return n_fail ? 1 : 0;
}
