/* SPDX-License-Identifier: GPL-2.0-only */
/*@ otop_alarms.c — the FORMATTED `otop -b -g a` alarms group (TASKS #589, W761 §12.5), OUR musl re-derivation of the
 * vendor otop's alarm fetch (table_get @0x403708) + formatter (entry_get @0x403740). NO live caller reads it (only the
 * `-b` dump-all path). Byte-identity (ioctl stream + stdout) is proven by omci-utils-ng/tools/vendor_exec_diff (otop
 * alarms controls). No %f fields (every data line is a single `%c` present/absent flag) — stdout is compared EXACT.
 *
 * DATA (MIPS16e via port_scoping/scripts/mips16_dis.py on unpacked/stock2/rootfs/opt/lantiq/bin/otop; alarms is rows[5]
 * of the 11-row table @0x40530c, entry_get @0x403740, table_get @0x403708):
 *   table_get issues TWO optic _IOR ioctls: req=0x405cc90f (size 92) at offset 712, req=0x4038cf0e (size 56) at offset
 *   938 (the ALARM_IOCS below) -> fields in [712,804) and [938,994).
 *   entry_get formats 17 body lines (index -1..15): a header, three blank separators, and 13 alarm flags. Each flag is
 *   "%-50s %c " with 'X' (ascii 88) when the alarm word is non-zero, '-' (ascii 45) when zero. The PLL/LOS/LOL/temp
 *   flags read a u32 at 784/788/792/796/800; the TX/RX flags read a u32 built from two u16 halves (hi@N, lo@N+2) =
 *   be32(b,N) at the non-monotonic offsets 946/958/950/954/962/966/970/974 — ported in the vendor's exact order.
 * Faithful bounds: none (all fixed offsets within the two fetched blocks).
 */
#include "base/base.h"
#include <string.h>
#include "top.h"
#include "otop_common.h"
#include <stdio.h>

#define AL_BUF 1024u

static const struct otop_ioc ALARM_IOCS[] = {
	{ 0x405cc90fu, 712, 92 },   /* ext-status block (PLL/LOS/LOL/temperature alarms) */
	{ 0x4038cf0eu, 938, 56 },   /* TX/RX alarm block (overload, rogue) */
};

/* one alarm flag line: "%-50s %c " with 'X' if v != 0 else '-' (the vendor's ascii 88 / 45) */
static void alarm_flag(int outfd, const char *label, u32 v)
{
	char line[256];
	snprintf(line, sizeof line, "%-50s %c ", label, v ? 'X' : '-');
	otop_emit(outfd, line);
}

int otop_fmt_alarms(const struct top_ctx *c, int outfd)
{
	static unsigned char b[AL_BUF];
	memset(b, 0, sizeof b);
	otop_fetch(c, b, ALARM_IOCS, sizeof ALARM_IOCS / sizeof ALARM_IOCS[0]);

	char line[256];
	snprintf(line, sizeof line, "%s ", "alarm overview");  otop_emit(outfd, line);
	snprintf(line, sizeof line, " ");                      otop_emit(outfd, line);

	alarm_flag(outfd, "PLL lock:", get_be32(b + 784));
	alarm_flag(outfd, "loss of signal:", get_be32(b + 788));
	alarm_flag(outfd, "loss of lock:", get_be32(b + 792));

	snprintf(line, sizeof line, " ");  otop_emit(outfd, line);
	alarm_flag(outfd, "temperature yellow alarm:", get_be32(b + 796));
	alarm_flag(outfd, "temperature red alarm:", get_be32(b + 800));

	snprintf(line, sizeof line, " ");  otop_emit(outfd, line);
	alarm_flag(outfd, "signal overload (RX):", get_be32(b + 946));
	alarm_flag(outfd, "Overcurrent, Bias+Modulation (TX):", get_be32(b + 958));
	alarm_flag(outfd, "Bias overload (TX):", get_be32(b + 950));
	alarm_flag(outfd, "Modulation overload (TX):", get_be32(b + 954));
	alarm_flag(outfd, "Rogue ONT P0 alarm (TX):", get_be32(b + 962));
	alarm_flag(outfd, "Rogue ONT P1 alarm (TX):", get_be32(b + 966));
	alarm_flag(outfd, "Rogue ONU P0 alarm (TX):", get_be32(b + 970));
	alarm_flag(outfd, "Rogue ONU P1 alarm (TX):", get_be32(b + 974));
	return 0;
}
