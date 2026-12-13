/* SPDX-License-Identifier: GPL-2.0-only */
/* mon_vsleep.c — TEST ONLY (never shipped): `mon_vsleep MS` sleeps MS milliseconds on the monitor sandbox's clock.
 * Under the player's virtual clock (/cfg/w476/vc/now present) the sleep is a park on V (mon_vclock.c), so a stub that must
 * be SLOW — procd answering the watchdog stop late (cfg ubus.-t.delay), a slow sector erase in the env write (fwslow: stock2's fw_setenv, our monitor's `--env-write` child) — takes
 * virtual time, deterministically; without it (stock2's sbs leg, a --real run) it is a plain real sleep. Exit 0, or 2 on a
 * bad argument. Linked like monitor_sim: this file + mon_vclock.o + librt.a with the clock wraps (tool.mk MON_VCLOCK_WRAP). */ /*@ W817 */
#include "base/base.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	u32 ms;
	(void)envp;
	if (argc != 2 || parse_u32_full(argv[1], 10, &ms) != 0) {
		io_write_str(2, "usage: mon_vsleep MS\n");
		return 2;
	}
	return mono_sleep_ms(ms) == 0 ? 0 : 1;
}
