/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ft_test.c — unit tests of ft_core.c, `omng flash_test`'s pure tier (W840, TASKS #638 step 5). Host x86_64 + ASan/UBSan and
 * MIPS under qemu. Every assertion name starts with "ft:"; the mutation runner (test/ft_mutate.py) keys on them.
 *
 * Every expected value is stated by hand beside the case: the spare's /proc/mtd and mtdparts= (DATA, the spare r658 2026-10-21:
 * `7424k(linux),8192k(image1)`, mtd2 linux @786432, mtd6 image1 @8388608), the slot windows of this board, the refusal codes,
 * flash_bad's text, the pattern bytes. The engine runs on an IN-MEMORY fake NOR (program = AND, erase = 0xFF, a program count per
 * 16-byte unit for the door's ECCDI) with each fault class; the env is a call log.
 */
#include "ft.h"
#include "omng_status.h"
#include "str/str.h"
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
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

static const char MTD_SPARE[] = "dev:    size   erasesize  name\n"
				"mtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
				"mtd2: 00740000 00010000 \"linux\"\nmtd3: 001f0000 00010000 \"kernel\"\n"
				"mtd4: 00550000 00010000 \"rootfs\"\nmtd5: 000b0000 00010000 \"rootfs_data\"\n"
				"mtd6: 00800000 00010000 \"image1\"\n";
static const s64 OFF_SPARE[] = { 0, 262144, 786432, 786432, 2818048, 7667712, 8388608 };
static const char CMD0[] = "console=ttyLTQ0,115200 rootfstype=erofs mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),"
			   "8192k(image1) init=/etc/preinit\n";
static const char MOUNTS[] = "/dev/root /rom erofs ro,relatime 0 0\nproc /proc proc rw 0 0\n";

static void spare_facts(struct ft_facts *f)
{
	memset(f, 0, sizeof *f);
	expect(ft_rows_set(f, (int)mtd_rows(MTD_SPARE, sizeof MTD_SPARE - 1, f->m, FT_MTD_MAX)) && f->nm == 7, "ft:mtd.parse");
	for (u32 i = 0; i < f->nm; i++) f->m[i].offset = OFF_SPARE[i];
	f->cmdline_read = ft_parse_cmdline(CMD0, f);
	f->mounts_read = true;
	f->root_flash = ft_root_is_flash(MOUNTS);
	f->env_read = true;
	f->committed = 0;
	f->valid[0] = f->valid[1] = 1;
}

static void t_facts(void)
{
	struct ft_facts f;
	spare_facts(&f);
	expect(str_eq(f.m[6].name, "image1") && f.m[6].size == 0x800000 && f.m[6].erasesize == 0x10000, "ft:mtd.row");
	expect(str_eq(f.mtdparts, "sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)"), "ft:cmdline.value");
	expect(f.root_flash, "ft:mounts.flash");
	expect(!ft_root_is_flash("rootfs / rootfs rw 0 0\n"), "ft:mounts.ram");
	expect(ft_mtdparts_booted("sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)") == 0, "ft:mtdparts.booted0");
	expect(ft_mtdparts_booted("sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)") == 1, "ft:mtdparts.booted1");
	expect(ft_mtdparts_booted("sflash:256k(uboot)ro,512k(uboot_env),0x740000(linux)") == 0, "ft:mtdparts.hex");
	expect(ft_mtdparts_booted("spi0.0:8192k@0x800000(linux)") == 1, "ft:mtdparts.at");
	expect(ft_mtdparts_booted("sflash:256k(uboot)ro,512k(uboot_env)") == -1, "ft:mtdparts.nolinux");
	expect(ft_mtdparts_booted("sflash:256k(uboot),256k(linux)") == -1, "ft:mtdparts.notslot");
	expect(ft_mtdparts_booted("") == -1, "ft:mtdparts.empty");
	struct ft_facts g;
	memset(&g, 0, sizeof g);
	expect(!ft_parse_cmdline("console=ttyLTQ0 root=/dev/ram\n", &g) && !g.mtdparts[0], "ft:cmdline.absent");
	expect(ft_parse_cmdline("mtdparts=a:1k(x) mtdparts=sflash:7424k@0xc0000(linux)\n", &g) &&
	       str_eq(g.mtdparts, "sflash:7424k@0xc0000(linux)"), "ft:cmdline.last");
}

