/* SPDX-License-Identifier: GPL-2.0-only */
/*@ onu_cli.c — the vendor `onu` program, OUR musl re-derivation of opt/lantiq/bin/onu (TASKS #589 complete 2026-10-13, W761
 * §8/§12.4; DEVIATIONS §G "The `onu` CLI front end REPLACED by an omng applet; its `-d` (onud) mode DROPPED").
 *
 * WHAT IT DOES: every CLI verb (ploamsg, onurg, lanpsg, gpe_vlan_mode_set, …) is ONE userland path — argv joined, each word + " ",
 *   dropped at >= 10599 bytes in total, no word → "help", ONE FIO_ONU_CLI (length incl. the trailing space), the reply printed
 *   (fputs, + '\n' when missing) unless -s; rc 0 iff the reply starts "errorcode=0", else 255; x.error != 0 → "can't execute
 *   command", 255. The verbs themselves are the driver's mini-CLI (gate 2it cli_exec_diff, the kernel side). Also: -v (FIO_ONU_
 *   VERSION_GET, 480 B, five lines), -h (the usage), the leading-option gate (-s, -f / --log-file with its <255-byte check and
 *   messages, uClibc's getopt messages, rc 255), and the SCE dumps `onu <xml_table|json_table|xml_wrapper|json_wrapper>
 *   <table> <index>` — a schema-driven generator (src/onu_cli/onu_sce.c: 48 classification tables, 6 config wrappers, index N
 *   and -1) instead of the vendor's ~95 formatters (gci_xml_table_dump.sh reads them).
 * PROOF: tools/vendor_exec_diff cases/onu.py against the shipped ELF (ioctl stream, stdout, stderr, exit code, files), incl. the
 *   118 SCE cases and the -DONU_SCE_MUTANT control.
 * DIFFERENCES (§G): -d (the "onud" event-FIFO logger) is NOT ported — no caller in the image; onu_daemon() says "not supported"
 *   (DEVIATIONS row above). The SCE dumps zero the request tail the vendor sends from uninitialised stack (the harness masks
 *   it). RESIDUAL: getopt_long's PERMUTATION of interleaved option and non-option words is not reproduced (the scanner stops at
 *   the first non-option; a leading run of options is byte-identical; no caller interleaves).
 *
 * DATA (re-derived this pass, MIPS16e via port_scoping/scripts/mips16_dis.py, vendor onu
 * md5 of unpacked/stock2/rootfs/opt/lantiq/bin/onu):
 *   main 0x400b00: three mode-flag ints init -1; getopt_long runs ONLY when argc>=2 && argv[1][0]=='-'
 *     (0x400b34/0x400b3c); dispatch order help→version→daemon→(open /dev/onu0)→(argc>=4 SCE dump)→CLI.
 *   CLI join 0x400da8-0x400dec: i=1..argc-1, total += strlen(argv[i])+1, append argv[i]+" " iff total<10599
 *     (0x400dc6 `sltiu 10599`); argc<2 → "help". length = strlen(buf) (trailing space included).
 *   onu_iocmd 0x401a5c: exchange {error=0, length, p_data}; ioctl()!=0 → "ERROR: ioctl.err = %i, ex.error =
 *     %i\n" and return -1; req==EVENT_FIFO & error==1 → "WARN: fifo overflow" return 0; else return x.error.
 *   success 0x400e10: rc = strncmp(reply,"errorcode=0",11)==0 ? 0 : -1; if !silence print reply (cut at
 *     10599, fputs, +'\n' iff last byte != '\n'); silence flag @0x400e98 ('s').
 *   onu_version 0x4010c0: open, FIO_ONU_VERSION_GET a3=480, print 5 fields at offsets 0/80/160/240/320.
 *   onu_open 0x401a40: open("/dev/onu0", O_RDWR=2, 0644). strings DATA: the exact format/usage bytes below.
 */
#include "base/base.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

static int g_help, g_version, g_daemon, g_console, g_silence, g_timestamp, g_ioctldump;
static const char *g_logfile;
static char g_logbuf[255];               /*@ DATA: vendor logbuf @0x42c1b0, the <255 guard bounds it to 254+NUL */

static char cmdbuf[GPON_ONU_IO_BUF_SIZE];  /* 10600; holds the joined command AND, in place, the reply */

/* onu_iocmd (vendor 0x401a5c), the 12-byte exchange helper every vendor tool shares. NOT static: onu_sce.c
 * (the SCE table-dump generator) calls it for FIO_GPE_TABLE_ENTRY_READ. */
