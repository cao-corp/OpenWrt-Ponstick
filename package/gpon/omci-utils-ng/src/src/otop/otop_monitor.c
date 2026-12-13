/* SPDX-License-Identifier: GPL-2.0-only */
/*@ otop_monitor.c — the FORMATTED `otop -b -g m` monitor calibr. group (TASKS #589, W761 §12.5), OUR musl
 * re-derivation of the vendor otop's monitor fetch (table_get @0x401de8) + formatter (entry_get @0x402064). NO live
 * caller reads it (only the `-b` dump-all path); it is ported for parity so the vendor ELF can be dropped (W761 §12
 * Done-when). It is the LAST remaining otop formatted group. Byte-identity with the shipped uClibc otop (ioctl stream +
 * stdout, the %f tia-gain fields within the §G 1-ULP tolerance) is proven by omci-utils-ng/tools/vendor_exec_diff
 * (control_otop_monitor, float-aware).
 *
 * DATA (MIPS16e via port_scoping/scripts/mips16_dis.py on unpacked/stock2/rootfs/opt/lantiq/bin/otop; monitor is rows[2]
 * of the 11-row table @0x40530c, entry_get @0x402064, table_get @0x401de8):
 *   table_get issues 31 optic ioctls into the ONE result struct (OBSERVED byte-for-byte in the vendor_exec_diff chroot):
 *     7 fixed _IOR, then six _IOWR LOOPS (i=0..2) each interleaved with one trailing _IOR. The stream, sizes and the
 *     _IOWR index packing (BE32(i) in the first 4 bytes of each input buffer, rest 0) are reproduced EXACTLY (axis 1).
 *   entry_get formats 19 lines (index -1..17) via a 19-way jump table @0x402080. The sprintf helper (libtop @0x400ee0)
 *     and strcpy (@0x400d00) are otop_status.c's snprintf-then-emit model (the '\n' is the caller's). The soft-float
 *     tia-gain line reads a 4-bit nibble = (u16@348 >> (sel*4)) & 0xF and looks it up in the 16-entry float table
 *     @0x406cc4 (float->double @0x400f20) for its %2.1f fields — the ONE §G class in this group (musl vs uClibc printf).
 *   The fixed-point helper (otop_fxp, otop_common.c) is optic @0x401320; the wrapper @0x401378 calls it with sign=NULL,
 *     the core @0x401320 (used by the crosstalk line) with a sign-out — exactly otop_fxp's 6th arg being NULL/non-NULL.
 *
 * ⭐ §G / D12 for the orchestrator: the tia-gain %2.1f fields are the one §G 1-ULP class (float_aware_stdout_eq); every
 *   other field is integer / %d.%0Nd fixed-point and compared EXACT. otop has NO D12 (PLOAM password) data — it is an
 *   optic-side credential absent from the optic status struct otop reads (confirmed again here: monitor is calibration
 *   data only). So otop needs NO mask. (gtop's Configuration group is the ONU-side one that may print the PLOAM pw.)
 * Faithful residuals (not divergences): the tia selector/nibble shift masks the count to 5 bits like the vendor's srav,
 *   and the MPD-reference-current string index is bounded to the 5-entry table (vendor reads an adjacent string ptr for
 *   an out-of-range index; valid data is 0..4) — a bounded residual like otop_config.c's enum selects.
 */
#include "base/base.h"
#include "gpon/gpon.h"
#include <sys/ioctl.h>
#include "top.h"
#include "otop_common.h"
#include <stdio.h>
#include <string.h>

#define MO_BUF 1024u

/*@ one monitor fetch: request id, destination offset, size; widx < 0 is an _IOR, widx >= 0 is an _IOWR whose input is
 * BE32(widx) in the first 4 bytes (the loop index). DATA: table_get @0x401de8, stream order. */