/* the document's "refused" list (ft_render) for a target refused with `bits` is exactly `want` */
static bool refused_is(u32 bits, const char *want)
{
	static struct ft_run r;
	static char ob[32768];
	char w[160];
	strbuf sb;
	memset(&r, 0, sizeof r);
	r.t.refuse = bits;
	struct ft_doc_in d = { &r, NULL, false, 0 };
	sb_init(&sb, ob, sizeof ob);
	ft_render(&sb, &d);
	snprintf(w, sizeof w, "\"refused\":[%s]", want);
	return sb_ok(&sb) && strstr(ob, w) != NULL;
}

static void t_decide(void)
{
	struct ft_facts f;
	struct ft_target t;
	spare_facts(&f);
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == 0 && t.slot == 1 && t.booted == 0 && t.mtd == 6 && t.off == 0x800000 && t.size == 0x800000 &&
	       t.blocks == 128, "ft:decide.spare_free");
	ft_decide(&f, 1, &t);
	expect(t.refuse == 0 && t.slot == 1, "ft:decide.spare_1");
	ft_decide(&f, 0, &t);
	expect((t.refuse & OMNG_FR_BOOTED) && (t.refuse & OMNG_FR_NO_SLOT) && (t.refuse & OMNG_FR_STARTS_TARGET), "ft:decide.booted");

	/* the boundary moved (image1 at 9 MiB, `omng flash_map layout`): the table on the command line places the slots */ /*@ W950 */
	{
		static const char M9[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
					 "mtd2: 00840000 00010000 \"linux\"\nmtd3: 001f0000 00010000 \"kernel\"\nmtd4: 00650000 00010000 \"rootfs\"\n"
					 "mtd5: 001b0000 00010000 \"rootfs_data\"\nmtd6: 00700000 00010000 \"image1\"\n";
		static const s64 O9[] = { 0, 262144, 786432, 786432, 2818048, 7667712, 9437184 };
		spare_facts(&f);
		ft_rows_set(&f, (int)mtd_rows(M9, sizeof M9 - 1, f.m, FT_MTD_MAX));
		for (u32 i = 0; i < f.nm; i++) f.m[i].offset = O9[i];
		ft_parse_cmdline("mtdparts=sflash:256k(uboot)ro,512k(uboot_env),8448k(linux),7168k(image1)", &f);
		expect(ft_boundary(f.mtdparts) == 0x900000, "ft:boundary.moved");
		ft_decide(&f, FT_WANT_FREE, &t);
		expect(t.refuse == 0 && t.slot == 1 && t.off == 0x900000 && t.size == 0x700000 && t.blocks == 112, "ft:decide.moved");
		/* the kernel's table and the command line disagree on the boundary: the slot is not where U-Boot put it */
		ft_parse_cmdline("mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)", &f);
		ft_decide(&f, FT_WANT_FREE, &t);
		expect((t.refuse & OMNG_FR_WINDOW) != 0, "ft:decide.moved_mismatch");
		/* the single-slot layout: one partition, nothing to test */
		static const char MS[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
					 "mtd2: 00f40000 00010000 \"linux\"\nmtd3: 001f0000 00010000 \"kernel\"\nmtd4: 00d50000 00010000 \"rootfs\"\n"
					 "mtd5: 008b0000 00010000 \"rootfs_data\"\n";
		spare_facts(&f);
		ft_rows_set(&f, (int)mtd_rows(MS, sizeof MS - 1, f.m, FT_MTD_MAX));
		for (u32 i = 0; i < f.nm; i++) f.m[i].offset = O9[i];
		ft_parse_cmdline("mtdparts=sflash:256k(uboot)ro,512k(uboot_env),15616k(linux)", &f);
		expect(ft_boundary(f.mtdparts) == FT_FLASH_END && ft_mtdparts_booted(f.mtdparts) == 0, "ft:boundary.single");
		ft_decide(&f, FT_WANT_FREE, &t);
		expect(t.refuse == OMNG_FR_SINGLE && t.booted == 0, "ft:decide.single");
		expect(refused_is(t.refuse, "\"single_slot\""), "ft:decide.single_name");
		/* ONE firmware partition (a Zyxel PMG3000-D20B on our image: "linux" from 0x70000, 8 MiB): one_slot alone, nothing else */
		static const char M1[] = "dev:    size   erasesize  name\nmtd0: 00060000 00010000 \"uboot\"\nmtd1: 00010000 00010000 \"uboot_env\"\n"
					 "mtd2: 00780000 00010000 \"linux\"\nmtd3: 00010000 00010000 \"SECTION_EGIS\"\n";
		static const s64 O1[] = { 0, 0x60000, 0x70000, 0x7F0000 };
		spare_facts(&f);
		ft_rows_set(&f, (int)mtd_rows(M1, sizeof M1 - 1, f.m, FT_MTD_MAX));
		for (u32 i = 0; i < f.nm; i++) f.m[i].offset = O1[i];
		ft_parse_cmdline("mtdparts=sflash:384k(uboot),64k(uboot_env),7680k(linux),64k(SECTION_EGIS)", &f);
		ft_decide(&f, FT_WANT_FREE, &t);
		expect(t.refuse == OMNG_FR_ONE_SLOT && t.slot == -1 && refused_is(t.refuse, "\"one_slot\""), "ft:decide.one_slot");
	}
	/* the part's limits: known only where its datasheet's are here; another part keeps its name, unknown (refused by the program) */
	{
		struct ft_part_caps c;
		ft_part_caps("gd25q64", false, false, &c);
		expect(c.known && c.erase_max_ms == 2100 && c.prog_max_ms == 750, "ft:caps.gd25q64");
		ft_part_caps("mx25l12805d", false, false, &c);
		expect(!c.known && str_eq(c.name, "mx25l12805d") && !c.erase_max_ms && !c.prog_max_ms, "ft:caps.no_limits");
	}

	spare_facts(&f);
	f.committed = 1;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_STARTS_TARGET, "ft:decide.starts_target");
	f.committed = -1;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_START_UNSET, "ft:decide.start_unset");

	spare_facts(&f);
	f.root_flash = false;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_RAM_BOOT, "ft:decide.ram_boot");

	spare_facts(&f);
	f.mtdparts[0] = 0;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect((t.refuse & OMNG_FR_NO_CMDLINE) && (t.refuse & OMNG_FR_RUNNING_UNKNOWN) && t.booted == -1, "ft:decide.no_cmdline");

	/* U-Boot booted image1 (mtdparts says so) but the kernel's table calls 0xC0000 "linux" (the pre-r518 fallback) */
	spare_facts(&f);
	ft_parse_cmdline("mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)", &f);
	ft_decide(&f, FT_WANT_FREE, &t);
	expect((t.refuse & OMNG_FR_RUNNING_UNKNOWN) && t.booted == -1, "ft:decide.disagree");

	spare_facts(&f);
	f.valid[0] = 0;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_RUNNING_INVALID, "ft:decide.running_invalid");

	spare_facts(&f);
	f.flash_bad_present = true;
	strlcpy(f.flash_bad, "image1:3,9", sizeof f.flash_bad);
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_RETIRED, "ft:decide.retired");
	strlcpy(f.flash_bad, "image0:3", sizeof f.flash_bad);
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == 0, "ft:decide.retired_other");

	spare_facts(&f);
	f.env_read = false;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_ENV, "ft:decide.env");

	/* hostile tables: a partition NAMED image1 over the env, over U-Boot, at the wrong size / erase size */
	spare_facts(&f);
	f.m[6].offset = 0x40000;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == (OMNG_FR_MTD1 | OMNG_FR_WINDOW), "ft:decide.mtd1");
	f.m[6].offset = 0x80000;
	f.m[6].size = 0x10000;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == (OMNG_FR_MTD1 | OMNG_FR_WINDOW), "ft:decide.mtd1_inside");
	f.m[6].offset = 0;
	f.m[6].size = 0x800000;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == (OMNG_FR_MTD0 | OMNG_FR_MTD1 | OMNG_FR_WINDOW), "ft:decide.mtd0");
	f.m[6].offset = 0x10000;
	f.m[6].size = 0x20000;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == (OMNG_FR_MTD0 | OMNG_FR_WINDOW), "ft:decide.mtd0_only");
	spare_facts(&f);
	f.m[6].erasesize = 0x40000;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_WINDOW, "ft:decide.erasesize");
	spare_facts(&f);
	f.m[6].offset = -1;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == OMNG_FR_WINDOW, "ft:decide.offset_unknown");
	/* two partitions named image1: ambiguous */
	spare_facts(&f);
	f.m[5] = f.m[6];
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse & OMNG_FR_NO_SLOT, "ft:decide.ambiguous");

	/* the image1-booted layout (addmtdparts1): the free slot is image0 at 0xC0000 */
	memset(&f, 0, sizeof f);
	{
		static const char B1[] = "mtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
					 "mtd2: 00740000 00010000 \"image0\"\nmtd3: 00800000 00010000 \"linux\"\n";
		ft_rows_set(&f, (int)mtd_rows(B1, sizeof B1 - 1, f.m, FT_MTD_MAX));
	}
	f.m[0].offset = 0;
	f.m[1].offset = 0x40000;
	f.m[2].offset = 0xC0000;
	f.m[3].offset = 0x800000;
	f.cmdline_read = ft_parse_cmdline("mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)", &f);
	f.mounts_read = f.root_flash = f.env_read = true;
	f.committed = 1;
	f.valid[0] = f.valid[1] = 1;
	ft_decide(&f, FT_WANT_FREE, &t);
	expect(t.refuse == 0 && t.slot == 0 && t.booted == 1 && t.mtd == 2 && t.blocks == 116, "ft:decide.image1_booted");

	expect(refused_is(OMNG_FR_MTD0, "\"mtd0\"") && refused_is(OMNG_FR_BOOTED, "\"booted\""), "ft:refusal.names");
}

