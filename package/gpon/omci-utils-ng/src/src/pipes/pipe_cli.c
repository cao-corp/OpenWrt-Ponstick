/* SPDX-License-Identifier: GPL-2.0-only */
/*@ pipe_cli.c — the command line shared by omci_pipe and ocal_pipe (drop-ins for stock2's Wake-built ELFs; W474).
 *
 * Stock contract kept (SPEC_PIPES §2.2, §4.1 C1-C5): argv[1] exactly "0", "1" or "2" is the pipe number and is
 * dropped; the remaining args are joined by ONE space and "\n" is appended = one request; stdout = the reply bytes
 * verbatim; rc 0 / 1; the stock stderr texts. Fixed (C7): an argument containing '\n' is refused instead of
 * injecting a second server command (R7); a request over 63999 bytes is refused instead of being cut silently at
 * 4095 without its newline (R8). The request goes to the caller's transport: ocal_pipe's lib_cli FIFO (pipe_client.c),
 * omci_pipe's ubus method of omcid (`cli`, omci_cli_call.c — W914, TASKS #658 D3: omcid has ONE transport).
 *
 * (W914: `omci_pipe --batch MARK` — W714 P5, r626: requests on stdin, one transaction each, MARK<k>:<rc> after each — went.
 * Its one consumer, model.uc's run_batch, left the unit with #658 W910 (the model reads omcid's API), and over the `cli`
 * method a batch saves no process: each request is one ubus call either way. `--batch` is now an unknown option.)
 */
#include "pipe_client.h"
#include "pipe_cli.h"
#include "str/str.h"
#include <string.h>

static char req[PC_REQ_MAX + 1];
_Static_assert(PC_REQ_MAX == 63999u, "the too-long message below spells the limit out");
#define PC_TOO_LONG "Error: command too long (max 63999 bytes incl. newline); nothing sent\n"

/*@ W855: the client's own usage. A server command never starts with '-', so a first word that does is the CLIENT's option:
 * --help / -h the usage on stdout (rc 0) — until W855 `omci_pipe --help` sent "--help" to omcid as a command — and any
 * other one a usage error naming it (rc 2). */
static void usage(int fd, const char *name, const char *server, const char *nums)
{
	pc_say(fd, "usage: ", name, "_pipe [", nums, "] <command> [arguments]\n"
	       "  sends one command to ", server, " and prints its answer; '", name, "_pipe help' lists the commands.\n", NULL);
	if (str_eq(nums, "0"))
		pc_say(fd, "  0: the pipe number of the vendor's command line (", server, " has only 0; it may be left out).\n", NULL);
	else
		pc_say(fd, "  ", nums, ": the pipe to use (default 0).\n", NULL);
}

int pc_cli_main(int argc, char **argv, const char *name, const char *server, const char *nums, pc_send_fn send)
{
	pc_process_init();
	int num = 0, i = 1;
	if (argc > 1 && (str_eq(argv[1], "0") || str_eq(argv[1], "1") || str_eq(argv[1], "2"))) {
		num = argv[1][0] - '0';
		i = 2;
	}
	if (i < argc && argv[i][0] == '-' && argv[i][1]) {
		if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage(1, name, server, nums);
			return 0;
		}
		pc_say(2, name, "_pipe: unknown option '", argv[i], "' (a command never starts with -); nothing sent\n", NULL);
		usage(2, name, server, nums);
		return 2;
	}
	strbuf sb;
	sb_init(&sb, req, sizeof req);           /* holds at most PC_REQ_MAX bytes + NUL */
	for (int k = i; k < argc; k++) {
		if (strchr(argv[k], '\n')) {
			char d[12];
			pc_say(2, "Error: newline in argument ", pc_itoa(k, d), " (it would inject a second ", name,
			       " command); nothing sent\n", NULL);
			return 1;
		}
		sb_puts(&sb, argv[k]);
		if (k < argc - 1) sb_putc(&sb, ' ');
	}
	sb_putc(&sb, '\n');
	if (!sb_ok(&sb)) {
		pc_say(2, PC_TOO_LONG, NULL);
		return 1;
	}
	return send(num, req, sb.len);
}
