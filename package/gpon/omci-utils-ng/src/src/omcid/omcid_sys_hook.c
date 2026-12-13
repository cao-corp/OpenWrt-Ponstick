/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_sys_hook.c — OUR omcid's OMCI hook, its SYS half: omio_init, what omcid_main.c calls first — the crash fail-fast
 * (omcid_sys_crash.c), then the PURE half (omcid_hook.c: the routing, the record points, the OMCI counters). omcid_api.c's dev_ioctl hands omio_hook() exactly the two
 * OMCI ids (omcid_hook.h omio_hook_id), with ioctl behind it. (TASKS #658 F19, W907: the two halves were one file, which the
 * sandboxes #included with OMCID_HOOK_SANDBOX and a renamed clock_gettime; they link omcid_hook.c now.)
 * OMCID-FIX(hook in-process): where stock2's omcid runs lib_hook.so as its first DT_NEEDED (DT_INIT before libc's own init;
 * signal()/sigaction() interposed for the five crash signals, its own SIGSEGV park handler recorded and never run), ours
 * runs omio_init at the top of main (after musl's start-up) and interposes nothing (src/omcid installs no crash handler, so
 * the evidence line never carries "; the program's handler … not run"). Design, not a bug fix.
 */
#include "omcid_hook.h"

void omio_crash_init(void);

void omio_init(void)
{
	omio_crash_init();          /* the crash signals' handler (omcid_sys_crash.c) */ /*@ W756 */
	omio_hook_init();
}