static void t_bad(void)
{
	char o[128];
	u32 bl[20];
	expect(ft_bad_names("image1:5,17", 1) && !ft_bad_names("image1:5,17", 0), "ft:bad.names");
	expect(ft_bad_names("image0:3 image1", 1) && ft_bad_names("image0:3 image1", 0), "ft:bad.names2");
	expect(!ft_bad_names("image10:1 ximage1", 1) && !ft_bad_names(NULL, 1) && !ft_bad_names("", 0), "ft:bad.strict");
	bl[0] = 5;
	bl[1] = 17;
	expect(!ft_bad_compose(NULL, 1, bl, 2, o, sizeof o) && str_eq(o, "image1:5,17"), "ft:bad.compose");
	expect(!ft_bad_compose("image0:3 image1:9", 1, bl, 2, o, sizeof o) && str_eq(o, "image0:3 image1:5,17"), "ft:bad.replace");
	for (u32 i = 0; i < 20; i++) bl[i] = i;
	expect(!ft_bad_compose("", 0, bl, 20, o, sizeof o) && str_eq(o, "image0:0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,+4"),
	       "ft:bad.cap");
	expect(ft_bad_compose("", 0, bl, 20, o, 10) == -1, "ft:bad.fit");
}

static void t_patterns(void)
{
	u8 p[FT_MAX_PATTERNS], b[16];
	u32 n;
	expect(!ft_patterns_parse("quick", p, &n) && n == 1 && p[0] == FT_P_ZERO, "ft:pat.quick");
	expect(!ft_patterns_parse("full", p, &n) && n == 4 && p[0] == FT_P_55 && p[1] == FT_P_AA && p[2] == FT_P_ADDR &&
	       p[3] == FT_P_PRNG, "ft:pat.full");
	expect(!ft_patterns_parse("aa,00", p, &n) && n == 2 && p[0] == FT_P_AA && p[1] == FT_P_ZERO, "ft:pat.list");
	expect(ft_patterns_parse("aa,ff", p, &n) && ft_patterns_parse("", p, &n) && ft_patterns_parse("00,00,00,00,00,00,00", p, &n),
	       "ft:pat.bad");
	ft_fill(FT_P_ADDR, 0, 0x800010, b, 8);
	expect(b[0] == 0 && b[1] == 0x80 && b[2] == 0 && b[3] == 0x10 && b[7] == 0x14, "ft:pat.addr");
	ft_fill(FT_P_55, 0, 0, b, 4);
	expect(b[0] == 0x55 && b[3] == 0x55, "ft:pat.55");
	u8 c[8];
	ft_fill(FT_P_PRNG, 1, 0x800000, b, 8);
	ft_fill(FT_P_PRNG, 2, 0x800000, c, 8);
	expect(memcmp(b, c, 8) != 0, "ft:pat.prng_seed");
	ft_fill(FT_P_PRNG, 1, 0x800000, c, 8);
	expect(memcmp(b, c, 8) == 0, "ft:pat.prng_repeat");
}

