/* SPDX-License-Identifier: GPL-2.0-only */
/*@ yield_test.c — the logger memory-request client (omng_yield.h; TASKS #643, W857) against fake loggers in forked children:
 *   yield_test                         the cases below (host build with ASan/UBSan; `make test-common-yield`)
 *   yield_test ask DIR LOCK NAME KB WAIT_MS   one request against a REAL logger (pon_watch_lifecycle_test.py, the bench spare):
 *                                      prints `rc=<r> id=<id> asked=<a> freed=<f> avail=<v> waited_ms=<w>`, exit 0 answered,
 *                                      1 no logger / no answer, 3 usage
 * A fake logger is a child that names itself pon_watch (prctl PR_SET_NAME: the client checks /proc/<pid>/comm), writes its pid
 * into the lock file, and then does what the case says: answer, answer late, answer with another id, or nothing (killed). */
#include "omng_yield.h"
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static u64 mono_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (u64)t.tv_sec * 1000u + (u64)t.tv_nsec / 1000000u;
}

static int fails, checks;
static void expect(int ok, const char *what)
{
	checks++;
	if (!ok)
		fails++;
	printf("%s yield %s\n", ok ? "ok  " : "FAIL", what);
}

static char D[256], L[300];

static void put(const char *p, const char *s)
{
	FILE *f = fopen(p, "w");
	if (f) {
		fputs(s, f);
		fclose(f);
	}
}

static int exists(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0;
}

enum how { ANSWER, ANSWER_LATE, OTHER_ID, SILENT, NO_DIR_ANSWER };

/* the fake logger: serve ONE request in `how`'s way; freed / avail are what it answers */
static pid_t fake(enum how how, long freed, long avail)
{
	pid_t k = fork();
	if (k)
		return k;
	char b[64], rq[300], ak[300], tmp[300], got[128];
	prctl(PR_SET_NAME, "pon_watch", 0, 0, 0);
	snprintf(b, sizeof b, "%d\n", (int)getpid());
	put(L, b);
	snprintf(rq, sizeof rq, "%s/omcid.req", D);
	snprintf(ak, sizeof ak, "%s/omcid.ack", D);
	snprintf(tmp, sizeof tmp, "%s/.omcid.ack.tmp", D);
	for (int i = 0; i < 400; i++) {                      /* 4 s at most */
		FILE *f = fopen(rq, "r");
		if (f) {
			unsigned long id = 0, kb = 0;
			int n = fscanf(f, "pon_watch-yield 1 %lu %lu", &id, &kb);
			fclose(f);
			if (n != 2)
				_exit(9);
			if (how == SILENT)
				for (;;)
					pause();
			unlink(rq);
			if (how == ANSWER_LATE)
				usleep(600000);
			snprintf(got, sizeof got, OMNG_YIELD_MAGIC " %lu %lu %ld %ld\n", how == OTHER_ID ? id + 1 : id, kb, freed, avail);
			put(tmp, got);
			rename(tmp, ak);
			for (;;)
				pause();
		}
		usleep(10000);
	}
	_exit(0);
}

static void reap(pid_t k)
{
	if (k > 0) {
		kill(k, SIGKILL);
		waitpid(k, NULL, 0);
	}
}

