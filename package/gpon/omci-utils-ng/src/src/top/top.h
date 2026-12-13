/* SPDX-License-Identifier: GPL-2.0-only */
/*@ top.h — the SHARED "top" batch core of the vendor `gtop`/`otop` programs (TASKS #589, W761 §5/§6/§10/§12.5),
 * OUR musl re-derivation of libtop's batch path (../libtop/top_linux.c in the vendor). gtop and otop are two thin
 * front ends over ONE batch engine: the same argv parser (getopt "hvbd:g:r:"), the same group-table lookup and
 * `-g` match rule, the same batch writer ("Page: %s\n" + body, or every group -> /tmp/gtop.txt), the same proc-file
 * group reader. This header is that engine's interface; the two front ends (src/gtop/gtop.c, src/otop/otop.c) build
 * a `struct top_ctx` and call top_main().
 *
 * DATA (re-derived this pass, MIPS16e via port_scoping/scripts/mips16_dis.py on unpacked/stock2/rootfs/opt/lantiq/bin/
 * {gtop,otop}, and behaviour OBSERVED under qemu-mips in the vendor_exec_diff chroot — the userland tools run
 * end-to-end there, W761 §11.1):
 *   gtop main @0x400e00, otop main @0x400fc0 (entry != main; main is in .dynsym). The group table is the 8-word row
 *     { u32 prefix; u32 key; char *name; entry_get; table_get; 0; 0; char *proc } — gtop @0x405278 (84 rows),
 *     otop @0x40530c (11 rows).
 *   device_open is the first call in main. gtop (0x4011ac): open("/dev/onu0",O_RDWR,0644) then ONE ioctl
 *     FIO_GPE_CAPABILITY_GET (0x401c0461, 28 B) — issued ALWAYS, even for -h/-v (OBSERVED: gtop -h ioctl.log = that
 *     one id). otop (0x4012e0): open("/dev/optic0",O_RDWR,0644) and NO ioctl (OBSERVED: otop -h/-v/proc = 0 ioctls).
 *   top_select_group (gtop 0x403ee4): strlen(arg)==1 -> match a prefix-0 row whose key == arg[0] (prefix!=0 rows are
 *     skipped for a 1-char key); strlen>1 -> exact strcmp against a row NAME (any prefix). No match -> caller prints
 *     "Invalid value for option 'g'" to STDERR and exits rc 0 (OBSERVED).
 *   top_batch (gtop 0x403d64, otop 0x404724): with a group selected -> that one group to stdout; without -g -> every
 *     group to /tmp/gtop.txt then "Saved dump to /tmp/gtop.txt" to stdout. Per group it writes "Page: <name>\n" then
 *     the body. Before each group the tool's ACTIVITY CHECK runs (activity_check @0x4030f0 -> the hook top_init stored):
 *     gtop's (gtop_activity_check @0x401130) is terr_get @0x402f54 = FIO_GPE_SCE_STATUS_GET (0x401c0440, 28 B; the FW
 *     TERR word at reply+4) — nonzero prints "ERROR: FW TERR = %u\n" + "ERROR: activity check failed\n" and the group
 *     (with -g: the run; without: the rest of the dump) is not written (W917). otop has no hook: nothing per group.
 *   proc-file group (gtop entry_get 0x4040a1 / table_get 0x4044a9 -> linux_file_read @0x404400; otop 0x404a61 /
 *     0x404e89 -> @0x404dc0, the same body): fread at most 25,000,000 bytes of "/proc/driver/<onu|optic>/<proc>", split
 *     at '\n' into at most 25,000 lines and print each — a trailing line with NO '\n' is DROPPED, a NUL byte ends the
 *     parse (the line it is in is dropped), and once the 25,000th line is complete that line is REPLACED by "... more
 *     data available" and nothing after it is read (W917, from the code; OBSERVED before it: 68 KB dumped
 *     byte-identical, a 1200-byte line whole, "A1\nA2" -> only "A1\n").
 *   -h/-v: the vendor printed "%s V7.5.1.0 (compiled on <date>)\n" (%s = basename(argv[0])); OURS (2026-10-23) prints
 *     "%s, part of <omci-utils-ng's build record>" (src/common/omng_build.h) — the vendor's line was true of its binary only.
 *     -h adds "Usage: %s [options]\n" + a static block (the exact bytes are embedded as <TOOL>_USAGE_TAIL in each front end —
 *     captured from the vendor).
 *   `-r/--remote-ip` is in the getopt string + help but has NO switch case in main: it is a NO-OP that only consumes
 *     its argument (no socket import exists). `-d 0`/`--delay 0` -> "Invalid value for option 'd'" to STDERR, exit 0.
 *   OURS since W855 (top_main; vexd _top_common.py W855_TOP): the options are read BEFORE the device is opened (no driver
 *     needed, and no CAPABILITY ioctl, for -h/-v), and every usage error above — an unknown option, a missing value, an
 *     invalid -d/-g, -r — names its argument, prints the usage on stderr and exits 2 (the vendor: exit 0).
 *
 * INFERENCE (the formatted (ioctl + float) groups): a group whose `proc` is NULL and whose `fmt` is non-NULL is a
 * ported formatted group (its fmt issues the fetch ioctls and writes the body); `proc`==NULL and `fmt`==NULL is still a
 * STUB that prints its Page header + a one-line "not ported" notice (no group is one today: otop's six formatted
 * groups — status (1), the one a live caller, rpcd luci.gpon status(), reads — are ported, #589). Every PROC caller (W761 §6: falcon.sh/vlan_injector use
 * gpe_vlan/gpe_fidass/gpe_dsgem) is byte-identical.
 */