/* ============================================================================================== the fake NOR */
#define FLASH (16u << 20)
static u8 *nor;
static u8 *pc;                          /* program count per unit since erase */
static struct {
	u32 erase_fail, prog_fail, read_fail, latch, ecc_unit, stuck1_addr, stuck0_addr, alias_from, alias_to, slow;
	int stuck1_bit, stuck0_bit;
	u32 env_fail_at;                    /* 1-based */
	u32 stop_after_ops;
	bool has_ecc, has_latch;
} FK;
static u32 base_abs, n_env, n_ops, first_erase_at_op, env_invalidate_at_op, now, last_blk, env_calls_before_erase;
static char envlog[512];
static u8 max_pc;

static u32 redir(u32 abs)
{
	if (FK.alias_from && (abs & ~(FT_BLOCK - 1)) == FK.alias_from) return FK.alias_to + (abs & (FT_BLOCK - 1));
	return abs;
}

static int f_erase(void *c, u32 off, u32 len)
{
	(void)c;
	u32 a = redir(base_abs + off);
	last_blk = a;
	n_ops++;
	if (!first_erase_at_op) {
		first_erase_at_op = n_ops;
		env_calls_before_erase = n_env;
	}
	now += a == FK.slow ? 900 : 92;
	u32 n = a == FK.erase_fail ? len / 2 : len;
	memset(nor + a, 0xff, n);
	memset(pc + a / 16, 0, n / 16);
	if (FK.stuck0_addr >= a && FK.stuck0_addr < a + len) nor[FK.stuck0_addr] &= (u8)~(1u << FK.stuck0_bit);
	return a == FK.erase_fail ? -EIO : 0;
}

