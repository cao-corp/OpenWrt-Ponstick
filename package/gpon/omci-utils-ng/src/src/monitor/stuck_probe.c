/* SPDX-License-Identifier: GPL-2.0-only */
/*@ stuck_probe.c — TEST ONLY (TASKS #632 step 3, W830): the monitor's omcid-stuck check, as the monitor runs it, on a REAL omcid.
 *
 *   mon_stuck_probe <omcid.json> <onu status file> <seconds> [<o5 file>]
 *
 * Once a second (CLOCK_MONOTONIC): omcid's status document -> mon_stuck_doc (the monitor's parse: its `omci` counts and its
 * pid), the instance = that pid while it is alive (kill(pid, 0): the daemon runs under qemu-user here, so /proc/<pid>/exe names
 * qemu — the monitor's exe test is the sandbox suite's, src/monitor/sbx), mon_stuck_page / mon_stuck_drv (the verdicts) with the
 * driver's count read from <onu status file> ("OMCI downstream = N": mon_onu_status_omci_down, the monitor's parse); O5 unless
 * <o5 file> exists and holds 0. One line per second on stdout:
 *     t=<s> doc=<0|1> pid=<n> down=<n> req=<n> rsp=<n> drv=<n|-> verdict=<-|A|B>
 * with the verdict's own figures after an A / B. Driven by tools/omcid_exec_diff/api_xdiff.py --checks stuck. rc 0. */
#include "mon_core.h"
#include "../common/omng_status.h"   /* OMNG_OMCID_DOC_MAX: the monitor's bound */
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <signal.h>

static char doc[OMNG_OMCID_DOC_MAX], st[8192];   /* omcid.json read with the monitor's bound (omng_status.h) */

static bool drv_read(const char *path, u32 *v)
{
	long n = io_read_file(path, st, sizeof st);
	return n > 0 && mon_onu_status_omci_down(st, v);
}

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	struct mon_stuck s;
	u32 secs, gen = 0, t0, t;
	s32 cur = 0;
	(void)envp;
	if (argc < 4 || parse_u32_full(argv[3], 10, &secs)) {
		dprintf(2, "usage: mon_stuck_probe <omcid.json> <onu status file> <seconds> [<o5 file>]\n");
		return 2;
	}
	memset(&s, 0, sizeof s);
	t0 = (u32)(mono_ms() / 1000u);
	for (t = 0; t <= secs; t++) {
		struct mon_stuck_in in = { 0, 0, 0, 0, 0 };
		s32 pid = 0;
		u32 drv = 0;
		bool o5 = true, ok, have_drv = false;
		char v = '-';
		long n = io_read_file(argv[1], doc, sizeof doc);
		u32 now = (u32)(mono_ms() / 1000u) - t0 + 1u;
		if (argc > 4) {
			char o[8];
			if (io_read_file(argv[4], o, sizeof o) > 0 && o[0] == '0') o5 = false;
		}
		ok = n > 0 && mon_stuck_doc(doc, (u32)n, &in, &pid);
		{
			s32 inst = ok && pid > 0 && kill((int)pid, 0) == 0 ? pid : 0;
			if (inst != cur) {                          /* the monitor's instance rule (monitor.c stuck_check) */
				cur = inst;
				if (++gen == 0) gen = 1;
				memset(&s, 0, sizeof s);
			}
		}
		enum mon_stk k = mon_stuck_page(&s, now, o5, ok, cur ? gen : 0u, ok ? &in : NULL);
		if (k == MON_STK_DEAF) {
			v = 'B';
		} else if (k == MON_STK_READ && (have_drv = drv_read(argv[2], &drv)) && mon_stuck_drv(&s, now, drv)) {
			v = 'A';
		}
		if (!have_drv) have_drv = drv_read(argv[2], &drv);
		if (have_drv)
			dprintf(1, "t=%u doc=%d pid=%d down=%u req=%u rsp=%u drv=%u verdict=%c", now, ok, (int)cur, in.down, in.req,
				   in.rsp, drv, v);
		else
			dprintf(1, "t=%u doc=%d pid=%d down=%u req=%u rsp=%u drv=- verdict=%c", now, ok, (int)cur, in.down, in.req,
				   in.rsp, v);
		if (v == 'A')
			dprintf(1, " frames=%u stood_s=%u", s.drv_n, now - s.pg_since);
		else if (v == 'B')
			dprintf(1, " requests=%u unanswered_s=%u", s.rq_n, now - s.rs_since);
		dprintf(1, "\n");
		mono_sleep_ms(1000);
	}
	return 0;
}
