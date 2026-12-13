/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gtop_fmt.c — the FORMATTED gtop groups (TASKS #589, W761 §6/§12.5), OUR musl re-derivation of the vendor gtop's
 * per-group table_get (fetch) + entry_get (formatter) pairs. gtop is the ONU/GPE "top": unlike otop (one fetch into one
 * optic struct), each gtop group's table_get issues ONE OR MORE onu ioctls via the vendor helper @0x40450c, which
 * builds the SAME exchange {s32 error; u32 length; void *p_data} otop_fetch uses and calls ioctl(fd, reqid, &exchange)
 * — so the fetch model is otop's, plus per-row _IOWR LOOPS that pack BE32(row index) into the first 4 bytes of each
 * input (exactly like otop_monitor.c). entry_get formats one row per call off the fetched struct; OUR port folds the
 * whole group (header + every row) into one function, as otop_fmt_* does. Byte-identity with the shipped uClibc gtop
 * (ioctl stream incl. the open CAPABILITY_GET + per-group SCE_STATUS_GET, + stdout) is proven by
 * omci-utils-ng/tools/vendor_exec_diff (control_gtop_groups).
 *
 * DATA (MIPS16e via port_scoping/scripts/mips16_dis.py on unpacked/stock2/rootfs/opt/lantiq/bin/gtop; the 84-row group
 * table @0x405278 carries each row's entry_get/table_get fn pointers): the per-group DATA (reqid/offset/size fetch map
 * + the formatter) is cited in each group function's header below. The sprintf helper (libtop @0x400d30) and strcpy
 * (@0x400b80) are otop's snprintf-then-emit model; the per-line '\n' is the batch writer's (otop_emit adds it).
 *
 * ⭐ §G / D12 for the orchestrator: gtop's Configuration group ('b') DOES print the PLOAM password as 10 hex bytes
 *   (label @0x4061d0, fmt "%-50s %02x..%02x" @0x4061a0) — confirmed by RE. Per the user-data policy (mask only what
 *   LEAVES the unit; gtop is a LOCAL CLI) it is printed FAITHFULLY, NO mask. See gtop_fmt_config() and the ledger.
 */
#include "base/base.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <sys/ioctl.h>
#include "top.h"
#include "otop_common.h"
#include "gtop_help_body.h"
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>

#define GB 4096u   /* the gtop result struct buffer (absolute offsets up to ~ struct+172+52*LANports) */

/* one gtop fetch: request id, destination offset in the result struct, size; widx < 0 is an _IOR, widx >= 0 packs
 * BE32(widx) (the loop row index) into the first 4 bytes of the input before the ioctl (DATA: the gtop per-row loops). */
struct gdesc { u32 req; u32 off; u32 size; int widx; };

int gtop_iocmd(int fd, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, (char *)data };
	int r = ioctl(fd, req, &x);
	if (r != 0) {
		dprintf(2, "ERROR: ioctl.err = %i, ex.error = %i\n", r, x.error);
		return -1;
	}
	/*@ the vendor's one special case (req 0x400802c8 with error 1 -> "WARN: fifo overflow") is for a request gtop never
	 * issues (DATA: 0x400802c8's only occurrence in the ELF is that compare's own literal @0x404554) */
	return x.error;
}

/* issue one fetch through gtop_iocmd, then the per-call memset of a failed reply (DATA: the gtop table_gets' `beqz v0;
 * memset(buf,0,size)`). Returns the driver error (0 on success). */
static int gfetch1(const struct top_ctx *c, unsigned char *b, u32 req, u32 off, u32 size, int widx)
{
	if (widx >= 0)
		set_be32(b + off, (u32)widx);
	int e = gtop_iocmd(c->fd, req, b + off, size);
	if (e != 0)
		memset(b + off, 0, size);
	return e;
}

/*@ the inner "FW register/table" fetch (vendor helper @0x40148c, reqid 0xc0540501 size 84). DATA: it builds its 84-byte
 * input from three args — a command word, an optional per-selector bitmask and a 16-bit parameter — then issues
 * ioctl(0xc0540501) with the exchange length set to (meminit + 16):
 *   dst[0..3]  = BE32(cmd)
 *   dst[4..7]  = (cmd >= 64) ? BE32(1u << sel) : 0            (DATA: btnez on `cmd < 64`, else 1<<sel packed BE)
 *   dst[8..11] = BE32(param & 0xffff)                         (DATA: arg3 is zero-extended halfword)
 *   dst[12..83]= reply overwrite space
 * §G / "fix bugs never copy them": the vendor memsets only `meminit` bytes of the input and then writes dst[0..11], so
 * dst[meminit..] (and dst[12..23] when meminit<12) is UNINITIALISED — the recorded `in=` tail LEAKS stack. OUR helper
 * ZEROES the whole 84-byte buffer (the leak-fix) and the comparator MASKS 0xc0540501's `in=` on both sides. Grep:
 * GTOP-FWREG-LEAKZERO. DEVIATIONS §G row "gtop FW-register helper leaked input zeroed". */
static int gfetch_fwreg(const struct top_ctx *c, unsigned char dst[84], u32 cmd, u32 sel, u32 param, u32 meminit)
{
	memset(dst, 0, 84);                 /* GTOP-FWREG-LEAKZERO: zero the whole input (vendor leaves a stale tail) */
	set_be32(dst + 0, cmd);
	if (cmd >= 64)
		set_be32(dst + 4, 1u << sel);
	set_be32(dst + 8, param & 0xffff);
	int e = gtop_iocmd(c->fd, 0xc0540501u, dst, meminit + 16);   /* length field = meminit+16 (vendor a3 = arg4+16) */
	if (e != 0)
		memset(dst, 0, 84);
	return e;
}

/*@ ============================= GTC alarms (prefix 't' key 'a') ============================================
 * DATA: table_get @0x402248 — ONE _IOR reqid 0x40540305 size 84 at struct offset 176 (fields at 180..256). entry_get
 * @0x402284 — a header ("%-50s %s","OPTION","VALUE") + 20 lines; 18 are "%-50s %d" (label, u32 @180+4*row), and row 14
 * ("Loss of allocation") appends a per-bit flag decode of the same u32 ("%-50s %d %s%s%s%s%s%s%s%s%s%s"). */
