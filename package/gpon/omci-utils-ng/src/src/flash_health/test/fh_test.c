/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fh_test.c — unit tests of fh_core.c, `omng flash_health`'s pure tier (TASKS #607 item 2). Host x86_64 + ASan/UBSan and
 * MIPS under qemu. Every assertion name starts with "fh:"; the mutation runner (test/fh_mutate.py) keys on them.
 *
 * Every expected value is stated by hand beside the case (never computed by the code under test): the status texts the door
 * prints for each part (the S25FL128S text is the spare's own, r650 2026-10-13; the W25Q128 and unknown-part texts are the
 * patch's format strings filled in), the unique ID, /proc/mounts, /proc/mtd, the scan plan on the image0-booted layout, the
 * scan's accounting (counts, partitions, runs, events, unreadable units, truncation), the exit code, the rendered document;
 * W1129: the Macronix c22018 texts and the SFDP spaces its datasheets publish (transcribed beside each case, page cited).
 */
#include "fh.h"
#include "omng_status.h"
#include "str/str.h"
#include <string.h>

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

static int has(const char *s, const char *needle)
{
	int ok = strstr(s, needle) != NULL;
	if (!ok) SAY("  missing %s\n", needle);
	return ok;
}

static const char ST_SPARE[] = "part s25fl128s1\njedec 0120184d0180\nsr1 0x00\nsr2 0x00\ncr1 0x02\nerr_latch p_err=0 e_err=0\n"
			       "ecc supported\n";
static const char ST_W25[] = "part w25q128\njedec ef4018\nsr1 0x00\nsr2 0x02\nsr3 0x60\n"
			     "err_latch unsupported (no program/erase error latch on this part)\n"
			     "ecc unsupported (no internal ECC on this part)\n";
static const char ST_UNKNOWN[] = "part unknown\njedec 012018030000\nerr_latch unsupported (part not recognised)\n"
				 "ecc unsupported (part not recognised)\n";

static void t_status(void)
{
	struct fh_status s;
	expect(fh_parse_status(ST_SPARE, &s) == 0, "fh:status.spare.ok");
	expect(s.have_part && s.part_known && str_eq(s.part, "s25fl128s1"), "fh:status.spare.part");
	expect(str_eq(s.jedec, "0120184d0180"), "fh:status.spare.jedec");
	expect(s.sr1 == 0 && s.sr2 == 0 && s.cr1 == 2 && s.sr3 == -1, "fh:status.spare.regs");
	expect(s.latch_supported && s.p_err == 0 && s.e_err == 0 && s.latch_reason[0] == 0, "fh:status.spare.latch");
	expect(s.ecc_supported && s.ecc_reason[0] == 0, "fh:status.spare.ecc");
	expect(s.unknown_keys == 0, "fh:status.spare.nounknown");

	expect(fh_parse_status("part s25fl128s0\njedec 0120184D0080\nsr1 0x40\nsr2 0x00\ncr1 0x02\n"
			       "err_latch p_err=1 e_err=0\necc supported\n", &s) == 0 &&
	       s.p_err == 1 && s.e_err == 0 && s.sr1 == 0x40 && str_eq(s.jedec, "0120184d0080"), "fh:status.p_err");
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\nsr1 0x20\nsr2 0x00\ncr1 0x02\n"
			       "err_latch p_err=0 e_err=1\necc supported\n", &s) == 0 && s.p_err == 0 && s.e_err == 1, "fh:status.e_err");

	expect(fh_parse_status(ST_W25, &s) == 0, "fh:status.w25.ok");
	expect(s.part_known && str_eq(s.part, "w25q128") && str_eq(s.jedec, "ef4018"), "fh:status.w25.part");
	expect(s.sr1 == 0 && s.sr2 == 2 && s.sr3 == 0x60 && s.cr1 == -1, "fh:status.w25.regs");
	expect(!s.latch_supported && s.p_err == -1 && str_eq(s.latch_reason, "no program/erase error latch on this part"),
	       "fh:status.w25.latch");
	expect(!s.ecc_supported && str_eq(s.ecc_reason, "no internal ECC on this part"), "fh:status.w25.ecc");

	expect(fh_parse_status(ST_UNKNOWN, &s) == 0 && !s.part_known && s.sr1 == -1 && !s.ecc_supported &&
	       str_eq(s.ecc_reason, "part not recognised"), "fh:status.unknown");

	/* an unknown key (a newer kernel) is counted, never fatal */
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\nnote ZZFHCANARY\nerr_latch p_err=0 e_err=0\necc supported\n",
			       &s) == 0 && s.unknown_keys == 1, "fh:status.unknown_key");
	/* malformed */
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\nerr_latch p_err=0 e_err=0\n", &s) == -1, "fh:status.no_ecc");
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\necc supported\n", &s) == -1, "fh:status.no_latch");
	expect(fh_parse_status("jedec 0120184d0180\nerr_latch p_err=0 e_err=0\necc supported\n", &s) == -1, "fh:status.no_part");
	expect(fh_parse_status("part s25fl128s1\nerr_latch p_err=0 e_err=0\necc supported\n", &s) == -1, "fh:status.no_jedec");
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\nsr1 0x100\nerr_latch p_err=0 e_err=0\necc supported\n", &s) == -1,
	       "fh:status.reg_range");
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\nsr1 7\nerr_latch p_err=0 e_err=0\necc supported\n", &s) == -1,
	       "fh:status.reg_shape");
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\nerr_latch p_err=2 e_err=0\necc supported\n", &s) == -1,
	       "fh:status.latch_value");
	expect(fh_parse_status("part s25fl128s1\njedec 0120184d0180\nerr_latch p_err=0 e_err=0\necc maybe\n", &s) == -1,
	       "fh:status.ecc_value");
	expect(fh_parse_status("part s25fl128s1\njedec 01xy\nerr_latch p_err=0 e_err=0\necc supported\n", &s) == -1,
	       "fh:status.jedec_shape");
	expect(fh_parse_status("", &s) == -1, "fh:status.empty");
}

