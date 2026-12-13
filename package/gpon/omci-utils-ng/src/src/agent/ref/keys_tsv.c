/* SPDX-License-Identifier: GPL-2.0-only */
/*@ keys_tsv.c — the host build of `config_onu keys` for the agent reference's generator (W1280, TASKS #777 R3): it prints what
 * gk_keys_tsv() makes — the one printer `config_onu keys` runs (src/common/gpon_keys_tsv.c) — so gen_ref.py reads the program's
 * own serialisation of the option table, never a parse of the C source. The form of gpon.onu.persona names no
 * library here (config_onu asks omcid first; the reference does not print those forms).
 *   build/host/keys_tsv          the table on stdout; rc 0, 1 when it does not fit or cannot be written, 2 with an argument */
#include "../../common/gpon_keys.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
	static char out[512 * 1024];
	size_t n;
	(void)argv;
	if (argc > 1) {
		fprintf(stderr, "keys_tsv: no arguments (it prints the option table as `config_onu keys` does)\n");
		return 2;
	}
	if (!gk_keys_tsv(out, sizeof out, &n)) {
		fprintf(stderr, "keys_tsv: the option table does not fit %zu bytes\n", sizeof out);
		return 1;
	}
	return fwrite(out, 1, n, stdout) == n && fflush(stdout) == 0 ? 0 : 1;
}