static const char *const GTCA_LABEL[20] = {
	"Signal fail", "Signal degrade", "Loss of Signal", "Loss of GEM frame", "GEM frame starvation",
	"Loss of GTC frame", "Loss of GTC superframe", "PLOAM receive error", "PLOAM receive buffer error",
	"PLOAM transmit buffer error", "Counter overflow", "Plen reception warning", "Plen reception error",
	"Physical Equipment Error received from OLT", "Loss of allocation",
	"PLOAM \"disable serial number\" message", "PLOAM \"deactivate ONU ID\" message",
	"PLOAM \"PST\" message mismatch", "PLOAM \"unknown\" message", "Start up failure",
};
/* the PEE bit-flag strings for row 14 (bit i set -> this string, else "") */
static const char *const GTCA_PEE[10] = {
	"OVH_SZ", "DAT_SZ ", "PAR_SZ ", "START ", "STOP ", "MIN_TC ", "PLOGAP ", "TCOVLP ", "NO_GEM ", "SWT ",
};

int gtop_fmt_gtc_alarms(const struct top_ctx *c, int outfd)
{
	static unsigned char b[GB];
	memset(b, 0, sizeof b);
	gfetch1(c, b, 0x40540305u, 176, 84, -1);

	char line[256];
	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);
	for (int i = 0; i < 20; i++) {
		u32 v = get_be32(b + (180 + 4 * i));
		if (i == 14) {
			const char *fl[10];
			for (int k = 0; k < 10; k++)
				fl[k] = (v & (1u << k)) ? GTCA_PEE[k] : "";
			snprintf(line, sizeof line, "%-50s %d %s%s%s%s%s%s%s%s%s%s", GTCA_LABEL[i], (int)v,
				 fl[0], fl[1], fl[2], fl[3], fl[4], fl[5], fl[6], fl[7], fl[8], fl[9]);
		} else {
			snprintf(line, sizeof line, "%-50s %d", GTCA_LABEL[i], (int)v);
		}
		otop_emit(outfd, line);
	}
	return 0;
}

/*@ ============================= GTC counters (prefix 't' key 'c') ==========================================
 * DATA: table_get @0x402704 — ONE _IOR reqid 0x40a8031f size 168 at struct offset 344 (fields at 344..512). entry_get
 * @0x402740 — a header + 20 lines "%-50s %llu" (label, a 64-bit counter: hi word @344+8*i, lo word @348+8*i). */
static const char *const GTCC_LABEL[20] = {
	"Received BIP errors", "Received correctable HEC errors", "Received uncorrectable HEC errors",
	"Received correctable bandwidth map errors", "Received uncorrectable bandwidth map errors",
	"Number of corrected FEC bytes", "Number of corrected FEC code words",
	"Number of uncorrectable FEC code words", "Total number of received FEC code words",
	"Total number of transmitted GEM frames", "Total number of transmitted GEM payload bytes",
	"Total number of transmitted GEM Idle Frames", "Received GEM frames/packets", "Received GEM payload bytes",
	"dropped GEM frames", "Dropped bad OMCI frames/packets", "All dropped frames/packets",
	"Oversized frames/packets", "Count all TCONTs of this ONU", "GTC Rejected TCONT Counter",
};

/*@ the per-counter HIGH-word offsets (DATA: entry_get cases @0x402798..): 344+8*i for i<9, then an 8-byte gap, so
 * 424+8*(i-9) for i>=9 (the low word is +4). */
static const u32 GTCC_OFF[20] = {
	344, 352, 360, 368, 376, 384, 392, 400, 408,
	424, 432, 440, 448, 456, 464, 472, 480, 488, 496, 504,
};

/*@ ============================= GPE capability (key 'w') ==================================================
 * DATA: table_get @0x4013d0 returns a constant 5 (NO fetch) — it reads the CAPABILITY_GET reply retained at open
 * (c->cap). entry_get @0x4012d0 — a header + 5 lines "%-50s %u" (label, be32 at cap[4*i]). */
static const char *const GPECAP_LABEL[5] = {
	"Max meter", "Max GPIX", "Max ETH UNI", "Max POTS UNI", "Max bridge port",
};

int gtop_fmt_gpe_capability(const struct top_ctx *c, int outfd)
{
	char line[256];
	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);
	for (int i = 0; i < 5; i++) {
		snprintf(line, sizeof line, "%-50s %u", GPECAP_LABEL[i], (unsigned)get_be32(c->cap + (4 * i)));
		otop_emit(outfd, line);
	}
	return 0;
}

/*@ ============================= Configuration (key 'b') ===================================================
 * DATA: table_get @0x401eac — FOUR _IOR (0x403a0302@20/58, 0x402c0304@78/44, 0x40200402@122/32, 0x40100702@154/16)
 * then a LAN-port _IOWR LOOP (0xc0340704 size 52, input BE32(port)) for `count` ports, count = be32 @CAPABILITY+8
 * (== "Max ETH UNI"). entry_get @0x401fcc — a header + 11 top-level lines + 2 lines per LAN port.
 * ⭐ D12: line 4 is the PLOAM password printed as 10 hex bytes (lbu @68..77). Printed FAITHFULLY (local CLI; no mask). */
