// SPDX-License-Identifier: GPL-2.0
/*@
 * early_test.c — W1455 part EE2: the early EEPROM's reader (../sfp_early.h, the very file mod_sfp_i2c compiles) on the host.
 *   cc -O2 -Wall -Wextra -o early_test early_test.c && ./early_test [<a 512 KiB uboot_env dump>]     (rc 0 = every case passed)
 * Cases: the CRC against its known vector; the environment copy U-Boot boots (both copies, either CRC bad, both bad, the
 * canonical flags, the non-canonical pairs where U-Boot's and fw_env's rules part — refused only when the data differ — and the
 * one-copy layout); the variable (absent, a look-alike name, an unterminated area, a truncated / overlong / padded value); every
 * check of the decoded snapshot (magic, version, payload, CRC, banks, A0h identifier and sums, A2h CC_DMI, the not-ready block,
 * a bank not served holding a byte); the census rule (all nine verdict pairs x the four bank sets: served only where FREE); the
 * FORMAT VECTOR shared with omci-utils-ng's writer (src/sfp_i2c/test/img_test.c section "snapshot": the same 528 characters from
 * the same pages). With a dump: its selected copy holds the U-Boot variables and no snapshot (read only; no value printed).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#include "../sfp_early.h"

static int g_fail, g_n;
#define CHECK(cond, ...) do { g_n++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); \
	printf("\n"); } } while (0)

/* the census verdicts as sfp_host_probe.h numbers them (HP_UNKNOWN 0, HP_FREE 1, HP_OCCUPIED 2) — the test's own copy */
enum { V_UNKNOWN = 0, V_FREE = 1, V_OCCUPIED = 2 };

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static void enc(const u8 *b, u32 n, char *out)
{
	u32 i, o = 0;

	for (i = 0; i + 2 < n; i += 3) {
		out[o++] = B64[b[i] >> 2];
		out[o++] = B64[(b[i] & 3) << 4 | b[i + 1] >> 4];
		out[o++] = B64[(b[i + 1] & 15) << 2 | b[i + 2] >> 6];
		out[o++] = B64[b[i + 2] & 63];
	}
	out[o] = 0;
}
static u8 sum(const u8 *p, u32 n) { u8 s = 0; while (n--) s = (u8)(s + *p++); return s; }
static void put32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

/* the vector's pages: A0h a page with an identifier and right sums, A2h 0..95 thresholds-like bytes and a right CC_DMI */
static void pages(u8 *a0, u8 *a2)
{
	u32 i;

	for (i = 0; i < 256; i++) a0[i] = (u8)(i ^ 0x5A);
	a0[0] = 0x03; a0[1] = 0x04;
	for (i = 2; i < 63; i++) a0[i] = (u8)(i * 7 + 3);
	a0[63] = sum(a0, 63);
	for (i = 64; i < 95; i++) a0[i] = (u8)(i * 5);
	a0[95] = sum(a0 + 64, 31);
	for (i = 0; i < 95; i++) a2[i] = (u8)(i * 3 + 1);
	a2[95] = sum(a2, 95);
	for (i = 96; i < 128; i++) a2[i] = 0;
	a2[110] = 0x01;
}
/* a snapshot as the writer builds it, sealed */
static void snap(u8 *b, u8 banks, const u8 *a0, const u8 *a2)
{
	memset(b, 0, SFPE_BIN_LEN);
	memcpy(b, "SFPS", 4);
	b[4] = 1; b[5] = banks; b[6] = 0x01; b[7] = 0x80;
	if (banks & 1) memcpy(b + 8, a0, 256);
	if (banks & 2) memcpy(b + 264, a2, 128);
	put32(b + 392, sfpe_crc32(b, 392));
}
static void reseal(u8 *b) { put32(b + 392, sfpe_crc32(b, 392)); }