static void t_uid(void)
{
	char h[40];
	expect(fh_parse_uid("0123456789ABCDEF0123456789abcdef\n", h, sizeof h) == 128 &&
	       str_eq(h, "0123456789abcdef0123456789abcdef"), "fh:uid.128");
	expect(fh_parse_uid("d1a2b3c4e5f60718\n", h, sizeof h) == 64 && str_eq(h, "d1a2b3c4e5f60718"), "fh:uid.64");
	expect(fh_parse_uid("abc\n", h, sizeof h) == -1, "fh:uid.odd");
	expect(fh_parse_uid("\n", h, sizeof h) == -1, "fh:uid.empty");
	expect(fh_parse_uid("zz\n", h, sizeof h) == -1, "fh:uid.nothex");
	expect(fh_parse_uid("0123456789abcdef0123456789abcdef01\n", h, sizeof h) == -1, "fh:uid.long");
	expect(fh_parse_uid("0123\nx", h, sizeof h) == -1, "fh:uid.trailing");
}

static void t_misc(void)
{
	char b[32];
	expect(fh_parse_line("s25fl128s1\n", b, sizeof b) && str_eq(b, "s25fl128s1"), "fh:line.ok");
	expect(!fh_parse_line("\n", b, sizeof b), "fh:line.empty");
	expect(!fh_parse_line("a b\n", b, sizeof b), "fh:line.space");
	expect(fh_debugfs_mounted("proc /proc proc rw 0 0\ndebugfs /sys/kernel/debug debugfs rw,noatime 0 0\n"), "fh:mounts.yes");
	expect(!fh_debugfs_mounted("proc /proc proc rw 0 0\ntmpfs /sys/kernel/debug tmpfs rw 0 0\n"), "fh:mounts.type");
	expect(!fh_debugfs_mounted("debugfs /sys/kernel/debugx debugfs rw 0 0\n"), "fh:mounts.path");
	expect(!fh_debugfs_mounted(""), "fh:mounts.empty");
	expect(fh_mode_parse("none") == FH_SCAN_NONE && fh_mode_parse("linux") == FH_SCAN_LINUX && fh_mode_parse("all") == FH_SCAN_ALL &&
	       fh_mode_parse("ALL") == -1 && fh_mode_parse("") == -1, "fh:mode");
	expect(FH_UNITS == 999424u, "fh:units");                       /*@ the door's eccsr size (patch 918 FALCON_SFLASH_ECC_UNITS) */
}

/* our image booted from image0 (U-Boot names the booting slot "linux"); offsets as sysfs gives them */
static const char MTD_TEXT[] = "dev:    size   erasesize  name\n"
			       "mtd0: 00040000 00010000 \"uboot\"\n"
			       "mtd1: 00080000 00010000 \"uboot_env\"\n"
			       "mtd2: 00740000 00010000 \"linux\"\n"
			       "mtd3: 00500000 00010000 \"rootfs\"\n"
			       "mtd4: 00080000 00010000 \"rootfs_data\"\n"
			       "mtd5: 00800000 00010000 \"image1\"\n";
static const s64 MTD_OFF[] = {0, 0x40000, 0xC0000, 0x300000, 0x780000, 0x800000};

static int mtds(struct mtd_row *m)
{
	int n = (int)mtd_rows(MTD_TEXT, sizeof MTD_TEXT - 1, m, FH_MTD_MAX);
	for (int i = 0; i < n && i < 6; i++) m[i].offset = MTD_OFF[i];
	return n;
}

static void t_plan(void)
{
	struct mtd_row m[FH_MTD_MAX];
	static struct fh_scan s;
	int n = mtds(m);
	expect(n == 6 && m[2].idx == 2 && str_eq(m[2].name, "linux") && m[2].size == 0x740000 && m[4].size == 0x80000,
	       "fh:mtd.parse");
	expect(mtd_rows("dev: size erasesize name\n", 25, m, FH_MTD_MAX) == 0, "fh:mtd.none");
	n = mtds(m);

	expect(fh_scan_plan(&s, FH_SCAN_LINUX, m, (u32)n) == 0 && s.planned && s.u0 == 0 && s.u1 == 475136, "fh:plan.linux.range");
	/* linux [0,475136) · rootfs [147456,475136) · rootfs_data [442368,475136); image1 starts at the range's end; mtd0/1 below it */
	expect(s.nparts == 3 && s.p[0].idx == 2 && s.p[1].idx == 3 && s.p[2].idx == 4, "fh:plan.linux.parts");
	expect(s.p[1].u0 == 147456 && s.p[1].u1 == 475136 && s.p[2].u0 == 442368 && s.p[2].u1 == 475136, "fh:plan.linux.part_units");

	expect(fh_scan_plan(&s, FH_SCAN_ALL, m, (u32)n) == 0 && s.u0 == 0 && s.u1 == 999424, "fh:plan.all.range");
	expect(s.nparts == 4 && s.p[3].idx == 5 && s.p[3].u0 == 475136 && s.p[3].u1 == 999424, "fh:plan.all.parts");
	/* ALL without /proc/mtd: still the whole range, no partitions */
	expect(fh_scan_plan(&s, FH_SCAN_ALL, m, 0) == 0 && s.u1 == 999424 && s.nparts == 0, "fh:plan.all.nomtd");

	/* the booted slot is image1 (the spare's stock layout): "linux" at 0x800000 */
	{
		struct mtd_row m2[3];
		memset(m2, 0, sizeof m2);
		m2[0].idx = 2; strlcpy(m2[0].name, "image0", sizeof m2[0].name); m2[0].size = 0x740000; m2[0].offset = 0xC0000;
		m2[1].idx = 3; strlcpy(m2[1].name, "linux", sizeof m2[1].name); m2[1].size = 0x800000; m2[1].offset = 0x800000;
		m2[2].idx = 1; strlcpy(m2[2].name, "uboot_env", sizeof m2[2].name); m2[2].size = 0x80000; m2[2].offset = 0x40000;
		expect(fh_scan_plan(&s, FH_SCAN_LINUX, m2, 3) == 0 && s.u0 == 475136 && s.u1 == 999424 && s.nparts == 1 &&
		       s.p[0].idx == 3, "fh:plan.linux.image1");
		m2[1].offset = -1;
		expect(fh_scan_plan(&s, FH_SCAN_LINUX, m2, 3) == -1 && !s.planned, "fh:plan.linux.nooffset");
		strlcpy(m2[1].name, "kernel", sizeof m2[1].name);
		m2[1].offset = 0x800000;
		expect(fh_scan_plan(&s, FH_SCAN_LINUX, m2, 3) == -1, "fh:plan.linux.absent");
	}
}