int gtop_fmt_config(const struct top_ctx *c, int outfd)
{
	static unsigned char b[GB];
	memset(b, 0, sizeof b);
	gfetch1(c, b, 0x403a0302u, 20, 58, -1);
	gfetch1(c, b, 0x402c0304u, 78, 44, -1);
	gfetch1(c, b, 0x40200402u, 122, 32, -1);
	gfetch1(c, b, 0x40100702u, 154, 16, -1);

	char line[256];
	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "BIP error interval", (unsigned)get_be32(b + 20));  otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "Signal Fail threshold", (unsigned)get_be32(b + 24)); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "Signal Degrade threshold", (unsigned)get_be32(b + 28)); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "ONU response time", (unsigned)get_be32(b + 114)); otop_emit(outfd, line);
	/* PLOAM password, 10 hex bytes @68..77, printed faithfully */ /*@ D12 */
	snprintf(line, sizeof line, "%-50s %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x", "PLOAM password",
		 b[68], b[69], b[70], b[71], b[72], b[73], b[74], b[75], b[76], b[77]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "GEM block length", (unsigned)get_be32(b + 122)); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "Maximum GEM payload size US", (unsigned)get_be32(b + 126));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s ETH:0x%04x OMCI:0x%04x IP:0x%04x MPLS:0x%04x", "Maximum PDU size DS",
		 (unsigned)get_be32(b + 130), (unsigned)get_be32(b + 134),
		 (unsigned)get_be32(b + 138), (unsigned)get_be32(b + 142));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "LAN GPHY firmware mode", (unsigned)get_be32(b + 154)); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d", "MDIO data rate", (int)get_be32(b + 158)); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s", "MDIO interface enable", get_be32(b + 166) ? "yes" : "no");
	otop_emit(outfd, line);

	/* LAN-port loop: count = be32 @CAPABILITY+8 ("Max ETH UNI"); two lines per port (enable + MDIO addr). */
	u32 count = get_be32(c->cap + 8);
	for (u32 p = 0; p < count; p++) {
		unsigned char lan[52];
		memset(lan, 0, sizeof lan);
		gfetch1(c, lan, 0xc0340704u, 0, 52, (int)p);   /* input = BE32(port) at lan[0] */
		snprintf(line, sizeof line, "[%u] %-46s %s", (unsigned)p, "LAN port enable",
			 get_be32(lan + 4) ? "yes" : "no");
		otop_emit(outfd, line);
		snprintf(line, sizeof line, "[%u] %-46s %u", (unsigned)p, "LAN port PHY MDIO device address",
			 (unsigned)get_be32(lan + 8));
		otop_emit(outfd, line);
	}
	return 0;
}

int gtop_fmt_gtc_counters(const struct top_ctx *c, int outfd)
{
	static unsigned char b[GB];
	memset(b, 0, sizeof b);
	gfetch1(c, b, 0x40a8031fu, 344, 168, -1);

	char line[256];
	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);
	for (int i = 0; i < 20; i++) {
		unsigned long long hi = get_be32(b + GTCC_OFF[i]);
		unsigned long long lo = get_be32(b + (GTCC_OFF[i] + 4));
		snprintf(line, sizeof line, "%-50s %llu", GTCC_LABEL[i], (hi << 32) | lo);
		otop_emit(outfd, line);
	}
	return 0;
}

/* a BE64 from two 32-bit words at result offsets hi_off, hi_off+4 (MIPS o32 passes a u64 as the hi word first) */
static unsigned long long gbe64(const unsigned char *b, u32 hi_off)
{ return ((unsigned long long)get_be32(b + hi_off) << 32) | get_be32(b + (hi_off + 4)); }

/*@ ============================= Help (key '?') ===========================================================
 * DATA: table_get @0x404028 returns a row count and fills a per-row string table from the group table; entry_get is the
 * shared proc line getter @0x4040a0. The rendered body is COMPILE-TIME CONSTANT (the 84-row group table never changes):
 * the interactive-UI key legend + the groups in a 2-column layout. Captured verbatim (gtop_help_body.h). NO fetch ioctl
 * (only the open CAPABILITY_GET + the per-group SCE_STATUS_GET, issued by top_core). */
int gtop_fmt_help(const struct top_ctx *c, int outfd)
{
	(void)c;
	static const char body[] = GTOP_HELP_BODY;   /* exact bytes after "Page: Help\n"; already '\n'-terminated */
	io_write_all(outfd, body, sizeof body - 1);
	return 0;
}

/*@ ============================= Alloc ID (key 'f') =======================================================
 * DATA: table_get @0x4013e0 issues 32 _IOWR 0xc010041d (size 16): input word 0 = BE32(row), result words +4/+8/+12 of a
 * 12-stride table. entry_get @0x401440 — header (0x405dac) + 32 rows "%4d  %8u  %8u  %8u" (0x405dd0) of (row, +4,+8,+12).
 * §G / "fix bugs never copy them": the VENDOR issues each _IOWR from a STACK buffer whose [4..15] tail is UNINITIALISED
 * (measured vendor row-0 input tail ...2b2abfc5). We ZERO the whole input buffer (the leak-fix); the ioctl-stream axis is
 * matched modulo that tail by MASKING req=0xc010041d's `in=` in the comparator (cases/gtop.py). Grep: GTOP-ALLOCID-LEAKZERO.
 * DEVIATIONS §G row "gtop Alloc ID stack-leak input zeroed". */
int gtop_fmt_alloc_id(const struct top_ctx *c, int outfd)
{
	char line[256];
	snprintf(line, sizeof line, "TCIX  Alloc ID      REPN      PEPN");  otop_emit(outfd, line);
	for (int p = 0; p < 32; p++) {
		unsigned char al[16];
		memset(al, 0, sizeof al);            /* GTOP-ALLOCID-LEAKZERO: zero the whole input (vendor leaks [4..15]) */
		gfetch1(c, al, 0xc010041du, 0, 16, p);  /* packs BE32(p) at al[0]; reply overwrites al */
		snprintf(line, sizeof line, "%4d  %8u  %8u  %8u", p,
			 (unsigned)get_be32(al + 4), (unsigned)get_be32(al + 8), (unsigned)get_be32(al + 12));
		otop_emit(outfd, line);
	}
	return 0;
}

/*@ ============================= Bridge port counter (key 's') ============================================
 * DATA: table_get @0x4016d4 issues 32 _IOWR 0xc02c046f (size 44): input word 0 = BE32(port) (from the zeroed bss result
 * slot — NO stack leak). entry_get @0x401724 — header (0x405e5c) + 32 rows "%3u  %8llu  %11llu  %16llu  %8llu  %10llu"
 * (0x405ea4): idx=reply[0]; five u64 from reply (hi,lo) at rel (12,16),(20,24),(4,8),(28,32),(36,40). */
int gtop_fmt_bridge_port(const struct top_ctx *c, int outfd)
{
	char line[256];
	snprintf(line, sizeof line, "IDX  IBP GOOD  IBP DISCARD  LEARNING DISCARD  EBP GOOD  EBP DISCARD  ");
	otop_emit(outfd, line);
	for (int p = 0; p < 32; p++) {
		unsigned char s[44];
		memset(s, 0, sizeof s);
		gfetch1(c, s, 0xc02c046fu, 0, 44, p);   /* packs BE32(port) at s[0]; reply overwrites s */
		snprintf(line, sizeof line, "%3u  %8llu  %11llu  %16llu  %8llu  %10llu",
			 (unsigned)get_be32(s + 0), gbe64(s, 12), gbe64(s, 20),
			 gbe64(s, 4), gbe64(s, 28), gbe64(s, 36));
		otop_emit(outfd, line);
	}
	return 0;
}