/* THE FORMAT VECTOR (banks 3, pages() above) — the same text is in omci-utils-ng src/sfp_i2c/test/img_test.c */
static const char VECTOR[] =
	"U0ZQUwEDAYADBBEYHyYtNDtCSVBXXmVsc3qBiI+WnaSrsrnAx87V3OPq8fj/Bg0UGyIpMDc+RUxTWmFob3Z9hIuSmaCnrrUeQEVKT1RZXmNo"
	"bXJ3fIGGi5CVmp+kqa6zuL3Cx8zR1tU6Ozg5Pj88PTIzMDE2NzQ1KisoKS4vLC0iIyAhJickJdrb2Nne39zd0tPQ0dbX1NXKy8jJzs/MzcLD"
	"wMHGx8TF+vv4+f7//P3y8/Dx9vf09err6Onu7+zt4uPg4ebn5OWam5iZnp+cnZKTkJGWl5SViouIiY6PjI2Cg4CBhoeEhbq7uLm+v7y9srOw"
	"sba3tLWqq6iprq+sraKjoKGmp6SlAQQHCg0QExYZHB8iJSgrLjE0Nzo9QENGSUxPUlVYW15hZGdqbXBzdnl8f4KFiIuOkZSXmp2go6aprK+y"
	"tbi7vsHEx8rN0NPW2dzf4uXo6+7x9Pf6/QADBgkMDxIVGBuyAAAAAAAAAAAAAAAAAAABAAAAAAAAAAAAAAAAAAAAAACyynpe";	/* checked with Python's base64 + zlib.crc32 */

/* an environment copy: entries packed "name=value\0", terminator, the rest 0x00 (U-Boot pads with 0), sealed */
struct env { u8 c[SFPE_COPY_SIZE]; u32 hdr, at; };
static void env_init(struct env *e, u32 hdr) { memset(e->c, 0, sizeof e->c); e->hdr = hdr; e->at = hdr; }
static void env_add(struct env *e, const char *kv) { u32 n = (u32)strlen(kv) + 1; memcpy(e->c + e->at, kv, n); e->at += n; }
static void env_seal(struct env *e, u8 flag)
{
	if (e->hdr == 5) e->c[4] = flag;
	put32(e->c, sfpe_crc32(e->c + e->hdr, SFPE_COPY_SIZE - e->hdr));
}
static char g_kv[1024];
static const char *snapvar(const char *val) { snprintf(g_kv, sizeof g_kv, "%s=%s", SFPE_VAR, val); return g_kv; }

static struct env E0, E1;
static u8 OUT[SFPE_BIN_LEN];

static void two(const char *v0, const char *v1, u8 f0, u8 f1, const char *other)
{
	env_init(&E0, 5); env_init(&E1, 5);
	env_add(&E0, "bootdelay=1"); env_add(&E1, "bootdelay=1");
	if (other) env_add(&E1, other);
	if (v0) env_add(&E0, snapvar(v0));
	if (v1) env_add(&E1, snapvar(v1));
	env_seal(&E0, f0); env_seal(&E1, f1);
}

static int load2(void) { return sfpe_load(2, E0.c, E1.c, OUT); }

static void t_crc(void)
{
	CHECK(sfpe_crc32((const u8 *)"123456789", 9) == 0xCBF43926u, "crc32(\"123456789\") = %08x", sfpe_crc32((const u8 *)"123456789", 9));
	CHECK(sfpe_crc32((const u8 *)"", 0) == 0, "crc32 of nothing");
	CHECK(sfpe_copies(0x80000) == 2 && sfpe_copies(0x50000) == 2 && sfpe_copies(0x4ffff) == 1 && sfpe_copies(0x10000) == 1 &&
	      sfpe_copies(0xffff) == 0, "copies by partition size");
}

static void t_vector(void)
{
	u8 a0[256], a2[128], b[SFPE_BIN_LEN];
	char s[SFPE_B64_LEN + 1];

	pages(a0, a2);
	snap(b, 3, a0, a2);
	enc(b, SFPE_BIN_LEN, s);
	CHECK(strlen(s) == SFPE_B64_LEN && !strcmp(s, VECTOR), "the format vector: built %s", s);
	CHECK(sfpe_decode(VECTOR, SFPE_B64_LEN, OUT) == 0 && !memcmp(OUT, b, SFPE_BIN_LEN) && sfpe_check(OUT) == 0,
	      "the format vector decodes to the pages and passes every check");
}

