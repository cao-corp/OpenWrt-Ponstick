/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fm_test.c — unit tests of fm_core.c, `omng flash_map`'s pure tier (W950). Host x86_64 + ASan/UBSan and MIPS under qemu. Every
 * assertion name starts with "fm:"; the mutation runner (test/fm_mutate.py) keys on them.
 *
 * Expected values are stated by hand: the spare's slot variables (DATA, device_backup/spare/spare_mtd1_*.bin — the dumps are read
 * when given with --spare-env / --live-env, never printed: the env holds the calibration and the credentials; --g010sa-env reads
 * a G-010S-A tester dump the same way, W1175 — it is never in the tree), the grammar of
 * fm.h, the JFFS2 node format (linux/jffs2.h, OpenWrt's mtd jffs2.c), the stash, the marker, ustar's header. */
#include "fm.h"
#include "co_uboot.h"
#include "crc32/crc32.h"
#include "uenv/uenv.h"
#include "str/str.h"
#include <string.h>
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

/* ============================================================================================== an env as a table */
#define NV 64
struct tenv { const char *n[NV]; char v[NV][1024]; u32 k; };
static const char *tget(const void *ctx, const char *name)
{
	const struct tenv *e = ctx;
	for (u32 i = 0; i < e->k; i++)
		if (str_eq(e->n[i], name)) return e->v[i][0] ? e->v[i] : NULL;
	return NULL;
}
static void tset(struct tenv *e, const char *name, const char *v)
{
	for (u32 i = 0; i < e->k; i++)
		if (str_eq(e->n[i], name)) { strlcpy(e->v[i], v ? v : "", sizeof e->v[i]); return; }
	e->n[e->k] = name;
	strlcpy(e->v[e->k++], v ? v : "", sizeof e->v[0]);
}

/* the spare's slot variables (DATA: device_backup/spare/spare_mtd1_20261015-0917_pre-r652-trial.bin, copy 1), the rest of
 * the boot chain as config_onu's templates have it */
static const char SEL[] = "setenv activate_image -1;if itest *${magic_addr} == ${magic_val} ; then if itest *${act_img_addr} == 0 ; then "
	"setenv activate_image 0;fi;if itest *${act_img_addr} == 1 ; then setenv activate_image 1;fi;mw ${magic_addr} 0x0;mw "
	"${act_img_addr} 0x0;fi;if test $activate_image = -1 ; then setenv c_img $committed_image;else setenv c_img $activate_image;"
	"setenv activate_image -1;fi;if test $c_img = 0 && test $image0_is_valid = 0 ; then setenv c_img 1;fi;if test $c_img = 1 && "
	"test $image1_is_valid = 0 ; then setenv c_img 0;fi;if test $image0_is_valid = 0 && test $image1_is_valid = 0 ; then setenv "
	"c_img _err;fi;exit 0";
#define MP0 "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)"
#define MP1 "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)"
static void spare_env(struct tenv *e)
{
	memset(e, 0, sizeof *e);
	tset(e, "bootcmd", "run flash_flash");
	tset(e, "flash_flash", "run select_image boot_image");
	tset(e, "boot_image", "run boot_image${c_img};");
	tset(e, "select_image", SEL);
	tset(e, "boot_image0", "run kernel0_from_sf flashargs addmtdparts0 addmisc && bootm ${ram_addr};run kernel0_from_sf_std "
			       "flashargs addmtdparts0 addmisc && bootm ${ram_addr}");
	tset(e, "boot_image1", "run kernel1_from_sf flashargs addip addmtdparts1 addmisc && bootm ${ram_addr};run kernel1_from_sf_std "
			       "flashargs addip addmtdparts1 addmisc && bootm ${ram_addr}");
	tset(e, "kernel0_from_sf", "sf probe 0 104000000;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}");
	tset(e, "kernel1_from_sf", "sf probe 0 104000000;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}");
	tset(e, "kernel0_from_sf_std", "sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}");
	tset(e, "kernel1_from_sf_std", "sf probe 0;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}");
	tset(e, "kernel0_offs", "0xC0000");
	tset(e, "kernel1_offs", "0x800000");
	tset(e, "image0_addr", "0xB00C0000");
	tset(e, "image1_addr", "0xB0800000");
	tset(e, "addmtdparts0", MP0);
	tset(e, "addmtdparts1", MP1);
	tset(e, "max_kernel_size", "210000");
}

static void t_layout(void)
{
	struct tenv e;
	struct fm_layout l;
	spare_env(&e);
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_TWO && l.b == 0x800000 && l.mks == 0x210000 && !l.why, "fm:layout.spare");
	expect(fm_slot_size(&l, 0) == 0x740000 && fm_slot_size(&l, 1) == 0x800000 && fm_slot_off(&l, 1) == 0x800000,
	       "fm:layout.sizes");
	/* lower-case hex is the same value */
	tset(&e, "kernel1_offs", "0x800000");
	tset(&e, "image1_addr", "0xb0800000");
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_TWO && l.b == 0x800000, "fm:layout.lowercase");
	/* max_kernel_size in U-Boot's 0x form (a tester's unit holds 0x400000) is the same value, as U-Boot reads it */ /*@ W1186 */
	spare_env(&e);
	tset(&e, "max_kernel_size", "0x400000");
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_TWO && l.mks == 0x400000 && !l.why, "fm:layout.mks_0x");
	/* every variable, one at a time, outside its form: "not supported", naming it */
	static const struct { const char *n, *v; } BAD[] = {
		{ "bootcmd", "run select_image boot_image" }, { "flash_flash", "run boot_image" }, { "boot_image", "run boot_image0" },
		{ "select_image", "setenv c_img 0" }, { "boot_image0", "run kernel0_from_sf flashargs addmtdparts1 addmisc && bootm ${ram_addr}" },
		{ "boot_image1", "" }, { "kernel0_from_sf", "sf read ${ram_addr} 0xC0000 ${max_kernel_size}" },
		{ "kernel1_from_sf", "sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}" },
		{ "kernel1_from_sf_std", "sf probe 0 104000000;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}" },
		{ "kernel0_offs", "0xD0000" }, { "kernel0_offs", "C0000" }, { "image0_addr", "0xB00D0000" },
		{ "max_kernel_size", "0X210000" }, { "max_kernel_size", "0x" }, { "max_kernel_size", "123456789" },   /* U-Boot refuses / misreads */ /*@ W1186 */
		{ "addmtdparts0", "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image0)" },
		{ "addmtdparts0", "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7400k(linux),8216k(image1)" },
		{ "addmtdparts0", "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8128k(image1)" },
		{ "addmtdparts0", MP0 " " }, { "addmtdparts0", "setenv mtdparts mtdparts=sflash:256k(uboot),512k(uboot_env),7424k(linux),8192k(image1)" },
		{ "addmtdparts1", "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7488k(image0),8128k(linux)" },
		{ "addmtdparts1", MP0 }, { "kernel1_offs", "0x810000" }, { "kernel1_offs", "" }, { "image1_addr", "0xB0810000" },
		{ "addmtdparts0", "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),07424k(linux),8192k(image1)" },
	};
	for (u32 i = 0; i < ARRAY_LEN(BAD); i++) {
		char nm[64];
		spare_env(&e);
		tset(&e, BAD[i].n, BAD[i].v);
		fm_layout_parse(tget, &e, &l);
		snprintf(nm, sizeof nm, "fm:layout.bad.%s.%u", BAD[i].n, i);
		expect(l.kind == FM_L_UNSUPPORTED && str_eq(l.why, BAD[i].n), nm);
	}
	/* kernel1_from_sf_std absent is fine (it is optional) */
	spare_env(&e);
	tset(&e, "kernel1_from_sf_std", "");
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_TWO, "fm:layout.std_absent");
}