/*@ ============================= BWM trace (prefix 't' key 'b') ===========================================
 * DATA: table_get @0x4024f4 — two _IOR (0x4028031c@260 size40, 0x402c031a@300 size44). entry_get @0x402558 — header
 * "%-50s %s"=OPTION/VALUE + 21 "%-50s %d" rows (fmt 0x4026a8); each value is a u32 at the result offset below (jump
 * table @0x402584, label table 0x4026ac..0x4026fc). */
static const char *const BWM_LABEL[21] = {
	"BWM trace enable",
	"BWMSTAT: GTC overhead size trigger", "BWMSTAT: GTC data size trigger", "BWMSTAT: FEC parity size trigger",
	"BWMSTAT: Start time trigger", "BWMSTAT: Stop time trigger", "BWMSTAT: Start/stop trigger",
	"BWMSTAT: PLOu size trigger", "BWMSTAT: T-CONT overlap trigger", "BWMSTAT: No GEM data trigger",
	"BWMSTAT: Software trigger enable",
	"BWMTMASK: GTC overhead size trigger", "BWMTMASK: GTC data size trigger", "BWMTMASK: FEC parity size trigger",
	"BWMTMASK: Start time trigger", "BWMTMASK: Stop time trigger", "BWMTMASK: Start/stop trigger",
	"BWMTMASK: PLOu size trigger", "BWMTMASK: T-CONT overlap trigger", "BWMTMASK: No GEM data trigger",
	"BWMTMASK: Software trigger enable",
};
static const u32 BWM_OFF[21] = {
	300, 260, 264, 268, 272, 276, 280, 284, 288, 292, 296,
	304, 308, 312, 316, 320, 324, 328, 332, 336, 340,
};

int gtop_fmt_bwm_trace(const struct top_ctx *c, int outfd)
{
	static unsigned char b[GB];
	memset(b, 0, sizeof b);
	gfetch1(c, b, 0x4028031cu, 260, 40, -1);
	gfetch1(c, b, 0x402c031au, 300, 44, -1);

	char line[256];
	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);
	for (int i = 0; i < 21; i++) {
		snprintf(line, sizeof line, "%-50s %d", BWM_LABEL[i], (int)get_be32(b + BWM_OFF[i]));
		otop_emit(outfd, line);
	}
	return 0;
}

/*@ ============================= FW perfmeter (key 'x') ===================================================
 * DATA (W917; until then ours printed constants and sampled once inside the formatter): the group's on_enter (@0x402adc)
 * zeroes the meters, sets the interval to 20 and starts a THREAD (pthread_create, fw_perfmeter_update @0x4029a4) that runs
 * until on_leave (@0x402b3c: the run flag cleared, pthread_join) — cnt_select calls them when the page is entered / left,
 * and -g selects it at start (batch included: the vendor never leaves at exit, ours leaves before the close — top_main). One
 * sample: FIO_GPE_SCE_STATUS_GET (0x401c0440, 28 B) — the bits set in its first word (TSTAT0, 0 if the call failed) are
 * added to an accumulator; then the FSQM register read 0xc0080101 (8 B, input BE32(32) + BE32(0xbd50002c)) — its second
 * word (0 on a failure) added to another; every 20th sample publishes perfmeter = acc / 20, perc = acc * 100 / 360 (18
 * threads x 20), ofsc = ofsc_acc / 20 and clears both; usleep(50). table_get (@0x402a90) issues nothing and returns 2;
 * entry_get (@0x402a94) prints the published values: "TSTAT0 perfmeter %u of %u (%u%%)" (perfmeter, 18, perc) and "OFSC
 * perfmeter %u" (ofsc). The vendor reads the globals unlocked; ours with relaxed atomics (the same values, no data race). */
static volatile unsigned char g_pm_run;
static pthread_t g_pm_thread;
static int g_pm_started;
static const struct top_ctx *g_pm_ctx;
static u32 g_pm_val, g_pm_perc, g_pm_ofsc;      /* published (read by the formatter) */

static void *gtop_pm_update(void *arg)
{
	volatile unsigned char *run = arg;
	u32 acc = 0, ofsc_acc = 0, left = 20;
	while (*run) {
		unsigned char b[28];
		memset(b, 0, sizeof b);
		u32 w = gtop_iocmd(g_pm_ctx->fd, 0x401c0440u, b, 28) == 0 ? get_be32(b) : 0;
		u32 bits = 0;
		for (int i = 0; i < 32; i++)
			bits += (w >> i) & 1u;
		acc += bits;
		set_be32(b + 0, 32u);
		set_be32(b + 4, 0xbd50002cu);
		ofsc_acc += gtop_iocmd(g_pm_ctx->fd, 0xc0080101u, b, 8) == 0 ? get_be32(b + 4) : 0;
		if (--left < 1) {
			left = 20;
			__atomic_store_n(&g_pm_val, acc / 20u, __ATOMIC_RELAXED);
			__atomic_store_n(&g_pm_perc, acc * 100u / 360u, __ATOMIC_RELAXED);
			__atomic_store_n(&g_pm_ofsc, ofsc_acc / 20u, __ATOMIC_RELAXED);
			acc = 0;
			ofsc_acc = 0;
		}
		usleep(50);
	}
	return NULL;
}

void gtop_fw_perfmeter_enter(const struct top_ctx *c)
{
	__atomic_store_n(&g_pm_val, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&g_pm_perc, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&g_pm_ofsc, 0u, __ATOMIC_RELAXED);
	g_pm_ctx = c;
	g_pm_run = 1;
	g_pm_started = pthread_create(&g_pm_thread, NULL, gtop_pm_update, (void *)&g_pm_run) == 0;
}

void gtop_fw_perfmeter_leave(const struct top_ctx *c)
{
	(void)c;
	g_pm_run = 0;
	if (g_pm_started)
		pthread_join(g_pm_thread, NULL);
	g_pm_started = 0;
}

int gtop_fmt_fw_perfmeter(const struct top_ctx *c, int outfd)
{
	(void)c;
	char line[256];
	snprintf(line, sizeof line, "TSTAT0 perfmeter                %u of %u (%u%%)",
		 __atomic_load_n(&g_pm_val, __ATOMIC_RELAXED), 18u, __atomic_load_n(&g_pm_perc, __ATOMIC_RELAXED));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "OFSC perfmeter                  %u", __atomic_load_n(&g_pm_ofsc, __ATOMIC_RELAXED));
	otop_emit(outfd, line);
	return 0;
}

