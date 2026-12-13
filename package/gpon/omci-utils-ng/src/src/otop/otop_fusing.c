/* SPDX-License-Identifier: GPL-2.0-only */
/*@ otop_fusing.c — the FORMATTED `otop -b -g f` fusing registers group (TASKS #589, W761 §12.5), OUR musl re-derivation
 * of the vendor otop's fusing fetch (table_get @0x402824) + formatter (entry_get @0x402848). NO live caller reads it
 * (only the `-b` dump-all path). Byte-identity with the shipped uClibc otop (ioctl stream + stdout) is proven by
 * omci-utils-ng/tools/vendor_exec_diff (otop fusing controls). No %f fields — all integers — so stdout is compared EXACT.
 *
 * DATA (MIPS16e via port_scoping/scripts/mips16_dis.py on unpacked/stock2/rootfs/opt/lantiq/bin/otop; fusing is rows[3]
 * of the 11-row table @0x40530c, entry_get @0x402848, table_get @0x402824):
 *   table_get issues ONE optic _IOR ioctl req=0x4011d02e (size 17) at offset 287 (the FUSING_IOCS below) -> fields 287..303.
 *   entry_get formats 10 body lines (index -1..8). Each value is a raw fuse byte: VCAL/RCAL/TEMP/BGP/GAIN* are read
 *   unsigned (lbu); the two DCDC OFFSET-pairs at 300 and 302 read the first byte SIGNED (lb) — the vendor's own mix,
 *   ported faithfully (OFFSETDDR at 298 stays unsigned, like the vendor).
 * Faithful bounds: none (all fixed byte offsets within [287,304)).
 */
#include "base/base.h"
#include <string.h>
#include <signal.h>
#include "top.h"
#include "otop_common.h"
#include <stdio.h>

#define FU_BUF 512u

static const struct otop_ioc FUSING_IOCS[] = {
	{ 0x4011d02eu, 287, 17 },   /* fuse register block */
};

int otop_fmt_fusing(const struct top_ctx *c, int outfd)
{
	static unsigned char b[FU_BUF];
	memset(b, 0, sizeof b);
	otop_fetch(c, b, FUSING_IOCS, sizeof FUSING_IOCS / sizeof FUSING_IOCS[0]);

	char line[256];

	snprintf(line, sizeof line, "%s ", "fusing register overview");  otop_emit(outfd, line);
	snprintf(line, sizeof line, " ");                                otop_emit(outfd, line);

	snprintf(line, sizeof line, "%-50s %d", "fusing format:", (int)b[287]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d  %d   ", "VCALMM20, VCALMM100, VCALMM400:",
		 (int)b[288], (int)b[289], (int)b[290]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "RCALMM, TEMPMM:", (int)b[291], (int)b[292]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d  %d   ", "TBGP, VBGP, IREFBGP:",
		 (int)b[293], (int)b[294], (int)b[295]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "GAINDRIVEDAC, GAINBIASDAC:", (int)b[296], (int)b[297]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "OFFSETDDRDCDC, GAINDDRDCDC:", (int)b[298], (int)b[299]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "OFFSET1V0DCDC, GAIN1V0DCDC:",
		 (int)(signed char)b[300], (int)b[301]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "OFFSETAPDDCDC, GAINAPDDCDC:",
		 (int)(signed char)b[302], (int)b[303]);
	otop_emit(outfd, line);
	return 0;
}