static void t_feed(void)
{
	struct mtd_row m[FH_MTD_MAX];
	static struct fh_scan s;
	int n = mtds(m);
	fh_scan_plan(&s, FH_SCAN_ALL, m, (u32)n);
	/* units 0..9 (linux): 0, ECCDI, ECCDI, 0, EECCD, EECC, ECCDI|EECCD, 0, 0, ECCDI with undefined high bits */
	static const u8 a[] = {0, 1, 1, 0, 2, 4, 3, 0, 0, 0xF9};
	fh_scan_feed(&s, 0, a, sizeof a);
	expect(s.units == 10 && s.flagged == 6, "fh:feed.units");
	expect(s.eccdi == 4 && s.eeccd == 2 && s.eecc == 1, "fh:feed.bits");
	expect(s.nev == 3 && s.ev[0].addr == 0xC0040 && s.ev[0].v == 2 && s.ev[1].addr == 0xC0050 && s.ev[1].v == 4 &&
	       s.ev[2].addr == 0xC0060 && s.ev[2].v == 3, "fh:feed.events");
	/*@ runs: [1 x2 @0xC0010] [2 @0xC0040] [4 @0xC0050] [3 @0xC0060] [1 @0xC0090] */
	expect(s.nruns == 5 && s.runs[0].addr == 0xC0010 && s.runs[0].units == 2 && s.runs[0].v == 1 && s.runs[4].addr == 0xC0090 &&
	       s.runs[4].v == 1, "fh:feed.runs");
	/* the run at unit 9 continues into the next read */
	static const u8 b[] = {1, 1, 0};
	fh_scan_feed(&s, 10, b, sizeof b);
	expect(s.nruns == 5 && s.runs[4].units == 3, "fh:feed.run_across_reads");
	/* an unreadable unit breaks a run, is listed, and is not counted as read */
	static const u8 c[] = {1};
	fh_scan_feed(&s, 13, c, 1);
	fh_scan_unreadable(&s, 14);
	fh_scan_feed(&s, 15, c, 1);
	expect(s.nruns == 7 && s.unreadable == 1 && s.nunr == 1 && s.unr[0] == 0xC00E0 && s.units == 15, "fh:feed.unreadable");
	/* partitions: everything so far is in linux (mtd2, p[0]); one EECC unit in rootfs_data, one ECCDI in image1 */
	static const u8 d[] = {4};
	fh_scan_feed(&s, 442368, d, 1);
	static const u8 e[] = {1, 0};
	fh_scan_feed(&s, 475136, e, 2);
	expect(s.p[0].units == 16 && s.p[0].eccdi == 8 && s.p[0].eeccd == 2 && s.p[0].eecc == 2 && s.p[0].unreadable == 1,
	       "fh:feed.part.linux");
	expect(s.p[1].units == 1 && s.p[1].eecc == 1 && s.p[2].units == 1 && s.p[2].eecc == 1, "fh:feed.part.rootfs_data");
	expect(s.p[3].units == 2 && s.p[3].eccdi == 1 && s.p[3].eecc == 0 && s.p[3].unreadable == 0, "fh:feed.part.image1");
	expect(s.ev[3].addr == 0x780000 && s.ev[3].v == 4, "fh:feed.event_addr");
}

static void t_trunc(void)
{
	static struct fh_scan s;
	static u8 buf[200];
	fh_scan_plan(&s, FH_SCAN_ALL, NULL, 0);
	for (u32 i = 0; i < sizeof buf; i++) buf[i] = (i % 2) ? 0 : 2;     /* 100 isolated EECCD units */
	fh_scan_feed(&s, 0, buf, sizeof buf);
	expect(s.eeccd == 100 && s.nev == FH_LIST_MAX && s.ev_trunc && s.ev[FH_LIST_MAX - 1].addr == 0xC0000 + 2 * 16 * 31,
	       "fh:trunc.events");
	expect(s.nruns == FH_RUNS_MAX && s.runs_trunc, "fh:trunc.runs");
	for (u32 i = 0; i < 40; i++) fh_scan_unreadable(&s, 1000 + i);
	expect(s.unreadable == 40 && s.nunr == FH_LIST_MAX && s.unr_trunc, "fh:trunc.unreadable");
}

/* a run never bridges a gap in the units (two reads that are not adjacent, same value) */
static void t_gap(void)
{
	static struct fh_scan s;
	static const u8 one[] = {1};
	fh_scan_plan(&s, FH_SCAN_ALL, NULL, 0);
	fh_scan_feed(&s, 100, one, 1);
	fh_scan_feed(&s, 200, one, 1);
	expect(s.nruns == 2 && s.runs[0].units == 1 && s.runs[1].addr == 0xC0000 + 200 * 16, "fh:feed.run_gap");
}

static void t_exit(void)
{
	static struct fh_run r;
	memset(&r, 0, sizeof r);
	expect(fh_exit_code(&r) == 1 && str_eq(fh_reason(&r), "no_door"), "fh:exit.absent");
	r.errors = FH_E_DEBUGFS_NOT_MOUNTED;
	expect(fh_exit_code(&r) == 1 && str_eq(fh_reason(&r), "debugfs_not_mounted"), "fh:exit.debugfs");
	r.errors = FH_E_NO_PERMISSION;
	expect(fh_exit_code(&r) == 2 && str_eq(fh_reason(&r), "no_permission"), "fh:exit.permission");
	r.errors = 0;
	r.available = true;
	expect(fh_exit_code(&r) == 2 && fh_reason(&r) == NULL, "fh:exit.status_unread");
	fh_parse_status(ST_SPARE, &r.st);
	r.status_read = true;
	expect(fh_exit_code(&r) == 0, "fh:exit.ok");
	r.errors = FH_E_SYSFS_PART_MISSING | FH_E_STATUS_UNKNOWN_KEY | FH_E_NO_MTD;
	expect(fh_exit_code(&r) == 0, "fh:exit.informational");
	for (u32 bit = 1; bit; bit <<= 1) {
		if (!(FH_E_HARD & bit)) continue;
		r.errors = bit;
		if (fh_exit_code(&r) != 2) {
			SAY("  bit 0x%x\n", bit);
			expect(0, "fh:exit.hard");
		}
	}
	r.errors = 0;
	fh_parse_status(ST_W25, &r.st);
	expect(fh_exit_code(&r) == 1, "fh:exit.w25");
	fh_parse_status(ST_UNKNOWN, &r.st);
	expect(fh_exit_code(&r) == 1, "fh:exit.unknown_part");
}