int onu_iocmd(int fd, u32 req, void *data, u32 len);
int onu_iocmd(int fd, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	int r = ioctl(fd, req, &x);
	if (r < 0) r = -errno;
	if (r != 0) {
		dprintf(2, "ERROR: ioctl.err = %i, ex.error = %i\n", r, x.error);
		return -1;
	}
	if (req == GPON_FIO_ONU_EVENT_FIFO && x.error == 1) {
		dprintf(2, "WARN: fifo overflow\n");
		return 0;
	}
	return x.error;
}

static int onu_open(void)
{
	return open(GPON_ONU_DEV, O_RDWR, 0644);      /* vendor: open("/dev/onu0", 2, 0644); no O_CLOEXEC, as the vendor */
}

/* -v / --version (vendor onu_version 0x4010c0). Returns 0 or -1 (→ exit 255). */
static int onu_version(void)
{
	int fd = onu_open();
	if (fd < 0) {
		/*@ vendor onu_version 0x4010c0: open -> slti -> btnez 0x40112d -> fputs(0x4140e8, stderr) only — no "oops" line
		 * (W833, DATA mips16_dis.py; until then ours printed one here) */
		dprintf(2, "ERROR: can't open device /dev/onu0.\n");
		return -1;
	}
	char v[480];
	memset(v, 0, sizeof v);
	int r = onu_iocmd(fd, GPON_FIO_ONU_VERSION_GET, v, sizeof v);
	if (r != 0) {
		dprintf(2, "ERROR: can't read version from device.\n");
		close(fd);
		return -1;
	}
	v[79] = v[159] = v[239] = v[319] = v[399] = 0;   /* each 80-byte field is NUL-bounded before %s */
	dprintf(1, "driver version: %s\n", v + 0);
	dprintf(1, "fw version:     %s\n", v + 80);
	dprintf(1, "cop version:    %s\n", v + 160);
	dprintf(1, "sce version:    %s\n", v + 240);
	dprintf(1, "chip id:        %s\n", v + 320);
	close(fd);
	return 0;
}

/* -h / --help (vendor usage printer). DATA: the exact bytes of every line (strings + the -h ground-truth run). */
static void onu_usage(const char *a0)
{
	dprintf(1, "%s\n",
		"@(#)GPON ONU control, version 7.5.1.0 (c) Copyright 2017, Intel Corporation - Testpatch GPONSW-3406 v H05");
	dprintf(1, "usage: %s [options] | <cli command>\n", a0);
	dprintf(1, "example: %s vig\n", a0);
	dprintf(1, "\nto dump SCE table use: %s <format> <table> <index>\n", a0);
	dprintf(1, "where format is 'xml_table', 'json_table', 'xml_wrapper' or 'json_wrapper' and index can be -1 to dump all entries\n\n");
	dprintf(1, " --help         (-h)\t- help screen\n");
	dprintf(1, " --version      (-v)\t- version\n");
	dprintf(1, " --daemon       (-d)\t- daemon\n");
	dprintf(1, " --log-file     (-f)\t- write log to specified file\n");
	dprintf(1, " --log-console  (-c)\t- write log to console\n");
	dprintf(1, " --silence      (-s)\t- no output\n");
	dprintf(1, " --times-tamp   (-t)\t- enable the timestamp\n");
	dprintf(1, " --ioctl-dump   (-i)\t- dump ioctl as CLI command\n");
}

/*@ onu -d / --daemon (the "onud" event-FIFO logger). NOT ported, and the usage grep found NO caller: nothing in
 * unpacked/stock2/, package/, openwrt-build/openwrt/package/gpon/ or omci-utils-ng/ ever runs `onu -d`/`--daemon`
 * (the only `onud*` tokens are the CLI VERBS `onu onudls`/`onu onudea`, which go through the plain CLI path above,
 * and pon_watch/`--daemon` is a different program). The vendor onud is a standalone diagnostic that WRITES test
 * modes (omci_delay_tx_enable=1 unconditionally — it perturbs a live omcid's OMCI TX timing) and logs the event
 * FIFO in the onu_control.log replay format; our image drains that FIFO with omci_ngd and replays logs with
 * omci_simulate_sh / `omci_rules replay`. ⇒ RECOMMENDATION (orchestrator's call, W761 §12 Done-when): DROP the
 * `-d` mode via a DEVIATIONS §G row when the binary ships, rather than port ~500 lines of dead diagnostic. This
 * stub keeps the option recognised and fails loudly; it is never reached by any caller or by the harness. */
