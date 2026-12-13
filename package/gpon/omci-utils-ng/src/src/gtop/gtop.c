/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gtop.c - the vendor `gtop` (ONU / GPE "top"), OUR musl re-derivation of opt/lantiq/bin/gtop (TASKS #589 complete 2026-10-13,
 * W761 §6/§12.5; DEVIATIONS §G "gtop's leaked `ioctl` inputs are ZEROED" and "`otop`/`gtop` take the path, and the top UI Ctrl-C
 * bug is FIXED"). This file is the 84-row group table and the per-tool constants; the batch engine and the interactive tty UI
 * are src/top/top_core.c (shared with otop), the 14 formatted groups src/gtop/gtop_fmt.c.
 *
 * WHAT IT DOES: /dev/onu0 opened with FIO_GPE_CAPABILITY_GET (0x401c0461, 28 B — even for -h / -v), and FIO_GPE_SCE_STATUS_GET
 * (0x401c0440) once per group dumped. getopt "hvbd:g:r:" as otop; `-b -g <group>`: the 70 PROC groups are /proc/driver/onu/<file>
 * verbatim (every caller in the image reads one: rpcd luci.gpon `GPE VLAN` / `GPE FID assignment`); the 14 FORMATTED groups
 * (GTC alarms, GTC counters, GPE capability, Configuration, Status, Alloc ID, Bridge
 * port counter, Upstream flow, FW perfmeter, BWM trace, FW status, FW detailed status, Meter, Help) fetch with the vendor's
 * stream — the per-row _IOWR loops packing BE32(index), the FW-register helper (vendor @0x40148c, reqid 0xc0540501, here
 * gfetch_fwreg) — and print its lines, the dynamic groups' row bodies included; `-b` alone saves every group to
 * /tmp/gtop.txt; no -b → the live display (top_core.c).
 * PROOF: tools/vendor_exec_diff (cases/gtop.py + _top_common.py's pty driver) against the shipped uClibc ELF — every group's
 * stream and stdout on zero and rich (count > 0) fixtures with a value positive control; the interactive first frame, help
 * frame, group switches (incl. the c/l/p/t prefixes) and Ctrl-X under a pty.
 * gtop's own hooks into the shared engine (W917, from the binary; vexd gtop.keys.* / gtop.activity.*): the device-open
 *   CAPABILITY_GET (gtop_device_open @0x4011ac); the ACTIVITY CHECK before every page (gtop_activity_check @0x401130:
 *   SCE_STATUS_GET, the FW TERR word at reply+4 — nonzero prints "ERROR: FW TERR = %u" and stops the page); the live
 *   display's DRIVER KEYS (gtop_custom_key @0x401154): Ctrl-R = FIO_ONU_COUNTERS_RESET BE32(1), Ctrl-V / Ctrl-B =
 *   FIO_ONU_TEST_MODE_SET "raw_mode=1" / "raw_mode=0" (32 bytes) — each key's screen is unchanged until the next refresh.
 *   Every gtop ioctl goes through gtop_iocmd (the vendor's onu_iocmd @0x40450c), which prints "ERROR: ioctl.err = …" when
 *   ioctl() itself fails.
 * DIFFERENCES, each a §G row: the _IOWR inputs the vendor sends from uninitialised stack / heap (Alloc ID, Meter, Status GEM,
 *   Upstream flow, the FW-register helper — markers GTOP-*-LEAKZERO) are zeroed, their `in=` tails masked on both sides of the
 *   compare (stdout byte-identical); the 21 bytes after the text of Ctrl-V / Ctrl-B, the vendor's stack, are zero
 *   (GTOP-KEY-ZEROED); the live display's own (shared with otop, top_core.c): Ctrl-C quits (TOP-UI-CTRLC-QUIT), Ctrl-H shows
 *   Help (TOP-UI-CTRLH-HELP), the filter is bounded (TOP-UI-FILTER-BOUND), Ctrl-A's redraw is not stale
 *   (TOP-UI-SAVEALL-REDRAW).
 * The Configuration group prints the PLOAM password as 10 hex bytes, as the vendor does: a local CLI, not a report (D12 — the
 *   logger is what strips).
 */
#include "base/base.h"
#include "top.h"
#include <stdio.h>
#include <string.h>

/* GTOP_USAGE_TAIL - the exact bytes of `gtop -h` after the "Usage: %s [options]\n" line (DATA: captured from the
 * shipped ELF under qemu, 3578 bytes; note the trailing spaces on the -b/-g/-r lines are the vendor's). */
#define GTOP_USAGE_TAIL \
	"\n" \
	"Options:\n" \
	"\t-b, --batch       Start in `Batch mode` \n" \
	"\t-d, --delay <ms>  Counters update delay\n" \
	"\t-g, --group <grp> Show specified counters upon startup \n" \
	"\t                  Possible group values(use either symbol or full name):\n" \
	"\t                     ? - Help\n" \
	"\t                     1 - OCTRLG dump\n" \
	"\t                     2 - LAN port out\n" \
	"\t                     3 - ICTRLG dump\n" \
	"\t                     4 - LAN port in\n" \
	"\t                     5 - FSQM dump\n" \
	"\t                     6 - IQM dump\n" \
	"\t                     7 - EIM dump\n" \
	"\t                     8 - GTC dump\n" \
	"\t                     9 - SSB dump\n" \
	"\t                     0 - GPE arbiter dump\n" \
	"\t                     a - Status\n" \
	"\t                     b - Configuration\n" \
	"\t                     d - GPE info\n" \
	"\t                     e - GEM port\n" \
	"\t                     f - Alloc ID\n" \
	"\t                     g - TMU dump\n" \
	"\t                     h - TMU EQT dump\n" \
	"\t                     i - TMU EPT dump\n" \
	"\t                     j - TMU SBIT dump\n" \
	"\t                     k - TMU SBOT dump\n" \
	"\t                     m - TMU TBST dump\n" \
	"\t                     o - MERGE dump\n" \
	"\t                     s - Bridge port counter\n" \
	"\t                     u - Upstream flow\n" \
	"\t                     v - Version\n" \
	"\t                     w - GPE capability\n" \
	"\t                     x - FW perfmeter\n" \
	"\t                     GPE status\n" \
	"\t                     GPE exception\n" \
	"\t                     GPE ipv6 Reduction hash\n" \
	"\t                     GPE ipv6 Reduction\n" \
	"\t                     GPE ACL LANE0\n" \
	"\t                     GPE ACL LANE1\n" \
	"\t                     GPE ACL LANE2\n" \
	"\t                     GPE ACL LANE3\n" \
	"\t                     GPE VLAN Start ID\n" \
	"\t                     GPE DS GEM port\n" \
	"\t                     GPE US GEM port\n" \
	"\t                     GPE DS MC IPV4\n" \
	"\t                     GPE DS MC IPV6\n" \
	"\t                     GPE tagging filter\n" \
	"\t                     GPE FID assignment\n" \
	"\t                     GPE FID hash\n" \
	"\t                     GPE L4 filter\n" \
	"\t                     GPE learning limitation\n" \
	"\t                     GPE short forward hash\n" \
	"\t                     GPE short forward ipv4\n" \
	"\t                     GPE short forward ipv4 mc\n" \
	"\t                     GPE short forward MAC\n" \
	"\t                     GPE short forward MAC mc\n" \
	"\t                     GPE VLAN\n" \
	"\t                     GPE extended VLAN\n" \
	"\t                     GPE VLAN rule\n" \
	"\t                     GPE VLAN treatment\n" \
	"\t                     GPE cop dump\n" \
	"\t                     GPE LAN port General\n" \
	"\t                     GPE LAN port VLAN\n" \
	"\t                     GPE LAN port Access Ctrl\n" \
	"\t                     GPE LAN port Traffic Mgmt\n" \
	"\t                     GPE LAN port OAM\n" \
	"\t                     GPE constants\n" \
	"\t                     GPE bridge port\n" \
	"\t                     GPE PMapper\n" \
	"\t                     GPE LAN port\n" \
	"\t                     GPE policer\n" \
	"\t                     GPE PCP decoding\n" \
	"\t                     GPE DSCP decoding\n" \
	"\t                     GPE PCP encoding\n" \
	"\t                     GPE DSCP encoding\n" \
	"\t                     GPE redirection\n" \
	"\t                     GPE activity\n" \
	"\t                     GPE bridge\n" \
	"\t                     GPE MAC filter\n" \
	"\t                     GPE Counter\n" \
	"\t                     GPE ethertype exception\n" \
	"\t                     OCTRLG table dump\n" \
	"\t                     ICTRLG table dump\n" \
	"\t                     GTC alarms\n" \
	"\t                     BWM trace\n" \
	"\t                     GTC counters\n" \
	"\t                     FW detailed status\n" \
	"\t                     Meter\n" \
	"\t                     FW status\n" \
	"\n" \
	"\t-r, --remote-ip <ip>[:<port>] Remote ONU IP address \n" \
	"\t-h, --help        Print help (this message)\n" \
	"\t-v, --version     Print version information\n" \
	""


/*@ the group table (DATA: gtop @0x405278, 84 rows). The 14 fmt==NULL non-proc rows are FORMATTED groups (all ported in
 * gtop_fmt.c); the 70 rows with a `proc` name are /proc/driver/onu/<proc> dumps. */
static const struct top_group gtop_groups[] = {
    { 0,   '?',  "Help", NULL, gtop_fmt_help, NULL, NULL },             /* PORTED: fixed key legend + group table */ /*@ W761 §12.5 */
    { 0,   '1',  "OCTRLG dump", "octrlg", NULL, NULL, NULL },
    { 0,   '2',  "LAN port out", "octrll", NULL, NULL, NULL },
    { 0,   '3',  "ICTRLG dump", "ictrlg", NULL, NULL, NULL },
    { 0,   '4',  "LAN port in", "ictrll", NULL, NULL, NULL },
    { 0,   '5',  "FSQM dump", "fsqm", NULL, NULL, NULL },
    { 0,   '6',  "IQM dump", "iqm", NULL, NULL, NULL },
    { 0,   '7',  "EIM dump", "eim", NULL, NULL, NULL },
    { 0,   '8',  "GTC dump", "gtc", NULL, NULL, NULL },
    { 0,   '9',  "SSB dump", "ssb", NULL, NULL, NULL },
    { 0,   '0',  "GPE arbiter dump", "gpearb", NULL, NULL, NULL },
    { 0,   'a',  "Status", NULL, gtop_fmt_status, NULL, NULL },         /* PORTED: 2 _IOR + 10 fixed fields + GEM-port rows */ /*@ W761 §12.5 */
    { 0,   'b',  "Configuration", NULL, gtop_fmt_config, NULL, NULL },  /*@ PORTED (W761 §12.5): 4 _IOR + LAN loop; D12 PLOAM pw */
    { 0,   'd',  "GPE info", "gpe_gem_port", NULL, NULL, NULL },
    { 0,   'e',  "GEM port", "gpe_gem_port_cnt", NULL, NULL, NULL },
    { 0,   'f',  "Alloc ID", NULL, gtop_fmt_alloc_id, NULL, NULL },     /* PORTED: 32 rows; stack-leak input zeroed+masked */ /*@ W761 §12.5 */
    { 0,   'g',  "TMU dump", "tmu", NULL, NULL, NULL },
    { 0,   'h',  "TMU EQT dump", "tmu_eqt", NULL, NULL, NULL },
    { 0,   'i',  "TMU EPT dump", "tmu_ept", NULL, NULL, NULL },
    { 0,   'j',  "TMU SBIT dump", "tmu_sbit", NULL, NULL, NULL },
    { 0,   'k',  "TMU SBOT dump", "tmu_sbot", NULL, NULL, NULL },
    { 0,   'm',  "TMU TBST dump", "tmu_tbst", NULL, NULL, NULL },
    { 0,   'o',  "MERGE dump", "merge", NULL, NULL, NULL },
    { 0,   's',  "Bridge port counter", NULL, gtop_fmt_bridge_port, NULL, NULL }, /* PORTED: 32 rows, 64-bit */ /*@ W761 §12.5 */
    { 0,   'u',  "Upstream flow", NULL, gtop_fmt_upstream_flow, NULL, NULL }, /* PORTED: header + per-GEM scan rows */ /*@ W761 §12.5 */
    { 0,   'v',  "Version", "version", NULL, NULL, NULL },
    { 0,   'w',  "GPE capability", NULL, gtop_fmt_gpe_capability, NULL, NULL }, /* PORTED: 5 lines from CAPABILITY reply */ /*@ W761 §12.5 */
    { 0,   'x',  "FW perfmeter", NULL, gtop_fmt_fw_perfmeter, /* the sampler thread's two lines */ /*@ W917 */
      gtop_fw_perfmeter_enter, gtop_fw_perfmeter_leave },
    { 'c', 'a',  "GPE status", "gpe_status", NULL, NULL, NULL },
    { 'c', 'b',  "GPE exception", "gpe_exp", NULL, NULL, NULL },
    { 'c', 'd',  "GPE ipv6 Reduction hash", "gpe_ipv6reducthash", NULL, NULL, NULL },
    { 'c', 'e',  "GPE ipv6 Reduction", "gpe_ipv6reduct", NULL, NULL, NULL },
    { 'c', '1',  "GPE ACL LANE0", "gpe_aclfltlane0", NULL, NULL, NULL },
    { 'c', '2',  "GPE ACL LANE1", "gpe_aclfltlane1", NULL, NULL, NULL },
    { 'c', '3',  "GPE ACL LANE2", "gpe_aclfltlane2", NULL, NULL, NULL },
    { 'c', '4',  "GPE ACL LANE3", "gpe_aclfltlane3", NULL, NULL, NULL },
    { 'c', '5',  "GPE VLAN Start ID", "gpe_vlan_start_id", NULL, NULL, NULL },
    { 'c', 'g',  "GPE DS GEM port", "gpe_dsgem", NULL, NULL, NULL },
    { 'c', 'h',  "GPE US GEM port", "gpe_usgem", NULL, NULL, NULL },
    { 'c', 'i',  "GPE DS MC IPV4", "gpe_dsmcipv4", NULL, NULL, NULL },
    { 'c', 'j',  "GPE DS MC IPV6", "gpe_dsmcipv6", NULL, NULL, NULL },
    { 'c', 'k',  "GPE tagging filter", "gpe_tagg", NULL, NULL, NULL },
    { 'c', 'n',  "GPE FID assignment", "gpe_fidass", NULL, NULL, NULL },
    { 'c', 'o',  "GPE FID hash", "gpe_fidhash", NULL, NULL, NULL },
    { 'c', 'l',  "GPE L4 filter", "gpe_l4filter", NULL, NULL, NULL },
    { 'c', 'p',  "GPE learning limitation", "gpe_learnlim", NULL, NULL, NULL },
    { 'c', 'q',  "GPE short forward hash", "gpe_shortfwdhash", NULL, NULL, NULL },
    { 'c', 'r',  "GPE short forward ipv4", "gpe_table_shortfwdipv4", NULL, NULL, NULL },
    { 'c', 's',  "GPE short forward ipv4 mc", "gpe_shortfwdipv4mc", NULL, NULL, NULL },
    { 'c', 't',  "GPE short forward MAC", "gpe_shortfwdmac", NULL, NULL, NULL },
    { 'c', 'u',  "GPE short forward MAC mc", "gpe_shortfwdmacmc", NULL, NULL, NULL },
    { 'c', 'v',  "GPE VLAN", "gpe_vlan", NULL, NULL, NULL },
    { 'c', 'w',  "GPE extended VLAN", "gpe_extvlan", NULL, NULL, NULL },
    { 'c', 'x',  "GPE VLAN rule", "gpe_vlanrule", NULL, NULL, NULL },
    { 'c', 'y',  "GPE VLAN treatment", "gpe_vlantreatment", NULL, NULL, NULL },
    { 'c', 'z',  "GPE cop dump", "gpe_table", NULL, NULL, NULL },
    { 'l', '1',  "GPE LAN port General", "gpe_lanport_general", NULL, NULL, NULL },
    { 'l', '2',  "GPE LAN port VLAN", "gpe_lanport_vlan", NULL, NULL, NULL },
    { 'l', '3',  "GPE LAN port Access Ctrl", "gpe_lanport_acc_ctrl", NULL, NULL, NULL },
    { 'l', '4',  "GPE LAN port Traffic Mgmt", "gpe_lanport_tfc_mgmt", NULL, NULL, NULL },
    { 'l', '5',  "GPE LAN port OAM", "gpe_lanport_oam", NULL, NULL, NULL },
    { 'p', 'a',  "GPE constants", "gpe_const", NULL, NULL, NULL },
    { 'p', 'b',  "GPE bridge port", "gpe_bridgeport", NULL, NULL, NULL },
    { 'p', 'c',  "GPE PMapper", "gpe_pmapper", NULL, NULL, NULL },
    { 'p', 'd',  "GPE LAN port", "gpe_lanport", NULL, NULL, NULL },
    { 'p', 'e',  "GPE policer", "gpe_policer", NULL, NULL, NULL },
    { 'p', 'f',  "GPE PCP decoding", "gpe_pcpdec", NULL, NULL, NULL },
    { 'p', 'g',  "GPE DSCP decoding", "gpe_dscpdec", NULL, NULL, NULL },
    { 'p', 'h',  "GPE PCP encoding", "gpe_pcpenc", NULL, NULL, NULL },
    { 'p', 'i',  "GPE DSCP encoding", "gpe_dscpenc", NULL, NULL, NULL },
    { 'p', 'j',  "GPE redirection", "gpe_redir", NULL, NULL, NULL },
    { 'p', 'k',  "GPE activity", "gpe_act", NULL, NULL, NULL },
    { 'p', 'm',  "GPE bridge", "gpe_bridge", NULL, NULL, NULL },
    { 'p', 'o',  "GPE MAC filter", "gpe_macfilter", NULL, NULL, NULL },
    { 'p', 'p',  "GPE Counter", "gpe_copcounter", NULL, NULL, NULL },
    { 'p', 'q',  "GPE ethertype exception", "gpe_ethertype_exp", NULL, NULL, NULL },
    { 't', '1',  "OCTRLG table dump", "octrlg_table", NULL, NULL, NULL },
    { 't', '3',  "ICTRLG table dump", "ictrlg_table", NULL, NULL, NULL },
    { 't', 'a',  "GTC alarms", NULL, gtop_fmt_gtc_alarms, NULL, NULL },  /* PORTED: 1 _IOR + 20 lines (PEE bitmask) */ /*@ W761 §12.5 */
    { 't', 'b',  "BWM trace", NULL, gtop_fmt_bwm_trace, NULL, NULL },    /* PORTED: 2 _IOR + 21 lines */ /*@ W761 §12.5 */
    { 't', 'c',  "GTC counters", NULL, gtop_fmt_gtc_counters, NULL, NULL }, /* PORTED: 1 _IOR + 20 %llu lines */ /*@ W761 §12.5 */
    { 't', 'd',  "FW detailed status", NULL, gtop_fmt_fw_detailed, NULL, NULL }, /* PORTED: shared fetch + 9-line PE blocks */ /*@ W761 §12.5 */
    { 't', 'e',  "Meter", NULL, gtop_fmt_meter, NULL, NULL },           /* PORTED: 256-meter 2D loop; leak inputs zeroed+masked */ /*@ W761 §12.5 */
    { 't', 's',  "FW status", NULL, gtop_fmt_fw_status, NULL, NULL },    /* PORTED: 1 _IOR + header + PE/reason rows */ /*@ W761 §12.5 */
};

/*@ the device-open check (gtop_device_open @0x4011ac): FIO_GPE_CAPABILITY_GET into c->cap through the one driver call */
static int gtop_open_check(struct top_ctx *c)
{
	memset(c->cap, 0, sizeof c->cap);
	return gtop_iocmd(c->fd, TOP_FIO_GPE_CAPABILITY_GET, c->cap, (u32)sizeof c->cap);
}

/*@ the activity check (gtop_activity_check @0x401130 over terr_get @0x402f54): FIO_GPE_SCE_STATUS_GET, and the FW TERR
 * word at reply+4 — nonzero means the firmware reported an error, which is printed to fd and stops the page. A failed
 * ioctl reads as TERR 0 (terr_get returns 0 then). */
static int gtop_activity_check(const struct top_ctx *c, int fd)
{
	unsigned char st[28];
	memset(st, 0, sizeof st);
	u32 terr = 0;
	if (gtop_iocmd(c->fd, TOP_FIO_GPE_SCE_STATUS_GET, st, (u32)sizeof st) == 0)
		terr = get_be32(st + 4);
	if (!terr)
		return 0;
	dprintf(fd, "ERROR: FW TERR = %u\n", terr);
	return -1;
}

/*@ the live display's driver keys (gtop_custom_key @0x401154): Ctrl-R resets the counters (FIO_ONU_COUNTERS_RESET with
 * BE32(1)), Ctrl-V / Ctrl-B switch the raw mode on / off (FIO_ONU_TEST_MODE_SET with the text "raw_mode=1" /
 * "raw_mode=0" in a 32-byte buffer). The screen does not change (the vendor redraws at the next refresh); a failed ioctl()
 * prints gtop_iocmd's line. Any other key: -1 (not ours). GTOP-KEY-ZEROED (DEVIATIONS §G): the vendor strcpy()s the text
 * into an uninitialised stack buffer and sends all 32 bytes, so 21 bytes of its stack go to the driver after the NUL;
 * ours are zero. */
static int gtop_custom_key(const struct top_ctx *c, int key)
{
	unsigned char b[32];
	memset(b, 0, sizeof b);
	if (key == 18) {                                        /* Ctrl-R */
		set_be32(b, 1);
		gtop_iocmd(c->fd, TOP_FIO_ONU_COUNTERS_RESET, b, 4);
		return 0;
	}
	if (key == 22 || key == 2) {                            /* Ctrl-V / Ctrl-B */
		memcpy(b, key == 22 ? "raw_mode=1" : "raw_mode=0", sizeof "raw_mode=1");
		gtop_iocmd(c->fd, TOP_FIO_ONU_TEST_MODE_SET, b, (u32)sizeof b);
		return 0;
	}
	return -1;
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	struct top_ctx c = {
		.dev = "/dev/onu0",
		.procdir = "/proc/driver/onu",
		.groups = gtop_groups,
		.ngroups = (int)(sizeof gtop_groups / sizeof gtop_groups[0]),
		.open_check = gtop_open_check,
		.activity_check = gtop_activity_check,
		.custom_key = gtop_custom_key,
		.usage_tail = GTOP_USAGE_TAIL,
		.open_fail_msg = "Can't open device /dev/onu0",
		.cap_fail_msg = "Can't get device capabilities",
		.fd = -1,
	};
	return top_main(&c, argc, argv);
}
