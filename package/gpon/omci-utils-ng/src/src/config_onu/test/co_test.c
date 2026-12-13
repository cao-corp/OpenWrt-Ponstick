/* SPDX-License-Identifier: GPL-2.0-only */
/* co_test.c — unit tests for config_onu's PURE tier (co_pure, co_inflate, co_goi). Built twice by tool.mk:
 *   host x86_64 with ASan+UBSan (-DRT_HOST_TEST) and static MIPS under qemu-mips-static (the target ISA + BE).
 * usage: co_test <vectors dir from gen_vectors.py> [<env dump> ...]
 * The env dumps (device_backup/, read-only) are the POSITIVE CONTROL on real data: each unit's goi_config must
 * parse. Values are never printed or copied; only verdicts and structure are.
 */
#include "co_pure.h"
#include "../../common/omng_cmdline.h"
#include "../common/omng_env.h"
#include "co_goi.h"
#include "co_inflate.h"
#include "uenv/uenv.h"
#include "str/str.h"
#include "ucf/ucf.h"
#include "../../common/omng_mac_home.h"
#include <stdlib.h>
#include "arena/arena.h"
#include "io/io.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#ifdef HOST_TEST
#include <stdio.h>
#define OUT(...) printf(__VA_ARGS__)
#else
#define OUT(...) dprintf(1, __VA_ARGS__)
#endif

static int g_pass, g_fail;
#define CHECK(cond, ...)                                                                                         \
	do {                                                                                                     \
		if (cond) g_pass++;                                                                              \
		else {                                                                                           \
			g_fail++;                                                                                \
			OUT("FAIL %s:%d: ", __FILE__, __LINE__);                                                 \
			OUT(__VA_ARGS__);                                                                        \
			OUT("\n");                                                                               \
		}                                                                                                \
	} while (0)

