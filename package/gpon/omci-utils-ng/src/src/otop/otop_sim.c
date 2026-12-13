/* SPDX-License-Identifier: GPL-2.0-only */
/* otop_sim.c — TEST ONLY: the fake /dev/optic0 behind otop_cli_test. otop issues NO GPON
 * ioctl on the ported (proc-group / -h / -v) paths, so this recorder fires only for a future formatted-group port;
 * it records as "optic" to match tools/vendor_exec_diff/fakedev.c. See src/top/top_sim.c for the shared logic. */ /*@ TASKS #589, W761 §11.2 */
#define TOP_SIM_DNAME "optic"
#include "../top/top_sim.c"