static void t_select(void)
{
	/* the snapshot in the copy U-Boot boots; a different variable in the other */
	two(VECTOR, NULL, 1, 0, "x=1");
	CHECK(load2() == 0, "flags (1,0): copy 0 holds it");
	two(NULL, VECTOR, 0, 1, NULL);
	CHECK(load2() == 0, "flags (0,1): copy 1 holds it");
	two(VECTOR, NULL, 0, 1, NULL);
	CHECK(load2() == -SFPE_ABSENT, "flags (0,1): copy 0's snapshot is not the one U-Boot boots");
	two(NULL, VECTOR, 1, 0, NULL);
	CHECK(load2() == -SFPE_ABSENT, "flags (1,0): copy 1's snapshot is not the one U-Boot boots");
	/* one CRC bad -> the other copy, whatever the flags */
	two(VECTOR, NULL, 0, 1, NULL);
	E1.c[100] ^= 1;
	CHECK(sfpe_select(2, E0.c, E1.c) == 0 && load2() == 0, "copy 1's CRC bad: copy 0");
	two(NULL, VECTOR, 1, 0, NULL);
	E0.c[0] ^= 0x80;
	CHECK(sfpe_select(2, E0.c, E1.c) == 1 && load2() == 0, "copy 0's CRC bad: copy 1");
	E1.c[2] ^= 1;
	CHECK(sfpe_select(2, E0.c, E1.c) == -SFPE_NO_ENV && load2() == -SFPE_NO_ENV, "both CRCs bad: nothing");
	/* non-canonical flags: U-Boot -> copy 1; fw_env -> copy 0 for equal flags or a 0xFF in copy 0 */
	two(VECTOR, VECTOR, 1, 1, "x=1");
	CHECK(sfpe_select(2, E0.c, E1.c) == -SFPE_DISAGREE && load2() == -SFPE_DISAGREE, "(1,1), data differ: refused");
	two(VECTOR, VECTOR, 0, 0, "x=1");
	CHECK(load2() == -SFPE_DISAGREE, "(0,0), data differ: refused");
	two(VECTOR, VECTOR, 0xFF, 0, "x=1");
	CHECK(load2() == -SFPE_DISAGREE, "(0xFF,0), data differ: refused");
	two(VECTOR, VECTOR, 0, 0xFF, "x=1");
	CHECK(sfpe_select(2, E0.c, E1.c) == 1 && load2() == 0, "(0,0xFF): both rules copy 1");
	env_init(&E0, 5); env_add(&E0, "bootdelay=1"); env_add(&E0, snapvar(VECTOR));
	memcpy(E1.c, E0.c, sizeof E0.c);
	env_seal(&E0, 1); env_seal(&E1, 1);
	CHECK(sfpe_select(2, E0.c, E1.c) == 1 && load2() == 0, "(1,1), the same data: read");
	/* one copy (a 64 KiB partition): 4-byte header, no flag */
	env_init(&E0, 4); env_add(&E0, "a=b"); env_add(&E0, snapvar(VECTOR)); env_seal(&E0, 0);
	CHECK(sfpe_load(1, E0.c, NULL, OUT) == 0, "one copy: read");
	E0.c[3] ^= 1;
	CHECK(sfpe_load(1, E0.c, NULL, OUT) == -SFPE_NO_ENV, "one copy, CRC bad: nothing");
	CHECK(sfpe_load(0, E0.c, NULL, OUT) == -SFPE_NO_ENV && sfpe_load(3, E0.c, E1.c, OUT) == -SFPE_NO_ENV, "no / three copies");
}