/*@ ============================= Status (key 'a') =========================================================
 * DATA: table_get @0x401ae4 — two _IOR (0x400c0604@0 size12, 0x402c0304@78 size44) then a per-GEM-port loop (count =
 * be32(CAPABILITY+8), _IOWR 0xc0140709 size 20 + _IOWR 0xc0080711 size 8). entry_get @0x401bf8 — header + 10 fixed
 * fields (jump table @0x401c28) + per-GEM rows (index>=10). The 10 fixed fields: bools/3-ways are (be16@a<<16)|be16@a+2.
 * ⚠ The per-GEM rows (count>0) are a RESUME-ledger item — see gtop.c; on a quiescent unit / the harness count==0, so the
 * verified output is header + the 10 fields. */
static u32 st_flag(const unsigned char *b, u32 o) { return (get_be16(b + o) << 16) | get_be16(b + (o + 2)); }

int gtop_fmt_status(const struct top_ctx *c, int outfd)
{
	static unsigned char b[GB];
	memset(b, 0, sizeof b);
	gfetch1(c, b, 0x400c0604u, 0, 12, -1);
	gfetch1(c, b, 0x402c0304u, 78, 44, -1);

	char line[256];
	/* 3-way state: v = (be16@o<<16)|be16@o+2; 0->hunt, 1->presync, else->sync (DATA: measured value->name map) */
	static const char *const SM3[3] = { "hunt", "presync", "sync" };
	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "PLOAM state", (unsigned)get_be32(b + 0)); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s", "Downstream FEC enable", st_flag(b, 78) ? "yes" : "no");
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s", "Upstream FEC enable", st_flag(b, 82) ? "yes" : "no");
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s", "PLOAMd message waiting in buffer", st_flag(b, 86) ? "yes" : "no");
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s", "PLOAMd message buffer overflow", st_flag(b, 90) ? "yes" : "no");
	otop_emit(outfd, line);
	{ u32 v = st_flag(b, 94); snprintf(line, sizeof line, "%-50s %s", "Receive state machine status",
		SM3[v == 0 ? 0 : (v == 1 ? 1 : 2)]); otop_emit(outfd, line); }
	{ u32 v = st_flag(b, 98); snprintf(line, sizeof line, "%-50s %s", "Receive superframe state machine status",
		SM3[v == 0 ? 0 : (v == 1 ? 1 : 2)]); otop_emit(outfd, line); }
	snprintf(line, sizeof line, "%-50s %s", "PEE received", st_flag(b, 102) ? "yes" : "no"); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %u", "ONU ID",
		 (unsigned)((get_be16(b + 106) << 16) | get_be16(b + 108))); otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s", "Start Offset enable", st_flag(b, 118) ? "yes" : "no");
	otop_emit(outfd, line);
	/*@ per-GEM-port rows (count = be32(CAPABILITY+8), "Max ETH UNI"). DATA: table_get GEM loop @0x401b26 — per port a
	 * _IOWR 0xc0140709 (size 20, input BE32(port)) into a 20-stride sub-array (ptr @result+12) and a _IOWR 0xc0080711
	 * (size 8, input BE32(port)) into an 8-stride sub-array (ptr @result+16). entry_get idx>=10 @0x401d84 — 4 lines/port
	 * (fmt 0x406100 "[%u] %-46s %u"): Interface mode=be32(sub1+p*20+4) @0x401d88, PHY status=be32(sub1+p*20+12)
	 * @0x401dba, PHY duplex=be32(sub1+p*20+16) @0x401de6, WOL status=be32(sub2+p*8+4) @0x401e12. We fetch one port at a
	 * time (same ioctl ORDER: the loop issues 0xc0140709 then 0xc0080711 per port; renders emit no ioctls) into our own
	 * buffers. §G: the vendor packs only BE32(port) into each sub-array entry and leaves the entry tail uninitialised,
	 * so the recorded `in=` leaks — we zero our buffers (GTOP-STATUS-GEM-LEAKZERO) and the comparator masks
	 * 0xc0140709/0xc0080711 `in=` on both sides. */
	u32 gems = get_be32(c->cap + 8);
	for (u32 g = 0; g < gems; g++) {
		unsigned char s1b[20], s2b[8];
		memset(s1b, 0, sizeof s1b);          /* GTOP-STATUS-GEM-LEAKZERO */
		memset(s2b, 0, sizeof s2b);
		gfetch1(c, s1b, 0xc0140709u, 0, 20, (int)g);   /* packs BE32(port) at s1b[0] */
		gfetch1(c, s2b, 0xc0080711u, 0, 8, (int)g);    /* packs BE32(port) at s2b[0] */
		snprintf(line, sizeof line, "[%u] %-46s %u", (unsigned)g, "Interface mode", (unsigned)get_be32(s1b + 4));
		otop_emit(outfd, line);
		snprintf(line, sizeof line, "[%u] %-46s %u", (unsigned)g, "PHY status", (unsigned)get_be32(s1b + 12));
		otop_emit(outfd, line);
		snprintf(line, sizeof line, "[%u] %-46s %u", (unsigned)g, "PHY duplex", (unsigned)get_be32(s1b + 16));
		otop_emit(outfd, line);
		snprintf(line, sizeof line, "[%u] %-46s %u", (unsigned)g, "WOL status", (unsigned)get_be32(s2b + 4));
		otop_emit(outfd, line);
	}
	return 0;
}