/*@ W1175: the Nokia G-010S-A (CIG board). Its slot variables, DATA from one unit's complete flash dump (2026-11-08, private,
 * kept outside the repository): U-Boot 2015.04-lantiq-gpon-1.3.6.1, two 6 MiB slots followed by Nokia's configfs / logfs / ri /
 * sfp / ribackup, and a select_image that picks the slot from commit / next_active (a one-shot trial when they differ) — not
 * committed_image. Every job of ours must read it as "not supported": a layout move or a copy-over would write image1's
 * 0x800000 boundary into Nokia's partitions, and a slot switch through committed_image changes nothing on this boot loader. */
static const char SEL_CIG[] = "if test -n $commit  ; then else setenv commit  _err;saveenv;fi;if test -n $image0_is_valid ; then else "
	"setenv image0_is_valid 1;saveenv;fi;if test -n $image1_is_valid ; then else setenv image1_is_valid 0;saveenv;fi;if itest "
	"*${magic_addr} == ${magic_val} ; then if itest *${act_img_addr} == 0 ; then setenv next_active 0;fi;if itest *${act_img_addr} "
	"== 1 ; then setenv next_active 1;fi;mw ${magic_addr} 0x0;mw ${act_img_addr} 0x0;fi;if test $next_active = -1 ; then setenv "
	"c_img $commit;else setenv c_img $next_active;if test $next_active != $commit ;then if test $next_active = 0 ;then setenv "
	"next_active 1;setenv commit 1;else setenv next_active 0;setenv commit 0;fi;saveenv;fi;fi;exit 0";
#define MP_CIG0 "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),6144k(linux),6144k(image1),1024k(configfs),2112k(logfs),64k(ri),64k(sfp),64k(ribackup)"
#define MP_CIG1 "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),6144k(image0),6144k(linux),1024k(configfs),2112k(logfs),64k(ri),64k(sfp),64k(ribackup)"
static void cig_env(struct tenv *e)
{
	memset(e, 0, sizeof *e);
	tset(e, "bootcmd", "run flash_flash");
	tset(e, "flash_flash", "run select_image boot_image");
	tset(e, "boot_image", "run boot_image${c_img};");
	tset(e, "select_image", SEL_CIG);
	tset(e, "boot_image0", "run kernel0_from_sf flashargs addip addmtdparts0 addmisc && bootm ${ram_addr}");
	tset(e, "boot_image1", "run kernel1_from_sf flashargs addip addmtdparts1 addmisc && bootm ${ram_addr}");
	tset(e, "kernel0_from_sf", "sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}");
	tset(e, "kernel1_from_sf", "sf probe 0;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}");
	tset(e, "kernel0_offs", "0xC0000");
	tset(e, "kernel1_offs", "0x6C0000");
	tset(e, "image0_addr", "0xB00C0000");
	tset(e, "image1_addr", "0xB0800000");             /* sic: the SDK default, not image1's 0x6C0000 */
	tset(e, "addmtdparts0", MP_CIG0);
	tset(e, "addmtdparts1", MP_CIG1);
	tset(e, "max_kernel_size", "180000");
	tset(e, "commit", "0");
	tset(e, "next_active", "0");
	tset(e, "c_img", "0");
	tset(e, "boot_fail", "2");
}