static long slurp(const char *path, void *buf, size_t cap)
{
#ifdef HOST_TEST
	FILE *f = fopen(path, "rb");
	if (!f) return -2;
	size_t n = fread(buf, 1, cap, f);
	int more = fgetc(f) != EOF;
	fclose(f);
	return more ? -27 : (long)n;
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

/* ============================================================================================ co_pure */
static void test_pure(void)
{
	char b[256];
	strlcpy(b, " \t\r\n abc \r\n", sizeof b);
	co_trim(b);
	CHECK(str_eq(b, "abc"), "trim");
	strlcpy(b, "\n\n", sizeof b);
	co_trim(b);
	CHECK(str_eq(b, ""), "trim all");
	strlcpy(b, "ac:9a:96:0f", sizeof b);
	co_upper(b);
	CHECK(str_eq(b, "AC:9A:96:0F"), "upper");
	CHECK(co_digits("15") && !co_digits("") && !co_digits("5 ") && !co_digits("-1") && !co_digits("5;x"), "digits");

	static const struct { const char *s; int v; } at[] = {
		{ "0", 0 }, { "  42", 42 }, { "-1", -1 }, { "+7x", 7 }, { "5 ", 5 }, { "abc", 0 }, { "", 0 },
		{ "2147483647", 2147483647 }, { "2147483648", 2147483647 }, { "99999999999", 2147483647 },
		{ "-2147483648", -2147483647 - 1 }, { "-99999999999", -2147483647 - 1 }, { "\n\t 12", 12 },
	};
	for (u32 i = 0; i < ARRAY_LEN(at); i++) CHECK(co_atoi(at[i].s) == at[i].v, "atoi(%s) = %d", at[i].s, co_atoi(at[i].s));

	/* hex_to_ascii exactly as stock (strtol on character pairs) */
	static const struct { const char *in, *out; } hx[] = {
		{ "48575443", "HWTC" }, { "4142434", "ABC\x04" }, { "0x41 0x42", "" }, { "", "" }, { "4g41", "\x04" "A" },
		{ " 541", "\x05" "A" }, { "-141", "\xff" "A" }, { "3030303030", "00000" }, { "00ff", "" },
	};
	for (u32 i = 0; i < ARRAY_LEN(hx); i++) {
		co_hex_to_ascii(hx[i].in, b, sizeof b);
		CHECK(str_eq(b, hx[i].out), "hex_to_ascii(%s)", hx[i].in);
	}
	co_hex_to_ascii("414243", b, 3);
	CHECK(str_eq(b, "AB"), "hex_to_ascii bounded");

	/* nPassword: both forms, every byte (the vectors: test_ploam). The vendor default is recognised by DECODING it
	 * (CLAUDE.md), here as a positive control */
	{
		u8 pw[CO_PLOAM_LEN];
		u32 n;
		CHECK(co_npassword_bytes("0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30", pw, &n) == CO_NPW_TOKENS && n == 10 &&
		      co_ploam_notation(pw, b, sizeof b) == 0 && str_eq(b, "0000000000"), "npassword: the vendor default decodes to 0000000000");
	}

	CHECK(co_cut_atoi("errorcode=0 pin=5 \n", '=', 3) == 5, "cut pin");
	CHECK(co_cut_atoi("errorcode=0 pin=-1 \nerrorcode=0 pin=7", '=', 3) == -1, "cut first line");
	CHECK(co_cut_atoi("12 no delimiter", '=', 3) == 12, "cut: a line without the delimiter is printed whole");
	CHECK(co_cut_atoi("errorcode=-1 ", '=', 3) == 0, "cut: missing field");
	CHECK(co_cut_atoi("", '=', 3) == 0, "cut empty");
	/*@ TASKS #666 / #672 (W975): the OMCC coherence check — the ONE list omcid reads too */
	{
		char w[160];
		static const char *const ok[] = { "", " ", "128", "129", "134", "150", "160", " 164 ", "176", "180" };
		static const char *const bad[] = { "127", "135", "149", "151", "165", "175", "181", "0x80", "128a", "-1", "99999" };
		for (u32 i = 0; i < ARRAY_LEN(ok); i++)
			CHECK(co_omcc_check(ok[i], w, sizeof w) == 0 && !w[0], "omcc '%s' coherent", ok[i]);
		for (u32 i = 0; i < ARRAY_LEN(bad); i++)
			CHECK(co_omcc_check(bad[i], w, sizeof w) == -1 && w[0], "omcc '%s' refused", bad[i]);
		CHECK(co_omcc_known(0xA4u) && !co_omcc_known(0xA5u) && !co_omcc_known(0x180u), "omcc known list");
	}

	static const char mtd_sbx[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\n"
				      "mtd1: 00080000 00010000 \"uboot_env\"\nmtd2: 00740000 00010000 \"image0\"\n"
				      "mtd3: 00800000 00010000 \"linux\"\n";
	static const char mtd_b1[] = "mtd2: 00740000 00010000 \"linux\"\nmtd5: 00800000 00010000 \"image1\"\n";
	static const char mtd_none[] = "mtd2: 00740000 00010000 \"linux\"\nmtd3: 00800000 00010000 \"rootfs\"\n";
	static const char mtd_short[] = "x image\nmtd12: 00800000 00010000 \"image1\"\n";   /* char 31 = 'e' */
	CHECK(co_mtd_slot_char(mtd_sbx, sizeof mtd_sbx - 1) == '0', "mtd slot 0");
	CHECK(co_mtd_slot_char(mtd_b1, sizeof mtd_b1 - 1) == '1', "mtd slot 1");
	CHECK(co_mtd_slot_char(mtd_none, sizeof mtd_none - 1) == 0, "mtd none");
	CHECK(co_mtd_slot_char(mtd_short, sizeof mtd_short - 1) == 'e', "mtd: a short line is skipped; a two-digit mtdN shifts column 31");
	CHECK(mtd_name_of(mtd_sbx, sizeof mtd_sbx - 1, 1, b, sizeof b) && str_eq(b, "uboot_env"), "mtd name");
	CHECK(!mtd_name_of(mtd_sbx, sizeof mtd_sbx - 1, 7, b, sizeof b), "mtd name absent");

	/* the LOS line's state from its sysfs attributes (kernel 6.18 gpiolib-sysfs.c: "out\n"/"in\n", "%zd\n", "%d\n") */ /*@ W812 */
	CHECK(co_gpio_driven_low("out\n", "0\n", "0\n"), "gpio out 0 = low");
	CHECK(co_gpio_driven_low("out", "0", NULL), "gpio out 0, no newline, no active_low = low");
	CHECK(co_gpio_driven_low("out\n", "0\n", ""), "gpio active_low unread = 0");
	CHECK(!co_gpio_driven_low("out\n", "1\n", "0\n"), "gpio out 1 = not low");
	CHECK(!co_gpio_driven_low("in\n", "0\n", "0\n"), "gpio in 0 = not driven (an input reading low, e.g. mod_onu's los line)");
	CHECK(!co_gpio_driven_low("out\n", "0\n", "1\n"), "gpio active_low 1, value 0 = physically high");
	CHECK(co_gpio_driven_low("out\n", "1\n", "1\n"), "gpio active_low 1, value 1 = physically low");
	CHECK(!co_gpio_driven_low(NULL, "0\n", NULL), "gpio no direction (not exported) = not low");
	CHECK(!co_gpio_driven_low("out\n", NULL, NULL), "gpio no value = not low");
	CHECK(!co_gpio_driven_low("outx\n", "0\n", NULL), "gpio unknown direction word");
	CHECK(!co_gpio_driven_low("out\n\n", "0\n", NULL), "gpio two newlines");
	CHECK(!co_gpio_driven_low("out\n", "00\n", NULL), "gpio value 00");
	CHECK(!co_gpio_driven_low("out\n", "-1\n", NULL), "gpio value -1 (a read error printed by value_show)");
	CHECK(!co_gpio_driven_low("out\n", "0\n", "2\n"), "gpio active_low 2");
	CHECK(!co_gpio_driven_low("lo\n", "0\n", NULL), "gpio 'lo' is no direction");

	/*@ (W1218: the `uci show` text parser these lines tested had no user — config_onu reads UCI through lib/ucf, whose
	 * quoting, lists and absent options tests/lib_test.c and uci_cache_co.c test) */
	/*@ (TASKS #620: the omcid start record and its line format retired with config_onu's omcid restart — omcid compares
	 * with what it APPLIED itself, omcid_reload.c) */

	/* the LCT address in the env's form (co_lct_ip4 / co_lct_addr) */ /*@ TASKS #418 */
	{
		static const struct { const char *ip, *nm, *addr, *mask; bool ok; } la[] = {
			{ "192.168.1.5", "255.255.255.0", "192.168.1.5", "255.255.255.0", true },     /* LuCI's plain form */
			{ "192.168.1.5", "", "192.168.1.5", "", true },                               /* no netmask option */
			{ "192.168.1.5", "255.255.255.0x", "192.168.1.5", "", true },                 /* a bad netmask is never written */
			{ "192.168.001.005", "255.255.0.0", "192.168.1.5", "255.255.0.0", true },     /* canonical decimal */
			{ "10.1.2.3/8", "255.255.255.0", "10.1.2.3", "255.0.0.0", true },             /* CIDR: the prefix wins */
			{ "10.1.2.3/24 172.16.0.1/12", "", "10.1.2.3", "255.255.255.0", true },       /* a list: the FIRST entry */
			{ " 10.1.2.3/255.255.0.0", "", "10.1.2.3", "255.255.0.0", true },             /* ipmask4 form */
			{ "10.1.2.3/0", "", "10.1.2.3", "0.0.0.0", true },
			{ "10.1.2.3/32", "", "10.1.2.3", "255.255.255.255", true },
			{ "10.1.2.3/33", "", "", "", false },
			{ "10.1.2.3/", "", "", "", false },
			{ "10.1.2.3/2x", "", "", "", false },
			{ "192.168.1.255", "", "", "", false },                                       /* lct.sh: each field < 255 */
			{ "192.168.1", "", "", "", false },
			{ "192.168.1.5.6", "", "", "", false },
			{ "192.168.1.1000", "", "", "", false },
			{ "192.168..5", "", "", "", false },
			{ "fe80::1", "", "", "", false },
			{ "", "255.255.255.0", "", "", false },
			{ "1.2.3.4';true;'", "", "", "", false },
		};
		char ad[16], mk[16];
		for (u32 i = 0; i < ARRAY_LEN(la); i++) {
			bool ok = co_lct_addr(la[i].ip, la[i].nm, ad, sizeof ad, mk, sizeof mk);
			CHECK(ok == la[i].ok && str_eq(ad, la[i].addr) && str_eq(mk, la[i].mask), "lct_addr(%s, %s) = %d %s %s",
			      la[i].ip, la[i].nm, ok, ad, mk);
		}
		CHECK(co_lct_ip4("255.255.255.255", 15, 256, ad, sizeof ad) && str_eq(ad, "255.255.255.255"), "lct_ip4 mask limit 256");
		CHECK(!co_lct_ip4("255.255.255.255", 15, 255, ad, sizeof ad) && !ad[0], "lct_ip4 address limit 255");
		CHECK(!co_lct_ip4("1.2.3.4", 7, 255, ad, 7), "lct_ip4 never cut to cap");
	}

	/* THE LCT GATEWAY RULE (co_lct_gw) — a usable host of one of the LCT's subnets, or no gateway */ /*@ W861 */
	{
		static const struct { const char *ip, *nm, *gw; int want; const char *out; } gv[] = {
			{ "192.168.1.10", "255.255.255.0", "192.168.2.0", CO_GW_OUTSIDE, "" },        /* stock's env default */
			{ "192.168.1.10", "255.255.0.0", "192.168.2.0", CO_GW_OK, "192.168.2.0" },    /* the same, inside a /16 */
			{ "192.168.2.10", "255.255.255.0", "192.168.2.0", CO_GW_NETWORK, "" },
			{ "192.168.1.1", "255.255.255.0", "192.168.1.255", CO_GW_BROADCAST, "" },
			{ "192.168.1.1", "255.255.255.0", "192.168.1.254", CO_GW_OK, "192.168.1.254" },
			{ "192.168.1.1", "255.255.255.0", "192.168.001.002", CO_GW_OK, "192.168.1.2" },/* canonical decimal */
			{ "192.168.1.1", "255.255.255.0", "192.168.1.1", CO_GW_SELF, "" },
			{ "192.168.1.1", "255.255.255.0", "0.0.0.0", CO_GW_ZERO, "" },
			{ "192.168.1.1", "255.255.255.0", "", CO_GW_ABSENT, "" },
			{ "192.168.1.1", "255.255.255.0", "router", CO_GW_NOT_IPV4, "" },
			{ "192.168.1.1", "255.255.255.0", "192.168.1.256", CO_GW_NOT_IPV4, "" },
			{ "192.168.1.1", "255.255.255.0", "fe80::1", CO_GW_NOT_IPV4, "" },
			{ "", "255.255.255.0", "192.168.1.254", CO_GW_NO_ADDRESS, "" },
			{ "300.1.1.1", "255.255.255.0", "192.168.1.254", CO_GW_NO_ADDRESS, "" },
			{ "192.168.1.1", "", "192.168.1.254", CO_GW_OUTSIDE, "" },                    /* no netmask: netifd's /32 */
			{ "192.168.1.1", "255.255.255.0x", "192.168.1.254", CO_GW_OUTSIDE, "" },      /* a bad one: /32 too */
			{ "192.168.1.1", "255.255.0.255", "192.168.3.4", CO_GW_OK, "192.168.3.4" },   /* netifd: the LEADING ones (/16) */
			{ "10.1.2.3/8", "255.255.255.0", "10.200.0.1", CO_GW_OK, "10.200.0.1" },      /* CIDR: the prefix wins */
			{ "10.0.0.1/8", "", "10.0.255.1", CO_GW_OK, "10.0.255.1" },                   /* a 255 field may be a host */
			{ "10.0.0.1/8", "", "10.255.255.255", CO_GW_BROADCAST, "" },
			{ "192.168.8.1/16 10.1.1.1/8", "", "10.2.3.4", CO_GW_OK, "10.2.3.4" },        /* EVERY entry counts */
			{ "192.168.8.1/16 10.1.1.1/8", "", "10.0.0.0", CO_GW_NETWORK, "" },
			{ "10.0.0.1/24 10.0.0.2/24", "", "10.0.0.1", CO_GW_SELF, "" },                /* local in ANY entry */
			{ "10.0.0.1/31", "", "10.0.0.0", CO_GW_OK, "10.0.0.0" },                      /* /31: no network address */
			{ "10.0.0.1/32", "", "10.0.0.2", CO_GW_OUTSIDE, "" },
			{ "10.0.0.1/30", "", "10.0.0.3", CO_GW_BROADCAST, "" },
			{ "10.0.0.1/30", "", "10.0.0.2", CO_GW_OK, "10.0.0.2" },
			{ "10.1.2.3/0", "", "8.8.8.8", CO_GW_OK, "8.8.8.8" },
		};
		char o[16];
		for (u32 i = 0; i < ARRAY_LEN(gv); i++) {
			int r = co_lct_gw(gv[i].ip, gv[i].nm, gv[i].gw, o, sizeof o);
			CHECK(r == gv[i].want && str_eq(o, gv[i].out), "lct_gw(%s, %s, %s) = %d \"%s\" (want %d)", gv[i].ip, gv[i].nm,
			      gv[i].gw, r, o, gv[i].want);
		}
		CHECK(co_lct_gw("192.168.1.1", "255.255.255.0", "192.168.1.254", o, 12) == CO_GW_NOT_IPV4 && !o[0],
		      "lct_gw never cut to cap");
		CHECK(co_lct_gw(NULL, NULL, "192.168.1.254", o, sizeof o) == CO_GW_NO_ADDRESS, "lct_gw NULL address");
		CHECK(!co_lct_gw_why(CO_GW_OK)[0] && strstr(co_lct_gw_why(CO_GW_NETWORK), "network address") &&
		      strstr(co_lct_gw_why(CO_GW_OUTSIDE), "outside"), "lct_gw reasons");
	}

	bool dl;                                       /*@ r626 D4: omng_env.h's rule with config_onu's policy */
	CHECK(omng_exe_is("/usr/sbin/omng", OMNG_PROGRAM_PATH, false, &dl), "installed exe");
	/* the old per-tool path: on the unit it is a symlink, so /proc/self/exe never reads it — a file there is a COPY */
	CHECK(!omng_exe_is("/opt/lantiq/bin/config_onu", OMNG_PROGRAM_PATH, false, &dl) && !omng_exe_is("/tmp/omng", OMNG_PROGRAM_PATH, false, &dl) &&
	      !omng_exe_is("/usr/sbin/omng.new", OMNG_PROGRAM_PATH, false, &dl) && !omng_exe_is("", OMNG_PROGRAM_PATH, false, &dl) && !omng_exe_is("/cfg/ng/omng", OMNG_PROGRAM_PATH, false, &dl),
	      "not the installed exe");
	/*@ W487 F2: a suffix match accepted an install-tree copy anywhere; exact path only */
	CHECK(!omng_exe_is("/tmp/pkg/usr/sbin/omng", OMNG_PROGRAM_PATH, false, &dl) && !omng_exe_is("/overlay/upper/usr/sbin/omng", OMNG_PROGRAM_PATH, false, &dl) &&
	      !omng_exe_is("/rom/usr/sbin/omng", OMNG_PROGRAM_PATH, false, &dl) && !omng_exe_is("/usr/sbin/omng (deleted)", OMNG_PROGRAM_PATH, false, &dl) &&
	      !omng_exe_is("//usr/sbin/omng", OMNG_PROGRAM_PATH, false, &dl), "installed exe: exact path, no suffix match (W487 F2)");
	CHECK(co_is_number("12", 2) && co_is_number("-0.5", 4) && co_is_number("0x1f", 4) && co_is_number("1e-3", 4) &&
	      co_is_number(".5", 2) && co_is_number("5.", 2), "numbers");
	CHECK(!co_is_number("", 0) && !co_is_number("0x", 2) && !co_is_number("1e", 2) && !co_is_number("abc", 3) &&
	      !co_is_number("1.2.3", 5) && !co_is_number("-", 1), "not numbers");
}

/* ============================================================================================ inflate */
static u8 g_in[256 * 1024], g_exp[256 * 1024], g_out[256 * 1024];
static char g_txt[64 * 1024];

static void test_inflate(const char *dir)
{
	char path[512], line[256];
	snprintf(path, sizeof path, "%s/inflate/cases.txt", dir);
	long n = slurp(path, g_txt, sizeof g_txt - 1);
	CHECK(n > 0, "inflate manifest %s", path);
	if (n <= 0) return;
	g_txt[n] = 0;
	u32 cases = 0;
	size_t l;
	for (const char *p = co_next_line(g_txt, (size_t)n, NULL, &l); p; p = co_next_line(g_txt, (size_t)n, p, &l)) {
		if (!l || l >= sizeof line) continue;
		memcpy(line, p, l);
		line[l] = 0;
		char *kind = line, *name = strchr(kind, ' ');
		if (!name) continue;
		*name++ = 0;
		char *exp = strchr(name, ' ');
		if (!exp) continue;
		*exp++ = 0;
		snprintf(path, sizeof path, "%s/inflate/%s.in", dir, name);
		long in = slurp(path, g_in, sizeof g_in);
		snprintf(path, sizeof path, "%s/inflate/%s.out", dir, name);
		long ex = slurp(path, g_exp, sizeof g_exp);
		CHECK(in >= 0 && ex >= 0, "vector %s", name);
		if (in < 0 || ex < 0) continue;
		long r;
		if (str_eq(kind, "raw")) {
			u32 used = 0;
			r = co_inflate(g_in, (u32)in, &used, g_out, sizeof g_out);
			CHECK(r < 0 || used == (u32)in, "%s: consumed %u of %ld", name, used, in);
		} else {
			r = co_gunzip(g_in, (u32)in, g_out, sizeof g_out);
		}
		if (str_eq(exp, "ok"))
			CHECK(r == ex && !memcmp(g_out, g_exp, (size_t)ex), "%s: got %ld want %ld", name, r, ex);
		else
			CHECK(r < 0, "%s: must be refused, got %ld", name, r);
		/* bounded output: one byte too small must fail, never overrun */
		if (str_eq(exp, "ok") && ex > 0 && str_eq(kind, "gz"))
			CHECK(co_gunzip(g_in, (u32)in, g_out, (u32)ex - 1) == CO_INF_EOUTPUT, "%s: outcap-1", name);
		cases++;
	}
	/* every truncation of one member is refused and never reads past the input (ASan watches the host run) */
	snprintf(path, sizeof path, "%s/inflate/tar_gzall.in", dir);
	long in = slurp(path, g_in, sizeof g_in);
	if (in > 0) {
		u32 refused = 0;
		for (long k = 0; k < in; k++) {
			static u8 cut[64 * 1024];
			memcpy(cut, g_in, (size_t)k);
			refused += co_gunzip(cut, (u32)k, g_out, sizeof g_out) < 0;
		}
		CHECK(refused == (u32)in, "every truncation refused (%u/%ld)", refused, in);
	}
	OUT("inflate: %u vector cases\n", cases);
}

/* ============================================================================================ goi */
static struct co_goi g_cur, g_new;
static u8 g_arena[64 * 1024] __attribute__((aligned(8)));
static char g_v1[20000], g_v2[20000];

static void test_goi(const char *dir)
{
	char path[512], line[512], whyb[256];
	const char *allow[CO_GOI_MAX_MEMBERS];
	char abuf[1024];
	u32 nallow = co_goi_allowlist(NULL, 0, abuf, sizeof abuf, allow, CO_GOI_MAX_MEMBERS);
	CHECK(nallow == 5, "builtin allowlist");
	static const char conf[] = "# c\n etc/optic/goi_age \n/etc/config/goi_config\n\n";
	const char *al2[4];
	u32 n2 = co_goi_allowlist(conf, sizeof conf - 1, abuf, sizeof abuf, al2, 4);
	CHECK(n2 == 2 && str_eq(al2[0], "etc/optic/goi_age") && str_eq(al2[1], "etc/config/goi_config"), "allowlist parse");
	nallow = co_goi_allowlist(NULL, 0, abuf, sizeof abuf, allow, CO_GOI_MAX_MEMBERS);

	snprintf(path, sizeof path, "%s/goi/cases.txt", dir);
	long n = slurp(path, g_txt, sizeof g_txt - 1);
	CHECK(n > 0, "goi manifest");
	if (n <= 0) return;
	g_txt[n] = 0;
	u32 cases = 0;
	size_t l;
	for (const char *p = co_next_line(g_txt, (size_t)n, NULL, &l); p; p = co_next_line(g_txt, (size_t)n, p, &l)) {
		if (!l || l >= sizeof line) continue;
		memcpy(line, p, l);
		line[l] = 0;
		char *nw = line, *cur = strchr(nw, ' ');
		*cur++ = 0;
		char *exp = strchr(cur, ' ');
		*exp++ = 0;
		char *sub = strchr(exp, ' ');
		if (sub) *sub++ = 0;
		snprintf(path, sizeof path, "%s/goi/%s.txt", dir, nw);
		long a = slurp(path, g_v1, sizeof g_v1 - 1);
		CHECK(a > 0, "goi vector %s", nw);
		if (a <= 0) continue;
		g_v1[a] = 0;
		strbuf why;
		sb_init(&why, whyb, sizeof whyb);
		struct arena ar;
		arena_init(&ar, g_arena, sizeof g_arena);
		int r = co_goi_parse(&g_new, g_v1, allow, nallow, &ar, &why);
		if (!r && !str_eq(cur, "-")) {
			snprintf(path, sizeof path, "%s/goi/%s.txt", dir, cur);
			long b = slurp(path, g_v2, sizeof g_v2 - 1);
			g_v2[b > 0 ? b : 0] = 0;
			strbuf w2;
			char w2b[256];
			sb_init(&w2, w2b, sizeof w2b);
			int rc = co_goi_parse(&g_cur, g_v2, NULL, 0, &ar, &w2);
			CHECK(rc == 0, "current %s parses: %s", cur, w2b);
			if (!rc) r = co_goi_compare(&g_cur, &g_new, &ar, &why);
		}
		if (str_eq(exp, "ok")) CHECK(r == 0, "goi %s vs %s: must be accepted, refused: %s", nw, cur, whyb);
		else CHECK(r < 0 && sub && strstr(whyb, sub), "goi %s vs %s: must be refused with '%s', got r=%d '%s'", nw, cur,
			   sub ? sub : "", r, whyb);
		cases++;
	}
	OUT("goi: %u vector cases\n", cases);
}

/* positive control on REAL data: each unit's own goi_config parses; the value is never printed */
static u8 g_env[512 * 1024];
static char g_real[2][8192];

static void test_real(int argc, char **argv)
{
	int nreal = 0;
	for (int i = 2; i < argc && nreal < 2; i++) {
		long n = slurp(argv[i], g_env, sizeof g_env);
		if (n < 0x50000) { OUT("real: %s not readable (%ld) — skipped\n", argv[i], n); continue; }
		int cur = uenv_select(g_env, g_env + 0x40000, 0x10000, UENV_FLAG_BOOLEAN, NULL);
		CHECK(cur >= 0, "%s: env selects", argv[i]);
		if (cur < 0) continue;
		const char *v = uenv_get(g_env + (cur ? 0x40000 : 0) + 5, 0x10000 - 5, "goi_config");
		CHECK(v != NULL, "%s: has goi_config", argv[i]);
		if (!v) continue;
		strlcpy(g_real[nreal], v, sizeof g_real[0]);
		memset(g_env, 0, sizeof g_env);
		const char *allow[CO_GOI_MAX_MEMBERS];
		char abuf[512], whyb[256];
		u32 na = co_goi_allowlist(NULL, 0, abuf, sizeof abuf, allow, CO_GOI_MAX_MEMBERS);
		strbuf why;
		sb_init(&why, whyb, sizeof whyb);
		struct arena ar;
		arena_init(&ar, g_arena, sizeof g_arena);
		int r = co_goi_parse(&g_new, g_real[nreal], allow, na, &ar, &why);
		CHECK(r == 0, "real goi_config of %s parses: %s", argv[i], whyb);
		if (!r) OUT("real: %s goi_config OK: %u chars, gz %u B, tar %u B, %u members\n", argv[i],
			    (u32)strlen(g_real[nreal]), g_new.gzlen, g_new.tarlen, g_new.n);
		r = co_goi_parse(&g_cur, g_real[nreal], NULL, 0, &ar, &why);
		if (!r) CHECK(co_goi_compare(&g_cur, &g_new, &ar, &why) == 0, "real: self-compare");
		nreal++;
	}
	if (nreal == 2) {
		/* DATA-driven observation, printed not asserted as policy: the two units keep P0_0/P1_0 in different
		 * sections, so each one's key set refuses the other's calibration */
		const char *allow[CO_GOI_MAX_MEMBERS];
		char abuf[512], whyb[256];
		u32 na = co_goi_allowlist(NULL, 0, abuf, sizeof abuf, allow, CO_GOI_MAX_MEMBERS);
		strbuf why;
		sb_init(&why, whyb, sizeof whyb);
		struct arena ar;
		arena_init(&ar, g_arena, sizeof g_arena);
		co_goi_parse(&g_cur, g_real[0], NULL, 0, &ar, &why);
		co_goi_parse(&g_new, g_real[1], allow, na, &ar, &why);
		int r = co_goi_compare(&g_cur, &g_new, &ar, &why);
		OUT("real: cross-unit update %s -> %s: %s%s\n", argv[2], argv[3], r ? "REFUSED: " : "accepted", r ? whyb : "");
	}
	explicit_bzero(g_real, sizeof g_real);
}

#include "../common/omng_ident.h"
#include "../sfp_i2c/sfp_img.h"
/* the identity text grammar config_onu, omci_ngd and LuCI share, and the stored-EEPROM field
 * read config_onu's "is it already presented" test relies on (sfp_i2c's own codec). Synthetic values only. */ /*@ D17 */
static void test_ident(void)
{
	u8 b[24], img[SFP_IMG], back[SFP_IMG];
	char t[4 * 24 + 1];
	static char enc[SFP_ENC_MAX];

	CHECK(omng_ident_decode("SPGMAC", b, 20) == 6 && !memcmp(b, "SPGMAC\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 20),
	      "decode: SPGMAC -> 53 50 47 4d 41 43 + 14 x 00 (= omcid's own default bytes)");
	CHECK(omng_ident_decode("SPGA", b, 4) == 4 && !memcmp(b, "SPGA", 4), "decode: SPGA -> 53 50 47 41");
	CHECK(omng_ident_decode("MA5671A-G1\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0", b, 20) == 21 &&
	      !memcmp(b, "MA5671A-G1\0\0\0\0\0\0\0\0\0\0", 20), "decode: \\0 is a 0x00 byte, not the text 5c 30");
	CHECK(omng_ident_fits("MA5671A-G1\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0\\0", 20), "fits: trailing \\0 past the field");
	CHECK(!omng_ident_fits("ABCDE", 4) && omng_ident_fits("ABCD", 4) && omng_ident_fits("ABCD\\0", 4),
	      "fits: a fifth character does not fit a 4-byte field, a fifth \\0 does");
	CHECK(omng_ident_decode("A\\x42\\x5c0\\xZZ\\q", b, 20) == 10 && !memcmp(b, "AB\\0\\xZZ\\q", 10),
	      "decode: \\xHH (either case), \\x5c = backslash, malformed escapes stay literal");
	omng_ident_decode("AB\\0CD", b, 20);
	CHECK(!omng_ident_tail_zero(b, 20), "tail_zero: a byte after a 0x00 cannot go through sfp_i2c -s");
	omng_ident_decode("ABCD\\0\\0", b, 20);
	CHECK(omng_ident_tail_zero(b, 20), "tail_zero: trailing 0x00 only");
	/* render: the inverse, exact through decode */
	static const u8 raw[20] = { 'M', 'A', '5', '6', '7', '1', 'A', '-', 'G', '1', 0x5c, '0', 0x5c, '0', 0x01, 0xff, 0, 0, 0, 0 };
	omng_ident_render(raw, 20, t);
	CHECK(str_eq(t, "MA5671A-G1\\x5c0\\x5c0\\x01\\xff"), "render: backslash / control / high bytes as \\xNN, padding dropped [%s]", t);
	omng_ident_decode(t, b, 20);
	CHECK(!memcmp(b, raw, 20), "render -> decode is exact");
	omng_ident_render((const u8 *)"SPGA", 4, t);
	CHECK(str_eq(t, "SPGA"), "render: plain text stays as it is");
	/* the stored-image field: encoded as sfp_i2c stores it, decoded as `-d yes` loads it */
	for (u32 i = 0; i < SFP_IMG; i++) img[i] = (u8)(i * 7 + 1);
	memcpy(img + 512, "BENCHEQUIP01\0\0\0\0\0\0\0\0", 20);
	memcpy(img + 532, "TEST", 4);
	CHECK(sfp_encode(enc, sizeof enc, "sfp_a2_info", img, SFP_IMG) > 0, "stored image: encode");
	memset(back, 0, sizeof back);
	back[0] = 0xff;
	CHECK(sfp_decode(enc, back, NULL) == 0 && !memcmp(back + 512, img + 512, 24),
	      "stored image: A2[512..535] come back (the equipment id and the vendor id)");
}

/* ============================================================================================ the PLOAM password
 * test/ploam_vectors.json through gen_vectors.py (<vectors>/ploam/cases.txt, every string as hex), then round trips over
 * seeded-random 10-byte values: bytes -> notation -> bytes, and bytes -> the env's "0xHH" tokens (sfp_i2c -g's format) ->
 * bytes, and the hex notation in its other spellings (upper case, separators, tokens) -> the same bytes. */
static int unhex(const char *h, u8 *out, u32 cap)
{
	if (str_eq(h, "-")) return 0;
	u32 n = 0;
	for (; h[0] && h[1] && n < cap; h += 2) {
		int a = h[0] <= '9' ? h[0] - '0' : (h[0] | 0x20) - 'a' + 10, c = h[1] <= '9' ? h[1] - '0' : (h[1] | 0x20) - 'a' + 10;
		out[n++] = (u8)(a * 16 + c);
	}
	return h[0] ? -1 : (int)n;
}

static int result_code(const char *r)
{
	static const struct { const char *n; int c; } R[] = {
		{ "set", CO_PW_SET }, { "empty", CO_PW_EMPTY }, { "fmt", CO_PW_E_FMT }, { "text_char", CO_PW_E_TEXT_CHAR },
		{ "text_long", CO_PW_E_TEXT_LONG }, { "hex_char", CO_PW_E_HEX_CHAR }, { "hex_len", CO_PW_E_HEX_LEN },
	};
	for (u32 i = 0; i < ARRAY_LEN(R); i++)
		if (str_eq(r, R[i].n)) return R[i].c;
	return 99;
}

static int form_code(const char *f)
{
	return str_eq(f, "tokens") ? CO_NPW_TOKENS : str_eq(f, "pairs") ? CO_NPW_PAIRS : str_eq(f, "empty") ? CO_NPW_EMPTY :
	       str_eq(f, "bad") ? CO_NPW_BAD : 99;
}

static u32 g_rng = 0x5eed1234u;
static u32 rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

static void test_ploam(const char *dir)
{
	char path[512], line[512], fmt[64], val[160], txt[64], env[128];
	u8 want[CO_PLOAM_LEN], got[CO_PLOAM_LEN], back[CO_PLOAM_LEN], tmp[160];
	snprintf(path, sizeof path, "%s/ploam/cases.txt", dir);
	long n = slurp(path, g_txt, sizeof g_txt - 1);
	CHECK(n > 0, "ploam manifest %s", path);
	if (n <= 0) return;
	g_txt[n] = 0;
	u32 ne = 0, nd = 0, nv = 0;
	size_t l;
	for (const char *p = co_next_line(g_txt, (size_t)n, NULL, &l); p; p = co_next_line(g_txt, (size_t)n, p, &l)) {
		if (!l || l >= sizeof line) continue;
		memcpy(line, p, l);
		line[l] = 0;
		char *w[5] = { line, 0, 0, 0, 0 };
		for (u32 i = 1; i < 5; i++) {
			w[i] = w[i - 1] ? strchr(w[i - 1], ' ') : NULL;
			if (w[i]) *w[i]++ = 0;
		}
		if (str_eq(w[0], "E") && w[4]) {
			int fl = unhex(w[1], tmp, sizeof tmp - 1), vl = unhex(w[2], (u8 *)val, sizeof val - 1);
			if (fl < 0 || vl < 0) { CHECK(0, "ploam vector line %.60s", line); continue; }
			memcpy(fmt, tmp, (size_t)fl);
			fmt[fl] = 0;
			val[vl] = 0;
			int exp = result_code(w[3]);
			int r = co_ploam_bytes(str_eq(w[1], "-") ? NULL : fmt, val, got);
			int bl = unhex(w[4], want, sizeof want);
			CHECK(r == exp, "ploam encode [%s] %s: result %d (want %s)", fmt, w[2], r, w[3]);
			if (exp == CO_PW_SET)
				CHECK(bl == CO_PLOAM_LEN && !memcmp(got, want, CO_PLOAM_LEN), "ploam encode [%s] %s: bytes", fmt, w[2]);
			else {
				static const u8 z[CO_PLOAM_LEN];
				CHECK(!memcmp(got, z, CO_PLOAM_LEN), "ploam encode [%s] %s: refused/empty leaves 10 x 0x00", fmt, w[2]);
			}
			ne++;
		} else if (str_eq(w[0], "D") && w[3]) {
			int bl = unhex(w[1], want, sizeof want), vl = unhex(w[3], (u8 *)val, sizeof val - 1);
			if (bl != CO_PLOAM_LEN || vl < 0) { CHECK(0, "ploam vector line %.60s", line); continue; }
			val[vl] = 0;
			int hexf = co_ploam_notation(want, txt, sizeof txt);
			CHECK(hexf == (str_eq(w[2], "hex") ? 1 : 0) && str_eq(txt, val), "ploam decode %s: %s %s", w[1],
			      hexf ? "hex" : "text", txt);
			CHECK(co_ploam_bytes(hexf ? "hex" : NULL, txt, back) == (txt[0] ? CO_PW_SET : CO_PW_EMPTY) &&
			      !memcmp(back, want, CO_PLOAM_LEN), "ploam decode %s: the notation encodes back to the same bytes", w[1]);
			nd++;
		} else if (str_eq(w[0], "V") && w[3]) {
			int el = unhex(w[1], (u8 *)env, sizeof env - 1);
			if (el < 0) { CHECK(0, "ploam vector line %.60s", line); continue; }
			env[el] = 0;
			u32 cnt = 99;
			int f = co_npassword_bytes(env, got, &cnt);
			CHECK(f == form_code(w[2]), "nPassword [%s]: form %d (want %s)", env, f, w[2]);
			if (!str_eq(w[3], "-")) {
				unhex(w[3], want, sizeof want);
				CHECK(!memcmp(got, want, CO_PLOAM_LEN), "nPassword [%s]: the 10 bytes", env);
			} else {
				CHECK(cnt == 0, "nPassword [%s]: bad decodes nothing", env);
			}
			nv++;
		} else {
			CHECK(0, "ploam vector line %.60s", line);
		}
	}
	CHECK(ne >= 30 && nd >= 10 && nv >= 15, "ploam vectors read: %u encode, %u decode, %u env", ne, nd, nv);

	/* round trips: 3000 values; a third printable + 0x00 padding (the text side), a third with 0x00 sprinkled in, a third
	 * uniform */
	u32 text = 0, hex = 0;
	for (u32 k = 0; k < 3000; k++) {
		u32 kind = k % 3, cut = rnd() % (CO_PLOAM_LEN + 1);
		for (u32 i = 0; i < CO_PLOAM_LEN; i++) {
			u32 r = rnd();
			want[i] = kind == 0 ? (i < cut ? (u8)(0x20 + r % 95) : 0) : kind == 1 ? ((r & 3) ? 0 : (u8)(r >> 8)) : (u8)(r >> 8);
		}
		int hexf = co_ploam_notation(want, txt, sizeof txt);
		hexf ? hex++ : text++;
		int r = co_ploam_bytes(hexf ? "hex" : "text", txt, back);
		static const u8 z[CO_PLOAM_LEN];
		bool allz = !memcmp(want, z, CO_PLOAM_LEN);
		CHECK(r == (allz && !hexf ? CO_PW_EMPTY : CO_PW_SET) && !memcmp(back, want, CO_PLOAM_LEN),
		      "round trip bytes -> notation -> bytes (#%u, %s)", k, hexf ? "hex" : "text");
		/* the env as sfp_i2c -g writes it, read back as config_onu load reads it */
		snprintf(env, sizeof env, "0x%02x 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x", want[0], want[1],
			    want[2], want[3], want[4], want[5], want[6], want[7], want[8], want[9]);
		u32 cnt = 0;
		CHECK(co_npassword_bytes(env, got, &cnt) == CO_NPW_TOKENS && cnt == CO_PLOAM_LEN && !memcmp(got, want, CO_PLOAM_LEN),
		      "round trip bytes -> env tokens -> bytes (#%u)", k);
		/* the same bytes typed in hex another way: upper case with colons, and the env's own tokens */
		snprintf(val, sizeof val, "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X", want[0], want[1], want[2], want[3],
			    want[4], want[5], want[6], want[7], want[8], want[9]);
		CHECK(co_ploam_bytes("hex", val, back) == CO_PW_SET && !memcmp(back, want, CO_PLOAM_LEN), "hex spelling A:B:… (#%u)", k);
		CHECK(co_ploam_bytes("hex", env, back) == CO_PW_SET && !memcmp(back, want, CO_PLOAM_LEN), "hex spelling 0xHH … (#%u)", k);
		co_ploam_hex(want, val, sizeof val);
		CHECK(strlen(val) == 20 && co_ploam_bytes("hex", val, back) == CO_PW_SET && !memcmp(back, want, CO_PLOAM_LEN),
		      "co_ploam_hex (the -X argument) encodes back (#%u)", k);
	}
	CHECK(text > 900 && hex > 1500, "round trips covered both notations (%u text, %u hex)", text, hex);
	CHECK(co_ploam_error(CO_PW_E_HEX_LEN)[0] && co_ploam_error(12345)[0], "co_ploam_error names every code");
}

/* the stall capture's parsers (co_stall.c) */ /*@ TASKS #583 (W740) */
#include "co_stall.h"
static void test_stall(void)
{
	struct cs_map m[4];
	bool x, st;
	u32 n = 0;
	CHECK(cs_map_parse("00400000-00493000 r-xp 00000000 1f:04 812        /opt/lantiq/bin/omcid\n", &m[n], &x, &st) && x && !st,
	      "maps: the program's text");
	CHECK(m[n].lo == 0x400000ul && m[n].hi == 0x493000ul && m[n].off == 0 && str_eq(m[n].name, "omcid"), "maps: fields (%s)",
	      m[n].name);
	n++;
	CHECK(cs_map_parse("77d24000-77d2c000 r-xp 00003000 00:10 18611      /opt/lantiq/lib/lib_hook.so", &m[n], &x, &st) && x,
	      "maps: a library");
	CHECK(m[n].off == 0x3000ul && str_eq(m[n].name, "lib_hook.so"), "maps: library offset/name");
	n++;
	CHECK(cs_map_parse("7fc4e000-7fc6f000 rw-p 00000000 00:00 0          [stack]", &m[n], &x, &st) && !x && st,
	      "maps: the stack (not executable)");
	CHECK(cs_map_parse("7f9a2000-7f9c3000 rwxp 00000000 00:00 0          [stack]", &m[n], &x, &st) && !x && st,
	      "maps: an EXECUTABLE stack (rwx, uClibc) is data, not code");
	CHECK(cs_map_parse("7799f000-779bf000 rwxp 00000000 00:00 0 ", &m[n], &x, &st) && !x,
	      "maps: an rwx anonymous mapping (a thread's stack) is not code");
	CHECK(cs_map_parse("77f00000-77f01000 r-xp 00000000 00:00 0 ", &m[n], &x, &st) && x && str_eq(m[n].name, "[anon]"),
	      "maps: an anonymous executable mapping (%s)", m[n].name);
	CHECK(!cs_map_parse("garbage line", &m[3], &x, &st) && !cs_map_parse("1000-0800 r-xp 0 0:0 0", &m[3], &x, &st),
	      "maps: refuses garbage and an empty range");
	char b[256];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	CHECK(cs_addr(&sb, m, 2, 0x77d24010ul) && str_eq(b, "lib_hook.so+0x3010"), "addr: file offset (%s)", b);
	sb_init(&sb, b, sizeof b);
	CHECK(!cs_addr(&sb, m, 2, 0x12345678ul) && b[0] == 0, "addr: outside every mapping -> nothing");
	struct cs_stat s;
	CHECK(cs_stat_parse("3241 (omcid) S 1 1538 1538 0 -1 4194624 300 0 0 0 125 37 0 0 -41 -5 10 0 1500 9000000 600 4294967295 "
			    "4194304 4800000 2147480000 0 0 0 0 0 0 0 0 0 -1 0 40 1 0 0 0", &s), "stat: parsed");
	CHECK(s.state == 'S' && s.utime == 125 && s.stime == 37 && s.cpu == 0 && s.rtprio == 40 && s.policy == 1,
	      "stat: fields (%c %lu %lu %d %lu %lu)", s.state, s.utime, s.stime, s.cpu, s.rtprio, s.policy);
	CHECK(cs_stat_parse("7 (a b) c)) R 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 31 32 33 "
			    "34 35 1 7 2", &s) && s.state == 'R' && s.utime == 11 && s.stime == 12 && s.cpu == 1 && s.rtprio == 7 && s.policy == 2,
	      "stat: a comm holding spaces and ')'");
	CHECK(!cs_stat_parse("12 (x) S 1 2", &s), "stat: a short line is refused");
	long nr;
	unsigned long sp, pc;
	CHECK(cs_syscall_parse("4238 0x77c51a10 0x80 0x2 0x0 0x0 0x0 0x7fc6e9d0 0x77d02c84\n", &nr, &sp, &pc) && nr == 4238 &&
	      sp == 0x7fc6e9d0ul && pc == 0x77d02c84ul, "syscall: in a syscall");
	CHECK(cs_syscall_parse("-1 0x7fc6e9d0 0x400123", &nr, &sp, &pc) && nr == -1 && pc == 0x400123ul, "syscall: blocked outside");
	CHECK(!cs_syscall_parse("running", &nr, &sp, &pc) && !cs_syscall_parse("4238 0x1 0x2", &nr, &sp, &pc),
	      "syscall: running / short refused");
	unsigned long w[] = { 0x12345678ul, 0x00400100ul, 0x7fc6e000ul, 0x77d24abcul, 0xdeadbeeful, 0x00492fffu };
	char big[512];
	sb_init(&sb, big, sizeof big);
	u32 got = cs_scan(&sb, w, 6, m, 2, 48, "  ");
	CHECK(got == 3 && strstr(big, "omcid+0x100") && strstr(big, "lib_hook.so+0x3abc") && strstr(big, "omcid+0x92fff"),
	      "scan: the three code words (%u: %s)", got, big);
	CHECK(!strstr(big, "12345678") && !strstr(big, "deadbeef") && !strstr(big, "7fc6e000"),
	      "scan: no data word is written (%s)", big);
	sb_init(&sb, big, sizeof big);
	CHECK(cs_scan(&sb, w, 6, m, 2, 1, "") == 1, "scan: the cap holds");
}

/*@ ============================================================================ TASKS #465 Phase 2 (W762): the boot's values */
/*@ REFERENCE MODELS of the driver's parsers (written from the 7.5.1 decode, independently of co_pure.c):
 *   kstrtoul_like: the kernel's simple_strtoul (lib/kstrtox.c _parse_integer_fixup_radix + _parse_integer) behind onu_strtoul's
 *     "0x" sniff — base 0: "0x"/"0X" + hex digit -> 16 (prefix skipped), a leading '0' -> 8, else 10; base 16 skips a "0x" too;
 *     digits until the first one invalid for the base; no sign, no blank skipped.
 *   gtcsns_ref: 7.5.1's gtcsns (.text 0x1a0-0x514) for a token that does not start with "RSISO": serial[0..3] = token[0..3]
 *     (the 256-byte buffer is zeroed first, @0x1e0), n = min(strlen, 12) (`slti 0xd`/`movn` @0x3e8), (n-4)/2 pairs from token[4]
 *     each through onu_strtoul(pair, base 16) into serial[4+i] (@0x410-0x444), an odd n's last character alone (@0x46c-0x4bc).
 *   gtccs_pw_ref: the %bu[10] after twelve %u: each token onu_strtoul(token, base 0) & 0xff; the scan must reach 22 (@0x5e4). */
static unsigned long kstrtoul_like(const char *s, unsigned base)
{
	if (s[0] == '0' && s[1] == 'x') base = 16;                       /* onu_strtoul's own sniff (lower-case x only) */
	if (base == 0) base = s[0] == '0' ? (((s[1] | 0x20) == 'x' && strchr("0123456789abcdefABCDEF", s[2]) && s[2]) ? 16 : 8) : 10;
	if (base == 16 && s[0] == '0' && (s[1] | 0x20) == 'x' && s[2] && strchr("0123456789abcdefABCDEF", s[2])) s += 2;
	unsigned long v = 0;
	for (;; s++) {
		int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 0x20) >= 'a' && (*s | 0x20) <= 'z' ? (*s | 0x20) - 'a' + 10 : 99;
		if (d >= (int)base) break;
		v = v * base + (unsigned)d;
	}
	return v;
}

static void gtcsns_ref(const char *tok, u8 out[8])
{
	char sn[256], pair[3];
	memset(sn, 0, sizeof sn);
	strlcpy(sn, tok, sizeof sn);
	memset(out, 0, 8);
	memcpy(out, sn, 4);
	int len = (int)strlen(sn);
	if (len > 12) len = 12;
	int cnt = (len - 4) / 2;
	for (int i = 0; i < cnt; i++) {
		pair[0] = sn[4 + 2 * i];
		pair[1] = sn[5 + 2 * i];
		pair[2] = 0;
		out[4 + i] = (u8)kstrtoul_like(pair, 16);
	}
	if (len & 1) {
		if (cnt < 0) cnt = 0;
		pair[0] = sn[len - 1];
		pair[1] = 0;
		out[4 + cnt] = (u8)kstrtoul_like(pair, 16);
	}
}

/* the ten %bu of `gtccs … $nPassword` after the shell's word splitting; -1 when the scan would not reach 22 */
static int gtccs_pw_ref(const char *v, u8 out[10])
{
	char w[64];
	int n = 0;
	const char *p = v;
	for (;;) {
		while (*p == ' ' || *p == '\t') p++;
		if (!*p) break;
		size_t k = 0;
		while (p[k] && p[k] != ' ' && p[k] != '\t') k++;
		if (n < 10) {
			if (k >= sizeof w) return -1;
			memcpy(w, p, k);
			w[k] = 0;
			out[n] = (u8)kstrtoul_like(w, 0);
		}
		n++;
		p += k;
	}
	return n >= 10 ? 0 : -1;
}

static void test_boot_values(void)
{
	u8 a[8], b[8], pa[10], pb[10];
	/* every ACCEPTED serial: the driver's own parse gives the same 8 bytes */
	static const char *const sn_ok[] = { "HWTC12345678", "SYNT00000001", "hwtcABCDEF09", "ALCLfcd03b4e", "A!~Z00ff00FF", "ZTEG0a1B2c3D" };
	for (u32 i = 0; i < ARRAY_LEN(sn_ok); i++) {
		gtcsns_ref(sn_ok[i], b);
		CHECK(co_sn_boot_wire(sn_ok[i], a) == 0 && !memcmp(a, b, 8), "boot serial %s = the driver's gtcsns bytes", sn_ok[i]);
	}
	CHECK(co_sn_boot_wire("HWTC12345678", a) == 0 && !memcmp(a, "HWTC\x12\x34\x56\x78", 8), "boot serial: the wire bytes");
	/* REFUSED: every form whose boot bytes are not certain (or differ from the plain decode), and the shell / CLI traps */
	static const char *const sn_bad[] = { "", "HWTC1234567", "HWTC123456789", "4857544312345678", "HWTC1234567G", "HW C12345678",
					      "HW=C12345678", "HW*C12345678", "H?TC12345678", "[WTC12345678", "-hTC12345678", "A-hC12345678",
					      "A/hC12345678", "A-?C12345678", "HW\tC12345678", "RSISO1234567", "HWTC 1234567",
					      "\x01WTC12345678", "HWT\x7f" "12345678", "HWT\x80" "12345678" };
	for (u32 i = 0; i < ARRAY_LEN(sn_bad); i++)
		CHECK(co_sn_boot_wire(sn_bad[i], a) == -1, "boot serial refused: [%u]", i);
	/* every ACCEPTED password: the driver's %bu parse gives the same 10 bytes */
	static const char *const pw_ok[] = { "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30",
					     "0x00 0x01 0x7f 0x80 0xff 0x0 0xa 0x0a 0xA 0X4b",
					     "  0x4e\t0x45 0x57 0x50 0x4c 0x4f 0x41 0x4d 0x30 0x31  " };
	for (u32 i = 0; i < ARRAY_LEN(pw_ok); i++) {
		CHECK(gtccs_pw_ref(pw_ok[i], pb) == 0, "password reference scans [%u]", i);
		CHECK(co_pw_boot_bytes(pw_ok[i], pa) == 0 && !memcmp(pa, pb, 10), "boot password [%u] = the driver's gtccs bytes", i);
	}
	/* REFUSED: fewer than 10 tokens (gtccs fails: no password at boot), more, the PAIRS form (one decimal token at boot), a
	 * token the env decoder does not take, a 3-digit token */
	static const char *const pw_bad[] = { "", "0x30 0x30 0x30", "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30",
					      "30303030303030303030", "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x3g",
					      "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x123", "48 48 48 48 48 48 48 48 48 48",
					      "0x30,0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30" };
	for (u32 i = 0; i < ARRAY_LEN(pw_bad); i++)
		CHECK(co_pw_boot_bytes(pw_bad[i], pa) == -1, "boot password refused: [%u]", i);
	/* the reference itself on the PAIRS form: ONE token, a decimal number — the boot gets no password (the scan stops at 13) */
	CHECK(gtccs_pw_ref("30303030303030303030", pb) == -1, "reference: the PAIRS form never reaches 22 conversions");
	/*@ (the seven ploam options' one-word rule, co_gtccs_words_ok, went with W1023: config_onu's keys_test pins the validator
	 *  the boot hands each through, and cb_box_test ploam_bad the boot itself) */
}

/* the CONFIGURED serial / password the boot registers (co_sn_config / co_pw_config) are EXACTLY what
 * the pre-W922 chain registered for the same configuration when every write worked: config_onu init's `sfp_i2c -i8 -s <the
 * normalised text>` (sfp_sn_bytes into A2[233..240]) and the onu step's `sfp_i2c -g` (get_gpon_sn: "%c%c%c%c%02X%02X%02X%02X" when
 * the bytes differ from the default A2 and the first four are printable); the password: the 10 bytes `-i11` stores, mirrored by
 * `-g` as "0x%02x" x 10. A configured value whose text is not one the driver can take is UNUSABLE (the next source is used). */ /*@ W922 (TASKS #657 D2 step 1) */
static void old_chain_sn(const char *cfg, char *out, size_t cap)
{
	char sn[64];
	u8 b[8];
	co_sn_normalise(cfg, sn, sizeof sn, NULL, 0);                /* config_onu get_device_info */
	sfp_sn_bytes(b, sn);                                          /* sfp_i2c -i8 -s */
	out[0] = 0;
	if (!memcmp(b, sfp_default_a2 + 233, 8)) return;             /* -g: the default image's serial -> the A0 fallback */
	for (int i = 0; i < 4; i++)
		if (b[i] < 0x20 || b[i] >= 0x7f) return;                   /* -g: not a usable serial -> the A0 fallback */
	snprintf(out, cap, "%c%c%c%c%02X%02X%02X%02X", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
}

static void test_boot_config_values(void)
{
	char t[CO_SN_TEXT_LEN], o[32], w[CO_PW_WORDS_LEN], v[64];
	u8 b[10], c[10];
	/* usable: the configured value, rendered as -g renders the bytes -i8 stores */
	static const struct { const char *cfg, *want; } sn_ok[] = {
		{ "HWTC12345678", "HWTC12345678" }, { "hwtc1234abcd", "hwtc1234ABCD" }, { "4857544312345678", "HWTC12345678" },
		{ "485754435eed1a2b", "HWTC5EED1A2B" }, { "ALCLfcd03b4e", "ALCLFCD03B4E" }, { "A!~Z00ff00FF", "A!~Z00FF00FF" } };
	for (u32 i = 0; i < ARRAY_LEN(sn_ok); i++) {
		CHECK(co_sn_config(sn_ok[i].cfg, t) == CO_ID_SET && str_eq(t, sn_ok[i].want), "configured serial %s -> %s", sn_ok[i].cfg,
		      sn_ok[i].want);
		old_chain_sn(sn_ok[i].cfg, o, sizeof o);
		CHECK(str_eq(o, t), "configured serial %s: the same text the -i8 / -g chain registered (%s)", sn_ok[i].cfg, o);
		u8 x[8], y[8];
		CHECK(co_sn_boot_wire(t, x) == 0 && co_sn_boot_wire(o, y) == 0 && !memcmp(x, y, 8), "configured serial %s: same wire bytes",
		      sn_ok[i].cfg);
	}
	CHECK(co_sn_config("", t) == CO_ID_BLANK && !t[0] && co_sn_config(NULL, t) == CO_ID_BLANK, "configured serial: blank");
	/* unusable: the next source is used (the boot: -g, the anchor, SPTC) */
	static const char *const sn_bad[] = { "HWTC1234567", "HWTC123456789", "HWTC1234567G", "AB=CD", "-n", "HW*C12345678",
					      "0000000012345678", "48575443123456", "4857544312345678AB", "HWTC 1234567" };
	for (u32 i = 0; i < ARRAY_LEN(sn_bad); i++)
		CHECK(co_sn_config(sn_bad[i], t) == CO_ID_UNUSABLE && !t[0], "configured serial unusable: [%u]", i);
	static char longv[600];
	memset(longv, 'A', sizeof longv - 1);
	CHECK(co_sn_config(longv, t) == CO_ID_UNUSABLE, "configured serial: a long value is unusable");
	/* the normalisation is get_device_info's: 16 hex -> 4 vendor characters + 8, the vendor characters given back */
	co_sn_normalise("4857544312345678", v, sizeof v, o, 5);
	CHECK(str_eq(v, "HWTC12345678") && str_eq(o, "HWTC"), "normalise: 16 hex digits");
	co_sn_normalise("ABCD12345678", v, sizeof v, o, 5);
	CHECK(str_eq(v, "ABCD12345678") && str_eq(o, "ABCD"), "normalise: 12 characters as they are");
	co_sn_normalise("", v, sizeof v, o, 5);
	CHECK(!v[0] && !o[0], "normalise: empty");
	/* the password: the 10 bytes in -g's mirror form, in both notations, decoded back by the boot's own decoder */
	static const struct { const char *fmt, *val, *words; } pw_ok[] = {
		{ "", "0000000000", "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30" },
		{ "text", " a b", "0x20 0x61 0x20 0x62 0x00 0x00 0x00 0x00 0x00 0x00" },
		{ "hex", "00112233445566778899", "0x00 0x11 0x22 0x33 0x44 0x55 0x66 0x77 0x88 0x99" },
		{ "hex", "0x4e45", "0x4e 0x45 0x00 0x00 0x00 0x00 0x00 0x00 0x00 0x00" } };
	for (u32 i = 0; i < ARRAY_LEN(pw_ok); i++) {
		CHECK(co_pw_config(pw_ok[i].fmt, pw_ok[i].val, w, sizeof w, b) == CO_ID_SET && str_eq(w, pw_ok[i].words),
		      "configured password [%u] -> the ten words", i);
		CHECK(co_pw_boot_bytes(w, c) == 0 && !memcmp(b, c, 10), "configured password [%u]: the boot's decoder gives the bytes", i);
		CHECK(co_ploam_bytes(pw_ok[i].fmt, pw_ok[i].val, c) == CO_PW_SET && !memcmp(b, c, 10),
		      "configured password [%u]: the bytes -i11 stores", i);
	}
	CHECK(co_pw_config("", "", w, sizeof w, b) == CO_ID_BLANK && !w[0], "configured password: blank");
	CHECK(co_pw_config("hex", " : ", w, sizeof w, b) == CO_ID_BLANK, "configured password: hex separators only = blank");
	CHECK(co_pw_config("text", "12345678901", w, sizeof w, b) == CO_ID_UNUSABLE && !w[0], "configured password: too long");
	CHECK(co_pw_config("hex", "0011", w, sizeof w, b) == CO_ID_UNUSABLE, "configured password: short hex");
	CHECK(co_pw_config("bogus", "x", w, sizeof w, b) == CO_ID_UNUSABLE, "configured password: unknown notation");
	CHECK(co_pw_config("", "0000000000", w, 10, b) == CO_ID_UNUSABLE && !w[0], "configured password: a buffer too small");
}


/*@ Daniil's tester report, 2026-10-17: the MAC rule (src/common/omng_mac.h), falcon_mac_get's derivation, the lct0
 * resolver and its log line */
/*@ 2026-10-23: an unexport is done when written, or when the kernel says the line was not exported (EINVAL) */
static void test_unexport(void)
{
	CHECK(co_unexport_done(4, 4), "unexport: written");
	CHECK(co_unexport_done(-EINVAL, 4), "unexport: EINVAL = the line was not exported, nothing to release");
	CHECK(!co_unexport_done(-EBUSY, 4) && !co_unexport_done(-EACCES, 4) && !co_unexport_done(-EIO, 4),
	      "unexport: any other error is a failure");
	CHECK(!co_unexport_done(2, 4) && !co_unexport_done(0, 0) && !co_unexport_done(-EOVERFLOW, 4),
	      "unexport: a short write or no text is a failure");
}

static void test_mac(void)
{
	u8 m[6];
	char b[600];
	struct omng_mac_pick r;
	static const struct { const char *s; int rc; } k[] = {
		{ "02:11:22:33:44:55", OMNG_MAC_OK }, { "AC:9A:96:00:02:00", OMNG_MAC_OK }, { "1a:2b:3c:4d:5F:0D", OMNG_MAC_OK },
		{ "", OMNG_MAC_EMPTY }, { NULL, OMNG_MAC_EMPTY }, { "00:00:00:00:00:00", OMNG_MAC_ZERO },
		{ "ff:ff:ff:ff:ff:ff", OMNG_MAC_BROADCAST }, { "FF:FF:FF:FF:FF:FF", OMNG_MAC_BROADCAST },
		{ "01:00:5e:00:00:01", OMNG_MAC_MULTICAST }, { "0b:11:22:33:44:55", OMNG_MAC_MULTICAST },
		{ "11:22:33:44:55:66", OMNG_MAC_MULTICAST }, { "02-11-22-33-44-55", OMNG_MAC_MALFORMED },
		{ "021122334455", OMNG_MAC_MALFORMED }, { "02:11:22:33:44", OMNG_MAC_MALFORMED },
		{ "02:11:22:33:44:55:66", OMNG_MAC_MALFORMED }, { "2:11:22:33:44:55", OMNG_MAC_MALFORMED },
		{ "02:11:22:33:44:5g", OMNG_MAC_MALFORMED }, { " 02:11:22:33:44:55", OMNG_MAC_MALFORMED },
		{ "02:11:22:33:44:55 ", OMNG_MAC_MALFORMED }, { "0x", OMNG_MAC_MALFORMED },
	};
	for (u32 i = 0; i < ARRAY_LEN(k); i++)
		CHECK(omng_mac_check(k[i].s, m) == k[i].rc, "mac check \"%s\" -> %d", k[i].s ? k[i].s : "(null)", k[i].rc);
	CHECK(omng_mac_check("Ac:9a:96:0F:02:00", m) == 0 && m[0] == 0xac && m[3] == 0x0f && m[5] == 0, "mac check: octets");
	omng_mac_fmt(m, b, false);
	CHECK(str_eq(b, "ac:9a:96:0f:02:00"), "mac fmt lower");
	omng_mac_fmt(m, b, true);
	CHECK(str_eq(b, "AC:9A:96:0F:02:00"), "mac fmt upper");
	/*@ falcon_mac_get's awk, MEASURED on the image's busybox awk under qemu (2026-10-17): offset 2 on octet 5 1f -> 21, fe -> fc,
	 * ff -> fd, 09 -> 0b, 0a -> 0c; 00:00:00:00:00:00 -> 00:00:00:00:02:00 */
	{
		static const struct { u8 in, out; } d[] = { { 0x1f, 0x21 }, { 0xfe, 0xfc }, { 0xff, 0xfd }, { 0x09, 0x0b }, { 0x0a, 0x0c },
							    { 0x00, 0x02 }, { 0xfd, 0xff } };
		u8 base[6] = { 0x02, 0x11, 0x22, 0x33, 0, 0x44 }, o[6];
		for (u32 i = 0; i < ARRAY_LEN(d); i++) {
			base[4] = d[i].in;
			omng_mac_derive(base, 2, o);
			CHECK(o[4] == d[i].out && o[0] == 0x02 && o[3] == 0x33 && o[5] == 0x44, "derive +2: %02x -> %02x", d[i].in, d[i].out);
		}
		base[4] = 0xfd;
		omng_mac_derive(base, 3, o);
		CHECK(o[4] == 0xfa, "derive +3 on fd: falcon.sh would print \"100\"; here -3 = fa");
		omng_mac_derive(base, 0, o);
		CHECK(o[4] == 0xfd, "derive +0 (host): the base");
	}
	/* the resolver's order (src/common/omng_mac_home.h omng_mac_resolve; the pick over a configuration: test_mac_home) */
	omng_mac_resolve("02:aa:bb:cc:dd:01", "02:aa:bb:cc:dd:02", "02:11:22:33:44:55", 2, &r);
	omng_mac_fmt(r.mac, b, false);
	CHECK(r.src == OMNG_MAC_SRC_DEVICE && str_eq(b, "02:aa:bb:cc:dd:01") && !omng_mac_pick_note(&r, "lct", "lct0", b, sizeof b) &&
	      !b[0], "lct mac: the device section wins (what netifd sets on lct0), nothing logged");
	omng_mac_resolve("", "02:aa:bb:cc:dd:02", "02:11:22:33:44:55", 2, &r);
	omng_mac_fmt(r.mac, b, false);
	CHECK(r.src == OMNG_MAC_SRC_IFACE && str_eq(b, "02:aa:bb:cc:dd:02") && !omng_mac_pick_note(&r, "lct", "lct0", b, sizeof b),
	      "lct mac: no device MAC -> network.lct.macaddr, nothing logged");
	omng_mac_resolve("00:00:00:00:00:00", "02:aa:bb:cc:dd:02", "02:11:22:33:44:55", 2, &r);
	CHECK(r.src == OMNG_MAC_SRC_IFACE && omng_mac_pick_note(&r, "lct", "lct0", b, sizeof b) &&
	      strstr(b, "config device) is all zeros") && strstr(b, "uses network.lct.macaddr") && !strstr(b, "02:"),
	      "lct mac: an all-zero device MAC is refused, logged without a value: %s", b);
	omng_mac_resolve("", "00:00:00:00:00:00", "02:11:22:33:44:55", 2, &r);
	omng_mac_fmt(r.mac, b, false);
	CHECK(r.src == OMNG_MAC_SRC_ETHADDR && str_eq(b, "02:11:22:33:46:55"), "lct mac: zero uci MAC -> ethaddr + 2 on octet 5");
	CHECK(omng_mac_pick_note(&r, "lct", "lct0", b, sizeof b) && strstr(b, "network.lct.macaddr is all zeros") &&
	      strstr(b, "derived from the U-Boot ethaddr"), "lct mac: the note: %s", b);
	omng_mac_resolve("ff:ff:ff:ff:ff:ff", "0x", "11:22:33:44:55:66", 2, &r);
	omng_mac_fmt(r.mac, b, false);
	CHECK(r.src == OMNG_MAC_SRC_VENDOR && str_eq(b, "ac:9a:96:00:02:00"),
	      "lct mac: broadcast device, malformed uci, multicast ethaddr -> the vendor default's derivation");
	CHECK(omng_mac_pick_note(&r, "lct", "lct0", b, sizeof b) && strstr(b, "is the broadcast address") &&
	      strstr(b, "network.lct.macaddr is not of the form") && strstr(b, "ethaddr is a multicast address") &&
	      strstr(b, "vendor's default"), "lct mac: all three refusals in ONE line: %s", b);
	omng_mac_resolve(NULL, NULL, NULL, 2, &r);
	omng_mac_fmt(r.mac, b, false);
	CHECK(r.src == OMNG_MAC_SRC_VENDOR && str_eq(b, "ac:9a:96:00:02:00") && !omng_mac_pick_note(&r, "lct", "lct0", b, sizeof b),
	      "lct mac: nothing set (the live unit's case: no ethaddr) -> the vendor default, as falcon.sh, nothing logged");
	omng_mac_resolve("", "", "02:11:22:33:fe:55", 2, &r);
	omng_mac_fmt(r.mac, b, false);
	CHECK(r.src == OMNG_MAC_SRC_ETHADDR && str_eq(b, "02:11:22:33:fc:55"), "lct mac: the fe guard");
	omng_mac_resolve(NULL, NULL, "02:11:22:33:44:55", 0, &r);
	omng_mac_fmt(r.mac, b, false);
	CHECK(r.src == OMNG_MAC_SRC_ETHADDR && str_eq(b, "02:11:22:33:44:55"), "host mac: nothing configured -> ethaddr + 0");
	/* every MAC the resolver can print is usable, whatever the inputs */
	{
		static const char *const in[] = { NULL, "", "00:00:00:00:00:00", "ff:ff:ff:ff:ff:ff", "01:02:03:04:05:06", "zz",
						  "02:00:00:00:00:00", "00:00:00:00:fe:00", "00:00:00:00:ff:00" };
		u32 bad = 0;
		for (u32 a = 0; a < ARRAY_LEN(in); a++)
			for (u32 c = 0; c < ARRAY_LEN(in); c++)
				for (u32 e = 0; e < ARRAY_LEN(in); e++)
					for (u32 off = 0; off <= 2; off += 2) {
						omng_mac_resolve(in[a], in[c], in[e], off, &r);
						bad += omng_mac_bytes_rc(r.mac) != OMNG_MAC_OK;
					}
		CHECK(bad == 0, "mac: %u of %u input triples gave an unusable MAC", bad,
		      (u32)(2 * ARRAY_LEN(in) * ARRAY_LEN(in) * ARRAY_LEN(in)));
	}
	/* the command line */
	/*@ omng_cmdline_get (src/common, W908 F-K: the ONE model; boot/test/cb_vectors.py holds it to the real awk) */
	CHECK(omng_cmdline_get("root=x ethaddr=02:11:22:33:44:55 machtype=SFP\n", "ethaddr", b, sizeof b) &&
	      str_eq(b, "02:11:22:33:44:55"), "cmdline ethaddr");
	CHECK(omng_cmdline_get("ethaddr=02:11:22:33:44:55\n", "ethaddr", b, sizeof b) && str_eq(b, "02:11:22:33:44:55"),
	      "cmdline ethaddr last, newline-ended");
	CHECK(omng_cmdline_get("a=1 ethaddr= b=2", "ethaddr", b, sizeof b) && !b[0], "cmdline: an empty ethaddr= (no env value)");
	CHECK(!omng_cmdline_get("a=1 xethaddr=1 ethaddrx=2", "ethaddr", b, sizeof b) && !b[0], "cmdline: no token named ethaddr");
	CHECK(omng_cmdline_get("ethaddr=1=2 ethaddr=3", "ethaddr", b, sizeof b) && str_eq(b, "1\n3"),
	      "cmdline: awk's $2 of EVERY token, one per line (the MAC rule then refuses the pair)");
	CHECK(omng_cmdline_get("ethaddr=a\tb x=1", "ethaddr", b, sizeof b) && str_eq(b, "a\tb"), "cmdline: a tab stays (FS is '=')");
}

/* THE MACs' ONE HOME (N3: co_pure.h co_mac_home_plan / _apply, src/common/omng_mac_home.h; the r682 tester note "network.@device[0]
 * .macaddr wins over network.lct.macaddr" and its second reader). Each fixture is an /etc/config/network shape; mh_run plans and
 * applies BOTH interfaces (lct on lct0, host on host) on one model, as config_onu `mac_home` does under its commit lock, reads
 * THE resolver's pick of each before and after (omng_mac_pick over the model, ethaddr MH_ETH), then plans again: no change. */
static char g_mh_mem[512 * 1024];
#define MH_ETH "02:11:22:33:44:55"
static void mh_load(ucf_pkg *p, struct arena *a, const char *text)
{
	arena_init(a, g_mh_mem, sizeof g_mh_mem);
	ucf_init(p, a, "network");
	if (ucf_parse(p, text, (u32)strlen(text))) {
		printf("BROKEN fixture (line %d)\n", p->err_line);
		exit(2);
	}
}
/* SEC[.OPT] of the model as `uci get` prints it; "-" when absent */
static const char *mh_get(const ucf_pkg *p, const char *sec, const char *opt)
{
	static char out[8][512];
	static u32 k;
	strbuf sb;
	char *o = out[k++ % 8];
	sb_init(&sb, o, sizeof out[0]);
	if (ucf_get_joined(p, sec, opt, &sb) < 0)
		return "-";
	return sb_str(&sb);
}
static const char *const MH_IF[2] = { "lct", "host" }, *const MH_DEV[2] = { "lct0", "host" };
static const unsigned MH_OFF[2] = { 2, 0 };
struct mh_res { struct co_mh_plan pl[2]; char before[2][18], after[2][18]; int src_after[2]; u32 again; };
static void mh_pick(ucf_pkg *p, int k, char out[18], int *src)
{
	struct omng_mac_pick r;
	omng_mac_pick(omng_ucf_get, p, MH_IF[k], MH_DEV[k], MH_ETH, MH_OFF[k], &r);
	omng_mac_fmt(r.mac, out, false);
	if (src) *src = r.src;
}
static void mh_run(const char *name, const char *text, ucf_pkg *p, struct arena *a, struct mh_res *m)
{
	static struct co_mh_plan again;
	memset(m, 0, sizeof *m);
	mh_load(p, a, text);
	for (int k = 0; k < 2; k++)
		mh_pick(p, k, m->before[k], NULL);
	bool ok = true;
	for (int k = 0; k < 2; k++) {
		co_mac_home_plan(p, MH_IF[k], MH_DEV[k], &m->pl[k]);
		ok = ok && co_mac_home_apply(p, &m->pl[k]) >= 0;
	}
	CHECK(ok, "mac home %s: the plans apply", name);
	for (int k = 0; k < 2; k++) {
		mh_pick(p, k, m->after[k], &m->src_after[k]);
		co_mac_home_plan(p, MH_IF[k], MH_DEV[k], &again);
		m->again += co_mac_home_changes(&again);
	}
	CHECK(m->again == 0, "mac home %s: a second run changes nothing (%u changes)", name, m->again);
}
/* the export of the model (the file the commit writes) */
static const char *mh_export(const ucf_pkg *p)
{
	static char out[16384];
	strbuf sb;
	sb_init(&sb, out, sizeof out);
	return ucf_export(p, &sb) >= 0 ? sb_str(&sb) : "";
}

#define MH_A "02:aa:bb:cc:dd:01"
#define MH_B "02:aa:bb:cc:dd:02"
#define MH_H "02:aa:bb:cc:dd:09"
#define MH_I "02:aa:bb:cc:dd:0a"
/* config_generate's own order (package/base-files bin/config_generate: generate_static_network, then per board.json network —
 * lct, host, host6 — `add network device` + name + macaddr BEFORE `delete network.$1; set network.$1='interface'`) */
#define MH_LO "config interface 'loopback'\n\toption device 'lo'\n\toption proto 'static'\n\toption ipaddr '127.0.0.1'\n" \
	"\toption netmask '255.0.0.0'\n\nconfig globals 'globals'\n\toption ula_prefix 'fd00:1:2::/48'\n\n"
#define MH_DEVSEC(nd, mac) "config device\n\toption name '" nd "'\n\toption macaddr '" mac "'\n\n"
#define MH_LCT "config interface 'lct'\n\toption device 'lct0'\n\toption proto 'static'\n\toption ipaddr '192.168.1.1'\n" \
	"\toption netmask '255.255.255.0'\n"
#define MH_HOST "config interface 'host'\n\toption device 'host'\n\toption proto 'none'\n"
#define MH_HOST6 "\nconfig interface 'host6'\n\toption device '@host'\n\toption proto 'none'\n"
/* r682's shape: config_generate's sections, 90-gpon-network's interface copies */
#define MH_GEN(dl, il, dh, ih) MH_LO MH_DEVSEC("lct0", dl) MH_LCT il "\n" MH_DEVSEC("host", dh) MH_HOST ih MH_HOST6
#define MH_IFMAC(v) "\toption macaddr '" v "'\n"

static void test_mac_home(void)
{
	static struct mh_res m;
	ucf_pkg p;
	struct arena a;
	char line[512];
	/* G1 — a fresh r684 configuration (config_generate's, no interface copy): both sections renamed IN PLACE, the order and
	 * every @device[N] index kept, both picks unchanged */
	mh_run("G1 fresh", MH_GEN(MH_A, "", MH_H, ""), &p, &a, &m);
	CHECK(m.pl[0].rename && m.pl[1].rename && m.pl[0].iface_mac == CO_MH_IF_NONE && m.pl[1].iface_mac == CO_MH_IF_NONE &&
	      str_eq(mh_get(&p, "lct0_dev", "macaddr"), MH_A) && str_eq(mh_get(&p, "host_dev", "macaddr"), MH_H) &&
	      str_eq(mh_get(&p, "@device[0]", "name"), "lct0") && str_eq(mh_get(&p, "@device[1]", "name"), "host") &&
	      str_eq(p.secs->next->next->name, "lct0_dev"),
	      "mac home G1: renamed in place, @device[0] still lct0's, @device[1] host's");
	CHECK(str_eq(m.before[0], m.after[0]) && str_eq(m.before[1], m.after[1]) && str_eq(m.after[0], MH_A) &&
	      str_eq(m.after[1], MH_H), "mac home G1: the picks unchanged (lct %s, host %s)", m.after[0], m.after[1]);
	CHECK(co_mac_home_note(&m.pl[0], "LCT", NULL, line, sizeof line) && strstr(line, "network.lct0_dev (named after its port)") &&
	      !strstr(line, "02:"), "mac home G1: the log line names the home, no value: %s", line);
	/* G2 — r682 kept settings, the copies equal (90-gpon-network's derivation = config_generate's): copies gone, nothing moves */
	mh_run("G2 r682 equal", MH_GEN(MH_A, MH_IFMAC(MH_A), MH_H, MH_IFMAC(MH_H)), &p, &a, &m);
	CHECK(m.pl[0].iface_mac == CO_MH_IF_DROPPED && m.pl[1].iface_mac == CO_MH_IF_DROPPED &&
	      str_eq(mh_get(&p, "lct", "macaddr"), "-") && str_eq(mh_get(&p, "host", "macaddr"), "-") &&
	      str_eq(m.before[0], m.after[0]) && str_eq(m.before[1], m.after[1]),
	      "mac home G2: both copies removed, both picks unchanged");
	CHECK(m.pl[1].dropped == CO_MH_DROP_SAME && co_mac_home_note(&m.pl[1], "Host", MH_H, line, sizeof line) &&
	      str_eq(line, "Host MAC: its setting is the device section network.host_dev (named after its port); "
		     "network.host.macaddr, a copy of the same address, removed."), "mac home G2: %s", line);
	/*@ G3 — THE TESTER'S SHAPE, both interfaces: the homes and the copies differ. The device sections were in force (netifd;
	 * ME 134 reported host's) — they stay; lct's pick unchanged; host's pick is the device section's (the IP-host filter, which
	 * read the copy on r682, now admits it: N3.md §2 S4) */
	mh_run("G3 tester differ", MH_GEN(MH_A, MH_IFMAC(MH_B), MH_H, MH_IFMAC(MH_I)), &p, &a, &m);
	CHECK(m.pl[0].iface_mac == CO_MH_IF_DROPPED && m.pl[1].iface_mac == CO_MH_IF_DROPPED &&
	      str_eq(mh_get(&p, "lct0_dev", "macaddr"), MH_A) && str_eq(mh_get(&p, "host_dev", "macaddr"), MH_H) &&
	      str_eq(m.before[0], MH_A) && str_eq(m.after[0], MH_A) && str_eq(m.after[1], MH_H) && str_eq(m.before[1], MH_H),
	      "mac home G3: the device sections' values kept (lct %s, host %s)", m.after[0], m.after[1]);
	/* N4 (N3's second reader, N2): the host copy that differed WAS r682's IP-host filter and ethaddr — the line says what it
	 * held and the key that uses it; its last sentence only when the boot loader's ethaddr holds exactly that address */
	CHECK(m.pl[1].dropped == CO_MH_DROP_DIFFERS && co_mac_home_note(&m.pl[1], "Host", MH_I, line, sizeof line) &&
	      str_eq(line, "Host MAC: its setting is the device section network.host_dev (named after its port). "
		     "network.host.macaddr held a different address than the one the module uses (its device section's) and was "
		     "removed. To use it, set network.host_dev.macaddr. The boot loader's ethaddr still holds it: a reset to defaults "
		     "starts from it.") && !strstr(line, "02:") && !strstr(line, "not in force"), "mac home G3: %s", line);
	CHECK(co_mac_home_note(&m.pl[1], "Host", MH_H, line, sizeof line) && strstr(line, "To use it, set network.host_dev.macaddr.") &&
	      !strstr(line, "ethaddr"), "mac home G3: ethaddr holds another address -> no reset sentence: %s", line);
	CHECK(co_mac_home_note(&m.pl[1], "Host", NULL, line, sizeof line) && !strstr(line, "ethaddr"),
	      "mac home G3: ethaddr not known -> no reset sentence: %s", line);
	CHECK(co_mac_home_note(&m.pl[1], "Host", "02-AA-BB-CC-DD-0A", line, sizeof line) && !strstr(line, "ethaddr"),
	      "mac home G3: an ethaddr that is no MAC -> no reset sentence: %s", line);
	CHECK(co_mac_home_note(&m.pl[1], "Host", "02:AA:BB:CC:DD:0A", line, sizeof line) && strstr(line, "still holds it"),
	      "mac home G3: the same octets in upper case -> the reset sentence: %s", line);
	CHECK(m.pl[0].dropped == CO_MH_DROP_DIFFERS && co_mac_home_note(&m.pl[0], "LCT", MH_I, line, sizeof line) &&
	      strstr(line, "network.lct.macaddr held a different address") && strstr(line, "set network.lct0_dev.macaddr.") &&
	      !strstr(line, "ethaddr"), "mac home G3 lct: %s", line);
	/* G4 — the homes hold no MAC (an owner removed it in LuCI), the copies usable: they were in force (lct: r682's resolver
	 * programmed it; host: omcid's filter admitted it) — they move in; the picks unchanged */
	mh_run("G4 home empty", MH_LO "config device\n\toption name 'lct0'\n\n" MH_LCT MH_IFMAC(MH_B)
	       "\nconfig device\n\toption name 'host'\n\n" MH_HOST MH_IFMAC(MH_I), &p, &a, &m);
	CHECK(m.pl[0].iface_mac == CO_MH_IF_MOVED && m.pl[1].iface_mac == CO_MH_IF_MOVED &&
	      str_eq(mh_get(&p, "lct0_dev", "macaddr"), MH_B) && str_eq(mh_get(&p, "host_dev", "macaddr"), MH_I) &&
	      str_eq(mh_get(&p, "lct", "macaddr"), "-") && str_eq(mh_get(&p, "host", "macaddr"), "-") &&
	      str_eq(m.after[0], MH_B) && str_eq(m.after[1], MH_I), "mac home G4: the copies moved into the homes");
	/* G5 — unusable homes (zero / multicast), usable copies: moved */
	mh_run("G5 home unusable", MH_GEN("00:00:00:00:00:00", MH_IFMAC(MH_B), "01:00:5e:00:00:01", MH_IFMAC(MH_I)), &p, &a, &m);
	CHECK(m.pl[0].iface_mac == CO_MH_IF_MOVED && m.pl[1].iface_mac == CO_MH_IF_MOVED &&
	      str_eq(mh_get(&p, "lct0_dev", "macaddr"), MH_B) && str_eq(mh_get(&p, "host_dev", "macaddr"), MH_I),
	      "mac home G5: an unusable home takes the usable copy");
	/* G6 — nothing usable: the copies go, the homes keep what they had; the picks (the derivation) unchanged */
	mh_run("G6 nothing usable", MH_GEN("ff:ff:ff:ff:ff:ff", MH_IFMAC("00:00:00:00:00:00"), "zz", MH_IFMAC("02-aa-bb-cc-dd-0a")),
	       &p, &a, &m);
	CHECK(m.pl[0].iface_mac == CO_MH_IF_DROPPED && m.pl[1].iface_mac == CO_MH_IF_DROPPED &&
	      str_eq(mh_get(&p, "lct0_dev", "macaddr"), "ff:ff:ff:ff:ff:ff") && str_eq(mh_get(&p, "host_dev", "macaddr"), "zz") &&
	      str_eq(m.before[0], m.after[0]) && str_eq(m.after[0], "02:11:22:33:46:55") && str_eq(m.after[1], MH_ETH) &&
	      m.src_after[1] == OMNG_MAC_SRC_ETHADDR, "mac home G6: nothing usable -> the derivation (lct %s, host %s)", m.after[0],
	      m.after[1]);
	CHECK(m.pl[1].dropped == CO_MH_DROP_UNUSABLE && co_mac_home_note(&m.pl[1], "Host", MH_ETH, line, sizeof line) &&
	      str_eq(line, "Host MAC: its setting is the device section network.host_dev (named after its port); "
		     "network.host.macaddr, which held no usable address, removed."), "mac home G6: %s", line);
	/* G7 — NO device section (LuCI's Devices tab removed it, or a configuration older than r604): nothing is made, the file is
	 * the same, the resolver reads the interfaces' own MACs */
	mh_run("G7 no device section", MH_LO MH_LCT MH_IFMAC(MH_B) "\toption mtu '1400'\n\n" MH_HOST MH_IFMAC(MH_I), &p, &a, &m);
	CHECK(!m.pl[0].sec && !m.pl[1].sec && !m.pl[0].why[0] && !m.pl[1].why[0] && str_eq(mh_get(&p, "lct", "macaddr"), MH_B) &&
	      str_eq(mh_get(&p, "lct", "mtu"), "1400") && str_eq(m.after[0], MH_B) && str_eq(m.after[1], MH_I) &&
	      m.src_after[0] == OMNG_MAC_SRC_IFACE && m.src_after[1] == OMNG_MAC_SRC_IFACE,
	      "mac home G7: no device section -> nothing changed, the interfaces' MACs read (netifd's rule)");
	/*@ G8 — a device section with 15 more options (the reader's D1: 18 ops dropped the rest of the plan) + a copy: ONE rename,
	 * every option kept in order */
	mh_run("G8 many options", MH_LO "config device\n\toption name 'lct0'\n\toption mtu '1500'\n\toption mtu6 '1500'\n"
	       "\toption txqueuelen '1000'\n\toption ipv6 '1'\n\toption promisc '0'\n\toption rpfilter 'loose'\n"
	       "\toption acceptlocal '0'\n\toption igmpversion '2'\n\toption mldversion '1'\n\toption neighreachabletime '30000'\n"
	       "\toption neighgcstaletime '60'\n\toption dadtransmits '1'\n\toption multicast '1'\n\toption sendredirects '1'\n"
	       "\tlist ipv6_addr 'x'\n\toption macaddr '" MH_A "'\n\n" MH_LCT MH_IFMAC(MH_B), &p, &a, &m);
	CHECK(strstr(mh_export(&p), "\nconfig device 'lct0_dev'\n\toption name 'lct0'\n\toption mtu '1500'\n\toption mtu6 '1500'\n"
	      "\toption txqueuelen '1000'\n\toption ipv6 '1'\n\toption promisc '0'\n\toption rpfilter 'loose'\n"
	      "\toption acceptlocal '0'\n\toption igmpversion '2'\n\toption mldversion '1'\n\toption neighreachabletime '30000'\n"
	      "\toption neighgcstaletime '60'\n\toption dadtransmits '1'\n\toption multicast '1'\n\toption sendredirects '1'\n"
	      "\tlist ipv6_addr 'x'\n\toption macaddr '" MH_A "'\n") && !strstr(mh_export(&p), "config device\n") &&
	      str_eq(mh_get(&p, "lct", "macaddr"), "-") && co_mac_home_changes(&m.pl[0]) == 2 && str_eq(m.after[0], MH_A),
	      "mac home G8: every option and list kept in order through the rename, the copy removed: %s", mh_export(&p));
	/*@ G9 — two sections name each netdev (netifd applies the LAST): the earlier ones deleted, the last renamed, the picks
	 * (netifd's) unchanged */
	mh_run("G9 two sections each", MH_LO MH_DEVSEC("lct0", "02:00:00:00:00:11") MH_DEVSEC("host", "02:00:00:00:00:12") MH_LCT
	       "\n" MH_HOST "\n" MH_DEVSEC("lct0", MH_A) MH_DEVSEC("host", MH_H), &p, &a, &m);
	CHECK(m.pl[0].dups == 1 && m.pl[1].dups == 1 && str_eq(mh_get(&p, "lct0_dev", "macaddr"), MH_A) &&
	      str_eq(mh_get(&p, "host_dev", "macaddr"), MH_H) && !strstr(mh_export(&p), "02:00:00:00:00:1") &&
	      str_eq(m.before[0], MH_A) && str_eq(m.before[1], MH_H) && str_eq(m.after[0], MH_A) && str_eq(m.after[1], MH_H),
	      "mac home G9: the ignored sections deleted, netifd's renamed: %s", mh_export(&p));
	CHECK(co_mac_home_note(&m.pl[0], "LCT", NULL, line, sizeof line) && strstr(line, "1 more device section for lct0"),
	      "mac home G9: %s", line);
	/* G10 — already so: nothing, nothing logged */
	mh_run("G10 already so", MH_LO "config device 'lct0_dev'\n\toption name 'lct0'\n\toption macaddr '" MH_A "'\n\n" MH_LCT
	       "\nconfig device 'host_dev'\n\toption name 'host'\n\toption macaddr '" MH_H "'\n\n" MH_HOST, &p, &a, &m);
	CHECK(!m.pl[0].sec && !m.pl[1].sec && !co_mac_home_note(&m.pl[0], "LCT", NULL, line, sizeof line), "mac home G10: nothing due");
	/* G11 — the name lct0_dev taken by another section: lct left as it is (why said), host still done */
	mh_run("G11 name taken", MH_LO "config interface 'lct0_dev'\n\toption proto 'none'\n\n" MH_DEVSEC("lct0", MH_A) MH_LCT
	       MH_IFMAC(MH_B) "\n" MH_DEVSEC("host", MH_H) MH_HOST MH_IFMAC(MH_I), &p, &a, &m);
	CHECK(!m.pl[0].sec && strstr(m.pl[0].why, "not the device section") && str_eq(mh_get(&p, "lct", "macaddr"), MH_B) &&
	      m.pl[1].sec && str_eq(mh_get(&p, "host_dev", "macaddr"), MH_H) &&
	      co_mac_home_note(&m.pl[0], "LCT", NULL, line, sizeof line) && strstr(line, "LCT MAC left where it is"),
	      "mac home G11: %s", line);
	/* G12 — a netdev the plan cannot name (an alias) / none */
	mh_load(&p, &a, MH_GEN(MH_A, "", MH_H, ""));
	co_mac_home_plan(&p, "lct", "@host", &m.pl[0]);
	co_mac_home_plan(&p, "lct", "", &m.pl[1]);
	CHECK(!m.pl[0].sec && m.pl[0].why[0] && !m.pl[1].sec && !m.pl[1].why[0], "mac home G12: no plain netdev name -> nothing");
	/* G13 — the resolver reads the interface's MAC ONLY where no device section names the netdev (netifd's rule): a device
	 * section without a MAC beside a usable copy -> the copy is not read, the pick is the derivation (the migration moves such
	 * a copy into the home: G4, so a migrated configuration never has this shape) */
	mh_load(&p, &a, MH_LO "config device\n\toption name 'host'\n\n" MH_HOST MH_IFMAC(MH_I));
	mh_pick(&p, 1, line, &m.src_after[1]);
	CHECK(m.src_after[1] == OMNG_MAC_SRC_ETHADDR && str_eq(line, MH_ETH),
	      "mac home G13: a device section names host -> network.host.macaddr is not read (%s)", line);
	/* G14 / G15 — N4 (N3's second reader, N1): a section ALREADY CALLED <netdev>_dev that is a device section of the netdev, but
	 * not the last one (netifd's): until N4 the plan refused on every run ("not the device section", false) and the home's key
	 * named the section netifd ignores. It is one of the ignored sections: deleted, the last one renamed in its place; the
	 * picks (netifd's: the last section's) unchanged */
	mh_run("G14 named home not in force", MH_LO "config device 'lct0_dev'\n\toption name 'lct0'\n\toption macaddr '"
	       "02:00:00:00:00:11'\n\n" MH_DEVSEC("lct0", MH_A) MH_LCT "\nconfig device 'host_dev'\n\toption name 'host'\n\toption "
	       "macaddr '02:00:00:00:00:12'\n\n" MH_HOST "\nconfig device 'myhost'\n\toption name 'host'\n\toption macaddr '" MH_H
	       "'\n", &p, &a, &m);
	CHECK(m.pl[0].sec && m.pl[1].sec && !m.pl[0].why[0] && !m.pl[1].why[0] && m.pl[0].dups == 1 && m.pl[1].dups == 1 &&
	      m.pl[0].rename && m.pl[1].rename && str_eq(mh_get(&p, "lct0_dev", "macaddr"), MH_A) &&
	      str_eq(mh_get(&p, "host_dev", "macaddr"), MH_H) && str_eq(mh_get(&p, "myhost", NULL), "-") &&
	      !strstr(mh_export(&p), "02:00:00:00:00:1") && str_eq(m.before[0], MH_A) && str_eq(m.after[0], MH_A) &&
	      str_eq(m.before[1], MH_H) && str_eq(m.after[1], MH_H),
	      "mac home G14: the named section netifd ignored deleted, netifd's renamed into its name: %s", mh_export(&p));
	CHECK(str_eq(mh_get(&p, "@device[0]", "name"), "lct0") && str_eq(mh_get(&p, "@device[1]", "name"), "host") &&
	      str_eq(mh_get(&p, "@device[2]", NULL), "-"), "mac home G14: one device section per netdev left");
	CHECK(co_mac_home_note(&m.pl[1], "Host", NULL, line, sizeof line) && strstr(line, "1 more device section for host") &&
	      strstr(line, "network.host_dev (named after its port)"), "mac home G14: %s", line);
	/* G15 — the same name on a `config device` of ANOTHER netdev (and one without a name): not this netdev's section — the
	 * refusal stays, its reason true */
	mh_run("G15 named home of another netdev", MH_LO "config device 'lct0_dev'\n\toption name 'eth9'\n\n" MH_DEVSEC("lct0", MH_A)
	       MH_LCT "\nconfig device 'host_dev'\n\n" MH_DEVSEC("host", MH_H) MH_HOST, &p, &a, &m);
	CHECK(!m.pl[0].sec && !m.pl[1].sec && strstr(m.pl[0].why, "a section named lct0_dev exists that is not the device section of "
	      "lct0") && strstr(m.pl[1].why, "not the device section of host") && str_eq(mh_get(&p, "lct0_dev", "name"), "eth9") &&
	      str_eq(m.after[0], MH_A) && str_eq(m.after[1], MH_H), "mac home G15: refused, said why: %s", m.pl[0].why);
	/* G16 — the home already named, a usable copy of ANOTHER address (written after the migration, e.g. by hand): the line is
	 * the copy's sentence alone */
	mh_run("G16 named home, other copy", MH_LO "config device 'host_dev'\n\toption name 'host'\n\toption macaddr '" MH_H
	       "'\n\n" MH_HOST MH_IFMAC(MH_I), &p, &a, &m);
	CHECK(m.pl[1].sec && !m.pl[1].rename && !m.pl[1].dups && m.pl[1].dropped == CO_MH_DROP_DIFFERS &&
	      co_mac_home_note(&m.pl[1], "Host", MH_I, line, sizeof line) &&
	      str_eq(line, "Host MAC: network.host.macaddr held a different address than the one the module uses (its device "
		     "section's) and was removed. To use it, set network.host_dev.macaddr. The boot loader's ethaddr still holds it: "
		     "a reset to defaults starts from it.") && str_eq(m.after[1], MH_H), "mac home G16: %s", line);
}

int main(int argc, char **argv
#ifndef HOST_TEST
	 , char **envp
#endif
);
int main(int argc, char **argv
#ifndef HOST_TEST
	 , char **envp
#endif
)
{
#ifndef HOST_TEST
	(void)envp;
#endif
	if (argc < 2) {
		OUT("usage: co_test <vectors dir> [env dumps]\n");
		return 2;
	}
	test_pure();
	test_inflate(argv[1]);
	test_goi(argv[1]);
	test_real(argc, argv);
	test_ident();
	test_ploam(argv[1]);
	test_stall();
	test_boot_values();
	test_boot_config_values();
	test_mac();
	test_mac_home();
	test_unexport();
	OUT("co_test (%s): %d pass / %d fail\n",
#ifdef HOST_TEST
	    "host x86_64",
#else
	    "MIPS o32 BE",
#endif
	    g_pass, g_fail);
	return g_fail ? 1 : 0;
}