/*@ ============================= Upstream flow (key 'u') ==================================================
 * DATA: table_get @0x401500 — a port scan: port runs 0..4095 while the kept-row count < be32(CAPABILITY+4); per port a
 * _IOR-style _IOWR 0xc01c0406 (size 28, input BE32(port)) into a stack temp; a port whose fetch errors is SKIPPED and
 * not counted. For a kept port it builds a 32-stride result row:
 *   row[0]  = port                                                           (GEM PORT ID)
 *   row[4]  = reply@4 of 0xc01c0406                                          (GEM PORT IDX)
 *   if row[4]==255: row[8]=254, row[12]=1                                    (@0x4015b6 default valid path)
 *   else: fwreg(cmd=33,sel=0,param=reply_hw@6,meminit=8); row[8]=reply[19], row[12]=reply[20]>>7   (@0x401594)
 *   if row[12]!=0: 0xc00c044a (size12, input BE32(row[8])): row[16]=reply@8, row[20]=reply@4  (@0x4015d8); then a
 *       0..31 scan of 0xc010041d (size16, input BE32(s)): on (reply@4==reply@8 || reply@4==reply@12) set row[24]=s,
 *       row[28]=reply@4 (last match wins, @0x401602).
 * entry_get @0x40166c — header (0x405de8) then one row "%11u  %12u  %s  %8u  %9u  %3u  %4u  %8u" (fmt 0x405e34): the %s
 * V-column is "V" when row[12]!=0 else " " (@0x405de4 / @0x405ea0). On a quiescent unit / the harness count==0 (header
 * only). §G: the per-port _IOWR inputs are issued from uninitialised stack temps — OUR code zeroes them
 * (GTOP-UPSTREAM-LEAKZERO) and the comparator masks 0xc01c0406/0xc00c044a/0xc010041d/0xc0540501 `in=` on both sides. */
int gtop_fmt_upstream_flow(const struct top_ctx *c, int outfd)
{
	char line[256];
	snprintf(line, sizeof line, "GEM PORT ID  GEM PORT IDX  V  QUEUE ID  SBIN       EPN  TCIX  ALLOC ID  ");
	otop_emit(outfd, line);
	u32 count = get_be32(c->cap + 4);
	u32 kept = 0;
	for (u32 port = 0; port < 4096 && kept < count; port++) {
		unsigned char t1[28];
		memset(t1, 0, sizeof t1);                   /* GTOP-UPSTREAM-LEAKZERO */
		if (gfetch1(c, t1, 0xc01c0406u, 0, 28, (int)port) != 0)
			continue;                              /* a failed fetch is skipped and NOT counted */
		u32 idx = get_be32(t1 + 4);
		u32 qid, vflag;
		if (idx == 255) {
			qid = 254;
			vflag = 1;
		} else {
			unsigned char fw[84];
			gfetch_fwreg(c, fw, 33, 0, get_be16(t1 + 6), 8);
			qid = fw[19];
			vflag = (u32)(fw[20] >> 7);
		}
		u32 sbin = 0, epn = 0, tcix = 0, allocid = 0;
		if (vflag) {
			unsigned char t2[12];
			memset(t2, 0, sizeof t2);           /* GTOP-UPSTREAM-LEAKZERO */
			gfetch1(c, t2, 0xc00c044au, 0, 12, (int)qid);   /* input BE32(qid) */
			sbin = get_be32(t2 + 8);
			epn = get_be32(t2 + 4);
			for (u32 s = 0; s < 32; s++) {
				unsigned char t3[16];
				memset(t3, 0, sizeof t3);   /* GTOP-UPSTREAM-LEAKZERO */
				gfetch1(c, t3, 0xc010041du, 0, 16, (int)s);   /* input BE32(s) */
				/*@ DATA @0x401614: match when EPN (0xc00c044a reply@4) equals this entry's reply@8 or reply@12;
				 * on a match row[24]=s (TCIX) and row[28]=reply@4 (ALLOC ID). The vendor does NOT break, so the
				 * LAST matching s wins. */
				if (epn == get_be32(t3 + 8) || epn == get_be32(t3 + 12)) {
					tcix = s;
					allocid = get_be32(t3 + 4);
				}
			}
		}
		snprintf(line, sizeof line, "%11u  %12u  %s  %8u  %9u  %3u  %4u  %8u",
			 (unsigned)port, (unsigned)idx, vflag ? "V" : " ",
			 (unsigned)qid, (unsigned)sbin, (unsigned)epn, (unsigned)tcix, (unsigned)allocid);
		otop_emit(outfd, line);
		kept++;
	}
	return 0;
}

/*@ ============================= FW status (prefix 't' key 's') ===========================================
 * DATA: table_get @0x402b9c — one _IOR 0x40140403 (size 20) then a per-PE loop (count = reply word @offset 8; 12
 * reason-rows per PE via the 0x40148d sub-helper). entry_get @0x402c88 — header "PE %-25s Softthread   Virtual Machine
 * (HW Thread)" ("Reasons") then one row per (PE,reason) "%-2d %02hhx..x8   %hu            %hu". count==0 on the harness /
 * a quiescent unit (header + the one fetch). The per-PE rows (count>0) are a RESUME-ledger item (see gtop.c). */
int gtop_fmt_fw_status(const struct top_ctx *c, int outfd)
{
	static unsigned char b[GB];
	memset(b, 0, sizeof b);
	gfetch1(c, b, 0x40140403u, 116, 20, -1);        /* the FW-status summary table (count = reply word @ +8) */

	char line[256];
	snprintf(line, sizeof line, "PE %-25s Softthread   Virtual Machine (HW Thread)", "Reasons");
	otop_emit(outfd, line);
	/*@ per-PE reason rows. DATA: table_get @0x402b9c — count = be32(summary+8); for each PE 0..count-1 and reason 0..11
	 * two fwreg fetches (cmd 77, sel=PE, param=reason*2 then reason*2+1, meminit 4) build an 8-byte row = BE32(first
	 * reply[16]) ++ BE32(second reply[16]). entry_get @0x402c88 (fmt 0x402d0c) prints "%-2d" PE, the 8 row bytes as
	 * "%02hhx" x8, then "%hu" (reason&3 = Softthread) and "%hu" (reason>>2 = HW Thread). */
	u32 pes = get_be32(b + 124);
	for (u32 pe = 0; pe < pes; pe++) {
		for (u32 reason = 0; reason < 12; reason++) {
			unsigned char fw[84];
			gfetch_fwreg(c, fw, 77, pe, reason * 2, 4);
			u32 first = get_be32(fw + 16);
			gfetch_fwreg(c, fw, 77, pe, reason * 2 + 1, 4);
			u32 second = get_be32(fw + 16);
			snprintf(line, sizeof line,
				 "%-2d %02hhx %02hhx %02hhx %02hhx %02hhx %02hhx %02hhx %02hhx   %hu            %hu",
				 (int)pe,
				 (unsigned char)(first >> 24), (unsigned char)(first >> 16),
				 (unsigned char)(first >> 8), (unsigned char)first,
				 (unsigned char)(second >> 24), (unsigned char)(second >> 16),
				 (unsigned char)(second >> 8), (unsigned char)second,
				 (unsigned short)(reason & 3), (unsigned short)(reason >> 2));
			otop_emit(outfd, line);
		}
	}
	return 0;
}