static void t_g010sa(void)
{
	struct tenv e;
	struct fm_layout l;
	cig_env(&e);
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_UNSUPPORTED && str_eq(l.why, "select_image"), "fm:g010sa.stock_scheme");
	/* a G-010S-A whose select_image an MA5671A-line community sysupgrade rewrote to read committed_image (DATA: that
	 * firmware's lib/upgrade/common.sh default_do_upgrade) still has Nokia's partitions after its 6 MiB slots */
	cig_env(&e);
	tset(&e, "select_image", SEL);
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_UNSUPPORTED && str_eq(l.why, "addmtdparts0"), "fm:g010sa.nokia_partitions");
	/* the TARGET of the designed conversion: the A's own boot commands kept (boot_image0 with addip, the plain
	 * `sf probe 0` reads), the MA5671A select_image + a boot-counter reset, the 7424k / 8192k map, image1 at 0x800000 — must
	 * read exactly as an MA5671A / G-010S-P two-slot layout, so every job of ours treats a converted A as one */ /*@ W1175 §6 */
	cig_env(&e);
	char conv[sizeof SEL + 32];
	snprintf(conv, sizeof conv, "%.*ssetenv boot_fail 0;exit 0", (int)(sizeof SEL - 1 - strlen("exit 0")), SEL);
	tset(&e, "select_image", conv);
	tset(&e, "addmtdparts0", MP0);
	tset(&e, "addmtdparts1", MP1);
	tset(&e, "kernel1_offs", "0x800000");
	tset(&e, "committed_image", "0");
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_TWO && l.b == FM_FACTORY_B && l.mks == 0x180000, "fm:g010sa.converted_is_two_slot");
}

static void apply(struct tenv *e, const char **n, const char **v, int k)
{
	for (int i = 0; i < k; i++) tset(e, n[i], v[i]);
}

static void t_compose(void)
{
	struct tenv e;
	struct fm_layout l;
	const char *n[8], *v[8];
	char buf[1024];
	spare_env(&e);
	/* the factory layout composes to nothing */
	expect(fm_layout_compose(tget, &e, false, 0x800000, n, v, buf, sizeof buf) == 0, "fm:compose.same");
	/* grow image0 to 9 MiB from the flash start: image1 at 0x900000 */
	int k = fm_layout_compose(tget, &e, false, 0x900000, n, v, buf, sizeof buf);
	expect(k == 4 && str_eq(n[0], "addmtdparts0") &&
	       str_eq(v[0], "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),8448k(linux),7168k(image1)") &&
	       str_eq(v[1], "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),8448k(image0),7168k(linux)") &&
	       str_eq(n[2], "kernel1_offs") && str_eq(v[2], "0x900000") && str_eq(n[3], "image1_addr") && str_eq(v[3], "0xB0900000"),
	       "fm:compose.grow");
	apply(&e, n, v, k);
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_TWO && l.b == 0x900000, "fm:compose.grow_parses");
	/* single */
	k = fm_layout_compose(tget, &e, true, 0, n, v, buf, sizeof buf);
	expect(k == 4 && str_eq(v[0], "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),15616k(linux)") &&
	       str_eq(v[1], v[0]) && str_eq(v[2], "0xC0000") && str_eq(v[3], "0xB00C0000"), "fm:compose.single");
	apply(&e, n, v, k);
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_SINGLE && l.b == FM_FLASH_SIZE, "fm:compose.single_parses");
	/* back to the factory layout: byte for byte the spare's own texts */
	k = fm_layout_compose(tget, &e, false, FM_FACTORY_B, n, v, buf, sizeof buf);
	apply(&e, n, v, k);
	fm_layout_parse(tget, &e, &l);
	expect(k == 4 && l.kind == FM_L_TWO && l.b == FM_FACTORY_B && str_eq(tget(&e, "addmtdparts0"), MP0) &&
	       str_eq(tget(&e, "addmtdparts1"), MP1) && str_eq(tget(&e, "kernel1_offs"), "0x800000") &&
	       str_eq(tget(&e, "image1_addr"), "0xB0800000"), "fm:compose.factory_bytes");
	/* a single env with one slot definition not aliased is not supported */
	k = fm_layout_compose(tget, &e, true, 0, n, v, buf, sizeof buf);
	apply(&e, n, v, k);
	tset(&e, "kernel1_offs", "0x800000");
	fm_layout_parse(tget, &e, &l);
	expect(l.kind == FM_L_UNSUPPORTED && str_eq(l.why, "kernel1_offs"), "fm:compose.single_half");
	expect(fm_layout_compose(tget, &e, false, 0x900000, n, v, buf, 8) == -1, "fm:compose.small_buf");
}

/* ============================================================================================== decisions */
static const char MTD0[] = "dev:    size   erasesize  name\n"
			   "mtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
			   "mtd2: 00740000 00010000 \"linux\"\nmtd3: 001f0000 00010000 \"kernel\"\n"
			   "mtd4: 00550000 00010000 \"rootfs\"\nmtd5: 000b0000 00010000 \"rootfs_data\"\n"
			   "mtd6: 00800000 00010000 \"image1\"\n";
static const s64 OFF0[] = { 0, 0x40000, 0xC0000, 0xC0000, 0x2B0000, 0x750000, 0x800000 };