static int ask_main(int argc, char **argv)
{
	struct omng_yield_ans a;
	if (argc != 7)
		return 3;
	int r = omng_yield_ask(argv[2], argv[3], "/proc", argv[4], (u32)strtoul(argv[5], NULL, 10), (u32)strtoul(argv[6], NULL, 10), &a);
	printf("rc=%d id=%u asked=%ld freed=%ld avail=%ld waited_ms=%u\n", r, a.id, a.asked_kb, a.freed_kb, a.avail_kb, a.waited_ms);
	return r == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
	struct omng_yield_ans a;
	char rq[300], ak[300], m[200];
	u64 t0;
	int r;
	pid_t k;
	if (argc > 1)
		return argc > 1 && !strcmp(argv[1], "ask") ? ask_main(argc, argv) : 3;
	char tmpl[] = "/tmp/yield_test.XXXXXX";
	char *base = mkdtemp(tmpl);
	if (!base) {
		puts("BROKEN PROBE: no temporary directory");
		return 2;
	}
	snprintf(D, sizeof D, "%s/door", base);
	snprintf(L, sizeof L, "%s/pon_watch.lock", base);
	snprintf(rq, sizeof rq, "%s/omcid.req", D);
	snprintf(ak, sizeof ak, "%s/omcid.ack", D);

	/* parse */
	expect(omng_yield_parse_ack(OMNG_YIELD_MAGIC " 7 100 64 20000\n", &a) == 0 && a.id == 7 && a.asked_kb == 100 && a.freed_kb == 64 &&
	       a.avail_kb == 20000, "parse: the answer line");
	expect(omng_yield_parse_ack(OMNG_YIELD_MAGIC " 7 100 64\n", &a) && omng_yield_parse_ack("pon_watch-yield 2 7 1 1 1\n", &a) &&
	       omng_yield_parse_ack(OMNG_YIELD_MAGIC " 7 100 64 20000 9\n", &a) && omng_yield_parse_ack(OMNG_YIELD_MAGIC " -7 1 1 1", &a) &&
	       omng_yield_parse_ack(NULL, &a), "parse: a short line, another version, a trailing field, a sign, NULL are refused");
	/* arguments */
	expect(omng_yield_ask(D, L, "/proc", "Omcid", 10, 100, &a) == -EINVAL && omng_yield_ask(D, L, "/proc", "omcid", 0, 100, &a) == -EINVAL &&
	       omng_yield_ask(D, L, "/proc", "a/b", 10, 100, &a) == -EINVAL && omng_yield_ask(D, L, "/proc", "", 10, 100, &a) == -EINVAL,
	       "arguments: a name outside [a-z0-9_]{1,15} or 0 kB is refused");
	/* (1) no logger: no lock file, a dead pid, a live pid that is not a pon_watch — answered at once, nothing written */
	t0 = mono_ms();
	r = omng_yield_ask(D, L, "/proc", "omcid", 100, 2000, &a);
	expect(r == -ESRCH && mono_ms() - t0 < 50 && !exists(D), "no logger (no lock file): -ESRCH at once, no request written");
	put(L, "999999\n");
	mkdir(D, 0755);
	r = omng_yield_ask(D, L, "/proc", "omcid", 100, 2000, &a);
	snprintf(m, sizeof m, "%d\n", (int)getpid());
	put(L, m);
	int r2 = omng_yield_ask(D, L, "/proc", "omcid", 100, 2000, &a);
	expect(r == -ESRCH && r2 == -ESRCH && !exists(rq), "no logger (a dead pid; a live pid that is not pon_watch): -ESRCH, no request");
	/* (2) a logger that answers */
	k = fake(ANSWER, 640, 23456);
	usleep(50000);
	t0 = mono_ms();
	r = omng_yield_ask(D, L, "/proc", "omcid", 700, 2000, &a);
	snprintf(m, sizeof m, "a logger answers: rc 0, its numbers, ~ms (%u ms), the request and the answer removed", a.waited_ms);
	expect(r == 0 && a.asked_kb == 700 && a.freed_kb == 640 && a.avail_kb == 23456 && a.waited_ms < 500 && !exists(rq) && !exists(ak), m);
	reap(k);
	/* (3) an answer with another id (an earlier request's) is never taken: -ETIMEDOUT at the bound, the request removed */
	k = fake(OTHER_ID, 1, 1);
	usleep(50000);
	t0 = mono_ms();
	r = omng_yield_ask(D, L, "/proc", "omcid", 10, 400, &a);
	u64 took = mono_ms() - t0;
	expect(r == -ETIMEDOUT && took >= 400 && took < 700 && !exists(rq), "another id: not this request's answer — -ETIMEDOUT at the bound, request removed");
	reap(k);
	unlink(ak);
	/* (4) a stale answer left in the door is removed before asking (never read as this one's) */
	put(ak, OMNG_YIELD_MAGIC " 1 10 99999 99999\n");
	k = fake(ANSWER, 5, 6);
	usleep(50000);
	r = omng_yield_ask(D, L, "/proc", "omcid", 10, 2000, &a);
	expect(r == 0 && a.freed_kb == 5, "a stale answer in the door is removed first, the real one is read");
	reap(k);
	/* (5) THE LOGGER KILLED MID-REQUEST: it took the request and never answers; it is killed 200 ms in — the wait ends at the
	   next liveness check, long before the bound */
	k = fake(SILENT, 0, 0);
	usleep(50000);
	if (fork() == 0) {
		usleep(200000);
		kill(k, SIGKILL);
		_exit(0);
	}
	t0 = mono_ms();
	r = omng_yield_ask(D, L, "/proc", "omcid", 10, 3000, &a);
	took = mono_ms() - t0;
	waitpid(k, NULL, 0);
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;
	snprintf(m, sizeof m, "the logger killed mid-request: -ESRCH after %llu ms (bound 3000), the request removed", (unsigned long long)took);
	expect(r == -ESRCH && took < 200 + 2 * OMNG_YIELD_LIVE_MS + 100 && !exists(rq), m);
	/* (6) a logger that is alive but never answers (stopped): -ETIMEDOUT at the bound */
	k = fake(SILENT, 0, 0);
	usleep(50000);
	t0 = mono_ms();
	r = omng_yield_ask(D, L, "/proc", "omcid", 10, 300, &a);
	took = mono_ms() - t0;
	expect(r == -ETIMEDOUT && took >= 300 && took < 600 && !exists(rq), "a logger that never answers: -ETIMEDOUT at the bound, request removed");
	reap(k);
	/* (7) an answer that comes after the bound is not waited for */
	k = fake(ANSWER_LATE, 1, 1);
	usleep(50000);
	r = omng_yield_ask(D, L, "/proc", "omcid", 10, 300, &a);
	expect(r == -ETIMEDOUT, "an answer later than the bound: -ETIMEDOUT");
	reap(k);
	unlink(ak);
	/* (8) a running logger but no door (it was started with --yield-dir ''): -ESRCH, nothing created */
	k = fake(SILENT, 0, 0);
	usleep(50000);
	char cmd[400];
	snprintf(cmd, sizeof cmd, "rm -rf '%s'", D);
	if (system(cmd)) { /* best effort */ }
	r = omng_yield_ask(D, L, "/proc", "omcid", 10, 300, &a);
	expect(r == -ESRCH && !exists(D), "a logger with no door: -ESRCH at once, the directory not created");
	reap(k);
	snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
	if (system(cmd)) { /* best effort */ }
	printf("yield_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
