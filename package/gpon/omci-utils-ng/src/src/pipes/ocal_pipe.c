/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ocal_pipe — drop-in for stock2's /opt/lantiq/bin/ocal_pipe: one request to ocal's lib_cli pipe
 * /tmp/pipe/ocal_<n>_{cmd,ack} (ocal serves pipes 0, 1 and 2). Usage (unchanged): ocal_pipe [0|1|2] <command> [args...]
 * Env: OCAL_PIPE_TIMEOUT_MS (default 3000), OCAL_PIPE_TOTAL_MS (default 30000). Stock's 3 s PER CHUNK is gone: once
 * the first byte came, a reply is read to EOF within the total budget, so a gap inside it is not reported as a
 * failure (O02). ocal ignores no signal (SPEC_PIPES R10: no signal()/sigaction() import; its inherited SIGPIPE
 * disposition is Q7, unmeasured), so leaving before its reply ends would kill it by SIGPIPE, as stock ocal_pipe
 * does. Ours never leaves it that way: on a first-byte or total timeout we exit with stock's rc 1 and text at stock's
 * time, and a detached child keeps reading the reply to EOF (bounded by PC_OCAL_DRAIN_MS, 10 min; no writer within
 * 5 s = nothing to protect) — W489 F-07. */
#include "pipe_cli.h"
int main(int argc, char **argv, char **envp);

static int send_fifo(int num, const char *req, u32 len)
{
	struct pc_cfg c;
	pc_cfg_init(&c, "ocal", num, "OCAL response", "OCAL_PIPE");
	c.drain_ms = PC_OCAL_DRAIN_MS;
	return pc_transact(&c, req, len);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return pc_cli_main(argc, argv, "ocal", "ocal (the optical calibration server)", "0|1|2", send_fifo);
}