static void facts0(struct fm_facts *f)
{
	memset(f, 0, sizeof *f);
	expect(fm_rows_set(f, (int)mtd_rows(MTD0, sizeof MTD0 - 1, f->m, FM_MTD_MAX)) && f->nm == 7, "fm:facts.rows");
	for (u32 i = 0; i < f->nm; i++) f->m[i].offset = OFF0[i];
	f->cmdline_read = true;
	strlcpy(f->mtdparts, "sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)", sizeof f->mtdparts);
	f->root_flash = true;
	f->env_read = true;
	f->committed = 0;
	f->valid[0] = f->valid[1] = 1;
	f->lay.kind = FM_L_TWO;
	f->lay.b = FM_FACTORY_B;
	f->lay.mks = 0x210000;
	f->running = fm_running(f);
	f->span = 0x750000 - 0xC0000;
}

static void t_decide(void)
{
	struct fm_facts f;
	s32 t;
	u8 op;
	facts0(&f);
	expect(f.running == 0, "fm:running.image0");
	expect(fm_copy_decide(&f, 1, &t) == 0 && t == 1, "fm:copy.ok");
	f.committed = 1;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_STARTS_TARGET, "fm:copy.starts_target");
	f.committed = -1;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_START_UNSET, "fm:copy.start_unset");
	f.env_read = false;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_ENV, "fm:copy.env_alone");
	facts0(&f);
	f.flash_bad[1] = true;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_RETIRED, "fm:copy.retired");
	facts0(&f);
	f.valid[0] = 0;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_RUNNING_INVALID, "fm:copy.running_invalid");
	facts0(&f);
	f.ft_busy = true;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_BUSY, "fm:copy.busy");
	facts0(&f);
	f.marker = true;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_PENDING, "fm:copy.pending");
	facts0(&f);
	f.reset_marker = true;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_PENDING, "fm:copy.reset_pending");
	facts0(&f);
	f.span = 0x800000 - 4 * FM_BLOCK;                     /* 4 blocks left in image1 < 5 */
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_NO_FIT, "fm:copy.no_fit");
	f.span = 0x800000 - 5 * FM_BLOCK;
	expect(fm_copy_decide(&f, 1, &t) == 0, "fm:copy.fit_exact");
	/*@ 5 blocks left: a 31,000-byte archive fits (1 + 1 + JFFS2's 3), 40,000 bytes do not (1 + 2 + 3) — W1034 F2 */
	expect(fm_copy_decide(&f, 31000, &t) == 0, "fm:copy.settings_fit");
	expect(fm_copy_decide(&f, 40000, &t) == OMNG_FR_NO_FIT, "fm:copy.settings_blocks");
	expect(fm_copy_decide(&f, 0, &t) == 0, "fm:copy.no_settings");
	facts0(&f);
	f.span = 0;
	expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_SPAN, "fm:copy.span");
	facts0(&f);
	f.lay.b = 0x900000;                                   /* the env says 0x900000, the kernel still runs 0x800000 */
	expect(fm_copy_decide(&f, 1, &t) & OMNG_FR_TABLE, "fm:copy.table");
	facts0(&f);
	f.root_flash = false;
	f.running = fm_running(&f);
	expect((fm_copy_decide(&f, 1, &t) & (OMNG_FR_RAM_BOOT | OMNG_FR_RUNNING_UNKNOWN)) == (OMNG_FR_RAM_BOOT | OMNG_FR_RUNNING_UNKNOWN), "fm:copy.ram");
	facts0(&f);
	f.lay.kind = FM_L_UNSUPPORTED;
	expect(fm_copy_decide(&f, 1, &t) & OMNG_FR_LAYOUT, "fm:copy.layout");
	/* the single layout: "linux" alone, 15616 KiB, no image0/image1 */
	{
		static const char M1[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 "
					 "\"uboot_env\"\nmtd2: 00f40000 00010000 \"linux\"\nmtd3: 001f0000 00010000 \"kernel\"\n"
					 "mtd4: 00550000 00010000 \"rootfs\"\nmtd5: 00a50000 00010000 \"rootfs_data\"\n";
		static const s64 O1[] = { 0, 0x40000, 0xC0000, 0xC0000, 0x2B0000, 0x5B0000 };
		memset(&f, 0, sizeof f);
		fm_rows_set(&f, (int)mtd_rows(M1, sizeof M1 - 1, f.m, FM_MTD_MAX));
		for (u32 i = 0; i < f.nm; i++) f.m[i].offset = O1[i];
		f.cmdline_read = f.root_flash = f.env_read = true;
		strlcpy(f.mtdparts, "sflash:256k(uboot)ro,512k(uboot_env),15616k(linux)", sizeof f.mtdparts);
		f.committed = 0;
		f.valid[0] = f.valid[1] = 1;
		f.lay.kind = FM_L_SINGLE;
		f.lay.b = FM_FLASH_SIZE;
		f.lay.mks = 0x210000;
		f.running = fm_running(&f);
		f.span = 0x5B0000 - 0xC0000;
		expect(f.running == 0, "fm:single.running");
		expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_SINGLE && t == -1, "fm:single.copy");
		expect(fm_layout_decide(&f, true, 0, 1, &op) == OMNG_FR_SAME && op == FM_OP_NONE, "fm:single.same");
		expect(fm_layout_decide(&f, false, FM_FACTORY_B, 1, &op) == 0 && op == FM_OP_SHRINK, "fm:single.to_factory");
		/*@ the shrink's new overlay holds the settings and their restore (W1034 F2): the minimum boundary 0x600000 leaves 5
		 * blocks — the smallest archive fits, 40,000 bytes do not; 258,000 bytes need 5 + 8 + 3 = 16 blocks (0x6B0000) */
		expect(fm_layout_decide(&f, false, 0x600000, 1, &op) == 0 && op == FM_OP_SHRINK, "fm:shrink.settings_min");
		expect(fm_layout_decide(&f, false, 0x600000, 40000, &op) == OMNG_FR_NO_FIT, "fm:shrink.settings_40k");
		expect(fm_layout_decide(&f, false, 0x6A0000, 258000, &op) == OMNG_FR_NO_FIT, "fm:shrink.settings_258k_short");
		expect(fm_layout_decide(&f, false, 0x6B0000, 258000, &op) == 0, "fm:shrink.settings_258k_fit");
		expect(fm_layout_decide(&f, true, 0, FM_ARCHIVE_MAX, &op) == OMNG_FR_SAME, "fm:single.same_ignores_settings");
	}
	/* layout */
	facts0(&f);
	expect(fm_layout_decide(&f, false, 0x900000, 1, &op) == 0 && op == FM_OP_GROW, "fm:layout.grow");
	expect(fm_layout_decide(&f, false, 0x920000, FM_ARCHIVE_MAX, &op) == 0 && op == FM_OP_GROW, "fm:layout.grow_ignores_settings");
	/* the settings room (fm.h): JFFS2's write reserve, and the need of each archive size */
	expect(fm_jffs2_resv_blocks(5) == 3 && fm_jffs2_resv_blocks(16) == 3 && fm_jffs2_resv_blocks(100) == 5, "fm:room.reserve");
	expect(fm_overlay_need(0, 5) == FM_OVERLAY_MIN_BLOCKS && fm_overlay_need(1, 5) == 5 && fm_overlay_need(31000, 5) == 5,
	       "fm:room.small");
	expect(fm_overlay_need(40000, 5) == 6 && fm_overlay_need(258000, 16) == 16 && fm_overlay_need(FM_ARCHIVE_MAX, 16) == 16,
	       "fm:room.large");
	expect(fm_layout_decide(&f, false, 0x7B0000, 1, &op) == 0 && op == FM_OP_SHRINK, "fm:layout.shrink");
	expect(fm_layout_decide(&f, true, 0, 1, &op) == 0 && op == FM_OP_SINGLE, "fm:layout.single");
	expect(fm_layout_decide(&f, false, FM_FACTORY_B, 1, &op) == OMNG_FR_SAME, "fm:layout.same");
	expect(fm_layout_decide(&f, false, 0x908000, 1, &op) & OMNG_FR_BOUNDARY, "fm:layout.unaligned");
	expect(fm_layout_decide(&f, false, 0xC0000, 1, &op) & OMNG_FR_BOUNDARY, "fm:layout.at_slot0");
	expect(fm_layout_decide(&f, false, FM_FLASH_SIZE, 1, &op) & OMNG_FR_BOUNDARY, "fm:layout.at_end");
	/* span 0x690000 + 5 blocks = 0x6E0000: image0 needs b >= 0x7A0000, image1 needs b <= 0x920000 */
	expect(fm_layout_decide(&f, false, 0x790000, 1, &op) & OMNG_FR_NO_FIT, "fm:layout.shrink_no_fit");
	expect(fm_layout_decide(&f, false, 0x7A0000, 1, &op) == 0, "fm:layout.shrink_fit_exact");
	expect(fm_layout_decide(&f, false, 0x930000, 1, &op) & OMNG_FR_NO_FIT, "fm:layout.grow_no_fit");
	expect(fm_layout_decide(&f, false, 0x920000, 1, &op) == 0, "fm:layout.grow_fit_exact");
	u32 lo, hi;
	fm_boundary_range(f.span, &lo, &hi);
	expect(lo == 0x7A0000 && hi == 0x920000, "fm:layout.range");
	f.lay.mks = 0x6F0000 + 1;                                 /* larger than image1 at 0x920000 (0x6E0000) */
	expect(fm_layout_decide(&f, false, 0x920000, 1, &op) & OMNG_FR_MKS, "fm:layout.mks");
	facts0(&f);
	f.committed = 1;
	expect(fm_layout_decide(&f, false, 0x900000, 1, &op) == OMNG_FR_START_NOT_IMAGE0, "fm:layout.start_not_image0");
	f.committed = -1;
	expect(fm_layout_decide(&f, false, 0x900000, 1, &op) == OMNG_FR_START_UNSET, "fm:layout.start_unset");
	/* running image1: no layout change */
	{
		static const char M2[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 "
					 "\"uboot_env\"\nmtd2: 00740000 00010000 \"image0\"\nmtd3: 00800000 00010000 \"linux\"\n"
					 "mtd4: 001f0000 00010000 \"kernel\"\nmtd5: 00550000 00010000 \"rootfs\"\n"
					 "mtd6: 00190000 00010000 \"rootfs_data\"\n";
		static const s64 O2[] = { 0, 0x40000, 0xC0000, 0x800000, 0x800000, 0x9F0000, 0xE70000 };
		memset(&f, 0, sizeof f);
		fm_rows_set(&f, (int)mtd_rows(M2, sizeof M2 - 1, f.m, FM_MTD_MAX));
		for (u32 i = 0; i < f.nm; i++) f.m[i].offset = O2[i];
		f.cmdline_read = f.root_flash = f.env_read = true;
		strlcpy(f.mtdparts, "sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)", sizeof f.mtdparts);
		f.committed = 1;
		f.valid[0] = f.valid[1] = 1;
		f.lay.kind = FM_L_TWO;
		f.lay.b = FM_FACTORY_B;
		f.lay.mks = 0x210000;
		f.running = fm_running(&f);
		f.span = 0xE70000 - 0x800000;
		expect(f.running == 1, "fm:image1.running");
		expect(fm_layout_decide(&f, true, 0, 1, &op) & OMNG_FR_NOT_IMAGE0, "fm:image1.no_layout");
		expect(fm_copy_decide(&f, 1, &t) == 0 && t == 0, "fm:image1.copy_to_image0");
		f.span = 0x740000 - 4 * FM_BLOCK;
		expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_NO_FIT, "fm:image1.image0_smaller");
	}
	/* ONE firmware partition (a Zyxel PMG3000-D20B on our image, pmg3000_sim.OUR_PARTS): every job refuses one_slot ALONE, the
	 * map's parts are the kernel's top-level rows by offset; the MA5671A's two layouts are not one */
	{
		static const char M3[] = "dev:    size   erasesize  name\nmtd0: 00060000 00010000 \"uboot\"\nmtd1: 00010000 00010000 "
					 "\"uboot_env\"\nmtd2: 00780000 00010000 \"linux\"\nmtd3: 00010000 00010000 \"SECTION_EGIS\"\n"
					 "mtd4: 001f0000 00010000 \"kernel\"\nmtd5: 00450000 00010000 \"rootfs\"\n"
					 "mtd6: 00140000 00010000 \"rootfs_data\"\n";
		static const s64 O3[] = { 0, 0x60000, 0x70000, 0x7F0000, 0x70000, 0x260000, 0x6B0000 };
		memset(&f, 0, sizeof f);
		fm_rows_set(&f, (int)mtd_rows(M3, sizeof M3 - 1, f.m, FM_MTD_MAX));
		for (u32 i = 0; i < f.nm; i++) f.m[i].offset = O3[i];
		f.cmdline_read = f.root_flash = f.env_read = true;
		f.committed = f.valid[0] = f.valid[1] = -1;
		f.running = fm_running(&f);
		f.span = 0x6B0000 - 0x70000;
		expect(fm_one_slot(&f) && f.running == -1, "fm:one.detected");
		expect(fm_copy_decide(&f, 1, &t) == OMNG_FR_ONE_SLOT && t == -1, "fm:one.copy");
		expect(fm_layout_decide(&f, true, 0, 1, &op) == OMNG_FR_ONE_SLOT && op == FM_OP_NONE, "fm:one.single");
		expect(fm_layout_decide(&f, false, FM_FACTORY_B, 1, &op) == OMNG_FR_ONE_SLOT, "fm:one.factory");
		expect(fm_refusals_layout(&f) == OMNG_FR_ONE_SLOT, "fm:one.boundary");
		u32 idx[FM_MTD_MAX], n = fm_top_rows(&f, idx, FM_MTD_MAX);
		expect(n == 4 && idx[0] == 0 && idx[1] == 1 && idx[2] == 2 && idx[3] == 3, "fm:one.top_rows");
		expect(fm_flash_end(&f) == 0x800000, "fm:one.flash_end");
		facts0(&f);
		expect(!fm_one_slot(&f), "fm:one.not_two");
		static const char M4[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 "
					 "\"uboot_env\"\nmtd2: 00f40000 00010000 \"linux\"\n";
		static const s64 O4[] = { 0, 0x40000, 0xC0000 };
		fm_rows_set(&f, (int)mtd_rows(M4, sizeof M4 - 1, f.m, FM_MTD_MAX));
		for (u32 i = 0; i < f.nm; i++) f.m[i].offset = O4[i];
		expect(!fm_one_slot(&f), "fm:one.not_single");
	}
	/* the names disagree with the command line: unknown */
	facts0(&f);
	strlcpy(f.mtdparts, "sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)", sizeof f.mtdparts);
	expect(fm_running(&f) == -1, "fm:running.disagree");
	/* the ONE table (omng_flash_refuse.h): every bit 0 .. OMNG_FR_N-1 has its row, in bit order, its own code and a text */
	for (u32 i = 0; i < OMNG_FR_N; i++) {
		const struct omng_fr_row *r = omng_fr_at(i);
		bool own = true;
		for (u32 k = 0; k < i; k++) own = own && !str_eq(omng_fr_at(k)->code, r->code) && !str_eq(omng_fr_at(k)->text, r->text);
		expect(r && r->bit == 1u << i && !str_eq(omng_fr_code(r->bit), "?") && r->text[0] && own, "fm:refusal.named");
	}
	expect(!omng_fr_at(OMNG_FR_N) && (OMNG_FR_N >= 32 || str_eq(omng_fr_code(1u << (OMNG_FR_N & 31)), "?")), "fm:refusal.table_end");
}

