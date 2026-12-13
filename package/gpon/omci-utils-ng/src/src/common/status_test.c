/* SPDX-License-Identifier: GPL-2.0-only */
/* status_test.c — unit tests of omng_status.c: the JSON text (host + MIPS) and the writer/publisher (MIPS, qemu).
 *
 *   status_test <scratch dir (absolute, created by make)>
 */
#include "omng_status.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

static int fails, checks;

static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

static void t_text(void)
{
	char b[256];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	omng_env_open(&sb, "tool\"x", "v 1", -5);
	sb_puts(&sb, ",\"tool\\\"x\":{}");
	omng_env_close(&sb, 7, 4294967295u);
	expect(sb_ok(&sb) && str_eq(b, "{\"schema\":\"omci-ng/1\",\"tool\":\"tool\\\"x\",\"version\":\"v 1\",\"pid\":-5,"
					     "\"tool\\\"x\":{},\"uptime_s\":7,\"updated_s\":4294967295}\n"), "envelope text");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\x7f\x1f\x20~", 4);
	expect(str_eq(b, "\"\\u007f\\u001f ~\""), "escaper: 0x7f and 0x1f escaped, 0x20 and ~ kept");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xc3\xa9", 2);
	expect(str_eq(b, "\"\\u00e9\""), "escaper: UTF-8 e-acute (2 bytes) = U+00E9");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "a\xe2\x80\x94" "b", 5);
	expect(str_eq(b, "\"a\\u2014b\""), "escaper: UTF-8 em-dash (3 bytes) = U+2014, not three Latin-1 escapes (#501)");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xf0\x9f\x98\x80", 4);
	expect(str_eq(b, "\"\\ud83d\\ude00\""), "escaper: U+1F600 (4 bytes) = a surrogate pair");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xc0\xaf", 2);
	expect(str_eq(b, "\"\\u00c0\\u00af\""), "escaper: overlong 2-byte kept byte by byte");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xe0\x80\xaf", 3);
	expect(str_eq(b, "\"\\u00e0\\u0080\\u00af\""), "escaper: overlong 3-byte kept byte by byte");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xed\xa0\x80", 3);
	expect(str_eq(b, "\"\\u00ed\\u00a0\\u0080\""), "escaper: a UTF-16 surrogate in UTF-8 kept byte by byte");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xf4\x90\x80\x80", 4);
	expect(str_eq(b, "\"\\u00f4\\u0090\\u0080\\u0080\""), "escaper: beyond U+10FFFF kept byte by byte");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xe2\x80", 2);
	expect(str_eq(b, "\"\\u00e2\\u0080\""), "escaper: truncated tail kept byte by byte");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\xe2\x80\x94", 2);
	expect(str_eq(b, "\"\\u00e2\\u0080\""), "escaper: a sequence cut by n is not read past n");
	sb_init(&sb, b, sizeof b);
	omng_json_strn(&sb, "\x80\xe9", 2);
	expect(str_eq(b, "\"\\u0080\\u00e9\""), "escaper: a stray continuation byte and a lone Latin-1 byte, as before");
	sb_init(&sb, b, 8);
	omng_json_str(&sb, "0123456789");
	expect(!sb_ok(&sb), "escaper: overflow reported");
	sb_init(&sb, b, sizeof b);
	omng_json_key(&sb, "k");
	omng_json_bool(&sb, true);
	expect(str_eq(b, "\"k\":true"), "key + bool");
}

#if defined(__mips__)
static long slurp(const char *p, char *b, u32 cap)
{
	return io_read_file(p, b, cap);
}