static void t_var(void)
{
	char v[SFPE_B64_LEN + 8];
	u32 vl;

	two(NULL, NULL, 1, 0, NULL);
	CHECK(load2() == -SFPE_ABSENT, "absent");
	env_init(&E0, 5);
	env_add(&E0, "sfp_snapshot2=x"); env_add(&E0, "xsfp_snapshot=y"); env_add(&E0, "sfp_snapsho=z");
	CHECK(!sfpe_var(E0.c + 5, SFPE_COPY_SIZE - 5, SFPE_VAR, &vl), "look-alike names are not it");
	env_add(&E0, snapvar(VECTOR));
	CHECK(sfpe_var(E0.c + 5, SFPE_COPY_SIZE - 5, SFPE_VAR, &vl) && vl == SFPE_B64_LEN, "found after the look-alikes");
	env_add(&E0, "sfp_snapshot=second");
	CHECK(sfpe_var(E0.c + 5, SFPE_COPY_SIZE - 5, SFPE_VAR, &vl) && vl == SFPE_B64_LEN, "the first entry wins");
	/* an area without a NUL: nothing after the unterminated entry, nothing read past the end */
	{
		static u8 area[64];
		memset(area, 'a', sizeof area);
		memcpy(area, "k=v", 4);
		CHECK(!sfpe_var(area, sizeof area, SFPE_VAR, &vl), "an unterminated area");
		memcpy(area + 4, "sfp_snapshot=QUJD", 17);
		CHECK(!sfpe_var(area, 4 + 17, SFPE_VAR, &vl), "a value running to the end of the area is not an entry");
	}
	/* the value: truncated, overlong, padded, a stray character */
	memcpy(v, VECTOR, SFPE_B64_LEN); v[SFPE_B64_LEN - 1] = 0;
	two(v, NULL, 1, 0, NULL);
	CHECK(load2() == -SFPE_LENGTH, "truncated by one character");
	memcpy(v, VECTOR, 400); v[400] = 0;
	two(v, NULL, 1, 0, NULL);
	CHECK(load2() == -SFPE_LENGTH, "truncated to 400");
	memcpy(v, VECTOR, SFPE_B64_LEN); memcpy(v + SFPE_B64_LEN, "AAAA", 5);
	two(v, NULL, 1, 0, NULL);
	CHECK(load2() == -SFPE_LENGTH, "overlong");
	memcpy(v, VECTOR, SFPE_B64_LEN + 1); v[SFPE_B64_LEN - 1] = '=';
	two(v, NULL, 1, 0, NULL);
	CHECK(load2() == -SFPE_ALPHABET, "padding");
	memcpy(v, VECTOR, SFPE_B64_LEN + 1); v[7] = '-';
	two(v, NULL, 1, 0, NULL);
	CHECK(load2() == -SFPE_ALPHABET, "a character outside the alphabet");
	two("", NULL, 1, 0, NULL);
	CHECK(load2() == -SFPE_LENGTH, "empty");
}

static int chk(u8 *b) { return sfpe_check(b); }
static void t_check(void)
{
	u8 a0[256], a2[128], b[SFPE_BIN_LEN], z[256];

	memset(z, 0, sizeof z);
	pages(a0, a2);
	snap(b, 3, a0, a2); CHECK(chk(b) == 0, "both banks");
	snap(b, 1, a0, a2); CHECK(chk(b) == 0, "A0h only");
	snap(b, 2, a0, a2); CHECK(chk(b) == 0, "A2h only");
	snap(b, 3, a0, a2); b[0] = 'X'; reseal(b); CHECK(chk(b) == -SFPE_MAGIC, "magic");
	snap(b, 3, a0, a2); b[4] = 2; reseal(b); CHECK(chk(b) == -SFPE_VERSION_BAD, "version");
	snap(b, 3, a0, a2); b[7] = 0x7F; reseal(b); CHECK(chk(b) == -SFPE_PAYLOAD_BAD, "payload");
	snap(b, 3, a0, a2); b[100] ^= 4; CHECK(chk(b) == -SFPE_CRC, "a flipped bit in A0h");
	snap(b, 3, a0, a2); b[395] ^= 1; CHECK(chk(b) == -SFPE_CRC, "a flipped bit in the CRC");
	snap(b, 0, a0, a2); CHECK(chk(b) == -SFPE_BANKS, "no bank");
	snap(b, 7, a0, a2); CHECK(chk(b) == -SFPE_BANKS, "an unknown bank bit");
	snap(b, 3, a0, a2); b[8 + 63] ^= 1; reseal(b); CHECK(chk(b) == -SFPE_A0, "A0h CC_BASE");
	snap(b, 3, a0, a2); b[8 + 95] ^= 1; reseal(b); CHECK(chk(b) == -SFPE_A0, "A0h CC_EXT");
	memcpy(z, a0, 256); z[0] = 0; z[63] = sum(z, 63);
	snap(b, 3, z, a2); CHECK(chk(b) == -SFPE_A0, "A0h without an identifier (0x00)");
	z[0] = 0xFF; z[63] = sum(z, 63);
	snap(b, 3, z, a2); CHECK(chk(b) == -SFPE_A0, "A0h without an identifier (0xFF)");
	memset(z, 0, sizeof z);
	snap(b, 3, z, a2); CHECK(chk(b) == -SFPE_A0, "a blank A0h");
	snap(b, 3, a0, a2); b[264 + 95] ^= 1; reseal(b); CHECK(chk(b) == -SFPE_A2, "A2h CC_DMI");
	/* the not-ready block: 110 bit 0 set, every other byte of 96..127 zero */
	{
		static const u32 at[] = { 96, 100, 105, 106, 111, 112, 113, 114, 116, 117, 118, 123, 126, 127 };
		u32 k;
		for (k = 0; k < sizeof at / sizeof at[0]; k++) {
			snap(b, 3, a0, a2); b[264 + at[k]] = 0x80; reseal(b);
			CHECK(chk(b) == -SFPE_NOT_READY, "A2h byte %u set", at[k]);
		}
		snap(b, 3, a0, a2); b[264 + 110] = 0x00; reseal(b); CHECK(chk(b) == -SFPE_NOT_READY, "A2h 110 bit 0 clear (ready)");
		snap(b, 3, a0, a2); b[264 + 110] = 0x03; reseal(b); CHECK(chk(b) == -SFPE_NOT_READY, "A2h 110 with RX_LOS set");
	}
	snap(b, 2, a0, a2); b[8 + 20] = 'H'; reseal(b); CHECK(chk(b) == -SFPE_NOT_READY, "A0h not served but holds a byte");
	snap(b, 1, a0, a2); b[264 + 3] = 1; reseal(b); CHECK(chk(b) == -SFPE_NOT_READY, "A2h not served but holds a byte");
}