struct mdesc { u32 req; u32 off; u32 size; int widx; };
static const struct mdesc MON_IOCS[] = {
	{ 0x4022cf03u, 237,  34, -1 },   /* power-level block (s16[6] @255..266, strings 352.. are in later loops)   */
	{ 0x4004d004u, 808,   4, -1 },   /* manual-mode flag                                                        */
	{ 0x4004ca01u, 348,   4, -1 },   /* tia gain sel word (u16@348)                                             */
	{ 0x4064cc01u, 104, 100, -1 },   /* scale-factor Imod / crosstalk block                                     */
	{ 0x4002d03bu, 384,   2, -1 },   /* scale-factor Imod ch3                                                   */
	{ 0x4002d043u, 386,   2, -1 },   /* crosstalk ch3                                                           */
	{ 0x4004cf09u, 344,   4, -1 },   /* OMU manage mode (power-level marker select)                             */
	{ 0xc005d017u, 352,   5,  0 },   /* tia gain sel ch0 (byte@352)                                             */
	{ 0xc005d017u, 357,   5,  1 },   /* tia gain sel ch1 (byte@357)                                             */
	{ 0xc005d017u, 362,   5,  2 },   /* tia gain sel ch2 (byte@362)                                             */
	{ 0x4001d019u, 367,   1, -1 },   /* tia gain sel ch3 (byte@367; 255 -> "inval" format)                      */
	{ 0xc005d01bu, 368,   5,  0 },   /* MPD ref current ch0 (byte@368)                                          */
	{ 0xc005d01bu, 373,   5,  1 },   /* MPD ref current ch1 (byte@373)                                          */
	{ 0xc005d01bu, 378,   5,  2 },   /* MPD ref current ch2 (byte@378)                                          */
	{ 0x4001d01du, 383,   1, -1 },   /* MPD ref current ch3 (byte@383)                                          */
	{ 0xc014d01fu, 388,  20,  0 },   /* MPD gain/target refs ch0 (words @388/392/396/400)                       */
	{ 0xc014d01fu, 408,  20,  1 },   /* MPD gain/target refs ch1 (words @408/412/416/420)                       */
	{ 0xc014d01fu, 428,  20,  2 },   /* MPD gain/target refs ch2 (words @428/432/436/440)                       */
	{ 0x4010d021u, 448,  16, -1 },   /* MPD gain/target refs ch3 (words @448/452/456/460)                       */
	{ 0xc00cd023u, 464,  12,  0 },   /* offsets c/f ch0 (s16 pairs @464/468/472)                                */
	{ 0xc00cd023u, 476,  12,  1 },   /* offsets c/f ch1 (s16 pairs @476/480/484)                                */
	{ 0xc00cd023u, 488,  12,  2 },   /* offsets c/f ch2 (s16 pairs @488/492/496)                                */
	{ 0x400cd025u, 500,  12, -1 },   /* offsets c/f ch3 (s16 pairs @500/504/508)                                */
	{ 0xc006d037u, 512,   6,  0 },   /* coarse/fine ratios ch0 (u16 @512/514/516)                               */
	{ 0xc006d037u, 518,   6,  1 },   /* coarse/fine ratios ch1 (u16 @518/520/522)                               */
	{ 0xc006d037u, 524,   6,  2 },   /* coarse/fine ratios ch2 (u16 @524/526/528)                               */
	{ 0x4006d039u, 530,   6, -1 },   /* coarse/fine ratios ch3 (u16 @530/532/534)                               */
	{ 0xc004d03fu, 536,   4,  0 },   /* gain correct P0/P1 ch0 (u16 @536/538)                                   */
	{ 0xc004d03fu, 540,   4,  1 },   /* gain correct P0/P1 ch1 (u16 @540/542)                                   */
	{ 0xc004d03fu, 544,   4,  2 },   /* gain correct P0/P1 ch2 (u16 @544/546)                                   */
	{ 0x4004d041u, 548,   4, -1 },   /* gain correct P0/P1 ch3 (u16 @548/550)                                   */
};

