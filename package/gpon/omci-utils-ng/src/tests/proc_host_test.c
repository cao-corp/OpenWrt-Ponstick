/* SPDX-License-Identifier: GPL-2.0-only */
/*@ proc_host_test.c — TASKS #673: lib/proc's proc_spawn ALWAYS starts its child clean — no signal blocked, every signal at its
 * default — whatever the calling thread blocks and the process ignores, so proc_wait's SIGTERM (after a deadline) stops the
 * child within the grace instead of the SIGKILL 500 ms later. Run from a thread that blocks EVERY signal with SIGPIPE ignored
 * (an omci_ngd module thread's conditions, ngd_mod.h): proc_spawn + proc_wait, proc_capture (ocal's fw_setenv path: ocal_cli.c
 * h_css spawns fw_setenv through proc_capture — src/ocal/test/css_env_test.c wraps exactly that call), opt.keep and opt.setsid.
 * W1056 (TASKS #677): proc_wait's back-off sleeps — none while the child runs on the pidfd path, after the exit report only
 * while the zombie cannot be reaped yet (a ptracer holds it: modelled by this file's waitpid), none attributed to an exit on
 * the fallback.
 * A NATIVE host build of lib/proc (tests/host_sys_shim.c: why not qemu). The child is this binary itself, started as
 * ./fake_child (a symlink in WORKDIR): it reports its signal state and its descriptors, then sleeps.
 *
 *   make -C omci-utils-ng test-proc-host           (this test, then tests/proc_host_mutate.py's mutants)
 *   build/host/proc_host_test WORKDIR              rc 0 every check passed · 1 a check failed · 2 broken probe */
#define _GNU_SOURCE
#include "base/base.h"
#include "proc/proc.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int fails, checks;
static void expect(int ok, const char *what)
{
	checks++;
	if (!ok) fails++;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}
/*@ W1056: waitpid as lib/proc sees it (this executable's definition binds ahead of the C library's). While hold_reaps > 0, a
 * WNOHANG wait for a child that HAS exited answers 0 — the zombie exists and the caller cannot reap it yet, which is what a
 * ptracer holding it does (kernel/exit.c wait_consider_task: "a zombie ptracee is only visible to its ptracer"; measured
 * under suite_stamp's strace, W1056). Each such answer uses one hold; otherwise the real wait4. */
static int hold_reaps;
pid_t waitpid(pid_t pid, int *st, int opt);
pid_t waitpid(pid_t pid, int *st, int opt)
{
	if (hold_reaps > 0 && (opt & WNOHANG) && pid > 0) {
		siginfo_t si;
		memset(&si, 0, sizeof si);
		if (waitid(P_PID, (id_t)pid, &si, WEXITED | WNOHANG | WNOWAIT) == 0 && si.si_pid == pid) {
			hold_reaps--;
			return 0;
		}
	}
	return (pid_t)syscall(SYS_wait4, pid, st, opt, NULL);
}

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* THE CHILD: prints SigBlk / SigIgn of its status, its session and whether descriptor argv[2] is open, then sleeps argv[1] s */
static int child_main(int argc, char **argv)
{
	char st[4096], out[512];
	int n = 0;
	FILE *f = fopen("/proc/self/status", "r");
	if (!f) return 90;
	size_t k = fread(st, 1, sizeof st - 1, f);
	fclose(f);
	st[k] = 0;
	for (char *l = strtok(st, "\n"); l; l = strtok(NULL, "\n"))
		if (!strncmp(l, "SigBlk:", 7) || !strncmp(l, "SigIgn:", 7)) n += snprintf(out + n, sizeof out - n, "%s\n", l);
	n += snprintf(out + n, sizeof out - n, "sid:%d pid:%d\n", (int)getsid(0), (int)getpid());
	if (argc > 2) n += snprintf(out + n, sizeof out - n, "fd%s:%s\n", argv[2], fcntl(atoi(argv[2]), F_GETFD) < 0 ? "closed" : "open");
	if (write(1, out, (size_t)n) < 0) return 91;
	close(1);                                                  /* proc_capture reads to EOF: the report is complete now */
	double sl = argc > 1 ? atof(argv[1]) : 0;
	struct timespec ts = { (time_t)sl, (long)((sl - (time_t)sl) * 1e9) };
	while (nanosleep(&ts, &ts) < 0 && errno == EINTR) {}
	return 0;
}