static void t_publish(const char *dir)
{
	char path[256], b[512], doc[256], last[256];
	struct stat s1, s2;
	struct omng_pub pub = { .path = path, .last = last, .cap = sizeof last };
	strbuf sb;
	int r;
	/* a directory three levels below the scratch dir that does not exist yet: the writer creates it */
	snprintf(path, sizeof path, "%s/a/b/c/x.json", dir);
	pub.t0_ms = mono_ms();
	sb_init(&sb, doc, sizeof doc - 40);
	omng_env_open(&sb, "x", "1", 1);
	sb_puts(&sb, ",\"x\":{\"n\":1}");
	r = omng_publish(&pub, &sb, false);
	expect(r == 1 && slurp(path, b, sizeof b) > 0, "publish: first write creates the directories");
	expect(str_startswith(b, "{\"schema\":\"omci-ng/1\",\"tool\":\"x\"") && strstr(b, "\"x\":{\"n\":1},\"uptime_s\":") &&
	       b[strlen(b) - 1] == '\n' && b[strlen(b) - 2] == '}', "publish: body + tail on disk");
	expect(sb.len == pub.len && doc[sb.len] == 0, "publish: doc holds the body only again");
	stat(path, &s1);
	r = omng_publish(&pub, &sb, false);
	stat(path, &s2);
	expect(r == 0 && s1.st_ino == s2.st_ino && pub.skipped == 1, "publish: identical body -> no write (same inode)");
	r = omng_publish(&pub, &sb, true);
	stat(path, &s2);
	expect(r == 1 && s1.st_ino != s2.st_ino, "publish: force writes (a new inode: temp + rename)");
	sb_puts(&sb, ",\"y\":2");
	r = omng_publish(&pub, &sb, false);
	expect(r == 1 && slurp(path, b, sizeof b) > 0 && strstr(b, "\"y\":2,\"uptime_s\":"), "publish: changed body -> written");
	/* no temp left behind */
	snprintf(b, sizeof b, "%s.tmp", path);
	expect(access(b, F_OK) != 0 && errno == ENOENT, "publish: no temp file left");
	/* a body without room for the tail is refused, the file keeps the previous document */
	sb_init(&sb, doc, 20);
	sb_puts(&sb, "{\"schema\":\"omci-ng/1\"");
	r = omng_publish(&pub, &sb, false);
	expect(r < 0 && slurp(path, b, sizeof b) > 0 && strstr(b, "\"y\":2"), "publish: overflow refused, old file kept");
	/* an unwritable place: -errno, counted */
	pub.path = "/proc/omng_status_test/x.json";
	sb_init(&sb, doc, sizeof doc - 40);
	sb_puts(&sb, "{\"a\":1");
	r = omng_publish(&pub, &sb, false);
	expect(r < 0 && pub.failures == 2, "publish: a failed write is reported and counted");
	/* a document with a secret field is root-only. The default stays 0644;.mode = SECRET writes 0600 — also when
	 * an older writer's 0644 temp is still there (O_TRUNC keeps an existing file's mode: the writer fchmod()s it) */ /*@ W1038 (R4 #4) */
	snprintf(path, sizeof path, "%s/a/b/c/x.json", dir);
	pub.path = path;
	stat(path, &s1);
	expect((s1.st_mode & 0777) == OMNG_STATUS_MODE, "publish: a document is 0644 by default");
	snprintf(b, sizeof b, "%s/a/b/c/s.json", dir);
	char sp[256], tp[264];
	strlcpy(sp, b, sizeof sp);
	snprintf(tp, sizeof tp, "%s.tmp", sp);
	int fd = open(tp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) { (void)fchmod(fd, 0644); close(fd); }
	struct omng_pub sec = { .path = sp, .mode = OMNG_STATUS_MODE_SECRET };
	sec.t0_ms = mono_ms();
	sb_init(&sb, doc, sizeof doc - 40);
	sb_puts(&sb, "{\"a\":1");
	r = omng_publish(&sec, &sb, true);
	expect(r == 1 && stat(sp, &s2) == 0 && (s2.st_mode & 0777) == 0600, "publish: a secret document is 0600 (over a 0644 temp)");
	expect(omng_status_write_mode(sp, "{}\n", 3, OMNG_STATUS_MODE_SECRET) == 0 && stat(sp, &s2) == 0 && (s2.st_mode & 0777) == 0600,
	       "write_mode: 0600");
	expect(omng_status_write(sp, "{}\n", 3) == 0 && stat(sp, &s2) == 0 && (s2.st_mode & 0777) == 0644, "write: 0644");
}
#endif

/*@ r626 (W713 P5): omng_json_strn appends runs of plain bytes in one sb_putn. The pre-r626 definition (every byte through
 * sb_putc), kept here as the reference: random strings (plain text, quotes, backslashes, control bytes, NUL, well-formed and
 * broken UTF-8) into random capacities (overflow included) — the whole buffer, the length and the latch must be identical. */