static int f_program(void *c, u32 off, const u8 *b, u32 n)
{
	(void)c;
	u32 a = redir(base_abs + off);
	last_blk = a;
	n_ops++;
	now += 110;
	for (u32 i = 0; i < n; i++) nor[a + i] &= b[i];
	if (FK.stuck1_addr >= a && FK.stuck1_addr < a + n) nor[FK.stuck1_addr] |= (u8)(1u << FK.stuck1_bit);
	if (a == FK.prog_fail) nor[a + n / 2] |= 1;
	for (u32 u = 0; u < n / 16; u++) {
		if (pc[a / 16 + u] < 255) pc[a / 16 + u]++;
		if (pc[a / 16 + u] > max_pc) max_pc = pc[a / 16 + u];
	}
	return a == FK.prog_fail ? -EIO : 0;
}

static int f_read(void *c, u32 off, u8 *b, u32 n)
{
	(void)c;
	u32 a = redir(base_abs + off);
	if (a == FK.read_fail) return -EIO;
	memcpy(b, nor + a, n);
	return 0;
}

static int f_eccsr(void *c, u32 unit, u8 *o, u32 n)
{
	(void)c;
	if (!FK.has_ecc) return -EOPNOTSUPP;
	u32 a = redir(FT_ECC_MIN + unit * 16);
	for (u32 u = 0; u < n; u++) {
		u8 k = pc[a / 16 + u];
		o[u] = k > 1 ? 1 : 0;
		if (FK.ecc_unit && FK.ecc_unit / 16 == a / 16 + u && k == 1) o[u] |= 2;
	}
	return 0;
}