/*@ the tia-gain soft-float table @0x406cc4 (16 x f32, 4-bit nibble index). DATA: exact bit patterns (1.1f=0x3f8ccccd...). */
static const float TIA_FLOAT[16] = {
	1.1f, 2.7f, 3.8f, 5.7f, 2.7f, 6.8f, 9.4f, 14.0f,
	3.8f, 9.4f, 13.0f, 19.4f, 5.7f, 14.0f, 19.4f, 29.0f,
};

/*@ the MPD-reference-current string table @0x406cb0 (5 entries). DATA: captured from the ELF. */
static const char *const MPDREF[5] = { "inval", "inval", "100uA", " 1mA ", "inval" };
static const char *mpdref(unsigned v) { return (v < 5) ? MPDREF[v] : "inval"; }

/* a %3d.%02d (or %1d.%03d) fixed-point channel pair from a u16 at `off`, through otop_fxp */
static void fxp_u16(const unsigned char *b, u32 off, int shift, int scale, int *ip, int *fp)
{ otop_fxp((int)get_be16(b + off), shift, scale, ip, fp, 0); }

int otop_fmt_monitor(const struct top_ctx *c, int outfd)
{
	static unsigned char b[MO_BUF];
	memset(b, 0, sizeof b);

	/* ---- fetch: 31 ioctls, the 18 _IOWR with BE32(index) packed into the first 4 bytes (DATA) ---- */
	for (unsigned i = 0; i < sizeof MON_IOCS / sizeof MON_IOCS[0]; i++) {
		const struct mdesc *d = &MON_IOCS[i];
		if (d->widx >= 0)
			set_be32(b + d->off, (u32)d->widx);     /* _IOWR input = BE32(loop index), rest 0 */
		struct gpon_exchange x = { 0, d->size, (char *)(b + d->off) };
		ioctl(c->fd, d->req, &x);
	}

	char line[256];
	int i0, f0, i1, f1, i2, f2, i3, f3;

	/* header (index -1) and the blank line (index 0) */
	snprintf(line, sizeof line, "monitor calibrated settings");  otop_emit(outfd, line);
	snprintf(line, sizeof line, " ");                            otop_emit(outfd, line);

	/* line 1 — power level: three "%4d/%4duW %c" pairs + "manual %c". The six s16 values live at the odd stride
	 * 255/257/259/261/263/265 (paired (255,261)(257,263)(259,265)); the markers: '*' on the active power-level
	 * channel when NOT in manual mode (manage mode @344), '*' on "manual" in manual mode (flag @808). */
	{
		int manual = get_be32(b + 808) != 0;
		u32 mode = get_be32(b + 344);
		char m0 = (!manual && mode == 0) ? '*' : ' ';
		char m1 = (!manual && mode == 1) ? '*' : ' ';
		char m2 = (!manual && mode == 2) ? '*' : ' ';
		char mman = manual ? '*' : ' ';
		snprintf(line, sizeof line,
			 " power level:          %4d/%4duW %c %4d/%4duW %c %4d/%4duW %c    manual %c",
			 otop_s16v(b, 255), otop_s16v(b, 261), m0,
			 otop_s16v(b, 257), otop_s16v(b, 263), m1,
			 otop_s16v(b, 259), otop_s16v(b, 265), m2, mman);
		otop_emit(outfd, line);
	}

	/* line 2 — tia gain sel (0x%04X): per channel "%1d (%2.1f)" where %1d is the selector byte and %2.1f the float
	 * table entry at nibble = (u16@348 >> (sel*4)) & 0xF. If ch3's selector (@367) == 255, the 4th field is "inval". */
	{
		u32 word = get_be16(b + 348);
		unsigned s0 = b[352], s1 = b[357], s2 = b[362], s3 = b[367];
		double g0 = (double)TIA_FLOAT[(word >> ((s0 * 4) & 31)) & 0xF];
		double g1 = (double)TIA_FLOAT[(word >> ((s1 * 4) & 31)) & 0xF];
		double g2 = (double)TIA_FLOAT[(word >> ((s2 * 4) & 31)) & 0xF];
#ifdef OTOP_MONITOR_MUTANT_TIA
		g0 *= 2.0;   /*@ MUTANT (W761 §11.5 M5-style): a tia-gain float wrong by 2x — the float-aware
			      * comparison MUST catch it (proves the %2.1f tolerance is not a rubber-stamp). */
#endif
		if (s3 == 255) {
			snprintf(line, sizeof line,
				 " tia gain sel (0x%04X):   %1d (%2.1f)      %1d (%2.1f)      %1d (%2.1f)        inval ",
				 (unsigned)word, (int)s0, g0, (int)s1, g1, (int)s2, g2);
		} else {
			double g3 = (double)TIA_FLOAT[(word >> ((s3 * 4) & 31)) & 0xF];
			snprintf(line, sizeof line,
				 " tia gain sel (0x%04X):   %1d (%2.1f)      %1d (%2.1f)      %1d (%2.1f)      %1d (%2.1f)",
				 (unsigned)word, (int)s0, g0, (int)s1, g1, (int)s2, g2, (int)s3, g3);
		}
		otop_emit(outfd, line);
	}

	/* line 3 — MPD reference current: per channel "%s (%1d)", %s = the 5-entry string table[byte], %1d = the byte.
	 * channels at bytes 368/373/378/383. */
	snprintf(line, sizeof line, " MPD reference current:  %s (%1d)     %s (%1d)     %s (%1d)     %s (%1d)",
		 mpdref(b[368]), (int)b[368], mpdref(b[373]), (int)b[373],
		 mpdref(b[378]), (int)b[378], mpdref(b[383]), (int)b[383]);
	otop_emit(outfd, line);

	/* lines 4/5/6 — gain correct factor P0 / P1 / scale factor Imod: "%1d.%03d" x4, fxp shift 11 scale 1000. */
	fxp_u16(b, 536, 11, 1000, &i0, &f0); fxp_u16(b, 540, 11, 1000, &i1, &f1);
	fxp_u16(b, 544, 11, 1000, &i2, &f2); fxp_u16(b, 548, 11, 1000, &i3, &f3);
	snprintf(line, sizeof line, " gain correct factor P0:   %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d",
		 i0, f0, i1, f1, i2, f2, i3, f3);
	otop_emit(outfd, line);
	fxp_u16(b, 538, 11, 1000, &i0, &f0); fxp_u16(b, 542, 11, 1000, &i1, &f1);
	fxp_u16(b, 546, 11, 1000, &i2, &f2); fxp_u16(b, 550, 11, 1000, &i3, &f3);
	snprintf(line, sizeof line, " gain correct factor P1:   %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d",
		 i0, f0, i1, f1, i2, f2, i3, f3);
	otop_emit(outfd, line);
	fxp_u16(b, 110, 11, 1000, &i0, &f0); fxp_u16(b, 112, 11, 1000, &i1, &f1);
	fxp_u16(b, 114, 11, 1000, &i2, &f2); fxp_u16(b, 384, 11, 1000, &i3, &f3);
	snprintf(line, sizeof line, " scale factor Imod:        %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d",
		 i0, f0, i1, f1, i2, f2, i3, f3);
	otop_emit(outfd, line);

	/* lines 7/8/9/10 — P0/P1 MPD gain reference, P0/P1 MPD target ref.: "%4d" x4, 32-bit words. */
	snprintf(line, sizeof line, " P0 MPD gain reference:     %4d          %4d          %4d          %4d",
		 (int)get_be32(b + 388), (int)get_be32(b + 408), (int)get_be32(b + 428), (int)get_be32(b + 448));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, " P1 MPD gain reference:     %4d          %4d          %4d          %4d",
		 (int)get_be32(b + 392), (int)get_be32(b + 412), (int)get_be32(b + 432), (int)get_be32(b + 452));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, " P0 MPD target ref.:        %4d          %4d          %4d          %4d",
		 (int)get_be32(b + 396), (int)get_be32(b + 416), (int)get_be32(b + 436), (int)get_be32(b + 456));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, " P1 MPD target ref.:        %4d          %4d          %4d          %4d",
		 (int)get_be32(b + 400), (int)get_be32(b + 420), (int)get_be32(b + 440), (int)get_be32(b + 460));
	otop_emit(outfd, line);

	/* line 11 — crosstalk coefficient: "%c%2d.%02dmA" x4, fxp shift 8 scale 100 SIGNED (s16 @192/194/196/386). */
	{
		int s_0, s_1, s_2, s_3;
		otop_fxp(otop_s16v(b, 192), 8, 100, &i0, &f0, &s_0);
		otop_fxp(otop_s16v(b, 194), 8, 100, &i1, &f1, &s_1);
		otop_fxp(otop_s16v(b, 196), 8, 100, &i2, &f2, &s_2);
		otop_fxp(otop_s16v(b, 386), 8, 100, &i3, &f3, &s_3);
		snprintf(line, sizeof line,
			 " crosstalk coefficient:  %c%2d.%02dmA      %c%2d.%02dmA      %c%2d.%02dmA      %c%2d.%02dmA",
			 s_0 ? '-' : '+', i0, f0, s_1 ? '-' : '+', i1, f1,
			 s_2 ? '-' : '+', i2, f2, s_3 ? '-' : '+', i3, f3);
		otop_emit(outfd, line);
	}

	/* lines 12/13/14 — MPD offset / P0 delta / P1 delta offset c/f: "%3d/%-4d" x4, s16 coarse/fine pairs. */
	snprintf(line, sizeof line, " MPD offset c/f:          %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d",
		 otop_s16v(b, 464), otop_s16v(b, 466), otop_s16v(b, 476), otop_s16v(b, 478),
		 otop_s16v(b, 488), otop_s16v(b, 490), otop_s16v(b, 500), otop_s16v(b, 502));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, " P0 delta offset c/f:     %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d",
		 otop_s16v(b, 468), otop_s16v(b, 470), otop_s16v(b, 480), otop_s16v(b, 482),
		 otop_s16v(b, 492), otop_s16v(b, 494), otop_s16v(b, 504), otop_s16v(b, 506));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, " P1 delta offset c/f:     %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d",
		 otop_s16v(b, 472), otop_s16v(b, 474), otop_s16v(b, 484), otop_s16v(b, 486),
		 otop_s16v(b, 496), otop_s16v(b, 498), otop_s16v(b, 508), otop_s16v(b, 510));
	otop_emit(outfd, line);

	/* lines 15/16/17 — MPD / P0 / P1 coarse/fine ratio: "%3d.%02d" x4, fxp shift 9 scale 100 (u16). */
	fxp_u16(b, 512, 9, 100, &i0, &f0); fxp_u16(b, 518, 9, 100, &i1, &f1);
	fxp_u16(b, 524, 9, 100, &i2, &f2); fxp_u16(b, 530, 9, 100, &i3, &f3);
	snprintf(line, sizeof line, " MPD coarse/fine ratio:   %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d",
		 i0, f0, i1, f1, i2, f2, i3, f3);
	otop_emit(outfd, line);
	fxp_u16(b, 514, 9, 100, &i0, &f0); fxp_u16(b, 520, 9, 100, &i1, &f1);
	fxp_u16(b, 526, 9, 100, &i2, &f2); fxp_u16(b, 532, 9, 100, &i3, &f3);
	snprintf(line, sizeof line, " P0 coarse/fine ratio:    %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d",
		 i0, f0, i1, f1, i2, f2, i3, f3);
	otop_emit(outfd, line);
	fxp_u16(b, 516, 9, 100, &i0, &f0); fxp_u16(b, 522, 9, 100, &i1, &f1);
	fxp_u16(b, 528, 9, 100, &i2, &f2); fxp_u16(b, 534, 9, 100, &i3, &f3);
	snprintf(line, sizeof line, " P1 coarse/fine ratio:    %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d",
		 i0, f0, i1, f1, i2, f2, i3, f3);
	otop_emit(outfd, line);
	return 0;
}