static void ref_u4(strbuf *sb, u32 v)
{
	static const char hx[] = "0123456789abcdef";
	char e[6] = { '\\', 'u', hx[(v >> 12) & 15], hx[(v >> 8) & 15], hx[(v >> 4) & 15], hx[v & 15] };
	sb_putn(sb, e, 6);
}

static void ref_strn(strbuf *sb, const char *s, u32 n)
{
	sb_putc(sb, '"');
	for (u32 i = 0; i < n && s[i]; ) {
		u8 c = (u8)s[i];
		if (c == '"' || c == '\\') {
			sb_putc(sb, '\\');
			sb_putc(sb, (char)c);
			i++;
			continue;
		}
		if (c >= 0x20 && c < 0x7f) {
			sb_putc(sb, (char)c);
			i++;
			continue;
		}
		u32 cp = c, len = 1;
		if (c >= 0xc2 && c <= 0xf4) {
			u32 need = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3, v = c & (0x3fu >> need), k = 1;
			for (; k <= need && i + k < n; k++) {
				u8 d = (u8)s[i + k];
				if ((d & 0xc0) != 0x80) break;
				v = (v << 6) | (d & 0x3fu);
			}
			if (k == need + 1 && !(need == 2 && v < 0x800) && !(need == 3 && (v < 0x10000 || v > 0x10ffff)) &&
			    !(v >= 0xd800 && v <= 0xdfff)) {
				cp = v;
				len = need + 1;
			}
		}
		if (cp >= 0x10000) {
			ref_u4(sb, 0xd800 + ((cp - 0x10000) >> 10));
			ref_u4(sb, 0xdc00 + ((cp - 0x10000) & 0x3ff));
		} else {
			ref_u4(sb, cp);
		}
		i += len;
	}
	sb_putc(sb, '"');
}

static u32 g_rng = 0x6260u;
static u32 rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

static void t_strn_differential(void)
{
	static const u8 pick[] = { 'a', 'Z', ' ', '~', '"', '\\', 0x7f, 0x1f, 0x0a, 0x00, 0xc3, 0xa9, 0xe2, 0x80, 0x94, 0xf0, 0x9f,
				   0x98, 0xc0, 0xed, 0xa0, 0xf4, 0x90, 0xff, 0xbf };
	char a[160], b[160], s[64];
	u32 bad = 0, cut = 0;
	for (u32 r = 0; r < 20000; r++) {
		u32 n = rnd() % 48u, cap = 1u + rnd() % 150u, pre = rnd() % 4u;
		strbuf x, y;
		for (u32 i = 0; i < n; i++) s[i] = (char)((rnd() & 3u) ? (0x20u + rnd() % 0x5fu) : pick[rnd() % sizeof pick]);
		memset(a, 0x33, sizeof a);
		memset(b, 0x33, sizeof b);
		sb_init(&x, a, cap);
		sb_init(&y, b, cap);
		for (u32 i = 0; i < pre; i++) {                      /* something before it, so the string starts anywhere */
			sb_putc(&x, 'p');
			sb_putc(&y, 'p');
		}
		omng_json_strn(&x, s, n);
		ref_strn(&y, s, n);
		sb_puts(&x, ",");                                 /* and something after it */
		sb_puts(&y, ",");
		cut += x.overflow;
		if (x.len != y.len || x.overflow != y.overflow || memcmp(a, b, sizeof a)) bad++;
	}
	expect(bad == 0 && cut > 2000, "json string: the plain-run copy == the byte-by-byte definition (overflow included)");
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	t_text();
	t_strn_differential();
#if defined(__mips__)
	if (argc < 2 || argv[1][0] != '/') {
		SAY("status_test: BROKEN PROBE: need an absolute scratch dir\n");
		return 2;
	}
	t_publish(argv[1]);
#else
	(void)argc;
	(void)argv;
#endif
	SAY("status_test: %s (%d checks, %d failed)\n", fails ? "FAILED" : "PASSED", checks, fails);
	return fails ? 1 : 0;
}