/* ============================================================================================== JFFS2 */
static u32 be(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 be16r(const u8 *p) { return (u32)p[0] << 8 | p[1]; }

/* walk an image: every block opens with a cleanmarker (or the EOF marker), every node's CRCs hold, the file reassembles */
static bool jffs2_check(const u8 *img, u32 len, const u8 *data, u32 dlen, char *why, u32 cap)
{
	static const u8 cm[12] = { 0x19, 0x85, 0x20, 0x03, 0x00, 0x00, 0x00, 0x0c, 0xf0, 0x60, 0xdc, 0x98 };
	static u8 file[FM_ARCHIVE_MAX + 4096];
	u32 got = 0, ino = 0, dirents = 0;
	bool eof = false;
	memset(file, 0xEE, sizeof file);
	for (u32 b = 0; b < len; b += FM_BLOCK) {
		const u8 *k = img + b;
		if (be(k) == FM_EOF_MAGIC) {
			for (u32 i = 4; i < FM_BLOCK; i++)
				if (k[i] != 0xff) { snprintf(why, cap, "eof block not 0xff"); return false; }
			if (b + FM_BLOCK != len) { snprintf(why, cap, "eof block not last"); return false; }
			eof = true;
			break;
		}
		if (memcmp(k, cm, 12)) { snprintf(why, cap, "no cleanmarker at block %u", b / FM_BLOCK); return false; }
		u32 o = 12;
		while (o + 12 <= FM_BLOCK && be16r(k + o) == 0x1985) {
			const u8 *n = k + o;
			u32 tot = be(n + 4);
			if (fm_jffs2_crc(0, n, 8) != be(n + 8)) { snprintf(why, cap, "hdr_crc at %u", b + o); return false; }
			if (be16r(n + 2) == 0xE001) {
				u32 nl = n[28];
				if (fm_jffs2_crc(0, n, 32) != be(n + 32) || fm_jffs2_crc(0, n + 40, nl) != be(n + 36) || be(n + 12) != 1 ||
				    nl != 14 || memcmp(n + 40, "sysupgrade.tgz", 14) || n[29] != 8) {
					snprintf(why, cap, "dirent at %u", b + o);
					return false;
				}
				ino = be(n + 20);
				dirents++;
			} else if (be16r(n + 2) == 0xE002) {
				u32 off = be(n + 44), cs = be(n + 48);
				if (fm_jffs2_crc(0, n, 60) != be(n + 64) || fm_jffs2_crc(0, n + 68, cs) != be(n + 60) || be(n + 12) != ino ||
				    be(n + 28) != dlen || be(n + 52) != cs || n[56] != 0 || off + cs > dlen || tot != 68 + cs) {
					snprintf(why, cap, "inode at %u", b + o);
					return false;
				}
				memcpy(file + off, n + 68, cs);
				got += cs;
			} else {
				snprintf(why, cap, "node type %x", be16r(n + 2));
				return false;
			}
			o += (tot + 3) & ~3u;
		}
		for (; o < FM_BLOCK; o++)
			if (k[o] != 0xff) { snprintf(why, cap, "junk after the nodes of block %u", b / FM_BLOCK); return false; }
	}
	if (!eof || dirents != 1 || ino != 2 || got != dlen || memcmp(file, data, dlen)) {
		snprintf(why, cap, "eof %d dirents %u ino %u got %u/%u", eof, dirents, ino, got, dlen);
		return false;
	}
	return true;
}

static u8 img[(FM_STASH_BLOCKS + 3) * FM_BLOCK], data[FM_ARCHIVE_MAX];
static void t_jffs2(void)
{
	for (u32 i = 0; i < sizeof data; i++) data[i] = (u8)(i * 2654435761u >> 13);
	static const u32 LENS[] = { 1, 100, 4096, 4097, 65000, 65536 - 12 - 56 - 68 - 128, 65536 - 12 - 56 - 68 - 129, 131072,
				    200000, FM_ARCHIVE_MAX };
	for (u32 i = 0; i < ARRAY_LEN(LENS); i++) {
		char nm[64], why[120] = "";
		struct fm_file f = { data, LENS[i], 0100644, 1700000000, 1700000001, 1700000002 };
		u32 n = fm_jffs2_build(&f, img, sizeof img);
		snprintf(nm, sizeof nm, "fm:jffs2.len.%u", LENS[i]);
		expect(n && n == fm_jffs2_len(LENS[i]) && n % FM_BLOCK == 0, nm);
		snprintf(nm, sizeof nm, "fm:jffs2.walk.%u", LENS[i]);
		bool ok = n && jffs2_check(img, n, data, LENS[i], why, sizeof why);
		if (!ok) SAY("  %s: %s\n", nm, why);
		expect(ok, nm);
	}
	struct fm_file f = { data, FM_ARCHIVE_MAX, 0100644, 0, 0, 0 };
	expect(fm_jffs2_build(&f, img, 2 * FM_BLOCK) == 0, "fm:jffs2.cap");
	/* the JFFS2 CRC: crc32 without the inversions (mtd's crc32.h) */
	expect(fm_jffs2_crc(0, "123456789", 9) == 0x2DFD2D88u, "fm:jffs2.crc_vector");   /* = zlib's crc32(0xffffffff, …) ^ ~0 */
}

static void t_stash(void)
{
	u8 h[FM_STASH_HDR];
	u32 l, c, b;
	struct fm_stash_hdr sh = { 1, 2, 70000, 0xdeadbeef, 0x800000 }, got;
	fm_stash_header(h, &sh);
	expect(fm_stash_parse(h, &got) == 0 && !memcmp(&got, &sh, sizeof sh), "fm:stash.roundtrip");
	h[9] ^= 1;
	expect(fm_stash_parse(h, &got) == -1, "fm:stash.corrupt");
	sh.len = FM_ARCHIVE_MAX + 1, sh.count = fm_stash_count(sh.len);
	fm_stash_header(h, &sh);
	expect(fm_stash_parse(h, &got) == -1, "fm:stash.too_big");
	sh = (struct fm_stash_hdr){ 2, 2, 70000, 1, 0x800000 };
	fm_stash_header(h, &sh);
	expect(fm_stash_parse(h, &got) == -1, "fm:stash.index");
	sh = (struct fm_stash_hdr){ 0, 1, 70000, 1, 0x800000 };
	fm_stash_header(h, &sh);
	expect(fm_stash_parse(h, &got) == -1, "fm:stash.count");
	expect(fm_stash_count(1) == 1 && fm_stash_count(FM_STASH_CHUNK) == 1 && fm_stash_count(FM_STASH_CHUNK + 1) == 2 &&
	       fm_stash_count(FM_ARCHIVE_MAX) == FM_STASH_BLOCKS, "fm:stash.chunks");
	memset(img, 0xff, FM_BLOCK);
	expect(fm_block_clean(img, FM_BLOCK), "fm:clean.ff");
	static const u8 cm[12] = { 0x19, 0x85, 0x20, 0x03, 0x00, 0x00, 0x00, 0x0c, 0xf0, 0x60, 0xdc, 0x98 };
	memcpy(img, cm, 12);
	expect(fm_block_clean(img, FM_BLOCK), "fm:clean.cleanmarker");
	img[100] = 0;
	expect(!fm_block_clean(img, FM_BLOCK), "fm:clean.data");
	char m[96];
	u32 ph;
	expect(fm_marker_compose(0x800000, 1, 2000, 0x1234abcd, m, sizeof m) == 0 && str_eq(m, "shrink:800000:1:2000:1234abcd"),
	       "fm:marker.text");
	expect(fm_marker_parse(m, &b, &ph, &l, &c) == 0 && b == 0x800000 && ph == 1 && l == 2000 && c == 0x1234abcd, "fm:marker.parse");
	expect(fm_marker_parse("shrink:800000:3:2000:1234abcd", &b, &ph, &l, &c) == -1, "fm:marker.phase");
	expect(fm_marker_parse("shrink:808000:1:2000:1234abcd", &b, &ph, &l, &c) == -1, "fm:marker.unaligned");
	expect(fm_marker_parse("shrink:800000:1:2000:1234ABCD", &b, &ph, &l, &c) == -1, "fm:marker.noncanonical");
	expect(fm_marker_parse("shrink:800000:1:2000:1234abcd ", &b, &ph, &l, &c) == -1, "fm:marker.trailing");
	expect(fm_marker_parse("grow:800000:1:2000:1234abcd", &b, &ph, &l, &c) == -1, "fm:marker.op");
}

static void t_tar(void)
{
	u8 h[512];
	fm_tar_header(h, "uboot_env.bin", 0x80000, 1700000000);
	u32 sum = 0;
	for (u32 i = 0; i < 512; i++) sum += (i >= 148 && i < 156) ? ' ' : h[i];
	char cs[8];
	snprintf(cs, sizeof cs, "%06o", sum);
	expect(!memcmp(h + 148, cs, 6) && h[154] == 0 && h[155] == ' ' && !memcmp(h + 124, "00002000000", 11) && h[156] == '0' &&
	       !memcmp(h + 257, "ustar", 6) && str_eq((char *)h, "uboot_env.bin"), "fm:tar.header");
}

/* ============================================================================================== the real env dumps */
static u8 dump[0x80000];
struct denv { const u8 *d; u32 n; };
static const char *dget(const void *ctx, const char *name)
{
	const struct denv *e = ctx;
	return uenv_get(e->d, e->n, name);
}

static void t_dump(const char *path, const char *tag)
{
	FILE *f = fopen(path, "rb");
	char nm[64];
	snprintf(nm, sizeof nm, "fm:dump.%s.read", tag);
	if (!f) { expect(0, nm); return; }
	size_t n = fread(dump, 1, sizeof dump, f);
	fclose(f);
	expect(n == sizeof dump, nm);
	int good = 0;
	for (u32 c = 0; c < 2; c++) {
		const u8 *cp = dump + c * 0x40000;
		if (uenv_crc_stored(cp) != crc32_ieee(0, cp + 5, 0x10000 - 5)) continue;
		struct denv e = { cp + 5, 0x10000 - 5 };
		struct fm_layout l;
		fm_layout_parse(dget, &e, &l);
		snprintf(nm, sizeof nm, "fm:dump.%s.copy%u", tag, c);
		if (str_eq(tag, "g010sa")) {          /* a G-010S-A's real env reads as not supported, at its select_image */ /*@ W1175 */
			expect(l.kind == FM_L_UNSUPPORTED && str_eq(l.why, "select_image"), nm);
			good++;
			continue;
		}
		if (l.kind != FM_L_TWO || l.b != FM_FACTORY_B) SAY("  %s: kind %u why %s\n", nm, l.kind, l.why ? l.why : "-");
		expect(l.kind == FM_L_TWO && l.b == FM_FACTORY_B, nm);
		good++;
	}
	snprintf(nm, sizeof nm, "fm:dump.%s.valid_copy", tag);
	expect(good > 0, nm);
}

int main(int argc, char **argv)
{
	t_layout();
	t_g010sa();
	t_compose();
	t_decide();
	t_jffs2();
	t_stash();
	t_tar();
	for (int i = 1; i + 1 < argc; i += 2) {
		if (str_eq(argv[i], "--spare-env")) t_dump(argv[i + 1], "spare");
		else if (str_eq(argv[i], "--live-env")) t_dump(argv[i + 1], "live");
		else if (str_eq(argv[i], "--g010sa-env")) t_dump(argv[i + 1], "g010sa");   /* a tester's private dump: never in the tree */
	}
	SAY("fm_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
