/* SPDX-License-Identifier: GPL-2.0-only */
/*@ img_test.c — unit tests of the PURE sfp_i2c code (sfp_img.c), host (ASan/UBSan) and MIPS (qemu).
 * Expected values are stock's behaviour as decoded from the ELF (IMPL_SFP_I2C.md §3) — the sandbox differential
 * (sbx_diff.py) then checks the same paths end to end against the stock binary. */
#include "sfp_img.h"
#include "../common/omng_env.h"
#include "sfp_rd.h"
#include "sfp_chip.h"   /* section 19 */
#include <errno.h>
#include "sfp_flt.h"   /* sfp_ddm_temp (section 17) */
#include "crc32/crc32.h"  /* section 18: the snapshot's CRC */
#include <stdio.h>     /* snprintf "%.Nf" (musl on MIPS, glibc on the host — both exact) */
#include <stdlib.h>    /* strtod */
#if defined(__mips__)
#include "base/base.h"
#define PRINT(...) dprintf(1, __VA_ARGS__)
#define MEMCMP memcmp
#define STRCMP strcmp
#define STRLEN strlen
#define MEMSET memset
#else
#include <string.h>
#define PRINT(...) printf(__VA_ARGS__)
#define MEMCMP memcmp
#define STRCMP strcmp
#define STRLEN strlen
#define MEMSET memset
#endif

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; PRINT("FAIL %s:%d: ", __FILE__, __LINE__); PRINT(__VA_ARGS__); PRINT("\n"); } } while (0)

static u32 rs = 12345;
static u32 rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int strstr_local(const char *h, const char *n)          /* a substring test both builds have (no libc on MIPS) */
{
	for (; *h; h++) {
		const char *a = h, *b = n;
		while (*a && *b && *a == *b) { a++; b++; }
		if (!*b) return 1;
	}
	return 0;
}

static void sn_case(const char *in, const u8 want[8])
{
	u8 b[8];
	sfp_sn_bytes(b, in);
	CHECK(!MEMCMP(b, want, 8), "sn \"%s\" -> %02x %02x %02x %02x %02x %02x %02x %02x", in, b[0], b[1], b[2], b[3], b[4],
	      b[5], b[6], b[7]);
}

/* 19. Writing the board's own chip (sfp_chip.c): the target image, the journal's bytes, the driver's two report lines, the
 * reason table, the status object. Every expectation is written here: the field offsets of SFF-8472, the sums added up below,
 * the journal's layout and a CRC computed with zlib outside this program. */ /*@ TASKS #893 b */
static u8 sum8(const u8 *b, int from, int to) { u8 s = 0; for (int i = from; i <= to; i++) s = (u8)(s + b[i]); return s; }
static void chip_write_section(void)
{
	static const struct { int off, len; const char *text; const char *bytes; } F[SFP_A0V_N] = {
		{ 20, 16, "ACME", "ACME            " }, { 37, 3, "00:1a:2B", "\x00\x1a\x2b" }, { 40, 16, "XG-99", "XG-99           " },
		{ 56, 4, "B2", "B2  " }, { 68, 16, "NEWSN99", "NEWSN99         " }, { 84, 8, "2403157X", "2403157X" } };
	static u8 copy[256], t[256], want[SFP_A0V_N][SFP_A0V_MAXLEN];
	for (int i = 0; i < 256; i++) copy[i] = (u8)(0x41 + i % 26);       /* letters everywhere: every field differs from F */
	copy[0] = 0x03; copy[1] = 0x04;
	copy[63] = sum8(copy, 0, 62);
	copy[95] = (u8)(sum8(copy, 64, 94) ^ 0x5a);                      /* a WRONG CC_EXT: kept when nothing changes */
	for (u32 f = 0; f < SFP_A0V_N; f++) CHECK(sfp_a0v_parse(f, F[f].text, want[f]) == SFP_A0V_SET, "chip: parse %u", f);
	/* each field alone: its bytes, both sums right, nothing else moved */
	for (u32 f = 0; f < SFP_A0V_N; f++) {
		u32 ch = sfp_chip_target(copy, want, 1u << f, t);
		bool rest = true;
		for (int i = 0; i < 256; i++)
			if ((i < F[f].off || i >= F[f].off + F[f].len) && i != 63 && i != 95 && t[i] != copy[i]) rest = false;
		CHECK(ch == 1u << f && !MEMCMP(t + F[f].off, F[f].bytes, (size_t)F[f].len) && rest && t[63] == sum8(t, 0, 62) &&
		      t[95] == sum8(t, 64, 94), "chip: field %u alone (changed 0x%x, rest same %d)", f, ch, rest);
	}
	/* all six */
	u32 ch = sfp_chip_target(copy, want, 0x3f, t);
	bool all = ch == 0x3f && t[63] == sum8(t, 0, 62) && t[95] == sum8(t, 64, 94) && t[0] == 3 && t[1] == 4;
	for (u32 f = 0; f < SFP_A0V_N; f++) all = all && !MEMCMP(t + F[f].off, F[f].bytes, (size_t)F[f].len);
	CHECK(all, "chip: all six fields, both sums");
	/* an option left empty (not in the set) keeps the chip's field */
	ch = sfp_chip_target(copy, want, 1u << SFP_A0V_PN, t);
	CHECK(!MEMCMP(t + 20, copy + 20, 16) && !MEMCMP(t + 68, copy + 68, 16), "chip: unset fields keep the chip's bytes");
	/* the chip already holds them: 0, and the target IS the copy (its wrong CC_EXT included: nothing to write) */
	static u8 held[256];
	MEMSET(held, 0, sizeof held);
	sfp_chip_target(copy, want, 0x3f, held);
	held[95] = (u8)(held[95] ^ 0x77);                                     /* a held chip with a wrong CC_EXT */
	ch = sfp_chip_target(held, want, 0x3f, t);
	CHECK(ch == 0 && !MEMCMP(t, held, 256), "chip: target == copy -> 0, byte for byte (got 0x%x)", ch);

	/* the journal: layout, the zlib CRC of a fixed pair, damage of every kind refused */
	static u8 j[SFP_CHIP_JRN_LEN + 1], b0[256], t0[256], ob[256], ot[256];
	MEMSET(b0, 0, sizeof b0);
	MEMSET(t0, 0x11, sizeof t0);
	sfp_chip_jrn_build(j, b0, t0);
	CHECK(SFP_CHIP_JRN_LEN == 524 && !MEMCMP(j, "SFPCJRN1", 8) && !MEMCMP(j + 8, b0, 256) && !MEMCMP(j + 264, t0, 256) &&
	      j[520] == 0x8f && j[521] == 0xb2 && j[522] == 0x5f && j[523] == 0x34, "chip journal: layout and CRC 8fb25f34 (zlib)");
	MEMSET(ob, 0xee, sizeof ob);
	CHECK(sfp_chip_jrn_parse(j, 524, ob, ot) && !MEMCMP(ob, b0, 256) && !MEMCMP(ot, t0, 256), "chip journal: round trip");
	CHECK(!sfp_chip_jrn_parse(j, 523, ob, ot) && !sfp_chip_jrn_parse(j, 525, ob, ot) && !sfp_chip_jrn_parse(j, 0, ob, ot) &&
	      !sfp_chip_jrn_parse(j, -2, ob, ot), "chip journal: any other length is damaged");
	for (int i = 0; i < 524; i += 37) {
		j[i] ^= 0x01;
		MEMSET(ob, 0xee, sizeof ob);
		CHECK(!sfp_chip_jrn_parse(j, 524, ob, ot) && ob[0] == 0xee, "chip journal: one bit flipped at %d is damaged, nothing taken", i);
		j[i] ^= 0x01;
	}
	j[523] ^= 0x80;
	CHECK(!sfp_chip_jrn_parse(j, 524, ob, ot), "chip journal: the CRC's last bit");

	/* the driver's report lines */
	struct sfp_chip_stats s;
	sfp_chip_stats_parse("engine: tc\nchip_wp: on\nchip_write: refused bus_busy pages 0 polls 0 retries 8 lost 3 away 1 at_us "
			     "123456789\nbank: ff 51\n", &s);
	CHECK(s.have_wp && s.wp == SFP_CWP_ON && s.have_write && s.state == SFP_CW_REFUSED && !STRCMP(s.reason, "bus_busy") &&
	      s.pages == 0 && s.retries == 8 && s.lost == 3 && s.away == 1 && s.at_us == 123456789ull, "chip stats: a refusal");
	sfp_chip_stats_parse("chip_wp: off\nchip_write: ok - pages 10 polls 31 retries 0 lost 0 away 0 at_us 18446744073709551\n", &s);
	CHECK(s.wp == SFP_CWP_OFF && s.have_write && s.state == SFP_CW_OK && !s.reason[0] && s.pages == 10 && s.polls == 31 &&
	      s.at_us == 18446744073709551ull, "chip stats: ok, '-' is no reason");
	sfp_chip_stats_parse("chip_wp: unknown\nchip_write: never - pages 0 polls 0 retries 0 lost 0 away 0 at_us 0", &s);
	CHECK(s.have_wp && s.wp == SFP_CWP_UNKNOWN && s.have_write && s.state == SFP_CW_NEVER, "chip stats: never, no newline at the end");
	sfp_chip_stats_parse("chip_write: failed verify pages 3 polls 9 retries 0 lost 0 away 0 at_us 7\r\n", &s);
	CHECK(s.have_write && s.state == SFP_CW_FAILED && !STRCMP(s.reason, "verify") && !s.have_wp, "chip stats: failed, CRLF, no wp line");
	static const char *const BAD[] = {
		"chip_write: ok - pages 1 polls 1 retries 0 lost 0 away 0\n",                     /* at_us missing */
		"chip_write: ok - pages 1 polls 1 retries 0 lost 0 away 0 at_us 5 more\n",        /* a word too many */
		"chip_write: never verify pages 0 polls 0 retries 0 lost 0 away 0 at_us 0\n",     /* never with a reason */
		"chip_write: refused - pages 0 polls 0 retries 0 lost 0 away 0 at_us 1\n",        /* refused without one */
		"chip_write: maybe - pages 0 polls 0 retries 0 lost 0 away 0 at_us 1\n",          /* no such state */
		"chip_write: ok - pages x polls 0 retries 0 lost 0 away 0 at_us 1\n",             /* not a number */
		"chip_write: ok - pages 4294967296 polls 0 retries 0 lost 0 away 0 at_us 1\n",    /* past 32 bits */
		"chip_write: ok - polls 1 pages 1 retries 0 lost 0 away 0 at_us 1\n",             /* the labels out of order */
		"chip_write ok - pages 1 polls 1 retries 0 lost 0 away 0 at_us 1\n",              /* no colon */
		"xchip_write: ok - pages 1 polls 1 retries 0 lost 0 away 0 at_us 1\n" };          /* another key */
	for (u32 i = 0; i < ARRAY_LEN(BAD); i++) {
		sfp_chip_stats_parse(BAD[i], &s);
		CHECK(!s.have_write, "chip stats: refused line %u", i);
	}
	sfp_chip_stats_parse("chip_wp: maybe\n", &s);
	CHECK(!s.have_wp && s.wp == SFP_CWP_UNKNOWN, "chip stats: a wp word it does not know");
	char l[256];
	sfp_chip_stats_lines("engine: tc\nchip_wp: on\r\nloaded: 0 1\nchip_write: ok - pages 1 polls 3 retries 0 lost 0 away 0 at_us 9\n",
			     l, sizeof l);
	CHECK(!STRCMP(l, "chip_wp: on\nchip_write: ok - pages 1 polls 3 retries 0 lost 0 away 0 at_us 9"), "chip stats: the two lines (%s)", l);
	sfp_chip_stats_lines("engine: tc\n", l, sizeof l);
	CHECK(!l[0], "chip stats: no lines -> empty");

	/* the reason table: every word of the driver's contract and this program's, each its own sentence; errno fallbacks */
	static const char *const W[] = { "target", "no_chip", "second_device", "engine", "router_unlocked", "in_progress", "bus_busy",
					 "wp_control", "not_ready", "nak", "unchanged", "verify", "unread", "kernel", "not_armed", "unreadable", "journal", "pending",
					 "busy", "io", "error" };
	for (u32 i = 0; i < ARRAY_LEN(W); i++) {
		CHECK(sfp_chip_word_known(W[i]) && STRLEN(sfp_chip_say(W[i])) > 10, "chip say: %s", W[i]);
		for (u32 k = 0; k < i; k++) CHECK(STRCMP(sfp_chip_say(W[i]), sfp_chip_say(W[k])), "chip say: %s and %s differ", W[i], W[k]);
		CHECK(!strstr_local(sfp_chip_say(W[i]), "%"), "chip say: %s holds no format", W[i]);
	}
	CHECK(!sfp_chip_word_known("nope") && !sfp_chip_word_known(NULL) && !STRCMP(sfp_chip_say("nope"), sfp_chip_say("error")) &&
	      !STRCMP(sfp_chip_say(NULL), sfp_chip_say("error")), "chip say: an unknown word -> the error sentence");
	CHECK(!STRCMP(sfp_chip_errno_word(EINVAL), "target") && !STRCMP(sfp_chip_errno_word(ENODEV), "no_chip") &&
	      !STRCMP(sfp_chip_errno_word(ENXIO), "second_device") && !STRCMP(sfp_chip_errno_word(EAGAIN), "bus_busy") &&
	      !STRCMP(sfp_chip_errno_word(EBUSY), "busy") && !STRCMP(sfp_chip_errno_word(EIO), "io") &&
	      !STRCMP(sfp_chip_errno_word(EACCES), "error") && !STRCMP(sfp_chip_errno_word(0), "error"), "chip errno words");

	/* the status object */
	struct sfp_chip_view v;
	char o[512];
	MEMSET(&v, 0, sizeof v);
	v.supported = false;
	v.why_not = "no_chip";
	sfp_chip_fmt(o, sizeof o, &v);
	CHECK(!STRCMP(o, "\"chip_write\": { \"supported\": false, \"why_not\": \"no_chip\", \"armed\": false, \"state\": null, \"reason\": null, "
		      "\"at\": null, \"pages\": null, \"retries\": null, \"lost\": null, \"away\": null, \"journal\": \"none\" }"),
	      "chip fmt: no stats lines (%s)", o);
	sfp_chip_stats_parse("chip_write: failed not_ready pages 2 polls 40 retries 1 lost 2 away 3 at_us 65500000\n", &v.st);
	v.supported = true;
	v.armed = true;
	v.journal = SFP_CJ_PENDING;
	u32 n = sfp_chip_fmt(o, sizeof o, &v);
	CHECK(n == STRLEN(o) && !STRCMP(o, "\"chip_write\": { \"supported\": true, \"why_not\": null, \"armed\": true, \"state\": \"failed\", "
					 "\"reason\": \"not_ready\", \"at\": 65, \"pages\": 2, \"retries\": 1, \"lost\": 2, \"away\": 3, "
					 "\"journal\": \"pending\" }"), "chip fmt: a failure, journal pending (%s)", o);
	sfp_chip_stats_parse("chip_write: never - pages 0 polls 0 retries 0 lost 0 away 0 at_us 0\n", &v.st);
	v.journal = SFP_CJ_BAD;
	sfp_chip_fmt(o, sizeof o, &v);
	CHECK(strstr_local(o, "\"state\": \"never\", \"reason\": null, \"at\": null, \"pages\": 0") && strstr_local(o, "\"journal\": \"bad\""),
	      "chip fmt: never, journal bad (%s)", o);
	sfp_chip_stats_parse("chip_write: failed unchanged pages 3 polls 9 retries 0 lost 0 away 0 at_us 2000000\n", &v.st);
	sfp_chip_fmt(o, sizeof o, &v);
	CHECK(strstr_local(o, "\"state\": \"failed\", \"reason\": \"unchanged\", \"at\": 2,"), "chip fmt: unchanged (%s)", o);
	sfp_chip_stats_parse("chip_write: refused brand_new pages 0 polls 0 retries 0 lost 0 away 0 at_us 2000000\n", &v.st);
	sfp_chip_fmt(o, sizeof o, &v);
	CHECK(strstr_local(o, "\"reason\": \"brand_new\", \"at\": 2,"), "chip fmt: a word this program does not know is passed through (%s)", o);
	sfp_chip_stats_parse("chip_write: refused Odd\"Word pages 0 polls 0 retries 0 lost 0 away 0 at_us 2000000\n", &v.st);
	sfp_chip_fmt(o, sizeof o, &v);
	CHECK(v.st.have_write && strstr_local(o, "\"reason\": \"error\", \"at\": 2,"), "chip fmt: a word that is no plain token -> error (%s)", o);
	CHECK(sfp_chip_fmt(o, 40, &v) == 0, "chip fmt: too small -> 0");
	/* the userland's own stop of the last attempt (amendment 2 D): refused with its word, at its time, the counters 0 —
	 * over whatever the driver's line said before */
	sfp_chip_stats_parse("chip_write: failed unread pages 2 polls 6 retries 1 lost 0 away 0 at_us 9000000\n", &v.st);
	strcpy(v.stop, "pending");
	v.stop_at_s = 77;
	sfp_chip_fmt(o, sizeof o, &v);
	CHECK(strstr_local(o, "\"state\": \"refused\", \"reason\": \"pending\", \"at\": 77, \"pages\": 0, \"retries\": 0, \"lost\": 0, "
			      "\"away\": 0"), "chip fmt: a userland stop (%s)", o);
	v.stop[0] = 0;
	sfp_chip_fmt(o, sizeof o, &v);
	CHECK(strstr_local(o, "\"state\": \"failed\", \"reason\": \"unread\", \"at\": 9, \"pages\": 2"), "chip fmt: unread (%s)", o);
}

