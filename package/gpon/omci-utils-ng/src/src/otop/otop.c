/* SPDX-License-Identifier: GPL-2.0-only */
/*@ otop.c — the vendor `otop` (optic "top"), OUR musl re-derivation of opt/lantiq/bin/otop (TASKS #589 complete 2026-10-13, W761
 * §5/§12.5; DEVIATIONS §G "`otop`/`gtop` take the path, and the top UI Ctrl-C bug is FIXED"). This file is the group table and
 * the per-tool constants; the batch engine and the interactive tty UI are src/top/top_core.c (shared with gtop), the formatted
 * groups src/otop/otop_{status,config,range,monitor,fusing,alarms}.c over otop_common.{c,h}.
 *
 * WHAT IT DOES: getopt "hvbd:g:r:" (-r a no-op; a bad -d / -g → "Invalid value for option …" on stderr, rc 0); -v / -h (the
 * vendor's exact version line and usage); `-b -g <group>`: "Page: <name>\n" + the group — the five PROC groups (g gainset,
 * T temptrans, t temptable, v version, S status) are /proc/driver/optic/<file> verbatim and issue no ioctl, the six FORMATTED
 * groups (s status, c configuration, r range, m monitor calibr., f fusing, a alarms) fetch with the vendor's ioctl stream
 * (status 21 requests incl. two _IOWR packings, monitor 31 with six index-packed _IOWR loops) and print its lines; `-b` alone
 * saves every group to /tmp/gtop.txt; no -b → the live display (cbreak termios, TIOCGWINSZ, the vendor's frame, keys, help page
 * and save keys). rpcd luci.gpon's Overview parses `otop -b -g s` (five regexes).
 * PROOF: tools/vendor_exec_diff (cases/otop.py + _top_common.py's pty driver) against the shipped uClibc ELF — every group's
 * ioctl stream and stdout on zero / rich (a full-range ramp) / invalid fixtures, with value and float positive controls; the
 * interactive first frame, help frame, a group switch and Ctrl-X under a pty.
 * DIFFERENCES, each a §G row: the %f fields (status's dBm / mW, monitor's tia-gain %2.1f) are compared float-aware — musl vs
 *   uClibc printf may differ by 1 ULP (none seen in 30 random values); Ctrl-C quits the live display (TOP-UI-CTRLC-QUIT: the
 *   vendor's legend promises it, its cbreak ignores it). Indices the vendor reads raw (manage mode, power level, loop) are
 *   bounded — valid driver data never reaches the difference. otop prints no credential (the optic status struct holds none).
 */
#include "base/base.h"
#include "top.h"

/* OTOP_USAGE_TAIL — the exact bytes of `otop -h` after the "Usage: %s [options]\n" line (DATA: captured from the
 * shipped ELF under qemu, 794 bytes). */
#define OTOP_USAGE_TAIL \
	"\n" \
	"Options:\n" \
	"\t-b, --batch       Start in `Batch mode`\n" \
	"\t-d, --delay <ms>  Counters update delay\n" \
	"\t-g, --group <grp> Show specified counters upon startup\n" \
	"\t                  Possible group values:\n" \
	"\t                     ? - Help\n" \
	"\t                     c - configuration\n" \
	"\t                     r - range settings\n" \
	"\t                     m - monitor calibr.\n" \
	"\t                     f - fusing registers\n" \
	"\t                     s - status (1)\n" \
	"\t                     a - alarms\n" \
	"\t                     g - gain settings\n" \
	"\t                     T - temp trans table\n" \
	"\t                     t - temp tables\n" \
	"\t                     v - Version\n" \
	"\t                     S - Status (2)\n" \
	"\n" \
	"\t-r, --remote-ip <ip>[:<port>] Remote ONU IP address\n" \
	"\t-h, --help        Print help (this message)\n" \
	"\t-v, --version     Print version information\n"

/*@ the group table (DATA: otop @0x40530c, 11 rows). rows 0-5 are FORMATTED (fmt==NULL stub, LEFT); rows 6-10 are
 * /proc/driver/optic/<proc> dumps. */
static const struct top_group otop_groups[] = {
	{ 0,   'c',  "configuration", NULL, otop_fmt_config, NULL, NULL },   /* PORTED; NO PLOAM pw — all optic config */ /*@ W761 §12.5 */
	{ 0,   'r',  "range settings", NULL, otop_fmt_range, NULL, NULL },   /*@ PORTED (W761 §12.5) */
	{ 0,   'm',  "monitor calibr.", NULL, otop_fmt_monitor, NULL, NULL },/*@ PORTED (W761 §12.5): indexed _IOWR fetch + %2.1f §G */
	{ 0,   'f',  "fusing registers", NULL, otop_fmt_fusing, NULL, NULL },/*@ PORTED (W761 §12.5) */
	{ 0,   's',  "status (1)", NULL, otop_fmt_status, NULL, NULL },      /* PORTED: the LuCI Overview group */ /*@ W761 §12.5 */
	{ 0,   'a',  "alarms", NULL, otop_fmt_alarms, NULL, NULL },          /*@ PORTED (W761 §12.5) */
	{ 0,   'g',  "gain settings", "gainset", NULL, NULL, NULL },
	{ 0,   'T',  "temp trans table", "temptrans", NULL, NULL, NULL },
	{ 0,   't',  "temp tables", "temptable", NULL, NULL, NULL },
	{ 0,   'v',  "Version", "version", NULL, NULL, NULL },
	{ 0,   'S',  "Status (2)", "status", NULL, NULL, NULL },
};

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	struct top_ctx c = {
		.dev = "/dev/optic0",
		.procdir = "/proc/driver/optic",
		.groups = otop_groups,
		.ngroups = (int)(sizeof otop_groups / sizeof otop_groups[0]),
		/*@ no open check, activity check or custom key: otop's main passes 0 for all three to top_init (DATA @0x400ffc) */
		.usage_tail = OTOP_USAGE_TAIL,
		.open_fail_msg = "Can't open device /dev/optic0",
		.fd = -1,
	};
	return top_main(&c, argc, argv);
}
