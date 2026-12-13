/* SPDX-License-Identifier: GPL-2.0-only */
/*@ goi_save_test.c — ocal_optic_drv_init's goi_config sanitizer (og_sanitize, ocal_goi.c) once, inside
 * src/ocal/test/goi_save_test.py's chroot: it rewrites /etc/config/goi_config and /etc/optic/goi_table_vapd_bd.csv. With
 * `--fsize N` every regular-file write past N bytes fails (RLIMIT_FSIZE, SIGXFSZ ignored) — a full overlay in miniature;
 * the driver then checks both files are as they were (#CLONE-DELTA(ocal goi atomic save)).
 *   ocal_goi_save_test [--fsize N]    (built by src/ocal/tool.mk) */
#include "ocal.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc == 3 && strcmp(argv[1], "--fsize") == 0) {
		struct rlimit rl = { (rlim_t)strtoul(argv[2], 0, 10), (rlim_t)strtoul(argv[2], 0, 10) };
		signal(SIGXFSZ, SIG_IGN);
		if (setrlimit(RLIMIT_FSIZE, &rl) != 0) {
			dprintf(1, "setrlimit failed\n");
			return 2;
		}
	}
	bool cal = false;
	int vn = 0;
	u32 ver[3] = { 0, 0, 0 };
	int r = og_sanitize(&cal, &vn, ver);
	fflush(stdout);
	dprintf(1, "sanitize=%d calibrated=%d\n", r, cal);
	return 0;
}
