/* SPDX-License-Identifier: GPL-2.0-only */
/*@ crash_fake_inproc.c — TEST ONLY (crash_inproc.py, TASKS #608 / W756): a STATIC musl program that carries OUR lib_hook
 * in-process exactly as OUR omcid does (the daemon's objects: omcid_hook.c + omcid_sys_hook.c + omcid_sys_crash.c) and
 * calls omio_init() first thing in main and omio_start_cycle() next (omcid_main.c: after its options, before a device
 * opens — TASKS #620), then crashes on demand.
 *
 *   /crash segv    a store to address 0x14 in fault_here(), called from crash_caller()
 *   /crash fpe     a signed `add` that overflows in overflow_here() (SIGFPE / FPE_INTOVF; qemu turns GCC's divide traps
 *                  into SIGTRAP — crash_inproc.py's LIMITS)
 *   /crash abrt    musl's abort() (SIGABRT raised by the process itself)
 *   /crash idle    nothing: prints "fake: idle start <OMIO_START_*> crashed <0|1> dg <omio_start_dg>" and exits 0 (the omcid procd starts after a
 *                  crash or a restart — omio_start_cycle is the test)
 * --wrap=ioctl is the driver (as crash_drv.c was for the .so, deleted with src/omci_io at TASKS #632 step 3). The line flag is
 * the fake's own: enabled at the start unless /fake_line_off exists, set by `onules N` and by FIO_ONU_LINE_ENABLE_SET.
 * GPON_FIO_ONU_CLI logs "CLI <command>" on fd 1 and answers "onuleg " with "errorcode=0 enable=<the flag>", anything else
 * with "errorcode=0"; TASKS #688 (W1092) — the typed requests of the leave (omng_line_leave) log "CLI ioctl <name> [<args>]":
 * line_enable_set <v> / line_enable_get / ploam_state_get (O5 while /fake_o5 exists, else O1) / gtc_status_get (ONU-ID 0x2a
 * at word 7) / gtc_ploam_send <the 13 bytes in hex>. Each line is followed by "CLIT <CLOCK_MONOTONIC ms>"; any other request
 * returns -ENOTTY. */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "omcid_hook.h"
#include "../../../tests/wrap_musl.h"            /*@ the fakes below wrap musl's functions (TASKS #608 (2), W833) */

void abort(void);

static int g_line = -1;          /* the line flag (-1 = not read yet: /fake_line_off decides) */

static bool exists(const char *p)
{
	int f = open(p, O_RDONLY, 0);
	if (f >= 0) close(f);
	return f >= 0;
}

static void logline(const char *what)
{
	dprintf(1, "CLI %s\nCLIT %llu\n", what, (unsigned long long)mono_ms());   /* when (the 200 ms gap, the grace) */
}

/* the leave's typed requests (src/common/omng_line.h's ids) */ /*@ TASKS #688 */
static int fake_typed(u32 req, struct gpon_exchange *x)
{
	u8 *b = x->p_data;
	char t[64];
	x->error = 0;
	switch (req) {
	case 0x80040107u:                                   /* FIO_ONU_LINE_ENABLE_SET */
		if (x->length != 4) return -EINVAL;
		g_line = *(u32 *)b != 0;
		snprintf(t, sizeof t, "ioctl line_enable_set %d", g_line);
		logline(t);
		return 0;
	case 0x40040108u:                                   /* FIO_ONU_LINE_ENABLE_GET */
		if (x->length != 4) return -EINVAL;
		*(u32 *)b = (u32)g_line;
		logline("ioctl line_enable_get");
		return 0;
	case 0x400c0604u: {                                 /* FIO_PLOAM_STATE_GET */
		u32 st[3] = { exists("/fake_o5") ? 5u : 1u, 4u, 9u };
		if (x->length != 12) return -EINVAL;
		memcpy(b, st, sizeof st);
		logline("ioctl ploam_state_get");
		return 0;
	}
	case 0x402c0304u:                                   /* FIO_GTC_STATUS_GET: onu_id = word 7 */
		if (x->length != 44) return -EINVAL;
		memset(b, 0, 44);
		b[31] = 0x2a;
		logline("ioctl gtc_status_get");
		return 0;
	case 0x800d030du: {                                 /* FIO_GTC_PLOAM_SEND */
		if (x->length != 13) return -EINVAL;
		int n = snprintf(t, sizeof t, "ioctl gtc_ploam_send ");
		for (u32 i = 0; i < 13; i++) n += snprintf(t + n, sizeof t - (size_t)n, "%02x", b[i]);
		logline(t);
		return 0;
	}
	}
	return -ENOTTY;
}

static int fake_ioctl(int fd, u32 req, void *arg)
{
	struct gpon_exchange *x = arg;
	const char *r = "errorcode=0";
	char *d;
	u32 n;
	(void)fd;
	if (g_line < 0) g_line = exists("/fake_line_off") ? 0 : 1;
	if (!x || !x->p_data)
		return -ENOTTY;
	if (req != GPON_FIO_ONU_CLI)
		return fake_typed(req, x);
	d = x->p_data;
	logline(d);
	if (str_startswith(d, "onuleg"))
		r = g_line ? "errorcode=0 enable=1" : "errorcode=0 enable=0";
	else if (str_startswith(d, "onules "))
		g_line = d[7] != '0';
	n = (u32)strlen(r);
	memcpy(d, r, n + 1);
	x->length = n + 1;
	x->error = 0;
	return 0;
}

void fault_here(void);
void crash_caller(void);
int overflow_here(int a);

__attribute__((noinline)) void fault_here(void)
{
	volatile int *p = (volatile int *)0x14;
	__asm__("" : "+r"(p));                         /* laundered: GCC's bounds warning on a literal address */
	*p = 1;
}

/* the caller whose return address the line must map (ra) */
__attribute__((noinline)) void crash_caller(void)
{
	fault_here();
	io_write_str(1, "fake: survived the fault\n");
}

__attribute__((noinline)) int overflow_here(int a)
{
	int r;
	__asm__ volatile("add %0, %1, %2" : "=r"(r) : "r"(a), "r"(1));
	return r;
}

int main(int argc, char **argv)
{
	const char *s = argc > 1 ? argv[1] : "";
	bool crashed = false;
	int sc;
	omio_init();                                   /* omcid_main.c's first statement */
	sc = omio_start_cycle(&crashed);               /* omcid_main.c: after the options, before any device opens */
	if (s[0] == 'i') {
		dprintf(1, "fake: idle start %d crashed %d dg %u\n", sc, crashed ? 1 : 0, (unsigned)omio_start_dg());
		return 0;
	}
	if (s[0] == 's')
		crash_caller();
	else if (s[0] == 'f')
		dprintf(1, "fake: sum %d\n", overflow_here(0x7fffffff));
	else if (s[0] == 'a')
		abort();
	io_write_str(1, "fake: end of main\n");
	return 0;
}

WM_WRAP_IOCTL(fake_ioctl)