/* the census rule: served only where the snapshot says served AND this init's census found the address free */
static void t_serve(void)
{
	unsigned char v[2];
	u8 banks, got, want;
	int a, b;

	for (banks = 0; banks < 4; banks++)
		for (a = 0; a < 3; a++)
			for (b = 0; b < 3; b++) {
				v[0] = (unsigned char)a; v[1] = (unsigned char)b;
				got = sfpe_serve(banks, v, V_FREE);
				want = (u8)(((banks & 1) && a == V_FREE ? 1 : 0) | ((banks & 2) && b == V_FREE ? 2 : 0));
				CHECK(got == want, "banks %u census (%d,%d): served %u, want %u", banks, a, b, got, want);
				CHECK(!((got & 1) && a != V_FREE) && !((got & 2) && b != V_FREE), "an address not free answered");
			}
}

/* a real partition dump: the copy U-Boot boots holds U-Boot's own variables and (never written there) no snapshot */
static void t_dump(const char *path)
{
	static u8 part[0x80000];
	FILE *f;
	size_t n;
	u32 vl;
	int sel;

	if (!path) {
		printf("dump: not given (pass a 512 KiB uboot_env dump to check the reader on one)\n");
		return;
	}
	f = fopen(path, "rb");
	n = f ? fread(part, 1, sizeof part, f) : 0;
	if (f) fclose(f);
	CHECK(n == sizeof part, "the dump %s is not 512 KiB (%zu bytes read)", path, n);
	if (n != sizeof part) return;
	sel = sfpe_select(sfpe_copies(n), part, part + SFPE_COPY1_OFF);
	CHECK(sel == 0 || sel == 1, "the dump: no copy selected (%d)", sel);
	if (sel < 0) return;
	CHECK(sfpe_var(part + sel * SFPE_COPY1_OFF + 5, SFPE_COPY_SIZE - 5, "bootcmd", &vl) != NULL &&
	      sfpe_var(part + sel * SFPE_COPY1_OFF + 5, SFPE_COPY_SIZE - 5, "goi_config", &vl) != NULL, "the dump: bootcmd / goi_config");
	CHECK(sfpe_load(2, part, part + SFPE_COPY1_OFF, OUT) == -SFPE_ABSENT, "the dump holds no snapshot");
	printf("dump: copy %d selected (flags %u, %u)\n", sel, part[4], part[SFPE_COPY1_OFF + 4]);
}

int main(int argc, char **argv)
{
	t_crc();
	t_vector();
	t_select();
	t_var();
	t_check();
	t_serve();
	t_dump(argc > 1 ? argv[1] : NULL);
	printf("%d checks, %d failed\n", g_n, g_fail);
	return g_fail ? 1 : 0;
}
