/* SPDX-License-Identifier: GPL-2.0-only */
/*@ otop_range.c — the FORMATTED `otop -b -g r` range settings group (TASKS #589, W761 §12.5), OUR musl re-derivation
 * of the vendor otop's range fetch (table_get @0x401ba8) + formatter (entry_get @0x401bdc). NO live caller reads it
 * (only `gtop -b`/`otop -b` dump every group to /tmp/gtop.txt for `debug`); it is ported for parity so the vendor ELF
 * can be dropped (W761 §12 Done-when). Byte-identity with the shipped uClibc otop (ioctl stream + stdout) is proven by
 * omci-utils-ng/tools/vendor_exec_diff (otop range controls). This group has NO %f fields — every line is an integer
 * or a %d.%02d fixed-point value — so the stdout comparison is EXACT.
 *
 * DATA (MIPS16e via port_scoping/scripts/mips16_dis.py on unpacked/stock2/rootfs/opt/lantiq/bin/otop; range is rows[1]
 * of the 11-row table @0x40530c, entry_get @0x401bdc, table_get @0x401ba8):
 *   table_get issues ONE optic _IOR ioctl req=0x4028c904 (size 40) into the result struct at offset 304 (the RANGE_IOCS
 *   below). (On a negative ioctl return the vendor memset(base+304,0,40); the harness/driver always succeed, a residual.)
 *   entry_get formats 11 body lines (index -1..9). The two currents/voltages lines use the optic fxp helper (shift 8
 *   and 9, scale 100); the optical-power line scales the raw by 1000 at shift 17. Every value is integer or %d.%02d.
 * Faithful bounds: none needed (no index-into-table reads here); all fields are fixed offsets within [304,344).
 */
#include "base/base.h"
#include <string.h>
#include "top.h"
#include "otop_common.h"
#include <stdio.h>

#define RG_BUF 512u

/*@ the fetch ioctl map (DATA: table_get @0x401ba8 — one read, size 40, at offset 304) */
static const struct otop_ioc RANGE_IOCS[] = {
	{ 0x4028c904u, 304, 40 },   /* range block (min/max temps, currents, DCDC, optical power) */
};

int otop_fmt_range(const struct top_ctx *c, int outfd)
{
	static unsigned char b[RG_BUF];
	memset(b, 0, sizeof b);
	otop_fetch(c, b, RANGE_IOCS, sizeof RANGE_IOCS / sizeof RANGE_IOCS[0]);

	char line[256];

	/* header (index -1) and the blank line (index 0) */
	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);
	snprintf(line, sizeof line, " ");                            otop_emit(outfd, line);

	/* min/max corrected/nominal external/internal temperature: "%-50s %dK / %dK" (u16@304..318) */
	snprintf(line, sizeof line, "%-50s %dK / %dK", "min/max corrected external temperature",
		 (int)get_be16(b + 304), (int)get_be16(b + 306));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dK / %dK", "min/max nominal external temperature",
		 (int)get_be16(b + 308), (int)get_be16(b + 310));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dK / %dK", "min/max corrected internal temperature",
		 (int)get_be16(b + 312), (int)get_be16(b + 314));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dK / %dK", "min/max nominal internal temperature",
		 (int)get_be16(b + 316), (int)get_be16(b + 318));
	otop_emit(outfd, line);

	/* maximum ibias, imod, ibias+imod: fxp(u16@320/@322/@326, 8, 100) mA each */
	{
		int i1, f1, i2, f2, i3, f3;
		otop_fxp((int)get_be16(b + 320), 8, 100, &i1, &f1, 0);
		otop_fxp((int)get_be16(b + 322), 8, 100, &i2, &f2, 0);
		otop_fxp((int)get_be16(b + 326), 8, 100, &i3, &f3, 0);
		snprintf(line, sizeof line, "%-50s %2d.%02dmA  %2d.%02dmA  %2d.%02dmA",
			 "maximum ibias, imod, ibias+imod", i1, f1, i2, f2, i3, f3);
		otop_emit(outfd, line);
	}

	/* max integration coefficient Bias/Modulation: "%-50s %1d / %1d" (u8@328, u8@329) */
	snprintf(line, sizeof line, "%-50s %1d / %1d", "max integration coeeficient Bias/Modulation",
		 (int)b[328], (int)b[329]);
	otop_emit(outfd, line);

	/* min/max DCDC APD voltage: fxp(u16@330/@332, 9, 100) V */
	{
		int i1, f1, i2, f2;
		otop_fxp((int)get_be16(b + 330), 9, 100, &i1, &f1, 0);
		otop_fxp((int)get_be16(b + 332), 9, 100, &i2, &f2, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dV / %d.%02dV", "min/max DCDC APD voltage", i1, f1, i2, f2);
		otop_emit(outfd, line);
	}

	/* min/max DCDC APD saturation: "%-50s %d / %d" (u8@334, u8@335) */
	snprintf(line, sizeof line, "%-50s %d / %d", "min/max DCDC APD saturation", (int)b[334], (int)b[335]);
	otop_emit(outfd, line);

	/* min reported optical power: fxp(u16@342 * 1000, 17, 100) uW */
	{
		int i1, f1;
		otop_fxp((int)(get_be16(b + 342) * 1000u), 17, 100, &i1, &f1, 0);
		snprintf(line, sizeof line, "%-50s %d.%02duW", "min reported optical power", i1, f1);
		otop_emit(outfd, line);
	}
	return 0;
}