static char doc[32768];

static void t_render(void)
{
	static struct fh_run r;
	strbuf sb;
	memset(&r, 0, sizeof r);
	r.available = r.status_read = true;
	fh_parse_status(ST_SPARE, &r.st);
	r.uid_read = true;
	strlcpy(r.uid, "0123456789abcdef0123456789abcdef", sizeof r.uid);
	r.uid_bits = 128;
	r.sysfs_seen = true;
	strlcpy(r.sysfs_part, "s25fl128s1", sizeof r.sysfs_part);
	r.scan.mode = FH_SCAN_NONE;
	sb_init(&sb, doc, sizeof doc);
	fh_render(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "{\"version\":1,\"available\":true,\"reason\":null,\"supported\":true,\"part\":\"s25fl128s1\","
					 "\"jedec\":\"0120184d0180\",\"sysfs_part\":\"s25fl128s1\",\"part_match\":true,") &&
	       has(doc, "\"registers\":{\"sr1\":0,\"sr2\":0,\"sr3\":null,\"cr1\":2,\"scur\":null}") &&
	       has(doc, "\"err_latch\":{\"supported\":true,\"p_err\":false,\"e_err\":false,\"reason\":null}") &&
	       has(doc, "\"ecc\":{\"supported\":true,\"reason\":null}") &&
	       has(doc, "\"unique_id\":\"0123456789abcdef0123456789abcdef\",\"unique_id_bits\":128,\"sfdp\":null,\"scan\":null,\"errors\":[]"),
	       "fh:render.spare");
	/* the W25Q128: unsupported with the door's reasons, the latches null */
	fh_parse_status(ST_W25, &r.st);
	strlcpy(r.sysfs_part, "s25fl128s1", sizeof r.sysfs_part);
	r.errors = FH_E_PART_MISMATCH;
	sb_init(&sb, doc, sizeof doc);
	fh_render(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "\"supported\":false") && has(doc, "\"part_match\":false") &&
	       has(doc, "\"registers\":{\"sr1\":0,\"sr2\":2,\"sr3\":96,\"cr1\":null,\"scur\":null}") &&
	       has(doc, "\"err_latch\":{\"supported\":false,\"p_err\":null,\"e_err\":null,\"reason\":\"no program/erase error latch on this part\"}") &&
	       has(doc, "\"ecc\":{\"supported\":false,\"reason\":\"no internal ECC on this part\"}") &&
	       has(doc, "\"errors\":[\"part_mismatch\"]"), "fh:render.w25");
	/* absent: every field null, the reason named */
	memset(&r, 0, sizeof r);
	r.errors = FH_E_DEBUGFS_NOT_MOUNTED;
	r.scan.mode = FH_SCAN_LINUX;
	sb_init(&sb, doc, sizeof doc);
	fh_render(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "\"available\":false,\"reason\":\"debugfs_not_mounted\",\"supported\":false,\"part\":null") &&
	       has(doc, "\"unique_id\":null,\"unique_id_bits\":null") && has(doc, "\"scan\":{\"mode\":\"linux\",\"start\":null,\"end\":null,"
										 "\"units_planned\":0,\"done\":false"),
	       "fh:render.absent");
	/* a scan's object */
	{
		struct mtd_row m[FH_MTD_MAX];
		int n = mtds(m);
		static const u8 a[] = {1, 1, 0, 2};
		memset(&r, 0, sizeof r);
		fh_scan_plan(&r.scan, FH_SCAN_LINUX, m, (u32)n);
		fh_scan_feed(&r.scan, 0, a, sizeof a);
		fh_scan_unreadable(&r.scan, 4);
		sb_init(&sb, doc, sizeof doc);
		fh_render(&sb, &r);
		expect(sb_ok(&sb) && has(doc, "\"scan\":{\"mode\":\"linux\",\"start\":786432,\"end\":8388608,\"units_planned\":475136,"
						 "\"done\":false,\"units\":4,\"unreadable\":1,\"eccdi\":2,\"eeccd\":1,\"eecc\":0,"
						 "\"ecc_events\":[{\"addr\":786480,\"eccsr\":2}],\"ecc_events_truncated\":false,"
						 "\"unreadable_units\":[786496],\"unreadable_truncated\":false,"
						 "\"runs\":[{\"addr\":786432,\"units\":2,\"eccsr\":1},{\"addr\":786480,\"units\":1,\"eccsr\":2}],"
						 "\"runs_truncated\":false,\"partitions\":[{\"mtd\":2,\"name\":\"linux\",\"offset\":786432,"
						 "\"size\":7602176,\"units_planned\":475136,\"units\":4,\"unreadable\":1,\"eccdi\":2,\"eeccd\":1,"
						 "\"eecc\":0},"),
		       "fh:render.scan");
	}
	/* text */
	memset(&r, 0, sizeof r);
	r.available = r.status_read = true;
	fh_parse_status(ST_SPARE, &r.st);
	r.sysfs_seen = true;
	strlcpy(r.sysfs_part, "s25fl128s1", sizeof r.sysfs_part);
	sb_init(&sb, doc, sizeof doc);
	fh_render_text(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "part            : s25fl128s1 (JEDEC 0120184d0180), spi-nor agrees") &&
	       has(doc, "error latches   : P_ERR 0  E_ERR 0") && has(doc, "internal ECC    : supported"), "fh:render.text");
}

/*@ ---- W1129: Macronix c22018 — the door's texts (patch 918's format strings filled in) and the SFDP spaces the datasheets
 * publish, transcribed byte for byte where the decoder reads them (every other byte 0xFF) ---- */
static const char ST_MX[] = "part mx25l128xx\njedec c22018\nsr1 0x40\nscur 0xbf\nsfdp present\nerr_latch p_err=1 e_err=0\n"
			    "ecc unsupported (no internal ECC on this part)\n";
