/* SPDX-License-Identifier: GPL-2.0-only */
/*@ css_env_test.c — ocal_calibration_status_set (h_css) on ONE input from the command line, inside
 * src/ocal/test/css_env_test.py's chroot (a FILE-backed env, /etc/fw_env.config naming it): the handler's REAL write — since
 * W1363 omng_env.h's write sequence in this process — on a real env image. Prints "reply=<the reply text>". The driver compares
 * the env before / after: only goi_calibrated may ever change (W523 envguard style, #CLONE-DELTA(ocal mtd1 fail-close)).
 *   ocal_css_test '<input>'    (built by src/ocal/tool.mk, OCAL_MTD_WRITE=0: a file env only) */
#include "ocal.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>
int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	char buf[1024];
	strbuf sb;
	sb_init(&sb, buf, sizeof buf);
	h_css(-1, argc > 1 ? argv[1] : "", &sb);
	for (u32 i = 0; i < sb.len; i++) if (buf[i] == '\n') buf[i] = ' ';
	dprintf(1, "reply=%.*s\n", (int)sb.len, buf);
	return 0;
}