static int f_latch(void *c)
{
	(void)c;
	if (!FK.has_latch) return -EOPNOTSUPP;
	return FK.latch && last_blk == FK.latch;
}

static int f_env(void *c, const char *const *nm, const char *const *v, u32 n, char *why, u32 cap)
{
	(void)c;
	n_env++;
	if (FK.env_fail_at && n_env == FK.env_fail_at) {
		snprintf(why, cap, "injected");
		return -EIO;
	}
	for (u32 i = 0; i < n; i++) {
		size_t l = strlen(envlog);
		snprintf(envlog + l, sizeof envlog - l, "%s=%s;", nm[i], v[i]);
	}
	if (!strcmp(nm[0], "image1_is_valid")) env_invalidate_at_op = n_ops;
	return 0;
}

static u64 f_now(void *c)
{
	(void)c;
	return now;
}

static bool f_stop(void *c)
{
	(void)c;
	return FK.stop_after_ops && n_ops >= FK.stop_after_ops;
}

static const struct ft_ops OPS = { NULL, f_erase, f_program, f_read, f_eccsr, f_latch, f_env, f_now, f_stop, NULL };
static u8 bufA[FT_BLOCK], bufB[FT_BLOCK];

static int run_case(struct ft_run *r, const char *pats)
{
	struct ft_facts f;
	spare_facts(&f);
	memset(r, 0, sizeof *r);
	ft_decide(&f, FT_WANT_FREE, &r->t);
	ft_part_caps("s25fl128s1", FK.has_ecc, FK.has_latch, &r->caps);
	ft_patterns_parse(pats, r->pat, &r->npat);
	r->seed = 7;
	base_abs = (u32)r->t.off;
	memset(nor, 0x5a, FLASH);              /* every byte outside the slot must keep this */
	memset(pc, 1, FLASH / 16);
	n_env = n_ops = first_erase_at_op = env_invalidate_at_op = now = env_calls_before_erase = 0;
	max_pc = 0;
	envlog[0] = 0;
	ft_engine(r, &OPS, bufA, bufB);
	return ft_exit_code(r);
}

static bool outside_untouched(void)
{
	for (u32 i = 0; i < FLASH; i++) {
		if (i == 0x800000) i = FLASH;
		if (i < FLASH && nor[i] != 0x5a) return false;
	}
	return true;
}

static bool slot_erased(void)
{
	for (u32 i = 0x800000; i < FLASH; i++)
		if (nor[i] != 0xff) return false;
	return true;
}

static u32 failing(const struct ft_run *r, u32 *l)
{
	return ft_failing_blocks(r, l, FT_MAX_BLOCKS);
}

static void reset_faults(void)
{
	memset(&FK, 0, sizeof FK);
	FK.has_ecc = FK.has_latch = true;
}