static const char ST_MX05[] = "part mx25l128xx\njedec c22018\nsr1 0x00\nscur 0x60\nsfdp absent\n"
			      "err_latch unsupported (no SFDP: MX25L12805D, no fail flags)\n"
			      "ecc unsupported (no internal ECC on this part)\n";

/* put len bytes at off */
static void put(u8 *b, u32 off, const u8 *v, u32 len)
{
	memcpy(b + off, v, len);
}

/* an SFDP space with the JEDEC header + basic table (9 or 16 DWORDs at 0x30) and the Macronix table */
static void sfdp_e(u8 *b, u8 dword1_b2, u8 dword5_b0, u16 mx_dw2)
{
	/* MX25L12835E rev 1.3 p. 64 Table 9: "SFDP", rev 1.0, NPH 01h; JEDEC header: rev 1.0, 09h DWORDs at 30h;
	 * Macronix header: id C2h, rev 1.0, 04h DWORDs at 60h */
	static const u8 hdr[24] = {0x53, 0x46, 0x44, 0x50, 0x00, 0x01, 0x01, 0xFF, 0x00, 0x00, 0x01, 0x09, 0x30, 0x00, 0x00, 0xFF,
				   0xC2, 0x00, 0x01, 0x04, 0x60, 0x00, 0x00, 0xFF};
	/* Table 10 p. 65-66: 30h E5, 31h 20 (4 KiB erase 20h), 32h = the fast-read bits, 33h FF; 34h-37h 07FFFFFFh; 38h 44h,
	 * 39h EBh, 3Ah 08h, 3Bh 6Bh; 3Ch 08h, 3Dh 3Bh, 3Eh 04h, 3Fh BBh; 40h = 2-2-2 / 4-4-4 */
	const u8 bfpt[20] = {0xE5, 0x20, dword1_b2, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0x44, 0xEB, 0x08, 0x6B, 0x08, 0x3B, 0x04, 0xBB,
			     dword5_b0, 0xFF, 0xFF, 0xFF};
	/* Table 11 p. 67: 60h-63h VCC 3600h / 2700h; 64h-65h the feature word (bits 12/13 = program / erase suspend) */
	const u8 mx[8] = {0x00, 0x36, 0x00, 0x27, (u8)mx_dw2, (u8)(mx_dw2 >> 8), 0x77, 0x64};
	memset(b, 0xFF, FH_SFDP_LEN);
	put(b, 0, hdr, sizeof hdr);
	put(b, 0x30, bfpt, sizeof bfpt);
	put(b, 0x60, mx, sizeof mx);
}