static int onu_daemon(void)
{
	dprintf(2, "onu_cli: -d (the onud event logger) is not supported\n");
	return -1;
}

/*@ The SCE table dumps (`onu <xml_table|json_table|xml_wrapper|json_wrapper> <table> <index>`). PORTED the
 * BETTER way (user directive 2026-10-12, REVERSES W790 §3 keep-dropped): a schema-driven generator in
 * src/onu_cli/onu_sce.c replaces the vendor's ~95 per-table formatters. BOTH the xml_table/json_table modes (all
 * 48 SCE tables) AND the xml_wrapper/json_wrapper modes (6 config tables via the GPE *_GET/_CFG_GET ioctls — a
 * distinct mechanism, see onu_sce.c) are byte-identical to the vendor on the exec-diff harness. SCE is fully
 * ported. sce_dump() lives in onu_sce.c. */
int sce_dump(int fd, int argc, char **argv);

static bool streq(const char *a, const char *b) { return strcmp(a, b) == 0; }

/* A long-option name match that terminates at a '=' (uClibc `--opt=value` syntax): `n` is the text after
 * "--", which may carry an "=value" tail. DATA: getopt_long splits on '='; vendor relies on it (qemu-confirmed
 * `--log-file=mylog`). */
static bool long_is(const char *n, const char *name)
{
	while (*name) { if (*n != *name) return false; n++; name++; }
	return *n == 0 || *n == '=';
}

/* Apply a -f / --log-file argument exactly as the vendor does during option parsing (DATA: 0x400b58-0x400b78,
 * qemu-confirmed). optarg >= 255 bytes -> "missing log file name" (puts, trailing \n); else copy it into the
 * static logbuf and print "using log file %s". Both lines go to STDOUT, before the device is opened. */
static void onu_set_logfile(const char *optarg)
{
	if (optarg && strlen(optarg) < 255) {
		strlcpy(g_logbuf, optarg, sizeof g_logbuf);
		g_logfile = g_logbuf;
		dprintf(1, "using log file %s\n", optarg);
	} else {
		dprintf(1, "missing log file name\n");
	}
}

static bool is_table_format(const char *s)
{
	return streq(s, "xml_table") || streq(s, "json_table") ||
	       streq(s, "xml_wrapper") || streq(s, "json_wrapper");
}

/*@ The leading-option gate (vendor main: getopt_long(…, "hvdf:csti", longopts) runs only when argv[1][0]=='-').
 * Returns 0, or -1 when getopt would have reported an error and returned '?' (caller exits 255) — the uClibc
 * messages and rc are matched (qemu-confirmed: -z, --badopt, -f/--log-file with no argument).
 *   -f/--log-file takes an argument (short attached `-fFILE`, short separate `-f FILE`, long `--log-file FILE`
 *   and long `--log-file=FILE`); a present argument runs the vendor's length check + stdout line (onu_set_logfile),
 *   an absent one prints getopt's "requires an argument" message and returns -1.
 * ⚠ RESIDUAL (W761 §12.4): the vendor's getopt_long PERMUTES argv (options float before non-options) and the CLI
 * join then reads the permuted array; this scanner stops at the first non-option word, so an INTERLEAVED
 * option+non-option line whose argv[1] is an option (e.g. `onu -s verb -i`) parses/sends in raw order, not
 * permuted order. No caller interleaves (every `onu` invocation in the image is a plain verb or leads with its
 * options, W761 §8), and the only observable effect in the CLI path would be the joined command's word order and
 * a late -s/-f being missed. Contiguous leading options (`-f FILE verb`, `-s verb`) are byte-identical. */