#if defined(__mips__)
int main(int argc, char **argv, char **envp)
#else
int main(void)
#endif
{
	static u8 img[640], back[640];
	static char enc[1024];
	/* 1. encoder shape + round trip */
	for (int t = 0; t < 200; t++) {
		for (int i = 0; i < 640; i++) img[i] = (u8)rnd();
		u32 n2 = sfp_encode(enc, sizeof enc, "sfp_a2_info", img, 640);
		CHECK(n2 == 906, "a2 encoded length %u", n2);
		u32 n0 = sfp_encode(enc, sizeof enc, "sfp_a0_low_128", img, 640);
		CHECK(n0 == 909, "a0 encoded length %u", n0);
		CHECK(!MEMCMP(enc, "begin-base64 644 sfp_a0_low_128 @", 33), "header");
		CHECK(!STRCMP(enc + n0 - 6, "@====@"), "trailer");
		u32 dec = 0;
		for (int i = 0; i < 640; i++) back[i] = 0x5a;
		CHECK(sfp_decode(enc, back, &dec) == 0, "decode rc");
		CHECK(dec == 641 && !MEMCMP(img, back, 640), "round trip (dec %u: 640 + the trailer quad quirk)", dec);
	}
	CHECK(sfp_encode(enc, 100, "x", img, 640) == 0, "too small buffer refused");
	/* 2. the lenient decoder */
	for (int i = 0; i < 640; i++) back[i] = 0xee;
	u32 dec = 99;
	CHECK(sfp_decode("no at sign", back, &dec) == -1, "no '@'");
	CHECK(sfp_decode("hdr @QUJD", back, &dec) == 0 && dec == 3 && back[0] == 'A' && back[2] == 'C' && back[3] == 0xee,
	      "3 bytes, rest untouched (dec %u)", dec);
	CHECK(sfp_decode("@QUJD@====@", back, &dec) == 0 && dec == 4, "trailer quad counts as one zero byte (dec %u)", dec);
	CHECK(sfp_decode("@QU*D", back, 0) == -1, "bad char");
	CHECK(sfp_decode("@QUJ", back, 0) == -1, "3 chars = leftover");
	CHECK(sfp_decode("@QUJD@", back, 0) == 0, "lone trailing '@' tolerated");
	CHECK(sfp_decode("@QUJDR", back, 0) == -1, "leftover");
	CHECK(sfp_decode("@QQ==", back, &dec) == 0 && dec == 1 && back[0] == 'A', "padding (dec %u)", dec);
	CHECK(sfp_decode("@====", back, &dec) == 0 && dec == 1, "all padding -> ONE zero byte (the quirk)");
	CHECK(sfp_decode("@==", back, &dec) == -1, "short leftover");
	CHECK(sfp_decode("other-name @QUJD", back, 0) == 0, "name ignored");
	/* 3. SN parser (fn_4047f8 idx 8) + S7 */
	{ static const u8 w[8] = { 'H', 'W', 'T', 'C', 0x12, 0x34, 0x56, 0x78 }; sn_case("HWTC12345678", w); }
	{ static const u8 w[8] = { 'H', 'W', 'T', 'C', 0x12, 0x34, 0x56, 0x78 }; sn_case("HWTC12345678EXTRA", w); }
	{ static const u8 w[8] = { 'A', 'B', 'C', 'D', 0x10, 0, 0, 0 }; sn_case("ABCD1", w); }
	{ static const u8 w[8] = { 0, 0, 0, 0, 0, 0, 0, 0 }; sn_case("", w); }               /* S7: stock read past NUL */
	{ static const u8 w[8] = { 'A', 'B', 0, 0, 0, 0, 0, 0 }; sn_case("AB", w); }
	{ static const u8 w[8] = { 'A', 'B', 'C', 0, 0xc0, 0, 0, 0 }; sn_case("ABC", w); }   /* odd n=3: "C0" */
	{ static const u8 w[8] = { 'A', 'B', 'C', 'D', 0, 0, 0x20, 0 }; sn_case("ABCDXYZ12", w); }
	{ static const u8 w[8] = { 'Z', 0, 0, 0, 0x00, 0, 0, 0 }; sn_case("Z", w); }         /* n=1: "Z0" -> 0 */
	{ static const u8 w[8] = { '1', 0, 0, 0, 0x10, 0, 0, 0 }; sn_case("1", w); }
	{ static const u8 w[8] = { 'A', 'B', 'C', 'D', 0xf1, 0, 0, 0 }; sn_case("ABCD-F", w); } /* strtoul("-F") */
	/* 4. field fill */
	{
		u8 b[32];
		sfp_field_fill(b, &sfp_fields[2], "RevisionLong");
		CHECK(!MEMCMP(b, "Revi", 4), "truncate");
		sfp_field_fill(b, &sfp_fields[0], "HW");
		CHECK(b[0] == 'H' && b[1] == 'W' && b[2] == ' ' && b[15] == ' ', "space pad");
		sfp_field_fill(b, &sfp_fields[7], "ZTE");
		CHECK(b[3] == 0, "zero pad");
	}
	/* 5. checksums */
	{
		u8 b[96];
		for (int i = 0; i < 96; i++) b[i] = (u8)(i * 7 + 1);
		u8 s1 = 0, s2 = 0, s3 = 0;
		for (int i = 0; i < 63; i++) s1 = (u8)(s1 + b[i]);
		for (int i = 64; i < 95; i++) s2 = (u8)(s2 + b[i]);
		for (int i = 0; i < 95; i++) s3 = (u8)(s3 + b[i]);
		u8 c[96];
		for (int i = 0; i < 96; i++) c[i] = b[i];
		sfp_checksums(c, 0);
		CHECK(c[63] == s1 && c[95] == s2, "A0 checksums");
		for (int i = 0; i < 96; i++) c[i] = b[i];
		sfp_checksums(c, 1);
		u8 s3b = 0;
		for (int i = 0; i < 95; i++) s3b = (u8)(s3b + c[i]);
		CHECK(c[95] == s3b && c[63] == b[63] && s3 == s3b, "A2 CC_DMI");
	}
	/* 6. strtoul / strtol */
	{
		int e;
		CHECK(sfp_strtoul("0x10", &e, 0) == 16 && e == 4, "0x10");
		CHECK(sfp_strtoul("010", &e, 0) == 8 && e == 3, "octal");
		CHECK(sfp_strtoul("-1", &e, 0) == 0xffffffffu, "-1");
		CHECK(sfp_strtoul("99999999999", &e, 0) == 0xffffffffu && e == 11, "overflow");
		CHECK(sfp_strtoul(" 12x", &e, 0) == 12 && e == 3, "trailing");
		CHECK(sfp_strtoul("", &e, 0) == 0 && e == 0, "empty");
		CHECK(sfp_strtoul("0x", &e, 16) == 0 && e == 1, "0x without digit");
		CHECK(sfp_strtoul("zz", &e, 0) == 0 && e == 0, "no digits");
		CHECK(sfp_strtol("2147483648", &e, 0) == 0x7fffffff, "long max");
		CHECK(sfp_strtol("-2147483649", &e, 0) == (s32)0x80000000, "long min");
		CHECK(sfp_strtol("-5", &e, 0) == -5 && e == 2, "-5");
		CHECK(sfp_strtol("4", &e, 0) == 4 && e == 1, "4");
	}
	/*@ 7. the thresholds predicate, the volatile mask (W488 F4: exactly the bytes the unit rewrites), the MTD exe rule */
	{
		static u8 z[640];
		CHECK(sfp_thresholds_zero(z), "zero region: no threshold");
		z[39] = 1;
		CHECK(!sfp_thresholds_zero(z), "a threshold set");
		z[39] = 0; z[94] = 1;
		CHECK(sfp_thresholds_zero(z), "zero thresholds, calibration bytes set (S2 victim)");
		z[94] = 0;
		static const u8 unit[] = { 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 110, 111, 112, 113, 116, 117, 126, 127 };
		int nv = 0;
		for (u32 i = 0; i < 640; i++) {
			bool want = false;
			for (u32 k = 0; k < sizeof unit; k++) if (unit[k] == i) want = true;
			if (sfp_a2_volatile(i) != want) nv++;
		}
		CHECK(nv == 0, "volatile mask differs from the unit-rewritten set at %d bytes", nv);
		CHECK(!sfp_a2_volatile(106) && !sfp_a2_volatile(114) && !sfp_a2_volatile(118) && !sfp_a2_volatile(123),
		      "host-only bytes are persisted (106, 114, 118, 123)");
		/* a save keeps the STORED image's volatile bytes, every other byte is the live one's */ /*@ W862 */
		{
			static u8 live[640], st[640], kv[640];
			for (u32 i = 0; i < 640; i++) { live[i] = (u8)rnd(); st[i] = (u8)(live[i] ^ 0x5a); }
			memcpy(kv, live, sizeof kv);
			CHECK(sfp_img_keep_stored_volatile(1, kv, st), "A2: volatile bytes taken from the stored image");
			int bad = 0;
			for (u32 i = 0; i < 640; i++) bad += kv[i] != (sfp_a2_volatile(i) ? st[i] : live[i]);
			CHECK(bad == 0, "A2 keep: %d bytes neither the stored volatile nor the live owned byte", bad);
			CHECK(!sfp_img_unchanged(1, kv, st) && sfp_img_unchanged(1, kv, live), "A2 keep: owned bytes = live's");
			CHECK(!sfp_img_keep_stored_volatile(1, kv, st), "A2 keep: idempotent (nothing left to take)");
			memcpy(kv, live, sizeof kv);
			CHECK(!sfp_img_keep_stored_volatile(0, kv, st) && !MEMCMP(kv, live, 640), "A0: untouched (no volatile byte)");
		}
		bool d = true;
		CHECK(omng_exe_is("/usr/sbin/sfp_i2c", "/usr/sbin/sfp_i2c", true, &d) && !d, "exact path");
		CHECK(omng_exe_is("/usr/sbin/sfp_i2c (deleted)", "/usr/sbin/sfp_i2c", true, &d) && d, "replaced file");
		CHECK(!omng_exe_is("/tmp/pkg/usr/sbin/sfp_i2c", "/usr/sbin/sfp_i2c", true, &d), "suffix (W487 F2)");
		CHECK(!omng_exe_is("/overlay/upper/usr/sbin/sfp_i2c", "/usr/sbin/sfp_i2c", true, &d), "overlay path");
		CHECK(!omng_exe_is("/usr/sbin/sfp_i2cX", "/usr/sbin/sfp_i2c", true, &d), "longer name");
		CHECK(!omng_exe_is("/opt/lantiq/bin/sfp_i2", "/usr/sbin/sfp_i2c", true, &d), "shorter name");
		CHECK(!omng_exe_is("/usr/sbin/sfp_i2c (deleted)x", "/usr/sbin/sfp_i2c", true, &d), "deleted + junk");
		CHECK(!omng_exe_is("/usr/sbin/sfp_i2c (del", "/usr/sbin/sfp_i2c", true, &d), "truncated deleted");
		CHECK(!omng_exe_is("", "/usr/sbin/sfp_i2c", true, &d), "empty");
		/*@ r626 D4: the same rule with config_onu's policy — "(deleted)" refused */
		CHECK(omng_exe_is("/usr/sbin/omng", "/usr/sbin/omng", false, &d) && !d, "exact path, no (deleted) accepted");
		CHECK(!omng_exe_is("/usr/sbin/omng (deleted)", "/usr/sbin/omng", false, &d) && !d, "config_onu policy: replaced file refused");
	}
	/*@ 8. the §9 integer formatters against an EXACT "%.Nf" of the -t float (this build's snprintf: musl on MIPS, glibc on the
	 *    host — both round the exact binary value half to even), ALL inputs. Equal everywhere except a temperature that is an
	 *    exact tie at 2 decimals (raw * 100 % 256 == 128), where the integer formatter rounds half AWAY from zero like uClibc's
	 *    "%.2f" (stock's -t). That the integer text IS uClibc's on every input is test/fp_diff.py's tfmt/vfmt/bfmt check against
	 *    stock2's own libc (TASKS #617 retired this section's old reference, sfp_fp.c's replica of uClibc "%f"). Plus -t's
	 *    "% 3.Nf" shape (sfp_fmt_tval): ' ' + the formatter's text, none before a '-'. */
	{
		int bad = 0, ties = 0;
		for (u32 u = 0; u < 65536; u++) {
			char a[32], b[48], c[48];
			s32 r = (s16)u;
			sfp_fmt_temp(a, sizeof a, (u16)u);
			snprintf(b, sizeof b, "%.2f", (double)((float)r * 0x1p-8f));
			u32 m = (u32)(r < 0 ? -r : r) * 100u;
			if (m % 256u == 128u) {                                  /* an exact tie: the neighbour away from zero */
				u32 q = m / 256u + 1u;
				ties++;
				snprintf(c, sizeof c, "%s%u.%02u", r < 0 ? "-" : "", q / 100u, q % 100u);
				if (STRCMP(a, c) && bad++ < 5) PRINT("temp %u (tie): int %s want %s\n", u, a, c);
			} else if (STRCMP(a, b) && bad++ < 5) PRINT("temp %u: int %s float %s\n", u, a, b);
			sfp_fmt_tval(c, sizeof c, 0, (u16)u);
			snprintf(b, sizeof b, "%s%s", r < 0 ? "" : " ", a);
			if (STRCMP(c, b) && bad++ < 5) PRINT("tval 0 %u: %s want %s\n", u, c, b);
			sfp_fmt_1e4(a, sizeof a, u);
			snprintf(b, sizeof b, "%.4f", (double)((float)u / 10000.0f));
			if (STRCMP(a, b) && bad++ < 5) PRINT("1e4 %u: int %s float %s\n", u, a, b);
			sfp_fmt_tval(c, sizeof c, 1, (u16)u);
			snprintf(b, sizeof b, " %s", a);
			if (STRCMP(c, b) && bad++ < 5) PRINT("tval 1 %u: %s want %s\n", u, c, b);
			sfp_fmt_1e4(a, sizeof a, u * 20u);
			snprintf(b, sizeof b, "%.4f", (double)((float)u / 500.0f));
			if (STRCMP(a, b) && bad++ < 5) PRINT("bias %u: int %s float %s\n", u, a, b);
			sfp_fmt_tval(c, sizeof c, 2, (u16)u);
			snprintf(b, sizeof b, " %s", a);
			if (STRCMP(c, b) && bad++ < 5) PRINT("tval 2 %u: %s want %s\n", u, c, b);
		}
		CHECK(bad == 0, "integer status formatting != the exact float rendering in %d cases", bad);
		CHECK(ties == 1024, "temperature ties at 2 decimals: %d, want 1024 (1 raw word in 64)", ties);
	}
	/*@ 9. D31: the factory table (against the spare's stored A2[0..39] as hex, decoded independently of sfp_img.c from
	 *    the mtd1 dumps in device_backup/spare/ — every copy the same) and the MA5671A identity test */
	{
		static const char spare[] = "5f00ce005a00d3008ca0753088b87918afc8000088b800009b8222d07b862bd409cf000d07cb0010";
		int bad = 0;
		for (u32 i = 0; i < 40; i++) {
			char h[3] = { spare[2 * i], spare[2 * i + 1], 0 };
			if (sfp_ma5671a_thresholds[i] != (u8)sfp_strtoul(h, 0, 16)) bad++;
		}
		CHECK(bad == 0 && sizeof sfp_ma5671a_thresholds == 40, "factory table != the spare's stored A2[0..39] at %d bytes", bad);
		CHECK(!sfp_thresholds_zero(sfp_ma5671a_thresholds), "the factory table is not 'zero thresholds'");
		/* the decoded values the source comment states: temp words / 256 °C, Vcc / 10000 V, bias x 2 µA */
		const u8 *t = sfp_ma5671a_thresholds;
		char a[32];
		static const char *const temps[4] = { "95.00", "-50.00", "90.00", "-45.00" };
		for (int k = 0; k < 4; k++) {
			sfp_fmt_temp(a, sizeof a, (u16)(t[2 * k] << 8 | t[2 * k + 1]));
			CHECK(!STRCMP(a, temps[k]), "temperature threshold %d = %s", k, a);
		}
		static const char *const vcc[4] = { "3.6000", "3.0000", "3.5000", "3.1000" };
		for (int k = 0; k < 4; k++) {
			sfp_fmt_1e4(a, sizeof a, (u32)(t[8 + 2 * k] << 8 | t[9 + 2 * k]));
			CHECK(!STRCMP(a, vcc[k]), "Vcc threshold %d = %s", k, a);
		}
		static const u32 bias_ua[4] = { 90000, 0, 70000, 0 };
		for (int k = 0; k < 4; k++)
			CHECK((u32)(t[16 + 2 * k] << 8 | t[17 + 2 * k]) * 2u == bias_ua[k], "bias threshold %d", k);
		static u8 a0[256];
		for (u32 i = 0; i < 256; i++) a0[i] = 0;
		CHECK(!sfp_a0_is_ma5671a(a0), "all-zero A0 is not an MA5671A");
		const char *ven = "HUAWEI          ", *pn = "MA5671A         ";          /*@ the spare's and live unit's A0 */
		for (u32 i = 0; i < 16; i++) { a0[20 + i] = (u8)ven[i]; a0[40 + i] = (u8)pn[i]; }
		CHECK(sfp_a0_is_ma5671a(a0), "space-padded HUAWEI / MA5671A");
		for (u32 i = 6; i < 16; i++) a0[20 + i] = 0;
		for (u32 i = 7; i < 16; i++) a0[40 + i] = 0xff;
		CHECK(sfp_a0_is_ma5671a(a0), "NUL / 0xFF padding (what the status identity trims)");
		a0[47] = 'X';
		CHECK(!sfp_a0_is_ma5671a(a0), "MA5671AX is another part");
		a0[47] = ' '; a0[46] = ' ';
		CHECK(!sfp_a0_is_ma5671a(a0), "MA5671 is another part");
		a0[46] = 'A'; a0[20] = 'h';
		CHECK(!sfp_a0_is_ma5671a(a0), "vendor compared exactly (case)");
		a0[20] = 'H'; a0[39] = 'x';
		CHECK(sfp_a0_is_ma5671a(a0), "bytes outside the two fields do not matter");
		a0[40] = ' ';
		CHECK(!sfp_a0_is_ma5671a(a0), "a leading space is not padding");
		for (u32 i = 0; i < 256; i++) a0[i] = 0;
		const char *g010 = "G-010S-P        ";
		for (u32 i = 0; i < 16; i++) { a0[20 + i] = (u8)ven[i]; a0[40 + i] = (u8)g010[i]; }
		CHECK(!sfp_a0_is_ma5671a(a0), "another model's part number");
		CHECK(!sfp_a0_is_ma5671a(sfp_default_a0), "the built-in default A0 (LANTIQ) is not an MA5671A");
	}
	/*@ 10. TASKS #545 (W646): the status `thresholds` members (sfp_thr.c). Known answers: the MA5671A factory table (D31), stock2's
	 *     built-in `-d yes` A2 default, an all-zero (S2 victim) table, and an edge table (signed temperatures down to -128 and
	 *     the -0.00 of 0xFFFF, u16 extremes, the 0 uW -> null dBm, 1.0 mW = 0.00 dBm). The expected strings were produced by this
	 *     code and checked against an INDEPENDENT model (W646 §3: Python Decimal / exact log10, 3005 random tables + all 65 536
	 *     power words, |dBm difference| <= 0.005, every other value exact) before being pinned here. */
	{
		static const char kat_factory[] =
			"\"temperature\": { \"unit\": \"C\", \"high_alarm\": { \"raw\": 24320, \"value\": 95.00 }, \"low_alarm\": { \"raw\": 52736, "
			"\"value\": -50.00 }, \"high_warning\": { \"raw\": 23040, \"value\": 90.00 }, \"low_warning\": { \"raw\": 54016, \"value\": "
			"-45.00 } }, \"vcc\": { \"unit\": \"V\", \"high_alarm\": { \"raw\": 36000, \"value\": 3.6000 }, \"low_alarm\": { \"raw\": "
			"30000, \"value\": 3.0000 }, \"high_warning\": { \"raw\": 35000, \"value\": 3.5000 }, \"low_warning\": { \"raw\": 31000, "
			"\"value\": 3.1000 } }, \"tx_bias\": { \"unit\": \"mA\", \"high_alarm\": { \"raw\": 45000, \"value\": 90.0000 }, \"low_alarm\":"
			" { \"raw\": 0, \"value\": 0.0000 }, \"high_warning\": { \"raw\": 35000, \"value\": 70.0000 }, \"low_warning\": { \"raw\": 0,"
			" \"value\": 0.0000 } }, \"tx_power\": { \"unit\": \"uW\", \"high_alarm\": { \"raw\": 39810, \"value\": 3981.0, \"dbm\": 6.00 "
			"}, \"low_alarm\": { \"raw\": 8912, \"value\": 891.2, \"dbm\": -0.50 }, \"high_warning\": { \"raw\": 31622, \"value\": "
			"3162.2, \"dbm\": 5.00 }, \"low_warning\": { \"raw\": 11220, \"value\": 1122.0, \"dbm\": 0.50 } }, \"rx_power\": { \"unit\": "
			"\"uW\", \"high_alarm\": { \"raw\": 2511, \"value\": 251.1, \"dbm\": -6.00 }, \"low_alarm\": { \"raw\": 13, \"value\": 1.3, "
			"\"dbm\": -28.86 }, \"high_warning\": { \"raw\": 1995, \"value\": 199.5, \"dbm\": -7.00 }, \"low_warning\": { \"raw\": 16, "
			"\"value\": 1.6, \"dbm\": -27.96 } }";
		static const char kat_default[] =
			"\"temperature\": { \"unit\": \"C\", \"high_alarm\": { \"raw\": 21760, \"value\": 85.00 }, \"low_alarm\": { \"raw\": 55296, "
			"\"value\": -40.00 }, \"high_warning\": { \"raw\": 19200, \"value\": 75.00 }, \"low_warning\": { \"raw\": 60416, \"value\": "
			"-20.00 } }, \"vcc\": { \"unit\": \"V\", \"high_alarm\": { \"raw\": 36300, \"value\": 3.6300 }, \"low_alarm\": { \"raw\": "
			"29700, \"value\": 2.9700 }, \"high_warning\": { \"raw\": 34650, \"value\": 3.4650 }, \"low_warning\": { \"raw\": 31350, "
			"\"value\": 3.1350 } }, \"tx_bias\": { \"unit\": \"mA\", \"high_alarm\": { \"raw\": 30000, \"value\": 60.0000 }, \"low_alarm\":"
			" { \"raw\": 0, \"value\": 0.0000 }, \"high_warning\": { \"raw\": 25000, \"value\": 50.0000 }, \"low_warning\": { \"raw\": 0,"
			" \"value\": 0.0000 } }, \"tx_power\": { \"unit\": \"uW\", \"high_alarm\": { \"raw\": 20000, \"value\": 2000.0, \"dbm\": 3.01 "
			"}, \"low_alarm\": { \"raw\": 5000, \"value\": 500.0, \"dbm\": -3.01 }, \"high_warning\": { \"raw\": 20000, \"value\": "
			"2000.0, \"dbm\": 3.01 }, \"low_warning\": { \"raw\": 5000, \"value\": 500.0, \"dbm\": -3.01 } }, \"rx_power\": { \"unit\": "
			"\"uW\", \"high_alarm\": { \"raw\": 1995, \"value\": 199.5, \"dbm\": -7.00 }, \"low_alarm\": { \"raw\": 10, \"value\": 1.0, "
			"\"dbm\": -30.00 }, \"high_warning\": { \"raw\": 1000, \"value\": 100.0, \"dbm\": -10.00 }, \"low_warning\": { \"raw\": 20, "
			"\"value\": 2.0, \"dbm\": -26.99 } }";
		static const char kat_zero[] =
			"\"temperature\": { \"unit\": \"C\", \"high_alarm\": { \"raw\": 0, \"value\": 0.00 }, \"low_alarm\": { \"raw\": 0, \"value\": "
			"0.00 }, \"high_warning\": { \"raw\": 0, \"value\": 0.00 }, \"low_warning\": { \"raw\": 0, \"value\": 0.00 } }, \"vcc\": { "
			"\"unit\": \"V\", \"high_alarm\": { \"raw\": 0, \"value\": 0.0000 }, \"low_alarm\": { \"raw\": 0, \"value\": 0.0000 }, "
			"\"high_warning\": { \"raw\": 0, \"value\": 0.0000 }, \"low_warning\": { \"raw\": 0, \"value\": 0.0000 } }, \"tx_bias\": { "
			"\"unit\": \"mA\", \"high_alarm\": { \"raw\": 0, \"value\": 0.0000 }, \"low_alarm\": { \"raw\": 0, \"value\": 0.0000 }, "
			"\"high_warning\": { \"raw\": 0, \"value\": 0.0000 }, \"low_warning\": { \"raw\": 0, \"value\": 0.0000 } }, \"tx_power\": { "
			"\"unit\": \"uW\", \"high_alarm\": { \"raw\": 0, \"value\": 0.0, \"dbm\": null }, \"low_alarm\": { \"raw\": 0, \"value\": 0.0, "
			"\"dbm\": null }, \"high_warning\": { \"raw\": 0, \"value\": 0.0, \"dbm\": null }, \"low_warning\": { \"raw\": 0, \"value\": "
			"0.0, \"dbm\": null } }, \"rx_power\": { \"unit\": \"uW\", \"high_alarm\": { \"raw\": 0, \"value\": 0.0, \"dbm\": null }, "
			"\"low_alarm\": { \"raw\": 0, \"value\": 0.0, \"dbm\": null }, \"high_warning\": { \"raw\": 0, \"value\": 0.0, \"dbm\": null },"
			" \"low_warning\": { \"raw\": 0, \"value\": 0.0, \"dbm\": null } }";
		static const char kat_edge[] =
			"\"temperature\": { \"unit\": \"C\", \"high_alarm\": { \"raw\": 65535, \"value\": -0.00 }, \"low_alarm\": { \"raw\": 32768, "
			"\"value\": -128.00 }, \"high_warning\": { \"raw\": 65408, \"value\": -0.50 }, \"low_warning\": { \"raw\": 54144, \"value\": "
			"-44.50 } }, \"vcc\": { \"unit\": \"V\", \"high_alarm\": { \"raw\": 32767, \"value\": 3.2767 }, \"low_alarm\": { \"raw\": 1, "
			"\"value\": 0.0001 }, \"high_warning\": { \"raw\": 65535, \"value\": 6.5535 }, \"low_warning\": { \"raw\": 0, \"value\": "
			"0.0000 } }, \"tx_bias\": { \"unit\": \"mA\", \"high_alarm\": { \"raw\": 0, \"value\": 0.0000 }, \"low_alarm\": { \"raw\": 0, "
			"\"value\": 0.0000 }, \"high_warning\": { \"raw\": 0, \"value\": 0.0000 }, \"low_warning\": { \"raw\": 0, \"value\": 0.0000 }"
			" }, \"tx_power\": { \"unit\": \"uW\", \"high_alarm\": { \"raw\": 0, \"value\": 0.0, \"dbm\": null }, \"low_alarm\": { \"raw\": "
			"0, \"value\": 0.0, \"dbm\": null }, \"high_warning\": { \"raw\": 65535, \"value\": 6553.5, \"dbm\": 8.16 }, \"low_warning\":"
			" { \"raw\": 1, \"value\": 0.1, \"dbm\": -40.00 } }, \"rx_power\": { \"unit\": \"uW\", \"high_alarm\": { \"raw\": 10000, "
			"\"value\": 1000.0, \"dbm\": 0.00 }, \"low_alarm\": { \"raw\": 10001, \"value\": 1000.1, \"dbm\": 0.00 }, \"high_warning\": {"
			" \"raw\": 10, \"value\": 1.0, \"dbm\": -30.00 }, \"low_warning\": { \"raw\": 9, \"value\": 0.9, \"dbm\": -30.46 } }";
		static const u8 edge[40] = {
			0xff, 0xff, 0x80, 0x00, 0xff, 0x80, 0xd3, 0x80, 0x7f, 0xff, 0x00, 0x01, 0xff, 0xff, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0x00, 0x01,
			0x27, 0x10, 0x27, 0x11, 0x00, 0x0a, 0x00, 0x09,
		};
		static u8 zero[40];
		static char o[2048];
		u32 n = sfp_fmt_thresholds(o, sizeof o, sfp_ma5671a_thresholds);
		CHECK(n == STRLEN(kat_factory) && !STRCMP(o, kat_factory), "factory table: %s", o);
		n = sfp_fmt_thresholds(o, sizeof o, sfp_default_a2);
		CHECK(n == STRLEN(kat_default) && !STRCMP(o, kat_default), "stock2 default A2: %s", o);
		n = sfp_fmt_thresholds(o, sizeof o, zero);
		CHECK(n == STRLEN(kat_zero) && !STRCMP(o, kat_zero), "all-zero table: %s", o);
		n = sfp_fmt_thresholds(o, sizeof o, edge);
		CHECK(n == STRLEN(kat_edge) && !STRCMP(o, kat_edge), "edge table: %s", o);
		/* the capacity contract: exactly len+1 fits, len does not (0 and an empty string, never a cut document) */
		u32 len = (u32)STRLEN(kat_factory);
		n = sfp_fmt_thresholds(o, len + 1, sfp_ma5671a_thresholds);
		CHECK(n == len && !STRCMP(o, kat_factory), "fits in len+1");
		n = sfp_fmt_thresholds(o, len, sfp_ma5671a_thresholds);
		CHECK(n == 0 && o[0] == 0, "len bytes: refused, empty (n=%u)", n);
		n = sfp_fmt_thresholds(o, 1, sfp_ma5671a_thresholds);
		CHECK(n == 0 && o[0] == 0, "1 byte: refused, empty");
		/* the largest member text any table can produce fits the daemon's 2048-byte buffer: every word 0x8000 (temperature
		 * -128.00) or 0xFFFF elsewhere (the widest value of each formatter) */
		u8 wide[40];
		for (int i = 0; i < 40; i++) wide[i] = 0xff;
		wide[0] = wide[2] = wide[4] = wide[6] = 0x80; wide[1] = wide[3] = wide[5] = wide[7] = 0;
		n = sfp_fmt_thresholds(o, sizeof o, wide);
		CHECK(n > 0 && n < 1400, "widest table: %u bytes", n);
		/* dBm over every power word: monotone non-decreasing, the decade anchors exact */
		char a[40], b[40];
		int nonmono = 0;
		double prev = 0;
		for (u32 u = 1; u < 65536; u++) {
			sfp_fmt_dbm(a, sizeof a, (u16)u);
			double d = strtod(a, 0);
			if (u > 1 && d < prev && nonmono++ < 3) PRINT("dbm not monotone at %u: %s\n", u, a);
			prev = d;
		}
		CHECK(nonmono == 0, "dBm non-monotone in %d places", nonmono);
		static const struct { u16 raw; const char *dbm; } decade[] = { { 1, "-40.00" }, { 10, "-30.00" }, { 100, "-20.00" },
			{ 1000, "-10.00" }, { 10000, "0.00" }, { 65535, "8.16" } };
		for (u32 i = 0; i < sizeof decade / sizeof decade[0]; i++) {
			sfp_fmt_dbm(b, sizeof b, decade[i].raw);
			CHECK(!STRCMP(b, decade[i].dbm), "dbm(%u) = %s, want %s", decade[i].raw, b, decade[i].dbm);
		}
	}
	/*@ 11. TASKS #546 PHASE 2 (W652): the read-presence buckets and the VPE1 counter view (sfp_rd.c). Expected values are
	 * written out by hand from the bucket edges (A0 0|128|256, A2 0|96|128|256), never computed from sfp_rd_buckets. */
	{
		static u8 f[256];
		static char o[1024];
		struct sfp_rd_minor m[2];
		for (int i = 0; i < 2; i++) { m[i].valid = false; m[i].drains = 0; for (int k = 0; k < SFP_RD_NB_MAX; k++)
			m[i].b[k].present = m[i].b[k].drains_seen = m[i].b[k].last_seen_s = 0; }
		u32 n = sfp_rd_fmt(o, sizeof o, m);
		CHECK(n && !STRCMP(o, "\"host_reads\": { \"a0\": null, \"a2\": null }"), "before any drain: %s", o);
		/* A0: edges 0, 127 (identity), 128, 255 (vendor) + 5 (identity); a reply byte other than 1 still counts as set */
		for (int i = 0; i < 256; i++) f[i] = 0;
		f[0] = 1; f[5] = 2; f[127] = 1; f[128] = 1; f[255] = 1;
		sfp_rd_account(&m[0], 0, 0, f, 10);
		CHECK(m[0].valid && m[0].drains == 1 && m[0].b[0].present == 3 && m[0].b[1].present == 2, "A0 fold %u/%u",
		      m[0].b[0].present, m[0].b[1].present);
		/* A2: 0, 95 (thresholds) · 96, 127 (ddm_status) · 128, 200 (upper) */
		for (int i = 0; i < 256; i++) f[i] = 0;
		f[0] = f[95] = f[96] = f[127] = f[128] = f[200] = 1;
		sfp_rd_account(&m[1], 1, 0, f, 10);
		CHECK(m[1].b[0].present == 2 && m[1].b[1].present == 2 && m[1].b[2].present == 2, "A2 fold %u/%u/%u",
		      m[1].b[0].present, m[1].b[1].present, m[1].b[2].present);
		/* an empty drain: present 0, the history stays; then DDM only at t=12 */
		for (int i = 0; i < 256; i++) f[i] = 0;
		sfp_rd_account(&m[1], 1, 0, f, 11);
		CHECK(m[1].drains == 2 && m[1].b[0].present == 0 && m[1].b[0].drains_seen == 1 && m[1].b[0].last_seen_s == 10,
		      "empty drain keeps history");
		f[100] = 1; f[101] = 1; f[102] = 1;
		sfp_rd_account(&m[1], 1, 0, f, 12);
		CHECK(m[1].drains == 3 && m[1].b[1].present == 3 && m[1].b[1].drains_seen == 2 && m[1].b[1].last_seen_s == 12 &&
		      m[1].b[0].drains_seen == 1 && m[1].b[2].drains_seen == 1, "ddm drain");
		/* a failed drain: the minor is null, its history kept; the next success counts on */
		sfp_rd_account(&m[0], 0, -1, f, 13);
		CHECK(!m[0].valid && m[0].drains == 1 && m[0].b[0].drains_seen == 1, "failed drain -> null, history kept");
		n = sfp_rd_fmt(o, sizeof o, m);
		static const char kat1[] = "\"host_reads\": { \"a0\": null, \"a2\": { \"drains\": 3, \"thresholds\": { \"present\": 0, "
			"\"drains_seen\": 1, \"last_seen_s\": 10 }, \"ddm_status\": { \"present\": 3, \"drains_seen\": 2, \"last_seen_s\": 12 }, "
			"\"upper\": { \"present\": 0, \"drains_seen\": 1, \"last_seen_s\": 10 } } }";
		CHECK(n == STRLEN(kat1) && !STRCMP(o, kat1), "fmt: %s", o);
		for (int i = 0; i < 256; i++) f[i] = 0;
		sfp_rd_account(&m[0], 0, 0, f, 14);
		n = sfp_rd_fmt(o, sizeof o, m);
		static const char kat2[] = "\"host_reads\": { \"a0\": { \"drains\": 2, \"identity\": { \"present\": 0, \"drains_seen\": 1, "
			"\"last_seen_s\": 10 }, \"vendor\": { \"present\": 0, \"drains_seen\": 1, \"last_seen_s\": 10 } }, \"a2\": { \"drains\": 3, "
			"\"thresholds\": { \"present\": 0, \"drains_seen\": 1, \"last_seen_s\": 10 }, \"ddm_status\": { \"present\": 3, "
			"\"drains_seen\": 2, \"last_seen_s\": 12 }, \"upper\": { \"present\": 0, \"drains_seen\": 1, \"last_seen_s\": 10 } } }";
		CHECK(n == STRLEN(kat2) && !STRCMP(o, kat2), "fmt after recovery: %s", o);
		/* a bucket never seen publishes last_seen_s null; the whole 256 offsets set count 128 + 128 / 96 + 32 + 128 */
		struct sfp_rd_minor z[2] = { { false, 0, { { 0, 0, 0 } } }, { false, 0, { { 0, 0, 0 } } } };
		for (int i = 0; i < 256; i++) f[i] = 1;
		sfp_rd_account(&z[0], 0, 0, f, 1);
		sfp_rd_account(&z[1], 1, 0, f, 1);
		CHECK(z[0].b[0].present == 128 && z[0].b[1].present == 128 && z[0].b[2].present == 0 && z[1].b[0].present == 96 &&
		      z[1].b[1].present == 32 && z[1].b[2].present == 128, "all set");
		for (int i = 0; i < 256; i++) f[i] = 0;
		struct sfp_rd_minor y[2] = { { false, 0, { { 0, 0, 0 } } }, { false, 0, { { 0, 0, 0 } } } };
		sfp_rd_account(&y[0], 0, 0, f, 5);
		n = sfp_rd_fmt(o, sizeof o, y);
		CHECK(n && !STRCMP(o, "\"host_reads\": { \"a0\": { \"drains\": 1, \"identity\": { \"present\": 0, \"drains_seen\": 0, "
		      "\"last_seen_s\": null }, \"vendor\": { \"present\": 0, \"drains_seen\": 0, \"last_seen_s\": null } }, \"a2\": null }"),
		      "never seen: %s", o);
		/* the worst case fits the daemon's head with room (every counter at its maximum) */
		struct sfp_rd_minor w[2];
		for (int i = 0; i < 2; i++) { w[i].valid = true; w[i].drains = 0xffffffffu; for (int k = 0; k < SFP_RD_NB_MAX; k++) {
			w[i].b[k].present = 128; w[i].b[k].drains_seen = 0xffffffffu; w[i].b[k].last_seen_s = 0xffffffffu; } }
		n = sfp_rd_fmt(o, sizeof o, w);
		CHECK(n > 0 && n < 700, "widest host_reads: %u bytes", n);
		/* the capacity contract: len+1 fits, len is refused */
		u32 len = (u32)STRLEN(kat2);
		CHECK(sfp_rd_fmt(o, len + 1, m) == len, "len+1 fits");
		CHECK(sfp_rd_fmt(o, len, m) == 0, "len refused");
		{
			u32 d0 = m[0].drains;
			sfp_rd_account(&m[0], 2, 0, f, 1);                 /* a bad minor changes nothing (no crash) */
			CHECK(m[0].drains == d0, "bad minor ignored");
		}

		/* /proc/driver/sfp_i2c/stats — the driver's own text (drv_sfp_i2c.c sfp_i2c_stats_show) */
		struct sfp_vpe1 v;
		static const char pres[] = "load_addr: 0x83f00000\nhook: 0x041101c5\nmagic: 0x53465043\nstate: present\n"
			"busy_ticks: 1000\ntxn: 5\nseq: 5\nconsistent: yes\ncount_hz: 200000000\n";
		CHECK(sfp_vpe1_parse(pres, &v) == 0 && v.present && v.consistent && v.busy_ticks == 1000 && v.txn == 5 && v.seq == 5 &&
		      v.count_hz == 200000000u, "parse present");
		static const char notp[] = "load_addr: 0x83f00000\nhook: 0x0411fe9b\nmagic: 0x12345678\nstate: not present\n"
			"reason: the firmware at +0x920 is not the W647 measurement copy (want 0x041101c5)\n";
		CHECK(sfp_vpe1_parse(notp, &v) == 0 && !v.present, "parse not present");
		CHECK(sfp_vpe1_parse("load_addr: 0x00000000\nstate: not present\nreason: no VPE1 load address\n", &v) == 0 && !v.present,
		      "parse no load address");
		CHECK(sfp_vpe1_parse("", &v) == -1, "empty");
		CHECK(sfp_vpe1_parse("state: maybe\n", &v) == -1, "bad state");
		CHECK(sfp_vpe1_parse("state: present\nbusy_ticks: 1\ntxn: 1\nseq: 1\nconsistent: yes\n", &v) == -1, "missing count_hz");
		CHECK(sfp_vpe1_parse("state: present\nbusy_ticks: 4294967296\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 1\n", &v) == -1,
		      "u32 overflow");
		CHECK(sfp_vpe1_parse("state: present\nbusy_ticks: 12x\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 1\n", &v) == -1,
		      "trailing junk");
		/*@ OUR TC engine's PRESENT view (the default engine since W706): drv_sfp_i2c.c sfp_tc_stats_show's seq_printf formats,
		 * filled in — SMP form (the sda_* lines and ", shared …"). Its extra keys must be skipped, and the two that share a
		 * prefix or a suffix with a parsed key (busy_max_ticks, engine_state) must not be taken for busy_ticks / state:
		 * distinct values below catch a prefix match. busy_ticks is CP0 Count ticks like the vendor view's (sfp_i2c_tc.h). */
		static const char tc_pres[] = "engine: tc (TC2 on VPE1, shared with Linux CPU)\nload_addr: 0x83f00000\n"
			"sda_irq: 41\nsda_irqs: 7\nsda_rearms: 0\nstate: present\nengine_state: busy\nwakes: 9\nstarts: 8\ntxn: 6\n"
			"nomatch: 1\nrd_bytes: 512\nwr_bytes: 0\ntimeouts: 0\njoined_late: 0\nrefused: 0\nbusy_ticks: 12345\n"
			"busy_max_ticks: 999\nseq: 77\nconsistent: yes\ncount_hz: 200000000\nwp_refused: 3\nstrays: 1234\n"
			"clock_only: 56\nbit7_joins: 7\n";	/*@ the three W1239 counters (TASKS #761): skipped */
		CHECK(sfp_vpe1_parse(tc_pres, &v) == 0 && v.present && v.consistent && v.busy_ticks == 12345 && v.txn == 6 &&
		      v.seq == 77 && v.count_hz == 200000000u && v.have_wp && v.wp_refused == 3, "parse the TC engine's present view");
		/* the UP form (no sda_* lines, no ", shared …"), the reads that did not agree */
		static const char tc_up[] = "engine: tc (TC2 on VPE1)\nload_addr: 0x83f00000\nstate: present\nengine_state: idle\n"
			"wakes: 0\nstarts: 0\ntxn: 0\nnomatch: 0\nrd_bytes: 0\nwr_bytes: 0\ntimeouts: 0\njoined_late: 0\nrefused: 0\n"
			"busy_ticks: 0\nbusy_max_ticks: 0\nseq: 0\nconsistent: no\ncount_hz: 200000000\nwp_refused: 0\n";
		CHECK(sfp_vpe1_parse(tc_up, &v) == 0 && v.present && !v.consistent && v.txn == 0 && v.have_wp,
		      "parse the TC engine's UP view (consistent: no)");
		/*@ W1307 R-5: the engine header v3's calibration lines (margin_min -1 = none yet); an older engine has none */
		{
			static const char v3[] = "state: present\nbusy_ticks: 1\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 200000000\n"
				"aways: 42\naway_peak: 880\nmargin_min: 17\n";
			static const char v3n[] = "state: present\nbusy_ticks: 1\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 200000000\n"
				"aways: 0\naway_peak: 0\nmargin_min: -1\n";
			CHECK(sfp_vpe1_parse(v3, &v) == 0 && v.have_away && v.aways == 42 && v.away_peak == 880 && v.margin_min == 17,
			      "parse the away calibration");
			CHECK(sfp_vpe1_parse(v3n, &v) == 0 && v.have_away && v.margin_min == -1, "parse margin_min -1 (none yet)");
			CHECK(sfp_vpe1_parse(tc_up, &v) == 0 && !v.have_away, "an older engine: no calibration");
			CHECK(sfp_vpe1_parse("state: present\nbusy_ticks: 1\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 1\n"
					     "aways: 1\naway_peak: 2\nmargin_min: -7\n", &v) == -1, "margin_min -7 refused");
			struct sfp_vpe1_track tv = { -1, { false, false, 0, 0, 0, 0, false, 0, false, 0, 0, -1 }, false, 0, 0, 0, false, 0, 0, 0 };
			sfp_vpe1_update(&tv, (long)STRLEN(v3), v3, 1000);
			n = sfp_vpe1_fmt(o, sizeof o, &tv);
			CHECK(n && strstr_local(o, "\"aways\": 42, \"away_peak\": 880, \"margin_min\": 17,"), "published: %s", o);
			sfp_vpe1_update(&tv, (long)STRLEN(v3n), v3n, 2000);
			n = sfp_vpe1_fmt(o, sizeof o, &tv);
			CHECK(n && strstr_local(o, "\"margin_min\": null,"), "margin none yet published null: %s", o);
		}
		/* the TC engine that did not start: its engine line, then "state: not present" with no reason line */
		CHECK(sfp_vpe1_parse("engine: tc (TC2 on VPE1, shared with Linux CPU)\nload_addr: 0x83f00000\nsda_irq: -6\n"
				     "sda_irqs: 0\nsda_rearms: 0\nstate: not present\n", &v) == 0 && !v.present, "parse the TC not-present view");
		/* the TC view as published: the track takes a delta between two consistent present TC samples */
		{
			struct sfp_vpe1_track tt = { -1, { false, false, 0, 0, 0, 0, false, 0, false, 0, 0, -1 }, false, 0, 0, 0, false, 0, 0, 0 };
			static const char tc2[] = "engine: tc (TC2 on VPE1)\nstate: present\nengine_state: idle\ntxn: 16\n"
				"busy_ticks: 22345\nbusy_max_ticks: 999\nseq: 99\nconsistent: yes\ncount_hz: 200000000\n";
			sfp_vpe1_update(&tt, (long)STRLEN(tc_pres), tc_pres, 1000);
			sfp_vpe1_update(&tt, (long)STRLEN(tc2), tc2, 3000);
			CHECK(tt.state == 1 && tt.have_delta && tt.d_ms == 2000 && tt.d_busy == 10000 && tt.d_txn == 10,
			      "TC track: a 2 s delta of 10 transactions, 10000 busy ticks");
		}
		/* the track: null, first sample (no delta), a 5 s delta, wrap, inconsistent, a reload, not present, unreadable */
		struct sfp_vpe1_track t = { -1, { false, false, 0, 0, 0, 0, false, 0, false, 0, 0, -1 }, false, 0, 0, 0, false, 0, 0, 0 };
		n = sfp_vpe1_fmt(o, sizeof o, &t);
		CHECK(n && !STRCMP(o, "\"vpe1\": null"), "initial null: %s", o);
		sfp_vpe1_update(&t, (long)STRLEN(pres), pres, 1000);
		n = sfp_vpe1_fmt(o, sizeof o, &t);
		CHECK(n && !STRCMP(o, "\"vpe1\": { \"present\": true, \"busy_ticks\": 1000, \"txn\": 5, \"consistent\": true, "
		      "\"count_hz\": 200000000, \"aways\": null, \"away_peak\": null, \"margin_min\": null, \"delta\": null }"), "first sample: %s", o);
		static const char smp2[] = "state: present\nbusy_ticks: 100001000\ntxn: 9\nseq: 9\nconsistent: yes\ncount_hz: 200000000\n";
		sfp_vpe1_update(&t, 1, smp2, 6000);
		n = sfp_vpe1_fmt(o, sizeof o, &t);
		/* 1e8 ticks over 5000 ms at 2e8 Hz = 0.1 of the interval = 100 permille */
		CHECK(n && !STRCMP(o, "\"vpe1\": { \"present\": true, \"busy_ticks\": 100001000, \"txn\": 9, \"consistent\": true, "
		      "\"count_hz\": 200000000, \"aways\": null, \"away_peak\": null, \"margin_min\": null, \"delta\": { \"ms\": 5000, \"busy_ticks\": 100000000, \"txn\": 4, \"busy_permille\": 100 } }"),
		      "5 s delta: %s", o);
		static const char smp3[] = "state: present\nbusy_ticks: 4294967280\ntxn: 10\nseq: 10\nconsistent: yes\ncount_hz: 200000000\n";
		static const char smp4[] = "state: present\nbusy_ticks: 16\ntxn: 11\nseq: 11\nconsistent: yes\ncount_hz: 200000000\n";
		sfp_vpe1_update(&t, 1, smp3, 7000);
		sfp_vpe1_update(&t, 1, smp4, 8000);
		CHECK(t.have_delta && t.d_busy == 32 && t.d_txn == 1 && t.d_ms == 1000, "busy_ticks wrap: %u", t.d_busy);
		static const char smp5[] = "state: present\nbusy_ticks: 99\ntxn: 12\nseq: 11\nconsistent: no\ncount_hz: 200000000\n";
		sfp_vpe1_update(&t, 1, smp5, 9000);
		n = sfp_vpe1_fmt(o, sizeof o, &t);
		CHECK(n && !t.have_delta && strstr_local(o, "\"consistent\": false") && strstr_local(o, "\"delta\": null"),
		      "inconsistent: %s", o);
		static const char smp6[] = "state: present\nbusy_ticks: 1016\ntxn: 13\nseq: 13\nconsistent: yes\ncount_hz: 200000000\n";
		sfp_vpe1_update(&t, 1, smp6, 10000);
		CHECK(t.have_delta && t.d_busy == 1000 && t.d_txn == 2 && t.d_ms == 2000, "delta from the last CONSISTENT sample");
		static const char smp7[] = "state: present\nbusy_ticks: 50\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 200000000\n";
		sfp_vpe1_update(&t, 1, smp7, 11000);
		CHECK(!t.have_delta && t.have_prev && t.prev_txn == 1, "txn backwards: baseline restarts");
		static const char smp8[] = "state: present\nbusy_ticks: 60\ntxn: 2\nseq: 2\nconsistent: yes\ncount_hz: 0\n";
		sfp_vpe1_update(&t, 1, smp8, 12000);
		n = sfp_vpe1_fmt(o, sizeof o, &t);
		CHECK(n && strstr_local(o, "\"busy_permille\": null"), "count_hz 0: %s", o);
		sfp_vpe1_update(&t, 1, notp, 13000);
		n = sfp_vpe1_fmt(o, sizeof o, &t);
		CHECK(n && !STRCMP(o, "\"vpe1\": { \"present\": false, \"busy_ticks\": null, \"txn\": null, \"consistent\": null, "
		      "\"count_hz\": null, \"aways\": null, \"away_peak\": null, "
		      "\"margin_min\": null, \"delta\": null }") && !t.have_prev, "not present: %s", o);
		sfp_vpe1_update(&t, -2, "", 14000);
		n = sfp_vpe1_fmt(o, sizeof o, &t);
		CHECK(n && !STRCMP(o, "\"vpe1\": null"), "unreadable: %s", o);
		sfp_vpe1_update(&t, 5, "junk\n", 15000);
		CHECK(t.state == -1, "unparsable -> null");
		/* the engine's location (the TC engine's `engine:` line); the vendor view has none */ /*@ #535 */
		{
			struct sfp_engine e;
			static const char tc_smp[] = "engine: tc (TC2 on VPE1, shared with Linux CPU)\nload_addr: 0x83f00000\nstate: present\n";
			CHECK(sfp_engine_parse(tc_smp, &e) == 0 && !STRCMP(e.kind, "tc") && e.tc == 2 && e.vpe == 1 && e.shared,
			      "engine smp");
			CHECK(sfp_engine_parse("load_addr: 0x83f00000\nengine: tc (TC2 on VPE1)\n", &e) == 0 && e.vpe == 1 && !e.shared,
			      "engine up (not first line)");
			CHECK(sfp_engine_parse(pres, &e) == -1, "vendor view: no engine line");
			CHECK(sfp_engine_parse("engine: tc (TC2 on VPE)\n", &e) == -1, "engine: no VPE number");
			CHECK(sfp_engine_parse("engine: tc (TC2 on VPE1, shared with Linux CPU\n", &e) == -1, "engine: unclosed");
			CHECK(sfp_engine_parse("engine: tc (TC12345 on VPE1)\n", &e) == -1, "engine: absurd TC");
			e = (struct sfp_engine){ "tc", 2, 0, true };
			n = sfp_engine_fmt(o, sizeof o, &e, true);
			CHECK(n && !STRCMP(o, "\"engine\": { \"kind\": \"tc\", \"tc\": 2, \"vpe\": 0, \"shared\": true }"), "engine fmt: %s", o);
			n = sfp_engine_fmt(o, sizeof o, &e, false);
			CHECK(n && !STRCMP(o, "\"engine\": null"), "engine fmt null: %s", o);
		}
		/* widest vpe1 text */
		struct sfp_vpe1_track tw = { 1, { true, true, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, true, 0xffffffffu,
					       true, 0xffffffffu, 0xffffffffu, 0x7fffffff }, true, 0, 0, 0, true,
					     0xffffffffu, 0xffffffffu, 0xffffffffu };
		n = sfp_vpe1_fmt(o, sizeof o, &tw);
		CHECK(n > 0 && n < 300, "widest vpe1: %u bytes", n);
	}
	/* 12. IO4: the A0h vendor fields a user may set (sfp_a0v_*). Known answers written here, not computed by the code
	 * under test: the field table against SFF-8472 Table 4-1 offsets, the padding (0x20), the validation refusals, the
	 * checksum recomputation (CC_BASE = sum(0..62), CC_EXT = sum(64..94), summed independently below), the record codec. */ /*@ W680 */
	{
		static const struct { u8 off, len; const char *opt, *st; } T[SFP_A0V_N] = {
			{ 20, 16, "a0_vendor_name", "vendor" }, { 37, 3, "a0_vendor_oui", "vendor_oui" },
			{ 40, 16, "a0_vendor_pn", "part_number" }, { 56, 4, "a0_vendor_rev", "revision" },
			{ 68, 16, "a0_vendor_sn", "vendor_sn" }, { 84, 8, "a0_date_code", "date_code" } };
		for (u32 f = 0; f < SFP_A0V_N; f++)
			CHECK(sfp_a0v_fields[f].off == T[f].off && sfp_a0v_fields[f].len == T[f].len &&
			      !STRCMP(sfp_a0v_fields[f].opt, T[f].opt) && !STRCMP(sfp_a0v_fields[f].status, T[f].st), "a0v table %u", f);
		u8 o[SFP_A0V_MAXLEN];
		/* empty = leave alone; the bytes are never touched then */
		for (u32 f = 0; f < SFP_A0V_N; f++) {
			for (int i = 0; i < 16; i++) o[i] = 0xa5;
			CHECK(sfp_a0v_parse(f, "", o) == SFP_A0V_EMPTY && o[0] == 0xa5, "a0v empty %u", f);
		}
		/* ASCII: space padded to the width; trailing spaces are padding; exactly the width fits; one more does not */
		CHECK(sfp_a0v_parse(SFP_A0V_NAME, "ACME", o) == SFP_A0V_SET && !MEMCMP(o, "ACME            ", 16), "a0v name pad");
		CHECK(sfp_a0v_parse(SFP_A0V_NAME, "ACME   ", o) == SFP_A0V_SET && !MEMCMP(o, "ACME            ", 16), "a0v trailing");
		CHECK(sfp_a0v_parse(SFP_A0V_PN, "0123456789ABCDEF", o) == SFP_A0V_SET && !MEMCMP(o, "0123456789ABCDEF", 16), "a0v 16");
		CHECK(sfp_a0v_parse(SFP_A0V_PN, "0123456789ABCDEFG", o) == SFP_A0V_E_LONG, "a0v 17");
		CHECK(sfp_a0v_parse(SFP_A0V_SN, "0123456789ABCDEF  ", o) == SFP_A0V_SET, "a0v 16 + trailing spaces");
		CHECK(sfp_a0v_parse(SFP_A0V_REV, "1.0", o) == SFP_A0V_SET && !MEMCMP(o, "1.0 ", 4), "a0v rev pad");
		CHECK(sfp_a0v_parse(SFP_A0V_REV, "12345", o) == SFP_A0V_E_LONG, "a0v rev long");
		CHECK(sfp_a0v_parse(SFP_A0V_NAME, "A B~", o) == SFP_A0V_SET && !MEMCMP(o, "A B~            ", 16), "a0v inner space, ~");
		CHECK(sfp_a0v_parse(SFP_A0V_NAME, " ACME", o) == SFP_A0V_E_SPACE, "a0v leading space");
		CHECK(sfp_a0v_parse(SFP_A0V_NAME, "   ", o) == SFP_A0V_E_SPACE, "a0v spaces only");
		CHECK(sfp_a0v_parse(SFP_A0V_NAME, "AC\tME", o) == SFP_A0V_E_CHAR, "a0v tab");
		CHECK(sfp_a0v_parse(SFP_A0V_NAME, "AC\x7f", o) == SFP_A0V_E_CHAR, "a0v DEL");
		CHECK(sfp_a0v_parse(SFP_A0V_SN, "AC\xc3\xa9", o) == SFP_A0V_E_CHAR, "a0v UTF-8");
		/* OUI */
		CHECK(sfp_a0v_parse(SFP_A0V_OUI, "00:1a:2B", o) == SFP_A0V_SET && o[0] == 0 && o[1] == 0x1a && o[2] == 0x2b, "a0v oui");
		CHECK(sfp_a0v_parse(SFP_A0V_OUI, "00:00:00", o) == SFP_A0V_SET && !o[0] && !o[1] && !o[2], "a0v oui zero");
		static const char *const badoui[] = { "001a2b", "00-1a-2b", "0:1a:2b", "00:1a:2", "00:1a:2bc", "00:1g:2b", "00:1a:2b:",
						      "00:1a" };
		for (u32 i = 0; i < sizeof badoui / sizeof badoui[0]; i++)
			CHECK(sfp_a0v_parse(SFP_A0V_OUI, badoui[i], o) == SFP_A0V_E_OUI, "a0v bad oui %s", badoui[i]);
		/* date code */
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "171115", o) == SFP_A0V_SET && !MEMCMP(o, "171115  ", 8), "a0v date");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "171115A", o) == SFP_A0V_SET && !MEMCMP(o, "171115A ", 8), "a0v date lot 1");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "17111501", o) == SFP_A0V_SET && !MEMCMP(o, "17111501", 8), "a0v date lot 2");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "171115012", o) == SFP_A0V_E_LONG, "a0v date long");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "17111", o) == SFP_A0V_E_DATE, "a0v date short");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "17-115", o) == SFP_A0V_E_DATE, "a0v date non-digit");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "171315", o) == SFP_A0V_E_DATE_RANGE, "a0v month 13");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "170015", o) == SFP_A0V_E_DATE_RANGE, "a0v month 0");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "171132", o) == SFP_A0V_E_DATE_RANGE, "a0v day 32");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "171100", o) == SFP_A0V_E_DATE_RANGE, "a0v day 0");
		CHECK(sfp_a0v_parse(SFP_A0V_DATE, "991231", o) == SFP_A0V_SET, "a0v date 991231");
		CHECK(sfp_a0v_parse(99, "x", o) == SFP_A0V_EMPTY, "a0v field out of range");
		for (int c = SFP_A0V_E_DATE_RANGE; c <= SFP_A0V_E_CHAR; c++)
			CHECK(STRLEN(sfp_a0v_error(c)) > 10 && STRCMP(sfp_a0v_error(c), "invalid"), "a0v error text %d", c);
		/* apply: only the masked fields, checksums recomputed (summed independently), nothing when nothing changes */
		u8 a0[256], ref[256], want[SFP_A0V_N][SFP_A0V_MAXLEN];
		for (int i = 0; i < 256; i++) a0[i] = (u8)(i * 37 + 11);
		for (u32 f = 0; f < SFP_A0V_N; f++) for (int i = 0; i < 16; i++) want[f][i] = (u8)('a' + f);
		for (int i = 0; i < 256; i++) ref[i] = a0[i];
		CHECK(sfp_a0v_apply(a0, want, 0) == 0 && !MEMCMP(a0, ref, 256), "a0v apply mask 0 touches nothing");
		u32 ch = sfp_a0v_apply(a0, want, 1u << SFP_A0V_PN | 1u << SFP_A0V_OUI);
		u8 cb = 0, ce = 0;
		for (int i = 0; i < 63; i++) cb = (u8)(cb + a0[i]);
		for (int i = 64; i < 95; i++) ce = (u8)(ce + a0[i]);
		bool other = true;
		for (int i = 0; i < 256; i++) {
			bool in = (i >= 40 && i < 56) || (i >= 37 && i < 40) || i == 63 || i == 95;
			if (!in && a0[i] != ref[i]) other = false;
		}
		CHECK(ch == (1u << SFP_A0V_PN | 1u << SFP_A0V_OUI) && !MEMCMP(a0 + 40, want[SFP_A0V_PN], 16) &&
		      !MEMCMP(a0 + 37, want[SFP_A0V_OUI], 3) && a0[63] == cb && a0[95] == ce && other,
		      "a0v apply PN+OUI: changed %#x, CC_BASE %02x/%02x CC_EXT %02x/%02x, others untouched %d", ch, a0[63], cb, a0[95], ce,
		      other);
		for (int i = 0; i < 256; i++) ref[i] = a0[i];
		CHECK(sfp_a0v_apply(a0, want, 1u << SFP_A0V_PN | 1u << SFP_A0V_OUI) == 0 && !MEMCMP(a0, ref, 256),
		      "a0v apply again: nothing changes (written once)");
		/* a field equal to the want while another differs: only the differing one reported */
		ch = sfp_a0v_apply(a0, want, 1u << SFP_A0V_PN | 1u << SFP_A0V_DATE);
		cb = 0; ce = 0;
		for (int i = 0; i < 63; i++) cb = (u8)(cb + a0[i]);
		for (int i = 64; i < 95; i++) ce = (u8)(ce + a0[i]);
		CHECK(ch == 1u << SFP_A0V_DATE && a0[63] == cb && a0[95] == ce, "a0v apply date only: %#x", ch);
		/* render: trailing ' ', NUL, 0xFF trimmed; OUI upper-case, never trimmed */
		char r[24];
		u8 im[128];
		for (int i = 0; i < 128; i++) im[i] = 0;
		for (int i = 0; i < 16; i++) im[20 + i] = (u8)"HUAWEI          "[i];
		im[37] = 0; im[38] = 0xac; im[39] = 0x9a;
		for (int i = 0; i < 16; i++) im[68 + i] = (u8)(i < 4 ? 'S' : i < 8 ? 0 : 0xff);
		for (int i = 0; i < 8; i++) im[84 + i] = (u8)"171115  "[i];
		CHECK(sfp_a0v_render(SFP_A0V_NAME, im, r, sizeof r) == 6 && !STRCMP(r, "HUAWEI"), "a0v render name: %s", r);
		CHECK(sfp_a0v_render(SFP_A0V_OUI, im, r, sizeof r) == 8 && !STRCMP(r, "00:AC:9A"), "a0v render oui: %s", r);
		CHECK(sfp_a0v_render(SFP_A0V_SN, im, r, sizeof r) == 4 && !STRCMP(r, "SSSS"), "a0v render sn: %s", r);
		CHECK(sfp_a0v_render(SFP_A0V_DATE, im, r, sizeof r) == 6 && !STRCMP(r, "171115"), "a0v render date: %s", r);
		CHECK(sfp_a0v_render(SFP_A0V_REV, im, r, sizeof r) == 0 && !r[0], "a0v render empty rev");
		CHECK(sfp_a0v_render(SFP_A0V_NAME, im, r, 4) == 3 && !STRCMP(r, "HUA"), "a0v render cap");
		/* parse -> apply -> render round trip, every field */
		static const char *const rt_in[SFP_A0V_N] = { "ACME Corp", "AB:cd:EF", "PN-1", "A1", "SN0001", "24023101" };
		static const char *const rt_out[SFP_A0V_N] = { "ACME Corp", "AB:CD:EF", "PN-1", "A1", "SN0001", "24023101" };
		for (u32 f = 0; f < SFP_A0V_N; f++) {
			CHECK(sfp_a0v_parse(f, rt_in[f], want[f]) == SFP_A0V_SET, "a0v rt parse %u", f);
			sfp_a0v_apply(im, want, 1u << f);
			sfp_a0v_render(f, im, r, sizeof r);
			CHECK(!STRCMP(r, rt_out[f]), "a0v round trip %u: %s", f, r);
		}
		/* the record: format -> parse is exact; a damaged record is refused */
		char rec[SFP_A0V_REC_LEN + 4];
		u8 recb[96];
		for (int i = 0; i < 96; i++) ref[i] = (u8)(255 - i * 3);
		u32 rl = sfp_a0v_rec_format(rec, ref);
		CHECK(rl == SFP_A0V_REC_LEN && rec[rl] == 0 && rec[rl - 1] == '\n' && !MEMCMP(rec, "sfp_a0_original 1\n", 18), "a0v rec fmt");
		CHECK(sfp_a0v_rec_parse(rec, rl, recb) && !MEMCMP(recb, ref, 96), "a0v rec round trip");
		CHECK(sfp_a0v_rec_parse(rec, rl - 1, recb), "a0v rec without the newline");
		CHECK(!sfp_a0v_rec_parse(rec, rl - 2, recb), "a0v rec truncated");
		rec[30] = 'x';
		CHECK(!sfp_a0v_rec_parse(rec, rl, recb), "a0v rec bad hex");
		rec[30] = '0'; rec[0] = 'S';
		CHECK(!sfp_a0v_rec_parse(rec, rl, recb), "a0v rec bad header");
	}
	{
		/* X1: -X's hex argument -> the field's bytes (config_onu's PLOAM password with a 0x00 inside) */
		u8 hb[24];
		static const u8 pw[10] = { 0x31, 0x32, 0x00, 0x34, 0, 0, 0, 0, 0xff, 0x01 };
		MEMSET(hb, 0xee, sizeof hb);
		CHECK(sfp_hex_bytes("3132003400000000ff01", hb, 10) == 10 && !MEMCMP(hb, pw, 10), "hex: 10 bytes, a 0x00 inside");
		CHECK(sfp_hex_bytes("3132003400000000FF01", hb, 10) == 10 && !MEMCMP(hb, pw, 10), "hex: upper case");
		CHECK(sfp_hex_bytes("41", hb, 10) == 1 && hb[0] == 0x41, "hex: one byte (the caller pads)");
		CHECK(sfp_hex_bytes("3132003400000000ff0102", hb, 10) == -1, "hex: 11 bytes for a 10-byte field refused");
		CHECK(sfp_hex_bytes("3132003400000000ff0", hb, 10) == -1, "hex: odd count refused");
		CHECK(sfp_hex_bytes("", hb, 10) == -1 && sfp_hex_bytes(0, hb, 10) == -1, "hex: empty refused (-s \"\" clears)");
		CHECK(sfp_hex_bytes("31 32", hb, 10) == -1 && sfp_hex_bytes("0x31", hb, 10) == -1 && sfp_hex_bytes("3g", hb, 10) == -1 &&
		      sfp_hex_bytes("zz", hb, 10) == -1, "hex: separators, prefixes, non-hex letters refused");
	}
	{
		/* the auth mode after a LOID / LOID password write (sfp_loid_write_mode), every row of sfp_img.h's table */ /*@ #586 (W751) */
		u8 a2[256], envb[10], got[10];
		static const u8 before[10] = { 'P', 'L', 'O', 'A', 'M', 'P', 'W', '0', '0', '1' };
		static const u8 envpw[10] = { 'E', 'N', 'V', 'P', 'W', 0, 0, 0, 0, 0 };
		const u8 *pw = got;
		MEMSET(a2, 0, sizeof a2);
		/* a value -> 1, whatever came before */
		a2[191] = 'L';
		CHECK(sfp_loid_write_mode(9, a2, 2, before, true, envpw, &pw) == 1 && !pw, "loid mode: a LOID value -> 1");
		a2[191] = 0; a2[215] = 'p';
		CHECK(sfp_loid_write_mode(10, a2, 0, before, true, envpw, &pw) == 1 && !pw, "loid mode: a LOID password value -> 1");
		/* empty, before 2: stays 2; the LOID clear puts the password bytes back, the LOID-password clear touches nothing */
		MEMSET(a2, 0, sizeof a2);
		CHECK(sfp_loid_write_mode(9, a2, 2, before, true, envpw, &pw) == 2 && pw == before, "loid mode: clear on mode 2 keeps the password");
		CHECK(sfp_loid_write_mode(10, a2, 2, before, true, 0, &pw) == 0 && !pw,
		      "loid mode: lpwd clear on mode 2 over an empty password field -> 0 (W1036: the byte follows the field)");
		memcpy(a2 + 191, before, 10);
		CHECK(sfp_loid_write_mode(10, a2, 2, before, true, 0, &pw) == 2 && !pw, "loid mode: lpwd clear on mode 2, password kept");
		MEMSET(a2 + 191, 0, 10);
		CHECK(sfp_loid_write_mode(9, a2, 2, (const u8 *)"\0\0\0\0\0\0\0\0\0\0", true, 0, &pw) == 0 && pw,
		      "loid mode: LOID clear on mode 2 with no password before -> 0");
		/* a write of the PLOAM password field (sfp_pw_write_mode) — 2 only for a password */ /*@ W1036 (W1044 O1) */
		{
			static const u8 z[10], ffs[10] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
			bool wr;
			CHECK(sfp_pw_write_mode(before, 0, &wr) == 2 && wr, "pw mode: a password -> 2");
			CHECK(sfp_pw_write_mode(before, 1, &wr) == 2 && wr, "pw mode: a password over LOID mode -> 2 (stock)");
			CHECK(sfp_pw_write_mode(z, 2, &wr) == 0 && wr, "pw mode: a clear on mode 2 -> the factory 0");
			CHECK(sfp_pw_write_mode(z, 0, &wr) == 0 && wr, "pw mode: a clear on mode 0 stays 0");
			CHECK(sfp_pw_write_mode(ffs, 2, &wr) == 0 && wr, "pw mode: the 0xff filler is no password");
			CHECK(sfp_pw_write_mode(z, 1, &wr) == 1 && !wr, "pw mode: a clear in LOID mode writes nothing");
			CHECK(sfp_pw_write_mode(z, 0xff, &wr) == 0xff && wr, "pw mode: an unknown mode stays");
			CHECK(!sfp_pw_has_value(z) && !sfp_pw_has_value(ffs) && sfp_pw_has_value((const u8 *)"\0\0\0\0\0\0\0\0\0\x01"),
			      "pw has_value");
		}
		/* empty, before 1: the other half still set -> 1; gone -> 2 from the env, or 0, or 1 when the env is unreadable */
		a2[215] = 'p';
		CHECK(sfp_loid_write_mode(9, a2, 1, before, true, envpw, &pw) == 1 && !pw, "loid mode: LOID clear, lpwd remains -> 1");
		a2[215] = 0; a2[191] = 'L';
		CHECK(sfp_loid_write_mode(10, a2, 1, before, true, envpw, &pw) == 1 && !pw, "loid mode: lpwd clear, LOID remains -> 1");
		a2[191] = 0;
		CHECK(sfp_loid_write_mode(10, a2, 1, before, true, envpw, &pw) == 2 && pw == envpw, "loid mode: both gone -> 2 from env");
		CHECK(sfp_loid_write_mode(9, a2, 1, before, true, envpw, &pw) == 2 && pw == envpw, "loid mode: both gone (idx 9) -> 2");
		CHECK(sfp_loid_write_mode(9, a2, 1, before, true, 0, &pw) == 0 && !pw, "loid mode: both gone, no env password -> 0");
		CHECK(sfp_loid_write_mode(9, a2, 1, before, false, 0, &pw) == 1 && !pw, "loid mode: env unreadable -> 1 (stock)");
		/* bytes -g would not mirror (0xff: the built-in default's filler) are no value */
		MEMSET(a2 + 215, 0xff, 12);
		CHECK(sfp_loid_write_mode(9, a2, 1, before, true, envpw, &pw) == 2 && pw == envpw, "loid mode: 0xff lpwd filler is empty");
		MEMSET(a2 + 191, 0xff, 24);
		CHECK(sfp_loid_write_mode(10, a2, 1, before, true, envpw, &pw) == 2, "loid mode: 0xff LOID filler is empty");
		/* empty, before neither: unchanged */
		MEMSET(a2, 0, sizeof a2);
		CHECK(sfp_loid_write_mode(9, a2, 0, before, true, envpw, &pw) == 0 && !pw, "loid mode: mode 0 stays 0");
		CHECK(sfp_loid_write_mode(10, a2, 0xff, before, true, envpw, &pw) == 0xff && !pw, "loid mode: 0xff stays 0xff");
		CHECK(sfp_loid_has_value((const u8 *)"ab\0\xff", 4) && !sfp_loid_has_value((const u8 *)"a\x80", 2) &&
		      !sfp_loid_has_value((const u8 *)"", 1), "loid has_value");
		/* env nPassword: -g's own form only */
		CHECK(sfp_npw_canon("0x45 0x4e 0x56 0x50 0x57 0x00 0x00 0x00 0x00 0x00", envb) && !MEMCMP(envb, envpw, 10), "npw canon");
		CHECK(!sfp_npw_canon("0x45 0x4E 0x56 0x50 0x57 0x00 0x00 0x00 0x00 0x00", envb), "npw: upper case refused");
		CHECK(!sfp_npw_canon("0x45 0x4e 0x56 0x50 0x57 0x00 0x00 0x00 0x00", envb), "npw: 9 tokens refused");
		CHECK(!sfp_npw_canon("0x45 0x4e 0x56 0x50 0x57 0x00 0x00 0x00 0x00 0x00 ", envb), "npw: trailing space refused");
		CHECK(!sfp_npw_canon("0x45  0x4e 0x56 0x50 0x57 0x00 0x00 0x00 0x00 0x00", envb), "npw: double space refused");
		CHECK(!sfp_npw_canon("454e5650570000000000", envb) && !sfp_npw_canon("", envb) && !sfp_npw_canon("0x", envb) &&
		      !sfp_npw_canon("0x4", envb), "npw: other forms, short strings refused");
	}
	/* 13. SFP-BR-LANE: A0h byte 12 follows the host lane. Every expectation is written here (the lane table from
	 * lib/falcon.sh falcon_sgmii_mode + lan.sh's SFP arm; CC_BASE summed by this test's own loop), never computed by the code
	 * under test. The base is an MA5671A-like stored A0: byte 12 = 12 (both units' stored value), CC_BASE valid. */ /*@ TASKS #623 */
	{
		static const struct { const char *v; int mode; } lanes[] = {
			{ 0, 0 }, { "0", 0 }, { "1", 1 }, { "2", 2 }, { "3", 3 }, { "4", 4 }, { "5", 5 }, { "sgmii", 1 },
			{ "sgmii_fast", 2 }, { "serdes", 3 }, { "serdes_noaneg", 4 }, { "sgmii_fast_auto", 5 }, { "6", 0 },
			{ "garbage", 0 }, { "2=x", 2 }, { "=2", 0 }, { " 2", 0 }, { "2 ", 0 }, { "SGMII", 0 }, { "", 0 }, { "02", 0 },
			{ "sgmii_fast_auto_and_then_some_more", 0 }, { "sgmii_fast_auto=", 5 },
		};
		for (u32 i = 0; i < sizeof lanes / sizeof lanes[0]; i++)
			CHECK(sfp_sgmii_mode(lanes[i].v) == lanes[i].mode, "sgmii_mode \"%s\" -> %d (want %d)",
			      lanes[i].v ? lanes[i].v : "(absent)", sfp_sgmii_mode(lanes[i].v), lanes[i].mode);
		/* the vendor's bitrate_config mapping (2|5 -> 25), the default arm (0) -> 25, a 1G lane -> the stored byte */
		static const u8 lane_byte[6] = { 25, 12, 25, 12, 12, 25 };
		for (int m = 0; m < 6; m++) CHECK(sfp_br_lane_value(m, 12) == lane_byte[m], "lane %d -> %u", m, sfp_br_lane_value(m, 12));
		CHECK(sfp_br_lane_value(3, 0x0d) == 0x0d && sfp_br_lane_value(5, 0x0d) == 25, "lane value: a 1G lane keeps ANY stored byte");
		static const struct { const char *t; int src; u8 v; } ovr[] = {
			{ 0, SFP_BR_SRC_LANE, 0 }, { "", SFP_BR_SRC_LANE, 0 }, { "factory", SFP_BR_SRC_FACTORY, 0 },
			{ "12", SFP_BR_SRC_OVERRIDE, 12 }, { "25", SFP_BR_SRC_OVERRIDE, 25 }, { "1", SFP_BR_SRC_OVERRIDE, 1 },
			{ "255", SFP_BR_SRC_OVERRIDE, 255 }, { "025", SFP_BR_SRC_OVERRIDE, 25 }, { "0", SFP_BR_SRC_INVALID, 0 },
			{ "300", SFP_BR_SRC_INVALID, 0 }, { "256", SFP_BR_SRC_INVALID, 0 }, { "junk", SFP_BR_SRC_INVALID, 0 },
			{ "0255", SFP_BR_SRC_INVALID, 0 }, { "-1", SFP_BR_SRC_INVALID, 0 }, { "+5", SFP_BR_SRC_INVALID, 0 },
			{ " 25", SFP_BR_SRC_INVALID, 0 }, { "25 ", SFP_BR_SRC_INVALID, 0 }, { "Factory", SFP_BR_SRC_INVALID, 0 },
			{ "1e2", SFP_BR_SRC_INVALID, 0 }, { "000", SFP_BR_SRC_INVALID, 0 },
		};
		for (u32 i = 0; i < sizeof ovr / sizeof ovr[0]; i++) {
			u8 v = 0;
			int s = sfp_br_parse(ovr[i].t, &v);
			CHECK(s == ovr[i].src && (s != SFP_BR_SRC_OVERRIDE || v == ovr[i].v), "br option \"%s\" -> src %d value %u",
			      ovr[i].t ? ovr[i].t : "(absent)", s, v);
		}
		u8 base[96];
		for (int i = 0; i < 96; i++) base[i] = sfp_default_a0[i];
		base[12] = 12;
		const char *hw = "HUAWEI          MA5671A         ";
		for (int i = 0; i < 16; i++) { base[20 + i] = (u8)hw[i]; base[40 + i] = (u8)hw[16 + i]; }
		u8 s = 0;
		for (int i = 0; i < 63; i++) s = (u8)(s + base[i]);
		base[63] = s;
		/* the matrix: every lane value x every override text -> byte 12, CC_BASE, and the save view == the stored base */
		static const char *const ovt[] = { 0, "factory", "12", "25", "0", "300", "junk", "13" };
		static const int ovwant[] = { -1, 12, 12, 25, -1, -1, -1, 13 };    /* -1: follows the lane */
		for (u32 l = 0; l < sizeof lanes / sizeof lanes[0]; l++)
			for (u32 o = 0; o < sizeof ovt / sizeof ovt[0]; o++) {
				u8 v = 0, a0[96];
				int src = sfp_br_parse(ovt[o], &v);
				int want = ovwant[o] >= 0 ? ovwant[o] : lane_byte[lanes[l].mode];
				for (int i = 0; i < 96; i++) a0[i] = base[i];
				u8 w = sfp_br_want(src, v, sfp_sgmii_mode(lanes[l].v), base);
				bool ch = sfp_br_put(a0, w, base);
				u8 cs = 0;
				for (int i = 0; i < 63; i++) cs = (u8)(cs + a0[i]);
				bool rest = true;
				for (int i = 0; i < 96; i++) if (i != 12 && i != 63 && a0[i] != base[i]) rest = false;
				CHECK(a0[12] == want && a0[63] == cs && rest && ch == (want != 12), "br %s x %s -> byte 12 %u (want %d), CC %u "
				      "(sum %u), rest same %d, changed %d", lanes[l].v ? lanes[l].v : "(absent)", ovt[o] ? ovt[o] : "(absent)",
				      a0[12], want, a0[63], cs, rest, ch);
				sfp_br_store_view(a0, base);
				CHECK(!MEMCMP(a0, base, 96), "br %s x %s: the save view is the stored image byte for byte",
				      lanes[l].v ? lanes[l].v : "(absent)", ovt[o] ? ovt[o] : "(absent)");
			}
		/* nothing to do -> nothing touched, a WRONG stored CC_BASE included (stock2's built-in default's 0, SPEC S15 — ours
		 * carries the right sum since SFP-CC, so the image is the default with that byte put back) */
		{
			u8 d[96];
			for (int i = 0; i < 96; i++) d[i] = sfp_default_a0[i];
			CHECK(d[12] == 25 && d[63] == 0x2c, "the built-in default holds byte 12 = 25, CC_BASE 0x2c (SFP-CC)");
			d[63] = 0;
			CHECK(!sfp_br_put(d, 25, d) && d[63] == 0, "br put: the value already there -> no change, CC_BASE kept");
			u8 b2[96];
			for (int i = 0; i < 96; i++) b2[i] = d[i];
			CHECK(sfp_br_put(d, 12, b2) && d[12] == 12, "br put on the default: 25 -> 12");
			u8 cs = 0;
			for (int i = 0; i < 63; i++) cs = (u8)(cs + d[i]);
			CHECK(d[63] == cs, "br put on the default: CC_BASE recomputed over the live bytes");
			CHECK(sfp_br_store_view(d, b2) && !MEMCMP(d, b2, 96), "br view of the default: byte 12 AND the wrong CC_BASE back");
			CHECK(sfp_br_put(d, 12, b2) && sfp_br_put(d, 25, b2) && d[63] == 0, "br put back to the stored value -> the stored "
			      "CC_BASE (no change from the stored image at all)");
		}
		/* a vendor field changed in the live image after the derivation (a `-s` / a0v: CC_BASE recomputed over the live bytes):
		 * the save stores the field, the stored byte 12, and a CC_BASE valid over the STORED bytes */
		{
			u8 a0[96], cs = 0;
			for (int i = 0; i < 96; i++) a0[i] = base[i];
			sfp_br_put(a0, 25, base);
			a0[20] = 'X';
			for (int i = 0; i < 63; i++) cs = (u8)(cs + a0[i]);
			a0[63] = cs;
			CHECK(sfp_br_store_view(a0, base), "br view after a field change: changed");
			cs = 0;
			for (int i = 0; i < 63; i++) cs = (u8)(cs + a0[i]);
			CHECK(a0[12] == 12 && a0[20] == 'X' && a0[63] == cs, "br view after a field change: byte 12 %u, field kept, CC %u (sum "
			      "%u)", a0[12], a0[63], cs);
			/* a host write that left CC_BASE wrong stays exactly as wrong (shifted by the byte-12 difference) */
			for (int i = 0; i < 96; i++) a0[i] = base[i];
			sfp_br_put(a0, 25, base);
			a0[21] = 'Y';
			u8 bad = (u8)(a0[63] + 7);
			a0[63] = bad;
			sfp_br_store_view(a0, base);
			CHECK(a0[12] == 12 && a0[63] == (u8)(bad + 12 - 25), "br view after a host write: CC_BASE shifted by the difference");
			/* the live byte already the stored one: no view at all */
			for (int i = 0; i < 96; i++) a0[i] = base[i];
			a0[30] = 'Z';
			CHECK(!sfp_br_store_view(a0, base) && a0[63] == base[63] && a0[30] == 'Z', "br view: byte 12 = stored -> untouched");
		}
		/* the run record */
		{
			struct sfp_br b, r;
			char t[SFP_BR_REC_MAX];
			MEMSET(&b, 0, sizeof b);
			b.applied = true; b.src = SFP_BR_SRC_LANE; b.value = 25; b.lane = 5;
			for (int i = 0; i < 64; i++) b.base[i] = base[i];
			u32 n = sfp_br_rec_format(t, sizeof t, "boot-1", &b);
			CHECK(n == 13 + 6 + 1 + 1 + 1 + 1 + 1 + 2 + 1 + 1 + 1 + 128 + 1 && t[n - 1] == '\n' && t[n] == 0, "br record length %u", n);
			MEMSET(&r, 0, sizeof r);
			CHECK(sfp_br_rec_parse(t, n, "boot-1", &r) && r.applied && r.src == SFP_BR_SRC_LANE && r.value == 25 && r.lane == 5 &&
			      !MEMCMP(r.base, b.base, 64), "br record round trip");
			CHECK(!sfp_br_rec_parse(t, n, "boot-2", &r) && !sfp_br_rec_parse(t, n, "boot-", &r), "br record: another boot's is stale");
			CHECK(!sfp_br_rec_parse(t, n - 1, "boot-1", &r) && !sfp_br_rec_parse(t, n - 2, "boot-1", &r), "br record: truncated");
			b.applied = false; b.src = SFP_BR_SRC_FACTORY; b.value = 12; b.lane = -1;
			n = sfp_br_rec_format(t, sizeof t, "boot-1", &b);
			CHECK(sfp_br_rec_parse(t, n, "boot-1", &r) && !r.applied && r.src == SFP_BR_SRC_FACTORY && r.lane == -1 && r.value == 12,
			      "br record: factory, lane -1");
			t[20] = '7';
			CHECK(!sfp_br_rec_parse(t, n, "boot-1", &r), "br record: applied field 7 refused");
			CHECK(!STRCMP(sfp_br_src_text(SFP_BR_SRC_LANE), "lane") && !STRCMP(sfp_br_src_text(SFP_BR_SRC_FACTORY), "factory") &&
			      !STRCMP(sfp_br_src_text(SFP_BR_SRC_OVERRIDE), "override"), "br source texts");
		}
	}
	/*@ §14 TASKS #624 (SFP-WP): the SDK write-protect set, the -p index split, the option, the status runs, the engine counter.
	 * Expectations written from the SDK script (sfp_eeprom.sh: -i 0 -l 128 -p 1, -i 256 -l 128 -p 1, -i 366 -p 2 -m 0x87) */
	{
		u8 w[256], z[256];
		for (int m = 0; m < 2; m++) {
			sfp_wp_sdk(m, w);
			int bad = 0;
			for (int i = 0; i < 256; i++) {
				u8 want = i < 128 ? 0xFF : 0;
				if (m == 1 && i == 110) want = 0x87;
				if (w[i] != want) bad++;
			}
			CHECK(!bad, "wp sdk minor %d: %d bytes differ from the SDK script", m, bad);
			CHECK(sfp_wp_has_sdk(m, w), "wp has_sdk minor %d", m);
			w[200] = 0x0F;
			CHECK(sfp_wp_has_sdk(m, w), "wp has_sdk ignores 128..255 (minor %d)", m);
			w[5] = 0x7F;
			CHECK(!sfp_wp_has_sdk(m, w), "wp has_sdk: a byte below 128 short of 0xFF (minor %d)", m);
		}
		sfp_wp_sdk(1, w);
		w[110] = 0xC7;
		CHECK(!sfp_wp_has_sdk(1, w), "wp has_sdk: A2h 110 0xC7 (Zyxel's) is not the SDK's 0x87");
		sfp_wp_sdk(0, w);
		CHECK(w[110] == 0xFF, "wp sdk: A0h 110 is a whole byte");
		MEMSET(z, 0, sizeof z);
		CHECK(!sfp_wp_has_sdk(0, z) && !sfp_wp_has_sdk(1, z), "wp has_sdk: all zero is not the set");
		int mi = -1;
		u32 st = 999;
		CHECK(sfp_wp_index(0, &mi, &st) && mi == 0 && st == 0, "wp index 0");
		CHECK(sfp_wp_index(256, &mi, &st) && mi == 1 && st == 0, "wp index 256 = A2h 0");
		CHECK(sfp_wp_index(366, &mi, &st) && mi == 1 && st == 110, "wp index 366 = A2h 110");
		CHECK(sfp_wp_index(511, &mi, &st) && mi == 1 && st == 255, "wp index 511");
		CHECK(!sfp_wp_index(512, &mi, &st) && !sfp_wp_index(0xFFFFFFFFu, &mi, &st), "wp index past A2h refused");
		char o[1024];
		bool more = true;
		u32 n = sfp_wp_runs_fmt(o, sizeof o, z, &more);
		CHECK(n == 2 && !STRCMP(o, "[]") && !more, "wp runs empty: %s", o);
		sfp_wp_sdk(1, w);
		n = sfp_wp_runs_fmt(o, sizeof o, w, &more);
		CHECK(n && !more && !STRCMP(o, "[{ \"from\": 0, \"to\": 109, \"mask\": 255 }, { \"from\": 110, \"to\": 110, \"mask\": 135 }, "
		      "{ \"from\": 111, \"to\": 127, \"mask\": 255 }]"), "wp runs A2h SDK: %s", o);
		sfp_wp_sdk(0, w);
		n = sfp_wp_runs_fmt(o, sizeof o, w, &more);
		CHECK(n && !STRCMP(o, "[{ \"from\": 0, \"to\": 127, \"mask\": 255 }]"), "wp runs A0h SDK: %s", o);
		for (int i = 0; i < 256; i++) w[i] = (i & 1) ? 0xFF : 0;
		n = sfp_wp_runs_fmt(o, sizeof o, w, &more);
		CHECK(n && more, "wp runs: 128 runs -> capped at %u, more", SFP_WP_RUNS_MAX);
		w[255] = 0xFF; w[254] = 0xFF;
		for (int i = 0; i < 254; i++) w[i] = 0;
		n = sfp_wp_runs_fmt(o, sizeof o, w, &more);
		CHECK(n && !more && !STRCMP(o, "[{ \"from\": 254, \"to\": 255, \"mask\": 255 }]"), "wp runs at the end: %s", o);
		CHECK(sfp_wp_runs_fmt(o, 10, w, &more) == 0, "wp runs: too small a buffer -> 0");
		struct sfp_vpe1 v;
		const char *pv = "state: present\nbusy_ticks: 1\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 1\nwp_refused: 42\n";
		CHECK(sfp_vpe1_parse(pv, &v) == 0 && v.have_wp && v.wp_refused == 42, "vpe1 parse: wp_refused 42");
		CHECK(sfp_vpe1_parse("state: present\nbusy_ticks: 1\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 1\n", &v) == 0 &&
		      !v.have_wp, "vpe1 parse: no wp_refused line -> have_wp false");
		CHECK(sfp_vpe1_parse("state: present\nbusy_ticks: 1\ntxn: 1\nseq: 1\nconsistent: yes\ncount_hz: 1\nwp_refused: x\n", &v)
		      == -1, "vpe1 parse: a bad wp_refused refused");
	}
	(void)STRLEN;
	/* the stored serial's rule (-g's, config_onu's credential check) and the identity fields a stored-image
	 * change touches (the daemon's handover to config_onu) */ /*@ W922 (TASKS #657 D2) */
	{
		static unsigned char a2[640], b2[640], a0[640];
		char out[24], names[96];
		int bad;
		bool ctrl;
		unsigned int m;
		MEMSET(a2, 0, sizeof a2);
		for (int i = 0; i < 8; i++) a2[233 + i] = sfp_default_a2[233 + i];
		CHECK(sfp_a2_serial(a2, out, &bad, &ctrl) == 0 && !ctrl && !out[0], "a2 serial: the default image's -> the A0 fallback");
		a2[233] = 'S'; a2[234] = 'Y'; a2[235] = 'N'; a2[236] = 'T'; a2[237] = 0x9a; a2[238] = 0x8b; a2[239] = 0x7c; a2[240] = 0x6d;
		CHECK(sfp_a2_serial(a2, out, &bad, &ctrl) == 1 && !STRCMP(out, "SYNT9A8B7C6D"), "a2 serial: printed as -g prints it");
		a2[234] = 0x01;
		CHECK(sfp_a2_serial(a2, out, &bad, &ctrl) == 0 && ctrl, "a2 serial: a control byte -> the A0 fallback (S18)");
		a2[234] = 0x80;
		CHECK(sfp_a2_serial(a2, out, &bad, &ctrl) == -1 && bad == 1, "a2 serial: a byte >= 0x80 -> nothing printed");
		MEMSET(a0, 0, sizeof a0);
		MEMSET(a0 + 68, ' ', 16);
		a0[68] = 'V'; a0[69] = 'S'; a0[70] = 'N';
		CHECK(sfp_a0_serial(a0, 0, false, out) && !STRCMP(out, "VSN"), "a0 serial: up to the first space");
		CHECK(!sfp_a0_serial(a0, 0, true, out) && !out[0], "a0 serial: a0_vendor_sn set, no record -> none");
		static unsigned char orig[96];
		MEMSET(orig, 0, sizeof orig);
		MEMSET(orig + 68, ' ', 16);
		orig[68] = 'O';
		CHECK(sfp_a0_serial(a0, orig, true, out) && !STRCMP(out, "O"), "a0 serial: the record's");
		/* the identity fields */
		MEMSET(a2, 0x11, sizeof a2);
		a2[232] = 2;
		for (int i = 0; i < 640; i++) b2[i] = a2[i];
		CHECK(sfp_ident_changed(a2, b2) == 0, "ident: an equal image changes nothing");
		b2[1] ^= 1; b2[100] ^= 1; b2[600] ^= 1;
		CHECK(sfp_ident_changed(a2, b2) == 0, "ident: bytes outside the identity fields change nothing");
		b2[240] ^= 1;
		CHECK(sfp_ident_changed(a2, b2) == SFP_ID_SERIAL, "ident: the serial");
		b2[240] ^= 1; b2[200] ^= 1;
		CHECK(sfp_ident_changed(a2, b2) == SFP_ID_PLOAM, "ident: the password field in mode 2");
		b2[200] ^= 1; b2[214] ^= 1;
		CHECK(sfp_ident_changed(a2, b2) == 0, "ident: LOID bytes beyond the password in mode 2 change nothing");
		b2[214] ^= 1; b2[232] = 1;
		CHECK(sfp_ident_changed(a2, b2) == (SFP_ID_LOID | SFP_ID_LPWD), "ident: a mode changed to LOID -> the LOID pair");
		a2[232] = 1; b2[226] ^= 1;
		CHECK(sfp_ident_changed(a2, b2) == SFP_ID_LPWD, "ident: the LOID password field in mode 1");
		b2[226] ^= 1; b2[232] = 0;
		CHECK(sfp_ident_changed(a2, b2) == 0, "ident: mode 0 names no credential");
		b2[232] = 1; b2[512] ^= 1; b2[535] ^= 1;
		CHECK(sfp_ident_changed(a2, b2) == (SFP_ID_EQUIP | SFP_ID_VENDOR), "ident: equipment id and vendor id");
		sfp_ident_names(SFP_ID_SERIAL | SFP_ID_PLOAM | SFP_ID_VENDOR, names, sizeof names);
		CHECK(!STRCMP(names, "nSerial,ploam_password,vendor_id"), "ident names: %s", names);
		CHECK(sfp_ident_parse(names, &m) == 0 && m == (SFP_ID_SERIAL | SFP_ID_PLOAM | SFP_ID_VENDOR), "ident parse: round trip");
		sfp_ident_names(SFP_ID_ALL, names, sizeof names);
		CHECK(sfp_ident_parse(names, &m) == 0 && m == SFP_ID_ALL, "ident parse: all six (%s)", names);
		CHECK(sfp_ident_parse("nSerial,bogus", &m) == -1 && sfp_ident_parse("", &m) == -1 && sfp_ident_parse(0, &m) == -1 &&
		      sfp_ident_parse("nSerial,", &m) == 0 && m == SFP_ID_SERIAL, "ident parse: refusals");
		sfp_ident_names(0, names, sizeof names);
		CHECK(!names[0], "ident names: none");
	}
	/*@ §15 SFP-CC (W1238; DEVIATIONS §G "the EEPROM serves correct checksums"): sfp_cc_fix repairs exactly the wrong sums of an
	 * image about to be served, with sfp_checksums' rule, and touches nothing else; the built-in defaults carry correct sums. */
	{
		u8 a0[640], a2[640], t[640], old[2];
		CHECK(sfp_cc_fix((MEMSET(t, 0, sizeof t), t), 0, 0) == 0, "cc: an all-zero image is consistent");
		for (int i = 0; i < 256; i++) t[i] = sfp_default_a0[i];
		CHECK(sfp_cc_fix(t, 0, old) == 0 && old[0] == 0x2c && old[1] == 0xc6 && !MEMCMP(t, sfp_default_a0, 256),
		      "cc: the built-in default A0 carries CC_BASE 0x2c / CC_EXT 0xc6 (got %02x / %02x)", old[0], old[1]);
		for (int i = 0; i < 384; i++) t[i] = sfp_default_a2[i];
		CHECK(sfp_cc_fix(t, 1, old) == 0 && old[1] == 0x2e && !MEMCMP(t, sfp_default_a2, 384),
		      "cc: the built-in default A2 carries CC_DMI 0x2e (got %02x)", old[1]);
		for (int k = 0; k < 300; k++) {
			for (int i = 0; i < 640; i++) a0[i] = a2[i] = (u8)rnd();
			u8 s0 = 0, s1 = 0, s2 = 0;
			for (int i = 0; i < 63; i++) s0 = (u8)(s0 + a0[i]);
			for (int i = 64; i < 95; i++) s1 = (u8)(s1 + a0[i]);
			for (int i = 0; i < 95; i++) s2 = (u8)(s2 + a2[i]);
			u32 want0 = (a0[63] != s0 ? SFP_CC_BASE : 0) | (a0[95] != s1 ? SFP_CC_EXT : 0), want2 = a2[95] != s2 ? SFP_CC_DMI : 0;
			u8 o63 = a0[63], o95 = a0[95], o2 = a2[95];
			for (int i = 0; i < 640; i++) t[i] = a0[i];
			u32 g0 = sfp_cc_fix(a0, 0, old);
			bool rest0 = true;
			for (int i = 0; i < 640; i++) if (i != 63 && i != 95 && a0[i] != t[i]) rest0 = false;
			CHECK(g0 == want0 && a0[63] == s0 && a0[95] == s1 && old[0] == o63 && old[1] == o95 && rest0,
			      "cc A0 #%d: mask %u (want %u), sums %02x/%02x (want %02x/%02x), old %02x/%02x, rest kept %d", k, g0, want0,
			      a0[63], a0[95], s0, s1, old[0], old[1], rest0);
			CHECK(sfp_cc_fix(a0, 0, 0) == 0, "cc A0 #%d: a repaired image is consistent", k);
			for (int i = 0; i < 640; i++) t[i] = a2[i];
			u32 g2 = sfp_cc_fix(a2, 1, old);
			bool rest2 = true;
			for (int i = 0; i < 640; i++) if (i != 95 && a2[i] != t[i]) rest2 = false;
			CHECK(g2 == want2 && a2[95] == s2 && old[1] == o2 && rest2 && a2[63] == t[63],
			      "cc A2 #%d: mask %u (want %u), CC_DMI %02x (want %02x), byte 63 never touched, rest kept %d", k, g2, want2,
			      a2[95], s2, rest2);
		}
		/* the tester's case: only CC_EXT wrong — A0[95] 0xe0 over bytes that sum to 0xa0 */ /*@ W1236 */
		for (int i = 0; i < 96; i++) t[i] = sfp_default_a0[i];
		t[94] = (u8)(t[94] + (0xa0 - 0xc6));
		t[95] = 0xe0;
		CHECK(sfp_cc_fix(t, 0, old) == SFP_CC_EXT && t[95] == 0xa0 && t[63] == 0x2c && old[1] == 0xe0,
		      "cc: the tester's CC_EXT 0xe0 -> 0xa0, CC_BASE kept (got mask, %02x, %02x)", t[95], t[63]);
	}
	/*@ section 16 — SFP-THR-ZERO (W1291, W1298 F11): sfp_ddm_flags = stock's fn_403998 where a quantity has limits, nothing where all
	 * four of its thresholds are zero (Tersine's G-010S-A: 0xAA80 on both flag words against an all-zero table) */
	{
		static const u16 v[5] = { 10429, 32999, 4324, 18222, 28 };	/* his readings: 40.7 C, 3.30 V, 8.6 mA, 1.82 mW, 2.8 uW */
		u16 thr[4][5];
		memset(thr, 0, sizeof thr);
		CHECK(sfp_ddm_flags(thr, 0, v) == 0 && sfp_ddm_flags(thr, 1, v) == 0,
		      "thr-zero: an all-zero table raises nothing (alarms %04x, warnings %04x)", sfp_ddm_flags(thr, 0, v),
		      sfp_ddm_flags(thr, 1, v));
		thr[0][0] = 0x2000;			/* temperature: a high alarm of 32 C only */
		CHECK(sfp_ddm_flags(thr, 0, v) == 0x8000 && sfp_ddm_flags(thr, 1, v) == 0x8000,
		      "thr-zero: temperature judged as stock judges it (above its 32 C alarm and its 0 warning limit: 8000 / 8000), the "
		      "four quantities with no limits not "
		      "(alarms %04x, warnings %04x)", sfp_ddm_flags(thr, 0, v), sfp_ddm_flags(thr, 1, v));
		for (int q = 0; q < 5; q++) { thr[0][q] = 0xFFFF; thr[1][q] = 0; thr[2][q] = 0xFFFF; thr[3][q] = 0; }
		thr[0][0] = thr[2][0] = 0x7FFF;		/* s16 temperature: the highest limit */
		CHECK(sfp_ddm_flags(thr, 0, v) == 0 && sfp_ddm_flags(thr, 1, v) == 0, "thr-zero: wide limits raise nothing");
		thr[3][4] = 1000;			/* RX power under its low warning */
		CHECK(sfp_ddm_flags(thr, 1, v) == 0x0040 && sfp_ddm_flags(thr, 0, v) == 0, "thr-zero: RX low warning 0040 (got %04x)",
		      sfp_ddm_flags(thr, 1, v));
	}
	/* section 17 — SFP-SIGNED-TEMP: the DDM temperature word is SFF-8472's signed 1/256 °C below
	 * 0 °C (stock wrote 0x0000), stock's word at and above it. A zero slope makes the temperature the offset exactly; the stock
	 * defaults (0.9211 / 2.1916, as the floats the daemon parses) give the realistic words. Then the flags against the MA5671A
	 * factory table (low alarm -50 °C, low warning -45 °C): a cold reading raises them, as SFF-8472 means them to. */ /*@ W1439 part SM; DEVIATIONS §G */
	{
		static const struct { float off; u16 want; } k[] = {
			{ -0.5f, 0xFF80 }, { -10.0f, 0xF600 }, { -40.0f, 0xD800 }, { -46.0f, 0xD200 }, { -55.0f, 0xC900 },
			{ -127.99609375f, 0x8001 }, { -128.0f, 0x8000 }, { -200.0f, 0x8000 }, { -0.001f, 0xFFFF },
			{ 0.0f, 0x0000 }, { 0.5f, 0x0080 }, { 25.0f, 0x1900 }, { 127.99609375f, 0x7FFF },
		};
		for (u32 i = 0; i < sizeof k / sizeof k[0]; i++) {
			u16 w = sfp_ddm_temp(300, 0.0f, k[i].off), w0 = sfp_ddm_temp(0, 0.0f, k[i].off);
			CHECK(w == k[i].want && w0 == k[i].want, "signed temp: offset %d/1000 C -> %04x / %04x (want %04x)",
			      (int)(k[i].off * 1000.0f), w, w0, k[i].want);
		}
		float sl = (float)strtod("0.9211", NULL), of = (float)strtod("2.1916", NULL);
		/* raw K: 273 -> 2.0534 C (stock's word, unchanged), 263 -> -7.1574, 230 -> -37.552: floor(x 256) */
		CHECK(sfp_ddm_temp(273, sl, of) == 0x020D && sfp_ddm_temp(263, sl, of) == 0xF8D7 && sfp_ddm_temp(230, sl, of) == 0xDA72,
		      "signed temp: stock defaults, raw 273 / 263 / 230 -> %04x %04x %04x (want 020d f8d7 da72)", sfp_ddm_temp(273, sl, of),
		      sfp_ddm_temp(263, sl, of), sfp_ddm_temp(230, sl, of));
		u16 thr[4][5], v[5] = { 0, 33000, 4000, 15000, 1000 };	/* Vcc / bias / TX / RX inside the factory limits */
		for (int q = 0; q < 5; q++)
			for (int j = 0; j < 4; j++)
				thr[j][q] = (u16)(sfp_ma5671a_thresholds[q * 8 + j * 2] << 8 | sfp_ma5671a_thresholds[q * 8 + j * 2 + 1]);
		v[0] = sfp_ddm_temp(300, 0.0f, -40.0f);
		CHECK(sfp_ddm_flags(thr, 0, v) == 0 && sfp_ddm_flags(thr, 1, v) == 0, "signed temp: -40 C raises nothing (%04x / %04x)",
		      sfp_ddm_flags(thr, 0, v), sfp_ddm_flags(thr, 1, v));
		v[0] = sfp_ddm_temp(300, 0.0f, -46.0f);
		CHECK(sfp_ddm_flags(thr, 0, v) == 0 && sfp_ddm_flags(thr, 1, v) == 0x4000,
		      "signed temp: -46 C raises the low-temperature WARNING only (%04x / %04x)", sfp_ddm_flags(thr, 0, v),
		      sfp_ddm_flags(thr, 1, v));
		v[0] = sfp_ddm_temp(300, 0.0f, -55.0f);
		CHECK(sfp_ddm_flags(thr, 0, v) == 0x4000 && sfp_ddm_flags(thr, 1, v) == 0x4000,
		      "signed temp: -55 C raises the low-temperature ALARM and warning (%04x / %04x)", sfp_ddm_flags(thr, 0, v),
		      sfp_ddm_flags(thr, 1, v));
		v[0] = sfp_ddm_temp(300, 0.0f, 100.0f);
		CHECK(sfp_ddm_flags(thr, 0, v) == 0x8000 && sfp_ddm_flags(thr, 1, v) == 0x8000,
		      "signed temp: 100 C raises the high alarm and warning, as before (%04x / %04x)", sfp_ddm_flags(thr, 0, v),
		      sfp_ddm_flags(thr, 1, v));
	}
	/*@ section 18 — W1455 part EE2: env sfp_snapshot (sfp_img.h). THE FORMAT VECTOR is the driver's (the OpenWrt tree's
	 * package/gpon/gpon-sfp-i2c-drv/src/test/early_test.c VECTOR, checked there with Python's base64 + zlib.crc32): the same pages
	 * give the same 528 characters here. The A2h image handed over is a LIVE one (DDM values, flags, A2h 110 ready, the page byte,
	 * the credentials' bytes): none of it may reach the variable. */
	{
		static const char VECTOR[] =
			"U0ZQUwEDAYADBBEYHyYtNDtCSVBXXmVsc3qBiI+WnaSrsrnAx87V3OPq8fj/Bg0UGyIpMDc+RUxTWmFob3Z9hIuSmaCnrrUeQEVKT1RZXmNo"
			"bXJ3fIGGi5CVmp+kqa6zuL3Cx8zR1tU6Ozg5Pj88PTIzMDE2NzQ1KisoKS4vLC0iIyAhJickJdrb2Nne39zd0tPQ0dbX1NXKy8jJzs/MzcLD"
			"wMHGx8TF+vv4+f7//P3y8/Dx9vf09err6Onu7+zt4uPg4ebn5OWam5iZnp+cnZKTkJGWl5SViouIiY6PjI2Cg4CBhoeEhbq7uLm+v7y9srOw"
			"sba3tLWqq6iprq+sraKjoKGmp6SlAQQHCg0QExYZHB8iJSgrLjE0Nzo9QENGSUxPUlVYW15hZGdqbXBzdnl8f4KFiIuOkZSXmp2go6aprK+y"
			"tbi7vsHEx8rN0NPW2dzf4uXo6+7x9Pf6/QADBgkMDxIVGBuyAAAAAAAAAAAAAAAAAAABAAAAAAAAAAAAAAAAAAAAAACyynpe";
		static u8 a0[256], a2[SFP_IMG], bin[SFP_SNAP_BIN];
		static char val[SFP_SNAP_B64 + 1];
		u8 s;
		for (int i = 0; i < 256; i++) a0[i] = (u8)(i ^ 0x5A);
		a0[0] = 0x03; a0[1] = 0x04;
		for (int i = 2; i < 63; i++) a0[i] = (u8)(i * 7 + 3);
		s = 0; for (int i = 0; i < 63; i++) s = (u8)(s + a0[i]);
		a0[63] = s;
		for (int i = 64; i < 95; i++) a0[i] = (u8)(i * 5);
		s = 0; for (int i = 64; i < 95; i++) s = (u8)(s + a0[i]);
		a0[95] = s;
		for (int i = 0; i < SFP_IMG; i++) a2[i] = (u8)(0xC3 ^ i);               /* live bytes beyond 95 */
		for (int i = 0; i < 95; i++) a2[i] = (u8)(i * 3 + 1);
		s = 0; for (int i = 0; i < 95; i++) s = (u8)(s + a2[i]);
		a2[95] = s;
		a2[110] = 0x02;                                                     /* ready, RX_LOS set: never stored */
		a2[112] = 0xFF; a2[116] = 0xFF; a2[127] = 0x01;
		CHECK(sfp_snap_bin(0xFF, a0, a2, bin) == 3, "snapshot: unknown bank bits dropped");
		sfp_snap_seal(bin, crc32_ieee(0, bin, SFP_SNAP_CRC_OFF));
		sfp_snap_b64(bin, val);
		CHECK(STRLEN(val) == SFP_SNAP_B64 && !STRCMP(val, VECTOR), "snapshot: the format vector (got %s)", val);
		CHECK(bin[264 + 110] == 0x01 && bin[264 + 112] == 0 && bin[264 + 116] == 0 && bin[264 + 127] == 0 && bin[264 + 96] == 0,
		      "snapshot: A2h 96..127 the not-ready block, whatever the live bytes");
		CHECK(sfp_snap_bin(2, a0, a2, bin) == 2 && bin[8] == 0 && bin[8 + 20] == 0 && bin[264] == a2[0],
		      "snapshot: A0h not served -> all 0");
		CHECK(sfp_snap_bin(1, a0, a2, bin) == 1 && bin[8] == 0x03 && bin[264] == 0 && bin[264 + 110] == 0,
		      "snapshot: A2h not served -> all 0, no not-ready byte either");
		CHECK(sfp_snap_bin(0, a0, a2, bin) == 0, "snapshot: nothing served -> 0 (the caller deletes the variable)");
	}
	chip_write_section();
	PRINT("img_test: %d checks, %d failures\n", checks, fails);
	return fails != 0;
}