static void t_mx(void)
{
	struct fh_status s;
	static struct fh_run r;
	static u8 b[FH_SFDP_LEN];
	struct fh_sfdp f;
	strbuf sb;

	/* the status texts */
	expect(fh_parse_status(ST_MX, &s) == 0 && s.part_known && str_eq(s.part, "mx25l128xx") && str_eq(s.jedec, "c22018") &&
	       s.unknown_keys == 0, "fh:mx.status.ok");
	expect(s.sr1 == 0x40 && s.scur == 0xbf && s.sr2 == -1 && s.cr1 == -1 && s.sfdp == 1, "fh:mx.status.regs");
	expect(s.latch_supported && s.p_err == 1 && s.e_err == 0 && !s.ecc_supported, "fh:mx.status.latch");
	expect(fh_parse_status(ST_MX05, &s) == 0 && s.sfdp == 0 && s.scur == 0x60 && !s.latch_supported && s.p_err == -1 &&
	       str_eq(s.latch_reason, "no SFDP: MX25L12805D, no fail flags"), "fh:mx.status.05d");
	expect(fh_parse_status(ST_SPARE, &s) == 0 && s.sfdp == -1 && s.scur == -1, "fh:mx.status.not_mx");
	expect(fh_parse_status("part mx25l128xx\njedec c22018\nsfdp maybe\nerr_latch p_err=0 e_err=0\necc supported\n", &s) == -1,
	       "fh:mx.status.sfdp_value");
	expect(fh_parse_status("part mx25l128xx\njedec c22018\nscur 0x1ff\nerr_latch p_err=0 e_err=0\necc supported\n", &s) == -1,
	       "fh:mx.status.scur_range");

	/* the published SFDP spaces: each one is told apart */
	sfdp_e(b, 0xF1, 0xEE, 0xC99F);                       /* MX25L12835E pp. 64-67: F1h, EEh, suspend 0/0 (C99Fh) */
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.signature && f.major == 1 && f.minor == 0 && f.nhdr == 2 &&
	       f.ndec == 2 && f.bfpt_dwords == 9 && f.r112 == 1 && f.r122 == 1 && f.r144 == 1 && f.r114 == 1 && f.r222 == 0 &&
	       f.r444 == 0 && f.op114 == 0x6B && f.dummy114 == 8 && f.qer == -1 && !f.has_4bait && f.mx_suspend == 0,
	       "fh:sfdp.35e.fields");
	expect(f.match && str_eq(f.match, "MX25L12835E"), "fh:sfdp.35e.match");
	sfdp_e(b, 0xC1, 0xEE, 0xC99F);                       /* MX25L12836E pp. 37-39: C1h (no 1-2-2, no 1-4-4) */
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.match && str_eq(f.match, "MX25L12836E"), "fh:sfdp.36e.match");
	sfdp_e(b, 0xB8, 0xEE, 0xC99F);                       /* MX25L12845E pp. 38-40: B8h (no 1-1-2, no 1-1-4) */
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.r112 == 0 && f.r114 == 0 && f.op114 == -1 && f.match &&
	       str_eq(f.match, "MX25L12845E"), "fh:sfdp.45e.match");
	sfdp_e(b, 0xF1, 0xFE, 0xF99F);                       /* MX25L12873F pp. 77-80: F1h, FEh (4-4-4), suspend 1/1 */
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.r444 == 1 && f.mx_suspend == 1 && f.match &&
	       str_eq(f.match, "MX25L12873F"), "fh:sfdp.73f.match");
	sfdp_e(b, 0xF1, 0xFE, 0xC99F);                       /* a shape no datasheet publishes (73F bits, E-part suspend) */
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.signature && f.match == NULL, "fh:sfdp.unpublished");
	/* MX25L12845G pp. 83-94: rev 1.6, NPH 02h; JEDEC 1.6 16 DWORDs at 30h; Macronix 1.0 4 DWORDs at 110h; 4BAIT 84h 1.0 2 at C0h;
	 * 32h F9h, 40h FEh, 6Ah 29h (QER 010b = SR1 bit 6); 114h-115h F99Dh */
	{
		static const u8 hdr[32] = {0x53, 0x46, 0x44, 0x50, 0x06, 0x01, 0x02, 0xFF, 0x00, 0x06, 0x01, 0x10, 0x30, 0x00, 0x00,
					   0xFF, 0xC2, 0x00, 0x01, 0x04, 0x10, 0x01, 0x00, 0xFF, 0x84, 0x00, 0x01, 0x02, 0xC0, 0x00,
					   0x00, 0xFF};
		static const u8 bfpt[20] = {0xE5, 0x20, 0xF9, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0x44, 0xEB, 0x08, 0x6B, 0x08, 0x3B, 0x04,
					    0xBB, 0xFE, 0xFF, 0xFF, 0xFF};
		static const u8 qer[4] = {0xFF, 0xFF, 0x29, 0xFF};      /* DWORD15 = 68h-6Bh */
		static const u8 mx[8] = {0x00, 0x36, 0x00, 0x27, 0x9D, 0xF9, 0xC0, 0x64};
		memset(b, 0xFF, sizeof b);
		put(b, 0, hdr, sizeof hdr);
		put(b, 0x30, bfpt, sizeof bfpt);
		put(b, 0x68, qer, sizeof qer);
		put(b, 0x110, mx, sizeof mx);
		expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.major == 1 && f.minor == 6 && f.nhdr == 3 && f.bfpt_dwords == 16 &&
		       f.has_4bait && f.qer == 2 && f.r114 == 1 && f.op114 == 0x6B && f.mx_suspend == 1, "fh:sfdp.45g.fields");
		expect(f.match && str_eq(f.match, "MX25L12845G"), "fh:sfdp.45g.match");
		/* the 45G read short: the Macronix table outside the bytes is not read, so no match (never a guess) */
		expect(fh_sfdp_decode(b, 0x100, &f) == 0 && f.mx_suspend == -1 && f.match == NULL, "fh:sfdp.short");
	}
	/* no SFDP: the MX25L12805D's idle bus, high or low */
	memset(b, 0xFF, sizeof b);
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && !f.signature && f.match == NULL && f.bfpt_dwords == -1, "fh:sfdp.ff");
	memset(b, 0x00, sizeof b);
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && !f.signature, "fh:sfdp.00");
	expect(fh_sfdp_decode(b, 7, &f) == -1, "fh:sfdp.tiny");
	/* a header pointing past the bytes: the table is skipped, the decode survives */
	sfdp_e(b, 0xF1, 0xEE, 0xC99F);
	b[12] = 0xF0;
	b[13] = 0x01;                                        /* the JEDEC table at 1F0h, 36 bytes: past 512 */
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.bfpt_dwords == -1 && f.r112 == -1 && f.match == NULL, "fh:sfdp.outside");

	/* the exit code and the document */
	memset(&r, 0, sizeof r);
	r.available = r.status_read = true;
	fh_parse_status(ST_MX, &r.st);
	expect(fh_exit_code(&r) == 1, "fh:mx.exit");                       /* no internal ECC: like the W25Q128 */
	sfdp_e(r.sfdp_raw, 0xF1, 0xEE, 0xC99F);
	r.sfdp_len = 16;
	r.sfdp_read = true;
	r.sfdp_source = "door";
	fh_sfdp_decode(r.sfdp_raw, FH_SFDP_LEN, &r.sfdp);
	sb_init(&sb, doc, sizeof doc);
	fh_render(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "\"registers\":{\"sr1\":64,\"sr2\":null,\"sr3\":null,\"cr1\":null,\"scur\":191}") &&
	       has(doc, "\"err_latch\":{\"supported\":true,\"p_err\":true,\"e_err\":false,\"reason\":null}") &&
	       has(doc, "\"sfdp\":{\"present\":true,\"revision\":\"1.0\",\"headers\":2,\"tables\":[{\"id\":65280,\"revision\":\"1.0\","
			"\"dwords\":9,\"ptr\":48},{\"id\":65474,\"revision\":\"1.0\",\"dwords\":4,\"ptr\":96}],\"bfpt_dwords\":9,"
			"\"read_1_1_2\":true,\"read_1_2_2\":true,\"read_1_1_4\":true,\"read_1_4_4\":true,\"read_4_4_4\":false,"
			"\"op_1_1_4\":107,\"dummy_1_1_4\":8,\"qer\":null,\"four_byte_table\":false,\"suspend\":false,"
			"\"published_match\":\"MX25L12835E\",\"source\":\"door\",\"density\":16777216,\"quad_enable\":null,"
			"\"bytes\":\"53464450 000101ff 00000109 300000ff\"}"),
	       "fh:mx.render");
	sb_init(&sb, doc, sizeof doc);
	fh_render_text(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "registers       :  sr1 0x40  scur 0xbf") &&
	       has(doc, "SFDP            : revision 1.0, 2 table(s), basic table 9 DWORDs, 16384 KiB; the published table of MX25L12835E") &&
	       has(doc, "error latches   : P_ERR 1  E_ERR 0"), "fh:mx.text");
}


/*@ ---- W1434 ZC: a part the door does not know — the GigaDevice GD25Q64 (8 MiB) of a Zyxel PMG3000-D20B. The door prints
 * patch 918's unknown-part lines and the 6-byte RDID, which a 3-byte-ID part repeats; spi-nor keeps its copy of the part's SFDP.
 * The SFDP below is SYNTHETIC, written here from JESD216's layout: rev 1.6, the basic table (16 DWORDs at 30h: 1-1-2 / 1-2-2 /
 * 1-4-4 / 1-1-4 fast reads, 64 Mbit, QER 110b) and a vendor table id C8h (3 DWORDs at 90h); every other byte 0xFF. ---- */
static const char ST_GD[] = "part unknown\njedec c84017c84017\nerr_latch unsupported (part not recognised)\n"
			    "ecc unsupported (part not recognised)\n";