static void t_engine(void)
{
	static struct ft_run r;
	u32 l[FT_MAX_BLOCKS];
	nor = malloc(FLASH);
	pc = malloc(FLASH / 16);
	if (!nor || !pc) {
		expect(0, "ft:engine.alloc");
		return;
	}

	reset_faults();
	expect(run_case(&r, "full") == 0, "ft:engine.pass.rc");
	expect(r.state == FT_S_DONE && failing(&r, l) == 0 && r.invalidated && !r.retired, "ft:engine.pass.state");
	expect(str_eq(envlog, "image1_is_valid=0;"), "ft:engine.pass.env_only_invalidate");
	expect(env_invalidate_at_op == 0 && env_calls_before_erase == 1, "ft:engine.invalidate_first");
	expect(r.ops == 128u * 5u + 128u * 4u, "ft:engine.ops");
	expect(slot_erased() && r.end_erased, "ft:engine.ends_erased");
	expect(outside_untouched(), "ft:engine.outside");
	expect(max_pc == 1, "ft:engine.program_once");
	{
		u32 eccdi = 0;
		for (u32 k = 0; k < 128; k++) eccdi += r.b[k].eccdi_units;
		expect(eccdi == 0, "ft:engine.no_eccdi");
	}

	reset_faults();
	FK.erase_fail = 0x800000 + 3 * FT_BLOCK;
	expect(run_case(&r, "quick") == 1, "ft:engine.erase_fail.rc");
	expect(failing(&r, l) == 1 && l[0] == 3 && (r.b[3].flags & FT_B_ERASE_FAIL) && r.retired, "ft:engine.erase_fail.block");
	expect(str_eq(envlog, "image1_is_valid=0;image1_is_valid=0;flash_bad=image1:3;"), "ft:engine.erase_fail.env");
	expect(outside_untouched() && max_pc == 1, "ft:engine.erase_fail.once");

	reset_faults();
	FK.prog_fail = 0x800000 + 10 * FT_BLOCK;
	expect(run_case(&r, "quick") == 1 && (r.b[10].flags & FT_B_PROG_FAIL) && (r.b[10].flags & FT_B_VERIFY_FAIL) &&
	       r.b[10].bits_stuck1 == 1, "ft:engine.prog_fail");

	reset_faults();
	FK.stuck1_addr = 0x800000 + 20 * FT_BLOCK + 77;
	FK.stuck1_bit = 3;
	expect(run_case(&r, "full") == 1 && failing(&r, l) == 1 && l[0] == 20 && (r.b[20].flags & FT_B_VERIFY_FAIL) &&
	       r.b[20].bits_stuck1 >= 1 && r.b[20].bits_stuck0 == 0, "ft:engine.stuck1");

	reset_faults();
	FK.stuck0_addr = 0x800000 + 30 * FT_BLOCK + 5;
	FK.stuck0_bit = 6;
	expect(run_case(&r, "quick") == 1 && (r.b[30].flags & FT_B_BLANK_FAIL) && r.b[30].bits_stuck0 >= 1, "ft:engine.stuck0");
	expect(!r.end_erased, "ft:engine.stuck0.not_erased");

	reset_faults();
	FK.ecc_unit = 0x800000 + 40 * FT_BLOCK + 32;
	expect(run_case(&r, "quick") == 1 && (r.b[40].flags & FT_B_ECC) && r.b[40].ecc_units == 1 &&
	       !(r.b[40].flags & FT_B_VERIFY_FAIL), "ft:engine.ecc");
	FK.has_ecc = false;
	expect(run_case(&r, "quick") == 0 && !(r.b[40].flags & FT_B_ECC), "ft:engine.ecc_invisible_without_ecc");

	reset_faults();
	FK.alias_from = 0x800000 + 50 * FT_BLOCK;
	FK.alias_to = 0x800000 + 51 * FT_BLOCK;
	/* addr alone: block 50's words AND block 51's = block 50's (0x0832xxxx & 0x0833xxxx), so only 51 differs; with prng
	 * both blocks differ */
	expect(run_case(&r, "addr") == 1 && (r.b[51].flags & FT_B_VERIFY_FAIL), "ft:engine.alias_addr");
	expect(run_case(&r, "full") == 1 && (r.b[50].flags & FT_B_VERIFY_FAIL) && (r.b[51].flags & FT_B_VERIFY_FAIL),
	       "ft:engine.alias");

	reset_faults();
	FK.latch = 0x800000 + 60 * FT_BLOCK;
	expect(run_case(&r, "quick") == 1 && (r.b[60].flags & FT_B_LATCH), "ft:engine.latch");

	reset_faults();
	FK.read_fail = 0x800000 + 70 * FT_BLOCK;
	expect(run_case(&r, "quick") == 1 && (r.b[70].flags & FT_B_READ_FAIL), "ft:engine.read_fail");

	reset_faults();
	FK.slow = 0x800000 + 80 * FT_BLOCK;
	expect(run_case(&r, "quick") == 0 && (r.b[80].flags & FT_B_SLOW_ERASE), "ft:engine.slow_not_failing");

	/* the invalidation fails: NOTHING is erased */
	reset_faults();
	FK.env_fail_at = 1;
	expect(run_case(&r, "full") == 2 && r.state == FT_S_FAILED && (r.errors & FT_E_ENV_INVALIDATE), "ft:engine.env_first.rc");
	expect(first_erase_at_op == 0 && n_ops == 0, "ft:engine.env_first.nothing_erased");

	/* the retirement fails: rc 2, the slot stays invalid */
	reset_faults();
	FK.erase_fail = 0x800000;
	FK.env_fail_at = 2;
	expect(run_case(&r, "quick") == 2 && (r.errors & FT_E_ENV_RETIRE) && !r.retired && r.invalidated, "ft:engine.env_retire");

	/* interrupted after 50 operations, with a failure already found: retired anyway */
	reset_faults();
	FK.erase_fail = 0x800000 + 2 * FT_BLOCK;
	FK.stop_after_ops = 50;
	expect(run_case(&r, "full") == 2 && r.state == FT_S_INTERRUPTED && r.retired && !r.end_erased, "ft:engine.interrupt");

	/* refused: the engine touches nothing */
	{
		struct ft_facts f;
		spare_facts(&f);
		f.committed = 1;
		memset(&r, 0, sizeof r);
		ft_decide(&f, FT_WANT_FREE, &r.t);
		ft_patterns_parse("quick", r.pat, &r.npat);
		n_env = n_ops = 0;
		ft_engine(&r, &OPS, bufA, bufB);
		expect(r.state == FT_S_REFUSED && n_env == 0 && n_ops == 0 && ft_exit_code(&r) == 3, "ft:engine.refused");
	}

	/* the document */
	reset_faults();
	FK.erase_fail = 0x800000 + 3 * FT_BLOCK;
	run_case(&r, "quick");
	{
		static char ob[32768];
		strbuf sb;
		struct ft_facts f;
		spare_facts(&f);
		struct ft_doc_in d = { &r, &f, true, 44 };
		sb_init(&sb, ob, sizeof ob);
		ft_render(&sb, &d);
		expect(sb_ok(&sb) && strstr(ob, "\"verdict\":\"failed\"") && strstr(ob, "\"blocks_failed\":1") &&
		       strstr(ob, "\"block\":3,\"addr\":8585216,\"why\":[\"erase_failed\"") &&
		       strstr(ob, "\"flash_bad\":\"image1:3\"") && strstr(ob, "\"cannot_detect\":[]"), "ft:doc.failed");
		sb_init(&sb, ob, sizeof ob);
		ft_render_text(&sb, &d);
		expect(sb_ok(&sb) && strstr(ob, "retired") && strstr(ob, "block   3"), "ft:doc.text");
		r.caps.ecc = r.caps.latch = false;
		sb_init(&sb, ob, sizeof ob);
		ft_render(&sb, &d);
		expect(strstr(ob, "\"cannot_detect\":[\"weak_cells\",\"corrected_bits\",\"program_erase_errors\"]") != NULL,
		       "ft:doc.w25q128");
	}
	expect(ft_estimate_s(&r.caps, 128, 4) > 60 && ft_estimate_s(&r.caps, 128, 4) < 300, "ft:estimate");
	free(nor);
	free(pc);
}

int main(void)
{
	t_facts();
	t_decide();
	t_bad();
	t_patterns();
	t_engine();
	SAY("ft_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