static void *body(void *arg)
{
	char buf[1024], fdarg[16];
	int st = 0;
	(void)arg;
	/* 1. proc_capture (ocal's fw_setenv path): the child's report — nothing blocked, nothing ignored, the caller's session */
	const char *const a1[] = { "./fake_child", "0", NULL };
	long r = proc_capture(a1, buf, sizeof buf, 3000, &st);
	expect(r > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0, "proc_capture: the child ran and exited 0");
	expect(strstr(buf, "SigBlk:\t0000000000000000\n") != NULL, "proc_capture: no signal blocked in the child (the thread blocks all)");
	expect(strstr(buf, "SigIgn:\t0000000000000000\n") != NULL, "proc_capture: no signal ignored in the child (the process ignores SIGPIPE)");
	char me[32];
	snprintf(me, sizeof me, "sid:%d ", (int)getsid(0));
	expect(strstr(buf, me) != NULL, "proc_capture: the child stays in the caller's session (no setsid asked)");
	/* 2. the deadline: SIGTERM must end the child within the 500 ms grace (blocked, it lasts until the SIGKILL) */
	const char *const a2[] = { "./fake_child", "10", NULL };
	double t0 = now_ms();
	r = proc_capture(a2, buf, sizeof buf, 200, &st);
	double dt = now_ms() - t0;
	expect(r == -ETIMEDOUT && dt < 600.0, "proc_capture past its deadline: SIGTERM ends the child within the grace (ocal's fw_setenv path)");
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int pid = proc_spawn(a2, NULL, &io, NULL);
	t0 = now_ms();
	r = pid > 0 ? proc_wait(pid, 200) : pid;
	dt = now_ms() - t0;
	expect(r == -ETIMEDOUT && dt < 600.0, "proc_spawn + proc_wait past the deadline: SIGTERM ends the child within the grace");
	/* 3. opt.keep: a close-on-exec descriptor named there is open in the child at its own number; one not named is closed */
	int kfd = open("/dev/null", O_RDONLY | O_CLOEXEC), other = open("/dev/null", O_RDONLY | O_CLOEXEC);
	int p[2];
	if (kfd < 0 || other < 0 || pipe2(p, O_CLOEXEC)) { perror("setup"); exit(2); }
	snprintf(fdarg, sizeof fdarg, "%d", kfd);
	const char *const a3[] = { "./fake_child", "0", fdarg, NULL };
	int keep[1] = { kfd };
	struct proc_io ik = { PROC_NULL, p[1], PROC_NULL };
	struct proc_opt ok = { .keep = keep, .nkeep = 1 };
	pid = proc_spawn(a3, NULL, &ik, &ok);
	close(p[1]);
	ssize_t got = pid > 0 ? read(p[0], buf, sizeof buf - 1) : -1;
	buf[got > 0 ? got : 0] = 0;
	if (pid > 0) proc_wait(pid, 3000);
	char want[48];
	snprintf(want, sizeof want, "fd%d:open\n", kfd);
	expect(strstr(buf, want) != NULL, "opt.keep: the named descriptor is open in the child at its own number");
	close(p[0]);
	snprintf(fdarg, sizeof fdarg, "%d", other);
	const char *const a4[] = { "./fake_child", "0", fdarg, NULL };
	if (pipe2(p, O_CLOEXEC)) exit(2);
	struct proc_io in = { PROC_NULL, p[1], PROC_NULL };
	pid = proc_spawn(a4, NULL, &in, NULL);
	close(p[1]);
	got = pid > 0 ? read(p[0], buf, sizeof buf - 1) : -1;
	buf[got > 0 ? got : 0] = 0;
	if (pid > 0) proc_wait(pid, 3000);
	snprintf(want, sizeof want, "fd%d:closed\n", other);
	expect(strstr(buf, want) != NULL, "opt.keep: a close-on-exec descriptor not named stays closed in the child");
	close(p[0]);
	/* 4. opt.setsid: the child leads its own session */
	if (pipe2(p, O_CLOEXEC)) exit(2);
	struct proc_io is = { PROC_NULL, p[1], PROC_NULL };
	struct proc_opt os = { .setsid = true };
	pid = proc_spawn(a1, NULL, &is, &os);
	close(p[1]);
	got = pid > 0 ? read(p[0], buf, sizeof buf - 1) : -1;
	buf[got > 0 ? got : 0] = 0;
	if (pid > 0) proc_wait(pid, 3000);
	snprintf(want, sizeof want, "sid:%d pid:%d\n", pid, pid);
	expect(strstr(buf, want) != NULL, "opt.setsid: the child leads a session of its own");
	close(p[0]);
	expect(proc_spawn(a1, NULL, NULL, &(struct proc_opt){ .nkeep = 1 }) == -EINVAL,
	       "opt.nkeep without opt.keep: -EINVAL, nothing started");
	/*@ 5. W1056 (TASKS #677) the back-off sleeps of proc_wait, per path: the child lives 200 ms. 0: the pidfd wait — none while
	 * it runs (after its exit only a tracer's reap: suite_stamp's strace can hold it, so those are allowed and counted apart);
	 * 1: the same with the zombie held for 6 WNOHANG waits — the sleeps that follow are ALL after the exit report, and the
	 * holds were used; 2: the forced fallback — its 1-20 ms loop, and no sleep attributed to an exit report */
	const char *const a5[] = { "./fake_child", "0.2", NULL };
	static const char *const what5[] = {
		"the pidfd wait: no back-off sleep while the child runs",
		"the pidfd wait, a zombie not reapable yet (a tracer holds it): every back-off sleep is after the exit report",
		"the back-off fallback: its 1-20 ms loop, no sleep attributed to an exit report",
	};
	for (int mode = 0; mode < 3; mode++) {
		char w5[256];
		proc_wait_pidfd_set(mode != 2);
		hold_reaps = mode == 1 ? 6 : 0;
		u32 s0 = proc_wait_backoff_sleeps(), x0 = proc_wait_backoff_sleeps_exited();
		struct proc_io q = { PROC_NULL, PROC_NULL, PROC_NULL };
		pid = proc_spawn(a5, NULL, &q, NULL);
		st = pid > 0 ? proc_wait(pid, 5000) : pid;
		u32 ns = proc_wait_backoff_sleeps() - s0, nx = proc_wait_backoff_sleeps_exited() - x0;
		bool ok5 = pid > 0 && st >= 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 && nx <= ns;
		ok5 = ok5 && (mode == 0 ? ns - nx == 0 : mode == 1 ? nx >= 1 && ns - nx == 0 && hold_reaps == 0 : ns > 5 && nx == 0);
		snprintf(w5, sizeof w5, "%s (%u while it ran, %u after its exit, %d holds left)", what5[mode], ns - nx, nx, hold_reaps);
		expect(ok5, w5);
		hold_reaps = 0;
	}
	proc_wait_pidfd_set(true);
	return NULL;
}

int main(int argc, char **argv)
{
	const char *b = strrchr(argv[0], '/');
	if (!strcmp(b ? b + 1 : argv[0], "fake_child")) return child_main(argc, argv);
	char self[512];
	ssize_t sn = readlink("/proc/self/exe", self, sizeof self - 1);
	if (argc != 2 || sn <= 0 || chdir(argv[1]) != 0) {
		fprintf(stderr, "usage: proc_host_test WORKDIR (an existing, empty directory)\n");
		return 2;
	}
	self[sn] = 0;
	if (symlink(self, "fake_child") != 0) { perror("symlink fake_child"); return 2; }
	signal(SIGPIPE, SIG_IGN);
	sigset_t all;
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, NULL);
	pthread_t th;
	if (pthread_create(&th, NULL, body, NULL) != 0) { perror("pthread_create"); return 2; }
	pthread_join(th, NULL);
	printf("proc_host_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
