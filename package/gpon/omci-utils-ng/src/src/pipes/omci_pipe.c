/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omci_pipe — the command line of OUR omcid, with the syntax of stock2's /opt/lantiq/bin/omci_pipe:
 *   omci_pipe [0] <command> [args...]      (the vendor's pipe number 0 may be given; omcid has no other)
 * The arguments joined by one space are ONE request to omcid's ubus method `cli` (W914, TASKS #658 D3: omcid has ONE transport —
 * until W914 a lib_cli FIFO transaction on /tmp/pipe/omci_0_{cmd,ack}); stdout = the reply, byte for byte as before; rc 0 / 1.
 * Env: OMCI_PIPE_TOTAL_MS (the whole call, a long reply's pages included; default 30000). See omci_cli_call.h. */
#include "pipe_cli.h"
#include "omci_cli_call.h"
int main(int argc, char **argv, char **envp);

static int send_cli(int num, const char *req, u32 len)
{
	struct omci_cli_out out = { 1, NULL, 0, 0 };
	if (num != 0) {
		char d[12];
		pc_say(2, "Error: omcid has only pipe 0 (pipe ", pc_itoa(num, d), " asked); nothing sent\n", NULL);
		return 1;
	}
	return omci_cli_call(req, len, &out, omci_cli_total_ms(), 2);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return pc_cli_main(argc, argv, "omci", "omcid", "0", send_cli);
}
