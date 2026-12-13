/* SPDX-License-Identifier: GPL-2.0-only */
/* gtop_sim.c — TEST ONLY: the fake /dev/onu0 behind gtop_cli_test. gtop issues
 * FIO_GPE_CAPABILITY_GET at device-open and FIO_GPE_SCE_STATUS_GET per group (both _IOR, 28 B) — this recorder
 * records them as "onu" byte-identically to tools/vendor_exec_diff/fakedev.c and zero-fills the reply the applet
 * ignores. See src/top/top_sim.c for the shared logic. */ /*@ TASKS #589, W761 §11.2 */
#define TOP_SIM_DNAME "onu"
#include "../top/top_sim.c"
