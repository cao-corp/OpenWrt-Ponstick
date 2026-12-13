// SPDX-License-Identifier: GPL-2.0
/*@
 * window_test.c — TASKS #793: the module's window guard (../sfp_tc_window.h, the very file the module compiles) against the
 * System RAM the kernel registers from a boot command line.
 *   cc -O2 -Wall -Wextra -o window_test window_test.c && ./window_test     (rc 0 = every case passed)
 *
 * The model is the kernel's own rules on this build (6.18; re-derived in W1336, ruled in W1346), not the guard's:
 *   · early_parse_mem() (arch/mips/kernel/setup.c): the first mem= drops the detected RAM, every mem=SIZE[@START] then ADDS
 *     [START, START + SIZE) to memblock.memory, which merges what overlaps or touches;
 *   · resource_init() (same file; UNCAC_BASE == IO_BASE on 32-bit) registers one "System RAM" resource, flags
 *     IORESOURCE_SYSTEM_RAM | IORESOURCE_BUSY, per memory region — /proc/iomem's "System RAM" lines;
 *   · region_intersects() (kernel/resource.c): REGION_DISJOINT when no resource of the asked type overlaps the range, else
 *     REGION_INTERSECTS (the model has no other resource near the window, so never REGION_MIXED).
 * Anchor on the hardware: the live unit's and the testers' boot logs print the two memory regions of our line,
 * [mem 0x00000000-0x03efffff] and [mem 0x03f04000-0x03ffffff] — the model must register the same two.
 *
 * Cases, each with the result the module must reach: the shipped line (free); with log_buf_len=1M (free: the hole is never
 * memory, whatever Linux allocates); U-Boot's mem=64M in front of it (refused); mem=64M log_buf_len=1M (refused — the case the
 * guard's first form got wrong, W1346 §1.3); no region above the window (free); r682's 4 KiB-page line, which gives Linux the
 * window's upper half (refused).
 * THE POSITIVE CONTROL of the mem=64M log_buf_len=1M case: the guard's first form — every page frame outside the map or
 * PageReserved, inner 9c30011f — run on the page flags the same command line produces (a hole reserved by
 * init_unavailable_range(); every page Linux reserves for itself reserved by memmap_init_reserved_pages(): the kernel image at
 * the bottom, ramoops at 0x03800000, the boot-time memblock_alloc()s top-down — 396 KiB from the live unit's "Memory: …" line —
 * and log_buf_len's buffer), must LOAD there. If it does not, the case does not separate the two questions and the test fails.
 * The gate (2jn clause K) also rebuilds this test with the guard mutated (each must fail a case), and checks the guard's call,
 * its query and its place in sfp_tc_load() in the source.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the kernel's names the guard uses (include/linux/mm.h, include/linux/ioport.h), over the model below */
enum { REGION_DISJOINT, REGION_INTERSECTS, REGION_MIXED };
#define IORESOURCE_MEM		0x00000200ul
#define IORESOURCE_SYSRAM	0x01000000ul
#define IORESOURCE_BUSY		0x80000000ul
#define IORESOURCE_SYSTEM_RAM	(IORESOURCE_MEM | IORESOURCE_SYSRAM)
#define IORES_DESC_NONE		0ul

struct res { unsigned long start, end, flags; };	/* end inclusive, as struct resource */
static struct res iomem[16];
static int n_iomem;

static int region_intersects(unsigned long start, unsigned long size, unsigned long flags, unsigned long desc)
{
	int type = 0;

	for (int i = 0; i < n_iomem; i++)
		if (iomem[i].start <= start + size - 1 && iomem[i].end >= start && (iomem[i].flags & flags) == flags &&
		    desc == IORES_DESC_NONE)
			type++;
	return type ? REGION_INTERSECTS : REGION_DISJOINT;
}

#include "../sfp_tc_window.h"
typedef unsigned int u32;	/* sfp_i2c_tc.h's header struct (only its two constants are used here) */
#include "../sfp_i2c_tc.h"

/* the kernel's memparse: a number (0x allowed) and an optional K / M / G */
static unsigned long memparse(const char *s, const char **end)
{
	char *e;
	unsigned long v = strtoul(s, &e, 0);

	switch (*e) {
	case 'G': case 'g': v <<= 10; /* fall through */
	case 'M': case 'm': v <<= 10; /* fall through */
	case 'K': case 'k': v <<= 10; e++; break;
	}
	*end = e;
	return v;
}

/* memblock.memory from a command line (U-Boot's bootargs, then the kernel's built-in line), merged; registered as System RAM */
static unsigned long log_buf;
static void build(const char *cmdline)
{
	unsigned long st[16], en[16];
	int n = 0;
	const char *p = cmdline, *q;

	while ((p = strstr(p, "mem=")) != NULL) {
		const char *e;
		unsigned long size = memparse(p + 4, &e), s0 = 0;

		if (*e == '@')
			s0 = memparse(e + 1, &e);
		st[n] = s0;
		en[n] = s0 + size;
		n++;
		p = e;
	}
	log_buf = (q = strstr(cmdline, "log_buf_len=")) ? memparse(q + 12, &q) : 0;
	/* merge (sort by start, join what overlaps or touches) */
	for (int i = 0; i < n; i++)
		for (int j = i + 1; j < n; j++)
			if (st[j] < st[i]) {
				unsigned long t = st[i]; st[i] = st[j]; st[j] = t;
				t = en[i]; en[i] = en[j]; en[j] = t;
			}
	n_iomem = 0;
	for (int i = 0; i < n; i++) {
		if (n_iomem && st[i] <= iomem[n_iomem - 1].end + 1) {
			if (en[i] - 1 > iomem[n_iomem - 1].end)
				iomem[n_iomem - 1].end = en[i] - 1;
			continue;
		}
		iomem[n_iomem].start = st[i];
		iomem[n_iomem].end = en[i] - 1;
		iomem[n_iomem].flags = IORESOURCE_SYSTEM_RAM | IORESOURCE_BUSY;
		n_iomem++;
	}
}