static int parse_options(int argc, char **argv)
{
	if (!(argc >= 2 && argv[1][0] == '-'))
		return 0;
	for (int i = 1; i < argc; i++) {
		char *a = argv[i];
		if (a[0] != '-' || a[1] == 0)
			break;                         /* a non-option word (or bare "-") ends the scan */
		if (a[1] == '-') {
			char *n = a + 2;
			if (n[0] == 0)
				break;                 /* "--" ends options */
			char *eq = n;
			while (*eq && *eq != '=') eq++;   /* split off an "=value" tail (getopt_long long syntax) */
			if (long_is(n, "help"))           g_help = 1;
			else if (long_is(n, "version"))   g_version = 1;
			else if (long_is(n, "daemon"))    g_daemon = 1;
			else if (long_is(n, "log-console")) g_console = 1;
			else if (long_is(n, "silence"))   g_silence = 1;
			else if (long_is(n, "times-tamp")) g_timestamp = 1;
			else if (long_is(n, "ioctl-dump")) g_ioctldump = 1;
			else if (long_is(n, "log-file")) {
				if (*eq == '=') onu_set_logfile(eq + 1);
				else if (i + 1 < argc) onu_set_logfile(argv[++i]);
				else {
					dprintf(2, "%s: option `--log-file' requires an argument\n", argv[0]);
					return -1;
				}
			}
			else { dprintf(2, "%s: unrecognized option `%s'\n", argv[0], a); return -1; }
		} else {
			for (char *c = a + 1; *c; c++) {
				switch (*c) {
				case 'h': g_help = 1; break;
				case 'v': g_version = 1; break;
				case 'd': g_daemon = 1; break;
				case 'c': g_console = 1; break;
				case 's': g_silence = 1; break;
				case 't': g_timestamp = 1; break;
				case 'i': g_ioctldump = 1; break;
				case 'f':
					if (c[1]) onu_set_logfile(c + 1);            /* -fFILE: the rest of the cluster */
					else if (i + 1 < argc) onu_set_logfile(argv[++i]);
					else {
						dprintf(2, "%s: option requires an argument -- %c\n", argv[0], 'f');
						return -1;
					}
					goto next_arg;                              /* the argument consumed the cluster */
				default: dprintf(2, "%s: invalid option -- %c\n", argv[0], *c); return -1;
				}
			}
		}
	next_arg: ;
	}
	return 0;
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;                                    /* applet.h prototype is 3-arg; onu uses only argc/argv */
	if (parse_options(argc, argv) < 0)
		return 2;                              /* a usage error (the message above names the option); the vendor: 255 */ /*@ W855 */

	if (g_help) { onu_usage(argv[0]); return 0; }
	if (g_version) return onu_version();
	if (g_daemon) return onu_daemon();

	int fd = onu_open();
	if (fd < 0) {
		/*@ vendor main 0x400c8c-0x400cb2 (the path a verb takes; DATA W833: mips16_dis.py + the JUMP_SLOTs + a qemu exec trace):
		 * printf (STDOUT) "oops fd %d (errno=%d)\n" with open's -1 and *__errno_location(), then fputs(0x4140e8, stderr).
		 * Until W833 ours printed both on stderr with -errno as the fd. ⚠ The vendor then close()s the -1 and EXITS 0 (s1 = 0
		 * at 0x400be6, returned at 0x400e7a); ours exits 255 as it did before W833 — an open failure is not success. */
		/* one plain line on stderr (the vendor's "oops fd -1 (errno=2)" on stdout was a debug print) */ /*@ W855 */
		dprintf(2, "onu: cannot open /dev/onu0: %s (is the GPON driver loaded?)\n", strerror(errno));
		return -1;
	}

	if (argc >= 4 && is_table_format(argv[1])) {
		int r = sce_dump(fd, argc, argv);
		close(fd);
		return r;
	}

	/* the command line exactly as the vendor joins it: argv[1..] RAW, option words included (lib/gpon cli_join.c) */
	u32 len = gpon_cli_args(cmdbuf, sizeof cmdbuf, GPON_ONU_CLI_DROP, argc - 1, argv + 1);
	int r = onu_iocmd(fd, GPON_FIO_ONU_CLI, cmdbuf, len);
	if (r != 0) {
		dprintf(2, "ERROR: can't execute command.\n");
		close(fd);
		return r;                              /* -1 → 255 */
	}

	int rc = strncmp(cmdbuf, "errorcode=0", 11) == 0 ? 0 : -1;
	if (!g_silence) {
		u32 rl = (u32)strlen(cmdbuf);
		if (rl >= GPON_ONU_IO_BUF_SIZE)
			rl = GPON_ONU_CLI_DROP;        /* vendor caps at 10599 */
		cmdbuf[rl] = 0;
		io_write_all(1, cmdbuf, rl);
		if (rl == 0 || cmdbuf[rl - 1] != '\n')
			io_write_all(1, "\n", 1);
	}
	close(fd);
	return rc;                                     /* -1 → 255 */
}