/*@ ============================= FW detailed status (prefix 't' key 'd') ==================================
 * DATA: table_get @0x402d10 calls FW-status' table_get (the SAME 0x40140403 summary + per-(PE,reason) fwreg fetches)
 * and returns 10 * (count*12). entry_get @0x402d24 — 10 lines per (PE,reason) fwrow, dispatched by a jump table
 * @0x402d70 (line = idx%10, fwrow = idx/10). NO page-level header. Each 8-byte fwrow is BE32(first)/BE32(second) as
 * built by FW status; the 10 lines read individual bytes:
 *   line0 @0x402d84 "Detail page PE %u Softthread %u HWThread %u" (PE, reason&3, reason>>2)   [fmt 0x406b9c]
 *   line1 @0x402d92 "%-40s %u"       "Egress QID of last transmitted PDU" = row[0]            [fmt 0x406bc8]
 *   line2 @0x402dae "%-40s %s (%u)"  "Parser error code" = bitmask-decode of row[7]           [fmt 0x406bfc]
 *   line3 @0x402e38 "%-40s %s (%u)"  "First FW pass"            = reason_lookup(row[1]), row[1]
 *   line4 @0x402e58 "%-40s %s (%u)"  "Second replication/pass"  = reason_lookup(row[2]), row[2]
 *   line5 @0x402e78 "%-40s %s (%u)"  "Third replication/pass"   = reason_lookup(row[3]), row[3]
 *   line6 @0x402e98 "%-40s %s (%u)"  "Fourth replication/pass"  = reason_lookup(row[4]), row[4]
 *   line7 @0x402eb8 "%-40s %s (%u)"  "Fifth replication/pass"   = reason_lookup(row[5]), row[5]
 *   line8 @0x402ed8 "%-40s %s (%u)"  "Sixth replication/pass"   = reason_lookup(row[6]), row[6]
 *   line9 @0x402f00 blank line (entry_get writes an empty string; the batch writer still appends '\n').
 * reason_lookup is the 45-entry value->string table @0x4071f0 (helper @0x402980; {str@0,key@4}, default '?' @0x406a94).
 * The parser-error decode is the bit->string table @0x407368 (" | " join, "NO ERROR" when none). */

/*@ value->string reason lookup (DATA: the 45-entry table @0x4071f0, keyed by the byte value). */
static const struct { u32 key; const char *s; } GTD_REASON[] = {
	{0,"NO_ERROR"}, {1,"REASON_INGR_AUTHENTICATION"}, {2,"REASON_INGR_LAYER4_FILT"},
	{3,"REASON_INGR_PARSER_ERROR"}, {4,"REASON_INGR_EXCEPTION"}, {5,"REASON_INGR_INTERWORKING_OPT"},
	{6,"REASON_INGR_ETHERTYPE_FILT_B"}, {7,"REASON_INGR_ETHERTYPE_FILT_W"}, {8,"REASON_INGR_PPPoE_FILTER"},
	{9,"REASON_INGR_VLAN_COPERR"}, {10,"REASON_BUILD_KEY_FAILED"}, {11,"REASON_INGR_BRIDGEPORT_INVALID"},
	{12,"REASON_INGR_BRIDGEPORT_PSTATE"}, {13,"REASON_INGR_TAG_FILTER"}, {14,"REASON_INGR_ACL_FILTER"},
	{15,"REASON_INGR_ROUTER_DROP_MASK"}, {16,"REASON_INGR_US_VLAN_DISCARD"}, {17,"REASON_INGR_DS_VLAN_DISCARD"},
	{18,"REASON_LEARN_PORT_LOCK"}, {19,"REASON_LEARN_STATIC"}, {20,"REASON_LEARN_ADD_ERR_NOT0_4"},
	{21,"REASON_LEARN_PSTATE_NOT_FWD"}, {22,"REASON_FWD2_NO_KEY_BUILD"}, {25,"REASON_FWD_UNKNOWN_MC"},
	{26,"REASON_FWD_UNKNOWN_NO_FLOOD"}, {27,"REASON_FWD_UUC_FLOOD_DISABLED"}, {28,"REASON_METER_DISCARD"},
	{29,"REASON_FWD_UNKOWN_L3_MC"}, {33,"REASON_EGR_AUTHENTICATION"}, {34,"REASON_EGR_LAYER4_FILT"},
	{36,"REASON_EGR_EXCEPTION"}, {37,"REASON_EGR_PMAPPER_INVALID"}, {38,"REASON_EGR_ANI_US_GEM_ERR"},
	{39,"REASON_EGR_UNI_INVALID"}, {40,"REASON_EGR_UNKOWN_Nto1VID"}, {41,"REASON_EGR_VLAN_COPERR"},
	{42,"REASON_EGR_ROUTER_DROP_MASK"}, {43,"REASON_EGR_BRIDGEPORT_INVALID"}, {44,"REASON_EGR_BRIDGEPORT_PSTATE"},
	{45,"REASON_EGR_TAG_FILTER"}, {46,"REASON_EGR_BRIDGE_NO_LOC_SWITCH"}, {47,"REASON_EGR_BRIDGE2_FILTERING"},
	{48,"REASON_SA_FILTERING"}, {49,"REASON_DA_FILTERING"}, {50,"REASON_EGR_DS_VLAN_DISCARD"},
};
static const char *gtd_reason_lookup(u32 v)
{
	for (unsigned i = 0; i < sizeof GTD_REASON / sizeof GTD_REASON[0]; i++)
		if (GTD_REASON[i].key == v)
			return GTD_REASON[i].s;
	return "?";                             /*@ default string @0x406a94 */
}

/*@ parser-error bit->string table. DATA: the vendor @0x402dce loops tableptr over 0x407368..0x4073a0 (stride 8), ANDs
 * `row[7] & *(tableptr)` (the mask word) and appends the string at `*(tableptr-4)` — so the string is the one that
 * PRECEDES the matched mask by 4 bytes. The resulting 7-bit map (bit 0x01..0x40): the entry stops at 0x4073a0, so bit
 * 0x80 has no entry (empty tail -> never dereferenced; NO null-pointer path). Verified instruction-by-instruction and
 * bit-by-bit against the vendor (W761 §12.5). */