#ifndef OMNG_TOP_H
#define OMNG_TOP_H

#include "base/base.h"

/*@ the onu ioctls gtop's own code issues (7.5.1 literals, DATA: drv_onu_abi751_tables.c nr 97 / nr 64; W917: the two
 * live-display keys' requests read from gtop_custom_key @0x401154's literal pool @0x4011a4 / @0x4011a8) */
#define TOP_FIO_GPE_CAPABILITY_GET 0x401c0461u   /* _IOR, 28 B — gtop device_open */
#define TOP_FIO_GPE_SCE_STATUS_GET 0x401c0440u   /*@ _IOR, 28 B — gtop's activity check (terr_get @0x402f54) */
#define TOP_FIO_ONU_TEST_MODE_SET  0x8020010bu   /* _IOW, 32 B — Ctrl-V / Ctrl-B: "raw_mode=1" / "raw_mode=0" */
#define TOP_FIO_ONU_COUNTERS_RESET 0x8004010eu   /* _IOW, 4 B — Ctrl-R: BE32(1) */

/*@ the vendor's proc-file reader (linux_file_read, gtop @0x404400 / otop @0x404dc0, one body): it reads at most this many
 * bytes and keeps at most this many lines; when the line count reaches the cap, the last kept line is replaced by the
 * marker (DATA: the literals 0x17d7840, 25000 and the string pointer stored into the 25000th line slot) */
#define TOP_PROC_MAX_BYTES 25000000u
#define TOP_PROC_MAX_LINES 25000u
#define TOP_PROC_MORE      "... more data available"

struct top_ctx;

struct top_group {
	u32 prefix;             /* 0 = top-level (key shown in -h); else a sub-key group (name-only in -h) */
	u32 key;                /* the single-char key for a 1-char `-g` match (prefix-0 rows only) */
	const char *name;       /* the display name ("Page: <name>"), and the strcmp target for a long `-g` */
	const char *proc;       /* non-NULL: a /proc/driver/<dev>/<proc> dump; NULL: a formatted group */
	/*@ formatted groups only (proc==NULL): the per-group formatter, or NULL = a loud "not ported" stub (every otop
	 * formatted group has its formatter since #589; gtop has none). */
	int (*fmt)(const struct top_ctx *c, int fd);
	/*@ the row's on_enter / on_leave (vendor row words 5 / 6, called by cnt_select @0x403274 when the selected group changes:
	 * leave the old one, enter the new one; W917: only gtop's FW perfmeter has them — DATA, every row of both tables read) */
	void (*enter)(const struct top_ctx *c);
	void (*leave)(const struct top_ctx *c);
};

struct top_ctx {
	const char *dev;                /* "/dev/onu0" or "/dev/optic0" */
	const char *procdir;            /* "/proc/driver/onu" or "/proc/driver/optic" */
	const struct top_group *groups;
	int ngroups;
	/*@ the tool's hooks (NULL = none: otop passes 0 for all three to the vendor's top_init, DATA otop main @0x400ffc;
	 * gtop passes gtop_activity_check @0x401130 and gtop_custom_key @0x401154, DATA gtop main @0x400e3c/@0x400e40) */
	int (*open_check)(struct top_ctx *c);           /* after open(): gtop's CAPABILITY_GET into cap[]; != 0 = failed */
	int (*activity_check)(const struct top_ctx *c, int fd); /* before each page's fetch; != 0 = failed, its message
	                                                 * already written to fd (the caller adds "activity check failed") */
	int (*custom_key)(const struct top_ctx *c, int key); /* a key the dispatcher does not know: 0 = handled */
	const char *usage_tail;         /* the static -h block after the "Usage: %s [options]\n" line (vendor bytes) */
	const char *open_fail_msg;      /* the open()-failure stderr line (DATA per tool) */
	const char *cap_fail_msg;       /* the open_check-failure stderr line (gtop only) */
	u32 delay_ms;                   /* interactive refresh period (vendor default 1000; -d/--delay overrides). 0 at
	                                 * init -> top_main seeds 1000. The status line shows "Delay: %ums". */
	int fd;                         /* open device fd */
	unsigned char cap[28];          /* the open_check (gtop CAPABILITY_GET) reply, retained for the GPE-capability /
	                                 * FW-status groups that read it instead of issuing their own fetch (DATA) */
};

