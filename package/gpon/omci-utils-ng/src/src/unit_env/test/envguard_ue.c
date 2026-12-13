/* SPDX-License-Identifier: GPL-2.0-only */
/*@ envguard_ue.c — W844 (TASKS #637): the FOURTH env writer of the tree, `omng unit_env`'s (W841 restore, W844 reset), on ONE batch
 * from the command line inside src/common/envguard_test.py's chroot (a FILE-backed env; UNIT_ENV_MTD_WRITE is off here):
 *   envguard_ue restore|reset|reset-unarmed NAME=VALUE [NAME=VALUE ...]       (an empty VALUE deletes)
 * Each argument becomes a row the way the engine's planners make them — a delete of an absent variable or a set to the value it
 * already has is no row at all (set_or_keep) — and EVERY row goes through the rule the engine applies before its one write:
 *   restore        ue_write_ok, this module's own archive (calibration + chip match)
 *   reset          ue_reset_write_ok, phase B from an env whose marker names the booting slot (the envguard exception ARMED)
 *   reset-unarmed  ue_reset_write_ok, phase B without that marker (unarmed)
 * then omng_uenv_setvars. Prints "rc=<-1 refused by the rule | 0 written or nothing to write | the writer's error>"; the driver
 * compares the env file before/after. */
#include "ue.h"
#include "omng_env.h"
#include "omng_unitsnap.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc < 2) return 2;
	const char *mode = argv[1];
	static char buf[8][128];
	static struct ue_row rows[8];
	const char *n[8], *v[8];
	u32 k = 0, nr = 0;
	static struct omng_uenv x;
	int r = omng_uenv_open(&x, NULL, NULL, 0, true, OMNG_UENV_RT_LOCK, "envguard_ue");
	if (r) { dprintf(1, "rc=%d\n", r); return 0; }
	u32 hdr = x.e.redundant ? 5 : 4;
	const u8 *now = x.e.img[x.e.current] + hdr;
	u32 nl = x.e.envsize - hdr;
	for (int i = 2; i < argc && k < 8; i++) {
		const char *eq = strchr(argv[i], '=');
		if (!eq) continue;
		strlcpy(buf[k], argv[i], MIN(sizeof buf[k], (size_t)(eq - argv[i] + 1)));
		const char *cur = uenv_get(now, nl, buf[k]);
		bool set = eq[1] != 0;
		if (set ? str_eq(cur, eq + 1) : cur == NULL) continue;   /* no change: the planners make no row */
		rows[nr++] = (struct ue_row){ buf[k], ue_class_of(buf[k]), set ? UE_A_SET : UE_A_DELETE, set ? eq + 1 : NULL, "t" };
		n[k] = buf[k];
		v[k] = eq + 1;
		k++;
	}
	struct ue_unit same;
	ue_unit_decide(&same, UE_V_MATCH, UE_V_MATCH, UE_V_UNKNOWN);
	struct ue_rw w = { UE_RW_RUN, 0, str_eq(mode, "reset"), NULL };
	for (u32 i = 0; i < nr; i++) {
		bool present = uenv_get(now, nl, rows[i].name) != NULL;
		/*@ (no snapshot: this module's own archive then writes no identity variable at all, W876) */
		bool ok = str_eq(mode, "restore") ? ue_write_ok(&rows[i], &same, NULL, present) : ue_reset_write_ok(&rows[i], &w, present);
		if (!ok) {
			omng_uenv_release(&x);
			dprintf(1, "rc=-1\n");
			return 0;
		}
	}
	bool written = false;
	char why[200];
	r = k ? omng_uenv_setvars(&x, n, v, k, &written, why, sizeof why) : 0;
	omng_uenv_release(&x);
	dprintf(1, "rc=%d\n", r);
	return 0;
}
