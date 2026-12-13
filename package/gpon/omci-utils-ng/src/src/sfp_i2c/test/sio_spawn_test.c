/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sio_spawn_test.c — TASKS #673: the EEPROM monitor's children (sfp_io_rt.c sio_handover / sio_reboot / sio_reap) are started
 * spawn-style and DETACHED without blocking the module's thread, and none is left a zombie. A HOST test of the real seam: the
 * production sfp_io_rt.c compiled with SIO_PROGRAM_PATH = ./fake_omng, a symlink in the work directory to this binary, which
 * started under that name records its arguments, its session and its signal mask / ignored set, sleeps as told and exits as told
 * (fake_main).
 *
 *   make -C omci-utils-ng test-sfp_i2c-spawn          (this test, then test/sio_spawn_mutate.py's mutants)
 *   build/host/sio_spawn_test WORKDIR                 rc 0 every check passed · 1 a check failed · 2 broken probe
 *
 * Every check runs on a thread that blocks EVERY signal, with SIGPIPE ignored by the process — the module thread's own
 * conditions (ngd_mod.h, ngd_mod_process_init) — so a child that inherits them is seen. */
#define _GNU_SOURCE
#include "sfp_io.h"
#include "ngd_mod.h"                         /* ngd_mod_reap_idle — the host reaps a STOPPED module's children */ /*@ W1038 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* the host shims of lib/io and lib/slog: tests/host_sys_shim.c (slog's last line in host_shim_log) */
extern char host_shim_log[256];
#define g_log host_shim_log

static int fails, checks;
static void expect(int ok, const char *what)
{
	checks++;
	if (!ok) fails++;
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void put(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");
	if (!f) { perror(path); exit(2); }
	fputs(text, f);
	fclose(f);
}

/* the fake program's record of its run (rec.<pid>), "" until it exists */
static int rec_read(int pid, char *buf, size_t cap, int wait_ms)
{
	char p[64];
	snprintf(p, sizeof p, "rec.%d", pid);
	for (double t0 = now_ms(); now_ms() - t0 < wait_ms; usleep(5000)) {
		FILE *f = fopen(p, "r");
		if (!f) continue;
		size_t n = fread(buf, 1, cap - 1, f);
		fclose(f);
		buf[n] = 0;
		if (strstr(buf, "\nend\n")) return 0;
	}
	buf[0] = 0;
	return -1;
}

/* the pid the fake wrote last (pids.log, one per line); 0 none yet */
static int last_pid(void)
{
	FILE *f = fopen("pids.log", "r");
	int pid = 0, v;
	if (!f) return 0;
	while (fscanf(f, "%d", &v) == 1) pid = v;
	fclose(f);
	return pid;
}
static int g_prev;
/* the child the last start made: waits (3 s at most) for a pid other than the previous one in pids.log */
static int last_child(void)
{
	int pid = 0;
	for (double t0 = now_ms(); now_ms() - t0 < 3000; usleep(5000))
		if ((pid = last_pid()) && pid != g_prev) break;
	if (pid == g_prev) return 0;
	g_prev = pid;
	return pid;
}

/* 'Z' a zombie, 'R'/'S'/... running, 0 = no such process (reaped) */
static char proc_state(int pid)
{
	char p[64], b[256];
	snprintf(p, sizeof p, "/proc/%d/stat", pid);
	FILE *f = fopen(p, "r");
	if (!f) return 0;
	size_t n = fread(b, 1, sizeof b - 1, f);
	fclose(f);
	b[n] = 0;
	char *r = strrchr(b, ')');
	return r && r[1] == ' ' ? r[2] : '?';
}

static int wait_state(int pid, char want, int ms)
{
	for (double t0 = now_ms(); now_ms() - t0 < ms; usleep(5000))
		if (proc_state(pid) == want) return 1;
	return proc_state(pid) == want;
}

static void *body(void *arg)
{
	char rec[1024], want[128];
	(void)arg;
	/* 1. DETACHED hand-over: returns at once while the child runs 1.5 s */
	put("sleep_s", "1.5\n");
	put("exit_rc", "0\n");
	double t0 = now_ms();
	int r = sio_handover("serial,loid", 0);
	double dt = now_ms() - t0;
	expect(r == 0, "detached handover: started (0)");
	expect(dt < 250.0, "detached handover: the module thread did not wait for the child (returned in < 250 ms)");
	int pid = last_child();
	expect(pid > 0 && rec_read(pid, rec, sizeof rec, 3000) == 0, "detached handover: the child ran");
	snprintf(want, sizeof want, "args:config_onu host_identity serial,loid\n");
	expect(strstr(rec, want) != NULL, "detached handover: argv = config_onu host_identity <fields>");
	snprintf(want, sizeof want, "sid:%d\n", pid);
	expect(strstr(rec, want) != NULL, "detached handover: the child leads its own session (setsid)");
	expect(strstr(rec, "SigBlk:\t0000000000000000\n") != NULL,
	       "detached handover: no signal blocked in the child (the module thread blocks all)");
	expect(strstr(rec, "SigIgn:\t0000000000000000\n") != NULL,
	       "detached handover: no signal ignored in the child (the process ignores SIGPIPE)");
	sio_reap();
	expect(proc_state(pid) != 0 && proc_state(pid) != 'Z', "reap while the child runs: it is left running, not waited for");
	expect(wait_state(pid, 'Z', 3000), "the exited child is OUR child (a zombie until reaped: no init adoption)");
	t0 = now_ms();
	sio_reap();
	expect(now_ms() - t0 < 50.0 && proc_state(pid) == 0, "sio_reap: the exited child is reaped (no zombie left), at once");
	/* a detached child left by a module whose loop has ENDED (a crash, given up for the boot) is reaped by the
	 * HOST (omci_ngd's mods_check -> ngd_mod_reap_idle -> m->reap = sio_reap); while the loop runs the host leaves kids[] alone */ /*@ W1038 (R4 #8) */
	{
		struct ngd_mod m;
		memset(&m, 0, sizeof m);
		m.reap = sio_reap;
		m.started = true;                     /* running: started, its loop not returned */
		put("sleep_s", "0\n");
		expect(sio_handover("serial", 0) == 0, "idle reap: a detached child started");
		int kid = 0;
		for (double t1 = now_ms(); now_ms() - t1 < 3000 && (kid = last_child()) == pid; usleep(5000)) {}
		expect(kid > 0 && kid != pid && wait_state(kid, 'Z', 3000), "idle reap: the child exited (a zombie until reaped)");
		ngd_mod_reap_idle(&m);
		expect(proc_state(kid) == 'Z', "idle reap: a RUNNING module's children are its own loop's (the host leaves them)");
		__atomic_store_n(&m.done, 1, __ATOMIC_RELEASE);   /* its loop returned: the module is stopped */
		ngd_mod_reap_idle(&m);
		expect(proc_state(kid) == 0, "idle reap: a STOPPED module's exited child is reaped by the host (no zombie until exit)");
	}

	/* 2. the reboot: `omng reboot_unit --who sfp_i2c --why <why>`, detached */
	put("sleep_s", "0\n");
	put("exit_rc", "1\n");
	t0 = now_ms();
	r = sio_reboot("the test's reason");
	dt = now_ms() - t0;
	expect(r == 0 && dt < 250.0, "sio_reboot: started at once (0)");
	pid = last_child();
	expect(pid > 0 && rec_read(pid, rec, sizeof rec, 3000) == 0 &&
	       strstr(rec, "args:reboot_unit --who sfp_i2c --why the test's reason\n") != NULL,
	       "sio_reboot: argv = reboot_unit --who sfp_i2c --why <why> (the one reboot, as omcid starts it)");
	snprintf(want, sizeof want, "sid:%d\n", pid);
	expect(strstr(rec, want) != NULL, "sio_reboot: its own session");
	expect(wait_state(pid, 'Z', 3000), "sio_reboot: the child exited (status 1) and waits for its reaper");
	g_log[0] = 0;
	sio_reap();
	expect(proc_state(pid) == 0 && strstr(g_log, "reboot_unit") && strstr(g_log, "status 0x100"),
	       "sio_reap: the failed reboot_unit is reaped and its status logged");

	/* 3. a full table: four detached children running, the fifth refused (-EBUSY), nothing waited for */
	put("sleep_s", "1\n");
	put("exit_rc", "0\n");
	int kids[4], ok = 1;
	for (int i = 0; i < 4; i++) {
		ok &= sio_handover("serial", 0) == 0;
		ok &= (kids[i] = last_child()) > 0;
	}
	t0 = now_ms();
	r = sio_handover("serial", 0);
	expect(ok && r == -EBUSY && now_ms() - t0 < 250.0, "a full table of detached children: -EBUSY at once, no wait");
	for (int i = 0; i < 4; i++) wait_state(kids[i], 'Z', 3000);
	sio_reap();
	ok = 1;
	for (int i = 0; i < 4; i++) ok &= proc_state(kids[i]) == 0;
	expect(ok, "all four reaped by one sio_reap: no zombie left");

	/* 4. WAITED hand-over: the status counts, and proc_wait's SIGTERM reaches the child (no blocked mask inherited) */
	put("sleep_s", "0\n");
	put("exit_rc", "0\n");
	expect(sio_handover("serial", 3000) == 0, "waited handover: exit 0 -> 0");
	put("exit_rc", "3\n");
	expect(sio_handover("serial", 3000) == -EAGAIN, "waited handover: exit 3 -> -EAGAIN");
	put("sleep_s", "10\n");
	put("exit_rc", "0\n");
	t0 = now_ms();
	r = sio_handover("serial", 200);
	dt = now_ms() - t0;
	expect(r == -ETIMEDOUT && dt < 600.0,
	       "waited handover past its deadline: SIGTERM ends it within the grace (it would need the SIGKILL at +500 ms "
	       "with the thread's blocked mask)");
	return NULL;
}

/* THE FAKE PROGRAM: this test binary itself, started as ./fake_omng (a symlink to it). It must not be a shell script — a
 * shell clears its signal mask at start-up and would hide an inherited one. It records its argv, its session and the
 * SigBlk / SigIgn lines of its status as it started, then sleeps and exits as the files sleep_s / exit_rc say. */
static int fake_main(int argc, char **argv)
{
	char st[4096], rec[1024], tmp[64], fin[64], line[256];
	int n = 0;
	FILE *f = fopen("/proc/self/status", "r");
	if (!f) return 90;
	size_t k = fread(st, 1, sizeof st - 1, f);
	fclose(f);
	st[k] = 0;
	n += snprintf(rec + n, sizeof rec - n, "args:");
	for (int i = 1; i < argc; i++) n += snprintf(rec + n, sizeof rec - n, "%s%s", i > 1 ? " " : "", argv[i]);
	n += snprintf(rec + n, sizeof rec - n, "\n");
	for (char *l = strtok(st, "\n"); l; l = strtok(NULL, "\n"))
		if (!strncmp(l, "SigBlk:", 7) || !strncmp(l, "SigIgn:", 7)) n += snprintf(rec + n, sizeof rec - n, "%s\n", l);
	n += snprintf(rec + n, sizeof rec - n, "sid:%d\nend\n", (int)getsid(0));
	snprintf(tmp, sizeof tmp, "rec.%d.tmp", (int)getpid());
	snprintf(fin, sizeof fin, "rec.%d", (int)getpid());
	if (!(f = fopen(tmp, "w"))) return 91;
	fputs(rec, f);
	fclose(f);
	rename(tmp, fin);
	if (!(f = fopen("pids.log", "a"))) return 92;
	fprintf(f, "%d\n", (int)getpid());
	fclose(f);
	double sl = 0;
	int rc = 0;
	if ((f = fopen("sleep_s", "r"))) { if (fgets(line, sizeof line, f)) sl = atof(line); fclose(f); }
	if ((f = fopen("exit_rc", "r"))) { if (fgets(line, sizeof line, f)) rc = atoi(line); fclose(f); }
	struct timespec ts = { (time_t)sl, (long)((sl - (time_t)sl) * 1e9) };
	while (nanosleep(&ts, &ts) < 0 && errno == EINTR) {}
	return rc;
}

int main(int argc, char **argv)
{
	const char *b = strrchr(argv[0], '/');
	if (!strcmp(b ? b + 1 : argv[0], "fake_omng")) return fake_main(argc, argv);
	char self[512];
	ssize_t sn = readlink("/proc/self/exe", self, sizeof self - 1);
	if (argc != 2 || sn <= 0 || chdir(argv[1]) != 0) {
		fprintf(stderr, "usage: sio_spawn_test WORKDIR (an existing, empty directory)\n");
		return 2;
	}
	self[sn] = 0;
	if (symlink(self, "fake_omng") != 0) { perror("symlink fake_omng"); return 2; }
	signal(SIGPIPE, SIG_IGN);                 /* ngd_mod_process_init */
	sigset_t all;
	sigfillset(&all);
	pthread_t th;
	pthread_attr_t at;
	pthread_attr_init(&at);
	pthread_sigmask(SIG_BLOCK, &all, NULL);   /* the thread inherits it: every signal blocked, as a module's thread */
	if (pthread_create(&th, &at, body, NULL) != 0) { perror("pthread_create"); return 2; }
	pthread_join(th, NULL);
	printf("sio_spawn_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
