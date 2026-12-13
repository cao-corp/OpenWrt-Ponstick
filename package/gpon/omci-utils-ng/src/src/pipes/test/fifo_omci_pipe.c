/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fifo_omci_pipe.c — TEST ONLY (pipes_test.py, W914): the lib_cli FIFO engine (pipe_client.c + pipe_cli.c — ocal_pipe's
 * transport, shipped) under the name omci_pipe, as omci_pipe ran it until W914. pipes_test.py keeps proving the engine's fixes
 * (SPEC_PIPES R1-R12, W489 F-06 .. F-10, TASKS #516, W821) on the stock2 omci_pipe scenarios that found them. Not installed:
 * the shipped omci_pipe is the front end of omcid's ubus method `cli` (src/pipes/omci_pipe.c; omci_pipe_fe.py) — omcid has
 * ONE transport since TASKS #658 D3. */
#include "pipe_cli.h"
int main(int argc, char **argv, char **envp);

static int send_fifo(int num, const char *req, u32 len)
{
	struct pc_cfg c;
	pc_cfg_init(&c, "omci", num, "response", "OMCI_PIPE");   /* omcid ignored SIGPIPE: no drain child */
	return pc_transact(&c, req, len);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return pc_cli_main(argc, argv, "omci", "omcid", "0|1|2", send_fifo);
}
