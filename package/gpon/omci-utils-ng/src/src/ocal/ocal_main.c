/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ocal_main.c — the `ocal` command line (TASKS #657 C6, W933).
 *
 * The optical calibration server is a MODULE of omci_ngd since W933 (src/omci_ngd/ngd_mod.h; ocal_cli.c ocal_module_run): one
 * way to run it, never a second server on the same FIFOs. The omng applet `ocal` therefore only says where it runs (its help,
 * rc 0; an argument, rc 2 — W855; bare, rc 1 on stderr). The TEST builds (build/mips/ocal_test and its mutants,
 * -DOCAL_HOSTED_TEST) run the server on the supervisor's module host instead (ngd_mod_host_main: its thread, the process
 * holding just this module, SIGTERM its end as for the vendor's — rc 143), which the vendor exec-diff harness drives. */
#include "ocal.h"
#include "str/str.h"
#include <stdio.h>
#ifdef OCAL_HOSTED_TEST
#include "ngd_mod.h"
#endif

static const char ocal_main_usage[] =
	"usage: ocal\n"
	"The optical calibration server. It runs inside omci_ngd (/etc/init.d/omci_ngd) and takes commands\n"
	"on /tmp/pipe/ocal_0_cmd .. ocal_2_cmd; send them with ocal_pipe, e.g.\n"
	"  ocal_pipe help\n"
	"This command starts nothing.\n"
	"  -h, --help   show this text\n";

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc > 1) {
		if (str_eq(argv[1], "--help") || str_eq(argv[1], "-h")) {
			dprintf(1, "%s", ocal_main_usage);
			return 0;
		}
		dprintf(2, "ocal: unknown argument '%s' (it takes none)\n%s", argv[1], ocal_main_usage);
		return 2;
	}
#ifdef OCAL_HOSTED_TEST
	static struct ngd_mod m = { .name = "ocal", .run = ocal_module_run };
	return ngd_mod_host_main(&m);
#else
	dprintf(2, "ocal: the optical calibration server runs inside omci_ngd (/etc/init.d/omci_ngd); "
		   "send it commands with ocal_pipe\n");
	return 1;
#endif
}