static void sfdp_gd(u8 *b)
{
	static const u8 hdr[24] = {0x53, 0x46, 0x44, 0x50, 0x06, 0x01, 0x01, 0xFF, 0x00, 0x06, 0x01, 0x10, 0x30, 0x00, 0x00, 0xFF,
				   0xC8, 0x00, 0x01, 0x03, 0x90, 0x00, 0x00, 0xFF};
	/* DWORD1 F1h at 32h (1-1-2, 1-2-2, 1-4-4, 1-1-4), DWORD2 03FFFFFFh (2^26 bits = 8 MiB), DWORD3 1-1-4 6Bh / 8 clocks */
	static const u8 bfpt[12] = {0xE5, 0x20, 0xF1, 0xFF, 0xFF, 0xFF, 0xFF, 0x03, 0x44, 0xEB, 0x08, 0x6B};
	memset(b, 0xFF, FH_SFDP_LEN);
	put(b, 0, hdr, sizeof hdr);
	put(b, 0x30, bfpt, sizeof bfpt);
	b[0x6A] = 0x6F;                                     /* DWORD15 byte 2: bits 22:20 = 110b (QER 6) */
}

static void t_gd(void)
{
	struct fh_status s;
	static struct fh_run r;
	static u8 b[FH_SFDP_LEN];
	struct fh_sfdp f;
	strbuf sb;
	struct mtd_row m[FH_MTD_MAX];
	static struct fh_scan sc;

	expect(fh_parse_status(ST_GD, &s) == 0 && !s.part_known && str_eq(s.jedec, "c84017c84017") && s.sr1 == -1 &&
	       s.sr2 == -1 && s.sr3 == -1 && s.cr1 == -1 && s.scur == -1 && s.sfdp == -1 && !s.latch_supported &&
	       !s.ecc_supported, "fh:gd.status");
	sfdp_gd(b);
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.signature && f.major == 1 && f.minor == 6 && f.nhdr == 2 &&
	       f.bfpt_dwords == 16 && f.r112 == 1 && f.r122 == 1 && f.r144 == 1 && f.r114 == 1 && f.op114 == 0x6B &&
	       f.dummy114 == 8 && f.qer == 6 && f.density == 8388608u && !f.has_4bait && f.mx_suspend == -1, "fh:gd.sfdp.fields");
	expect(f.qe_reg && str_eq(f.qe_reg, "sr2") && f.qe_bit == 1 && str_eq(f.qe_from, "spi-nor default"), "fh:gd.sfdp.qe");
	fh_sfdp_for_part(&f, "c84017c84017");
	expect(f.match == NULL, "fh:gd.sfdp.nomatch");

	/* QER -> the bit spi-nor 6.18 sets (sfdp.c spi_nor_parse_bfpt; 6/7 reserved there: its default SR2 bit 1) */
	{
		static const struct { const char *reg; int bit; const char *from; } want[8] = {
			{NULL, -1, NULL}, {"sr2", 1, "sfdp"}, {"sr1", 6, "sfdp"}, {"sr2", 7, "sfdp"},
			{"sr2", 1, "sfdp"}, {"sr2", 1, "sfdp"}, {"sr2", 1, "spi-nor default"}, {"sr2", 1, "spi-nor default"}};
		int ok = 1;
		for (int q = 0; q < 8; q++) {
			b[0x6A] = (u8)(0x0F | q << 4);
			fh_sfdp_decode(b, FH_SFDP_LEN, &f);
			if (f.qer != q || !str_eq(f.qe_reg, want[q].reg) || f.qe_bit != want[q].bit || !str_eq(f.qe_from, want[q].from))
				ok = 0;
		}
		expect(ok, "fh:sfdp.qer_table");
		/* a basic table shorter than 15 DWORDs states no QER: nothing claimed */
		b[11] = 9;
		fh_sfdp_decode(b, FH_SFDP_LEN, &f);
		expect(f.qer == -1 && f.qe_reg == NULL && f.qe_bit == -1 && f.density == 8388608u, "fh:sfdp.qer_absent");
	}
	/* the density's two forms (JESD216 DWORD2): bit 31 set = 2^N bits; N below a byte = unknown */
	sfdp_gd(b);
	b[0x34] = 0x21; b[0x35] = 0x00; b[0x36] = 0x00; b[0x37] = 0x80;        /* 2^33 bits = 1 GiB */
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.density == 1073741824u, "fh:sfdp.density_pow2");
	b[0x34] = 0x02;
	expect(fh_sfdp_decode(b, FH_SFDP_LEN, &f) == 0 && f.density == 0, "fh:sfdp.density_tiny");

	/*@ the quad-enable bit SET: an SR1 bit from the door's sr1 (05h on every part); an SR2 bit from the door's "sr2" only where
	 * it is 35h — the GD25Q64 (QE = S9, GD25Q64C §6) and the W25Q128 — never on the S25FL128S (its sr2 is 07h). Synthetic
	 * register values. */
	sfdp_gd(b);
	fh_sfdp_decode(b, FH_SFDP_LEN, &f);
	fh_parse_status("part gd25q64\njedec c84017\nsr1 0x00\nsr2 0x02\nerr_latch unsupported (x)\necc unsupported (x)\n", &s);
	expect(fh_qe_set(&f, &s) == 1, "fh:gd.qe_set");
	fh_parse_status("part gd25q64\njedec c84017\nsr1 0xff\nsr2 0xfd\nerr_latch unsupported (x)\necc unsupported (x)\n", &s);
	expect(fh_qe_set(&f, &s) == 0, "fh:gd.qe_clear");
	fh_parse_status("part s25fl128s1\njedec 0120184d0180\nsr1 0x00\nsr2 0x02\ncr1 0x02\nerr_latch p_err=0 e_err=0\n"
			"ecc supported\n", &s);
	expect(fh_qe_set(&f, &s) == -1, "fh:qe_set.sr2_not_35h");
	b[0x6A] = 0x2F;                                     /* QER 010b: SR1 bit 6 */
	fh_sfdp_decode(b, FH_SFDP_LEN, &f);
	fh_parse_status("part x\njedec c84017\nsr1 0x40\nerr_latch unsupported (x)\necc unsupported (x)\n", &s);
	expect(fh_qe_set(&f, &s) == 1, "fh:qe_set.sr1");
	fh_parse_status("part x\njedec c84017\nsr1 0xbf\nerr_latch unsupported (x)\necc unsupported (x)\n", &s);
	expect(fh_qe_set(&f, &s) == 0, "fh:qe_set.sr1_clear");
	fh_parse_status(ST_GD, &s);
	expect(fh_qe_set(&f, &s) == -1, "fh:qe_set.no_register");
	/* the Macronix published tables name only a c22018 */
	{
		static const u8 hdr[32] = {0x53, 0x46, 0x44, 0x50, 0x06, 0x01, 0x02, 0xFF, 0x00, 0x06, 0x01, 0x10, 0x30, 0x00, 0x00,
					   0xFF, 0xC2, 0x00, 0x01, 0x04, 0x10, 0x01, 0x00, 0xFF, 0x84, 0x00, 0x01, 0x02, 0xC0, 0x00,
					   0x00, 0xFF};
		static const u8 bfpt[20] = {0xE5, 0x20, 0xF9, 0xFF, 0xFF, 0xFF, 0xFF, 0x07, 0x44, 0xEB, 0x08, 0x6B, 0x08, 0x3B, 0x04,
					    0xBB, 0xFE, 0xFF, 0xFF, 0xFF};
		static const u8 mx[8] = {0x00, 0x36, 0x00, 0x27, 0x9D, 0xF9, 0xC0, 0x64};
		memset(b, 0xFF, FH_SFDP_LEN);
		put(b, 0, hdr, sizeof hdr);
		put(b, 0x30, bfpt, sizeof bfpt);
		b[0x6A] = 0x29;
		put(b, 0x110, mx, sizeof mx);
		fh_sfdp_decode(b, FH_SFDP_LEN, &f);
		fh_sfdp_for_part(&f, "c22018");
		int mx_kept = f.match && str_eq(f.match, "MX25L12845G");
		fh_sfdp_decode(b, FH_SFDP_LEN, &f);
		fh_sfdp_for_part(&f, "c84017c84017");
		expect(mx_kept && f.match == NULL && fh_jedec_mx("c22018") && !fh_jedec_mx("c84017"), "fh:gd.for_part");
	}

	/* the scan plan on an 8 MiB part: the window ends at the last partition's end, not at the door's 16 MiB */
	{
		static const char T[] = "dev:    size   erasesize  name\n"
					"mtd0: 00040000 00010000 \"uboot\"\n"
					"mtd1: 00080000 00010000 \"uboot_env\"\n"
					"mtd2: 00740000 00010000 \"linux\"\n"
					"mtd3: 00500000 00010000 \"rootfs\"\n"
					"mtd4: 00080000 00010000 \"rootfs_data\"\n";
		static const s64 O[] = {0, 0x40000, 0xC0000, 0x300000, 0x780000};
		int n = (int)mtd_rows(T, sizeof T - 1, m, FH_MTD_MAX);
		for (int i = 0; i < n && i < 5; i++) m[i].offset = O[i];
		expect(n == 5 && fh_scan_plan(&sc, FH_SCAN_ALL, m, (u32)n) == 0 && sc.u0 == 0 && sc.u1 == 475136 &&
		       fh_unit_addr(sc.u1) == 0x800000u && sc.nparts == 3, "fh:gd.plan.all");
		/* a partition past the door's window is cut at the window */
		m[4].size = 0x1000000;
		expect(fh_scan_plan(&sc, FH_SCAN_ALL, m, (u32)n) == 0 && sc.u1 == FH_UNITS, "fh:plan.all.clip");
	}

	/* the run: exit 1 (not every register readable), the document and the text */
	memset(&r, 0, sizeof r);
	r.available = r.status_read = true;
	fh_parse_status(ST_GD, &r.st);
	r.errors = FH_E_PART_UNKNOWN;
	r.uid_bits = -1;
	r.sysfs_seen = true;
	strlcpy(r.sysfs_part, "gd25q64", sizeof r.sysfs_part);
	sfdp_gd(r.sfdp_raw);
	r.sfdp_len = 16;
	r.sfdp_read = true;
	r.sfdp_source = "spi-nor";
	fh_sfdp_decode(r.sfdp_raw, FH_SFDP_LEN, &r.sfdp);
	fh_sfdp_for_part(&r.sfdp, r.st.jedec);
	expect(fh_exit_code(&r) == 1, "fh:gd.exit");
	sb_init(&sb, doc, sizeof doc);
	fh_render(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "\"supported\":false,\"part\":\"unknown\",\"jedec\":\"c84017c84017\",\"sysfs_part\":\"gd25q64\","
				  "\"part_match\":null,\"registers\":{\"sr1\":null,\"sr2\":null,\"sr3\":null,\"cr1\":null,\"scur\":null}") &&
	       has(doc, "\"err_latch\":{\"supported\":false,\"p_err\":null,\"e_err\":null,\"reason\":\"part not recognised\"}") &&
	       has(doc, "\"qer\":6,") && has(doc, "\"published_match\":null,\"source\":\"spi-nor\",\"density\":8388608,"
					     "\"quad_enable\":{\"register\":\"sr2\",\"bit\":1,\"from\":\"spi-nor default\",\"set\":null},") &&
	       has(doc, "\"errors\":[\"part_unknown\"]"), "fh:gd.render");
	sb_init(&sb, doc, sizeof doc);
	fh_render_text(&sb, &r);
	expect(sb_ok(&sb) && has(doc, "part            : unknown (JEDEC c84017c84017); spi-nor found gd25q64\n") &&
	       has(doc, "registers       : not read (the kernel's health door does not know this part)\n") &&
	       has(doc, "SFDP            : revision 1.6, 2 table(s), basic table 16 DWORDs, 8192 KiB (spi-nor's copy, read at start-up)\n") &&
	       has(doc, "quad enable     : sr2 bit 1 (spi-nor's default for this part's SFDP), not read\n") &&
	       !strstr(doc, "Macronix") && !strstr(doc, "MX25"), "fh:gd.text");
}

int main(void)
{
	t_mx();
	t_gd();
	t_status();
	t_uid();
	t_misc();
	t_plan();
	t_feed();
	t_trunc();
	t_gap();
	t_exit();
	t_render();
	SAY("fh_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