/* ---- the positive control: the guard's first form (inner 9c30011f) on the page flags of the same command line */
#define PSHIFT		14u			/* 16 KiB pages (CONFIG_PAGE_SIZE_16KB) */
#define NPFN		(1u << 13)		/* 128 MiB of page frames: enough for any line here */
static unsigned char reserved[NPFN];
static unsigned long map_end;			/* max_mapnr: the end of the highest region, in page frames */
static int is_ram(unsigned long a) { return region_intersects(a, 1, IORESOURCE_SYSTEM_RAM, IORES_DESC_NONE) != REGION_DISJOINT; }
static void reserve(unsigned long a, unsigned long b)
{
	for (unsigned long pfn = a >> PSHIFT; pfn < (b + (1ul << PSHIFT) - 1) >> PSHIFT && pfn < NPFN; pfn++)
		reserved[pfn] = 1;
}
static void alloc_top_down(unsigned long size)	/* memblock.bottom_up = false: the highest free stretch that fits */
{
	unsigned long need = (size + (1ul << PSHIFT) - 1) >> PSHIFT, run = 0;

	for (long pfn = (long)map_end - 1; pfn >= 0; pfn--) {
		if (is_ram((unsigned long)pfn << PSHIFT) && !reserved[pfn]) {
			if (++run == need) {
				reserve((unsigned long)pfn << PSHIFT, ((unsigned long)pfn + need) << PSHIFT);
				return;
			}
		} else {
			run = 0;
		}
	}
}
static int page_reserved_rule(void)		/* 1 = that form would load the engine */
{
	map_end = (iomem[n_iomem - 1].end + 1) >> PSHIFT;
	for (unsigned long pfn = 0; pfn < NPFN; pfn++)
		reserved[pfn] = !is_ram(pfn << PSHIFT);		/* a hole: init_unavailable_range() */
	reserve(0x2000, 0x2000 + 7828ul * 1024);		/* the kernel image (r660's "Memory:" line) */
	reserve(0x03800000, 0x03810000);			/* ramoops (DT reserved-memory) */
	alloc_top_down(396ul * 1024);				/* the boot-time allocations */
	if (log_buf)
		alloc_top_down(log_buf);			/* log_buf_len= (kernel/printk/printk.c memblock_alloc) */
	for (unsigned long pfn = (SFP_TC_LINK & 0x1FFFFFFFul) >> PSHIFT;
	     pfn < ((SFP_TC_LINK & 0x1FFFFFFFul) + SFP_TC_WINDOW + (1ul << PSHIFT) - 1) >> PSHIFT; pfn++)
		if (pfn < map_end && !reserved[pfn])
			return 0;
	return 1;
}

static int fails;

/* control: 0 = no positive control for this case, 1 = the page-reserved rule must load here (wrongly) */
static void expect(const char *name, const char *cmdline, int want_free, int control)
{
	int got, old;

	build(cmdline);
	got = sfp_tc_window_free(SFP_TC_LINK & 0x1FFFFFFFul, SFP_TC_WINDOW);
	old = page_reserved_rule();
	printf("%s %s: %s", got == want_free ? "ok  " : "FAIL", name, got ? "free" : "refused");
	if (got != want_free)
		fails++;
	if (control) {
		printf(" — the page-reserved rule %s", old ? "loads (the positive control holds)" : "refuses: BROKEN CONTROL, the case "
		       "does not separate the two questions");
		if (!old)
			fails++;
	}
	printf("\n");
}

int main(void)
{
	static const char *const ours = "mem=63M mem=63M mem=1008K@0x3f04000";	/* U-Boot's mem=63M + config-6.18's line */

	build(ours);
	if (n_iomem != 2 || iomem[0].start != 0 || iomem[0].end != 0x03EFFFFFul || iomem[1].start != 0x03F04000ul ||
	    iomem[1].end != 0x03FFFFFFul) {
		printf("FAIL the shipped line does not register the boot log's two System RAM ranges\n");
		fails++;
	} else {
		printf("ok   the shipped line registers System RAM 00000000-03efffff and 03f04000-03ffffff (the boot log's regions)\n");
	}
	if (SFP_TC_WINDOW != 0x4000u || (SFP_TC_LINK & 0x1FFFFFFFu) != 0x03F00000u)
		printf("note: SFP_TC_WINDOW 0x%x, link 0x%08x — the cases below were written for 0x4000 at 0x03f00000\n",
		       SFP_TC_WINDOW, SFP_TC_LINK);
	expect("the shipped line", ours, 1, 0);
	expect("the shipped line with log_buf_len=1M", "mem=63M mem=63M mem=1008K@0x3f04000 log_buf_len=1M", 1, 0);
	expect("U-Boot's mem=64M in front of it", "mem=64M mem=63M mem=1008K@0x3f04000", 0, 0);
	expect("U-Boot's mem=64M with log_buf_len=1M (Linux's own buffer on the window)",
	       "mem=64M mem=63M mem=1008K@0x3f04000 log_buf_len=1M", 0, 1);
	expect("no region above the window", "mem=63M", 1, 0);
	expect("r682's 4 KiB-page line (the window's upper half Linux's)", "mem=63M mem=63M mem=1016K@0x3f02000", 0, 0);
	printf("%s\n", fails ? "WINDOW TEST FAILED" : "WINDOW TEST PASSED");
	return fails ? 1 : 0;
}