/*@ gtop's ONE driver call (the vendor's onu_iocmd @0x40450c, every gtop ioctl goes through it): the 12-byte exchange
 * {error=0, length=len, p_data=data}, ioctl(fd, req); a failed ioctl() prints "ERROR: ioctl.err = %i, ex.error = %i\n"
 * on stderr and returns -1, else it returns the driver's error (0 = success). src/gtop/gtop_fmt.c. */
int gtop_iocmd(int fd, u32 req, void *data, u32 len);

/* The whole program: parse argv, open the device, dispatch -h/-v/batch. Returns the process exit code
 * (0 in every observed path; a device-open failure returns 1). dname is the sim's record tag ("onu"/"optic"). */
int top_main(struct top_ctx *c, int argc, char **argv);

/*@ the FORMATTED otop group formatters (src/otop/otop_*.c, TASKS #589 W761 §12.5) */
int otop_fmt_status(const struct top_ctx *c, int outfd);   /* status (1) — src/otop/otop_status.c */
int otop_fmt_config(const struct top_ctx *c, int outfd);   /* configuration — src/otop/otop_config.c */
int otop_fmt_range(const struct top_ctx *c, int outfd);    /* range settings — src/otop/otop_range.c */
int otop_fmt_monitor(const struct top_ctx *c, int outfd);  /* monitor calibr. — src/otop/otop_monitor.c */
int otop_fmt_fusing(const struct top_ctx *c, int outfd);   /* fusing registers — src/otop/otop_fusing.c */
int otop_fmt_alarms(const struct top_ctx *c, int outfd);   /* alarms — src/otop/otop_alarms.c */

/*@ the FORMATTED gtop group formatters (src/gtop/gtop_fmt.c, TASKS #589 W761 §6/§12.5) */
int gtop_fmt_gtc_alarms(const struct top_ctx *c, int outfd);   /* GTC alarms — src/gtop/gtop_fmt.c */
int gtop_fmt_gtc_counters(const struct top_ctx *c, int outfd); /* GTC counters — src/gtop/gtop_fmt.c */
int gtop_fmt_gpe_capability(const struct top_ctx *c, int outfd); /* GPE capability — src/gtop/gtop_fmt.c */
int gtop_fmt_config(const struct top_ctx *c, int outfd);       /*@ Configuration (D12 PLOAM pw) — src/gtop/gtop_fmt.c */
/* the remaining 10 formatted gtop groups, src/gtop/gtop_fmt.c */ /*@ W761 §12.5 */
int gtop_fmt_help(const struct top_ctx *c, int outfd);          /* Help (?) — fixed key legend + group table */
int gtop_fmt_status(const struct top_ctx *c, int outfd);        /* Status (a) — 10 fixed fields + per-GEM rows */
int gtop_fmt_alloc_id(const struct top_ctx *c, int outfd);      /* Alloc ID (f) — 32 rows (zeroed _IOWR input) */
int gtop_fmt_bridge_port(const struct top_ctx *c, int outfd);   /* Bridge port counter (s) — 32 rows, 64-bit */
int gtop_fmt_upstream_flow(const struct top_ctx *c, int outfd); /* Upstream flow (u) — header + per-GEM rows */
int gtop_fmt_fw_perfmeter(const struct top_ctx *c, int outfd);  /* FW perfmeter (x) — the sampler's two lines */
void gtop_fw_perfmeter_enter(const struct top_ctx *c);           /*@ starts the sampler thread (vendor @0x402adc) */
void gtop_fw_perfmeter_leave(const struct top_ctx *c);           /*@ stops and joins it (vendor @0x402b3c) */
int gtop_fmt_bwm_trace(const struct top_ctx *c, int outfd);     /* BWM trace (tb) — 2 _IOR + 21 lines */
int gtop_fmt_fw_detailed(const struct top_ctx *c, int outfd);   /* FW detailed status (td) — per-entity 10-line blocks */
int gtop_fmt_meter(const struct top_ctx *c, int outfd);         /* Meter (te) — 256 meters, 2D _IOWR loop */
int gtop_fmt_fw_status(const struct top_ctx *c, int outfd);     /* FW status (ts) — header + per-PE rows */

#endif