static const struct { u32 mask; const char *s; } GTD_PERR[] = {
	{0x01,"PDUT_ERR_OFFS"}, {0x02,"RESERVED_1_ERR_OFFS"}, {0x04,"MAC_DA_ZERO_ERR_OFFS"},
	{0x08,"MAC_DA_SA_ERR_OFFS"}, {0x10,"VLAN_ERR_OFFS"}, {0x20,"RESERVED_5_ERR_OFFS"}, {0x40,"INGR_AGING_ERR_OFFS"},
};

int gtop_fmt_fw_detailed(const struct top_ctx *c, int outfd)
{
	static unsigned char b[GB];
	memset(b, 0, sizeof b);
	gfetch1(c, b, 0x40140403u, 116, 20, -1);        /* shared FW-status summary; count = be32(summary+8) */

	char line[512];                                 /* the parser-error line joins up to six reason strings */
	u32 pes = get_be32(b + 124);
	for (u32 pe = 0; pe < pes; pe++) {
		for (u32 reason = 0; reason < 12; reason++) {
			unsigned char fw[84];
			gfetch_fwreg(c, fw, 77, pe, reason * 2, 4);
			u32 first = get_be32(fw + 16);
			gfetch_fwreg(c, fw, 77, pe, reason * 2 + 1, 4);
			u32 second = get_be32(fw + 16);
			unsigned char row[8];
			set_be32(row + 0, first);
			set_be32(row + 4, second);

			snprintf(line, sizeof line, "Detail page PE %u Softthread %u HWThread %u",
				 (unsigned)pe, (unsigned)(reason & 3), (unsigned)(reason >> 2));
			otop_emit(outfd, line);
			snprintf(line, sizeof line, "%-40s %u", "Egress QID of last transmitted PDU", (unsigned)row[0]);
			otop_emit(outfd, line);
			/* line2: parser-error bitmask of row[7] */
			{
				char pb[256];
				pb[0] = 0;
				for (unsigned i = 0; i < sizeof GTD_PERR / sizeof GTD_PERR[0]; i++)
					if (row[7] & GTD_PERR[i].mask) {
						if (pb[0])
							strlcat(pb, " | ", sizeof pb);
						strlcat(pb, GTD_PERR[i].s, sizeof pb);
					}
				snprintf(line, sizeof line, "%-40s %s (%u)", "Parser error code",
					 pb[0] ? pb : "NO ERROR", (unsigned)row[7]);
				otop_emit(outfd, line);
			}
			static const char *const RLAB[6] = {
				"First FW pass", "Second replication/pass", "Third replication/pass",
				"Fourth replication/pass", "Fifth replication/pass", "Sixth replication/pass",
			};
			for (int k = 0; k < 6; k++) {
				u32 v = row[1 + k];
				snprintf(line, sizeof line, "%-40s %s (%u)", RLAB[k], gtd_reason_lookup(v), (unsigned)v);
				otop_emit(outfd, line);
			}
			/*@ line9 @0x402f00 writes an EMPTY string and returns length 0; the batch writer emits a line only
			 * for a non-zero entry_get, so NO blank line is produced between blocks — we simply skip it. */
		}
	}
	return 0;
}

/*@ ============================= Meter (prefix 't' key 'e') ===============================================
 * DATA: table_get @0x4017a0 — a fixed 256-iteration loop (j=0..255; meter index s0 = 0,2,..,510): per iteration a _IOWR
 * 0xc01c0413 (size 28, input word0 = BE32(index)) into a 28-byte block and a _IOWR 0xc0140414 (size 20, input word0 =
 * BE32(index)) into a 20-byte block. entry_get @0x401848 — one row per meter "%3u %9u %9u %8u %8u %8u %11u %8u %8u %8u
 * %8u" (fmt 0x401a08, 11 big-endian u32: IDX,CIR,PIR,CBS,PBS from block1 [0,4,8,12,16]; Mode,ColorAware from block1
 * [24,20]; TBC,LTS,ETS,VTS from block2 [4,8,12,16]). The header "%3s %9s ..." column names (fmt 0x405ed0).
 * §G / "fix bugs never copy them": the 0xc01c0413 input is a STACK buffer (only word0 set) and 0xc0140414's is a
 * malloc'd (uninitialised) buffer -> both tails are leak-prone (0 in the measured run). We ZERO both and MASK their
 * `in=` in the comparator. Grep: GTOP-METER-LEAKZERO. DEVIATIONS §G row "gtop Meter stack/heap-leak inputs zeroed". */
int gtop_fmt_meter(const struct top_ctx *c, int outfd)
{
	char line[256];
	snprintf(line, sizeof line, "%3s %9s %9s %8s %8s %8s %11s %8s %8s %8s %8s",
		 "IDX", "CIR", "PIR", "CBS", "PBS", "Mode", "Color Aware", "TBC", "LTS", "ETS", "VTS");
	otop_emit(outfd, line);
	for (int m = 0; m < 256; m++) {
		u32 idx = (u32)m * 2u;
		unsigned char b1[28], b2[20];
		memset(b1, 0, sizeof b1);            /* GTOP-METER-LEAKZERO: zero the whole input */
		memset(b2, 0, sizeof b2);
		gfetch1(c, b1, 0xc01c0413u, 0, 28, (int)idx);   /* block1 (packs BE32(idx) at b1[0]) */
		gfetch1(c, b2, 0xc0140414u, 0, 20, (int)idx);   /* block2 (packs BE32(idx) at b2[0]) */
		snprintf(line, sizeof line, "%3u %9u %9u %8u %8u %8u %11u %8u %8u %8u %8u",
			 (unsigned)get_be32(b1 + 0), (unsigned)get_be32(b1 + 4), (unsigned)get_be32(b1 + 8),
			 (unsigned)get_be32(b1 + 12), (unsigned)get_be32(b1 + 16), (unsigned)get_be32(b1 + 24),
			 (unsigned)get_be32(b1 + 20), (unsigned)get_be32(b2 + 4), (unsigned)get_be32(b2 + 8),
			 (unsigned)get_be32(b2 + 12), (unsigned)get_be32(b2 + 16));
		otop_emit(outfd, line);
	}
	return 0;
}
