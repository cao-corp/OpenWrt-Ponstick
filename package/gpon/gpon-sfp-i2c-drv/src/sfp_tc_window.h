/* SPDX-License-Identifier: GPL-2.0 */
/*@
 * sfp_tc_window.h — TASKS #793 (#FAITHFUL-DEVIATION(sfp_i2c window guard), DEVIATIONS B57): is any byte of the EEPROM engine's
 * window Linux's RAM?
 *
 * mod_sfp_i2c copies its engine to vpe1_load_addr= (a U-Boot bootarg) and the engine runs there for good. That RAM is hidden from
 * Linux only because the kernel's own command line (falcon/config-6.18 CONFIG_CMDLINE, appended after U-Boot's) adds the memory
 * around it and not it: `mem=63M mem=1008K@0x3f04000` leaves [0x03f00000, 0x03f04000) out (DEVIATIONS F-VPE1-RAM). A boot line
 * whose own mem= covers that address (mem=64M) hands it to Linux, and the header checks would still let the module copy the
 * engine over whatever Linux put there.
 *
 * The question is asked of the kernel's resource tree, on this build (6.18; W1336 re-derived it, W1346 ruled it):
 * resource_init() (arch/mips/kernel/setup.c) registers one "System RAM" resource (IORESOURCE_SYSTEM_RAM) per memory region the
 * command line built — free pages and the pages Linux reserved for itself alike — and nothing for a hole between two regions.
 * region_intersects() answers REGION_DISJOINT only when no byte of the range lies in such a resource (kernel/resource.c): the
 * window is nobody's RAM. Asking "is the page PageReserved" instead (this guard's first form, inner 9c30011f) answers the wrong
 * question: memmap_init_reserved_pages() marks every page Linux reserved for ITSELF at boot (the kernel image, the memory map,
 * every memblock_alloc — memblock places them top-down), so `mem=64M log_buf_len=1M` puts Linux's own log buffer on the window
 * and that form loaded the engine over it (W1346 §1.3; test/window_test.c keeps it as the positive control of that case).
 *
 * Shared, byte for byte, by the module (drv_sfp_i2c.c, sfp_tc_load) and its host test (test/window_test.c: the System RAM
 * ranges the kernel builds from a command line). The includer provides region_intersects(), REGION_DISJOINT,
 * IORESOURCE_SYSTEM_RAM and IORES_DESC_NONE — <linux/mm.h> and <linux/ioport.h> in the module, the model in the test.
 */
#ifndef SFP_TC_WINDOW_GUARD_H
#define SFP_TC_WINDOW_GUARD_H

/* 1 when no byte of [phys, phys + size) is System RAM, 0 otherwise */
static int sfp_tc_window_free(unsigned long phys, unsigned long size)
{
	return region_intersects(phys, size, IORESOURCE_SYSTEM_RAM, IORES_DESC_NONE) == REGION_DISJOINT;
}

#endif
