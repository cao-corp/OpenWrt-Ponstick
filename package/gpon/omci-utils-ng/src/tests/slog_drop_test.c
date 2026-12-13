/* SPDX-License-Identifier: GPL-2.0-only */
/*@ slog_drop_test.c — lib/slog/slog.c on a FULL /dev/log queue (TASKS #812 follow-up): a line that finds logd's queue full is
 * dropped without waiting, COUNTED, and the count said once in front of the next line taken; the kernel-log fallback is not a
 * drop; a forked child does not report its parent's count.
 *
 * usage: slog_drop_test <scratch-dir>   — run INSIDE `unshare -rn` (make test-slog-drop): a fresh network namespace has
 *        net.unix.max_dgram_qlen = 10, the unit's value (the laptop's is 512, and a 513-datagram queue would hide every case).
 *        It checks that value AND measures the queue (11 datagrams fit: qlen + 1) before any scenario: BROKEN PROBE otherwise.
 * rc 0 PASS · 1 FAIL ("FAIL [slog-drop] ...", even beside a BROKEN line) · 2 BROKEN PROBE (the queue is not the unit's, or a
 *        scenario lost nothing — and nothing failed)
 * SLOG_DROP_DEBUG=1 in the environment lists every item the fake logd received, per scenario; SLOG_DROP_ONLY=<scenario> runs one.
 *
 * Each scenario: the test process is the fake logd (a bound AF_UNIX datagram socket it reads, stops reading, closes, rebinds);
 * a forked PRODUCER logs numbered lines "s <thread> <seq> <mono ms>" through slog() with SLOG_PID and reports how
 * many it produced and its longest slog() call. Accounting, per stream (tag): produced = received + the sum of the reports'
 * N (+ the datagrams a killed daemon still held, which the sender cannot see — the fake daemon reads them before it closes and
 * counts them apart). For a single-threaded stream the ORDER is checked too: each report's N is exactly the lines missing since
 * the previous report, up to the line right after it — or, for a gap whose next line went out inside the previous report's
 * 10 s hold (the line's stamp says when), at the next report.
 * NO VERDICT DEPENDS ON THE MACHINE'S LOAD: every change of the fake logd's state (frozen, reading, killed, restarted) and
 * every point where a report must fit (a module's end, the exit) is a SYNC the producer asks for (sync_daemon: it waits on a
 * pipe until the fake logd did the step — read its whole queue, or closed, or rebound — and answered): the test's pacing, never
 * slog()'s. What still runs at the machine's pace (a burst against a slower logd, threads against a reading one) is judged by
 * exact accounting, never by when a drop happened.
 */
#include "base/base.h"
#include "slog/slog.h"
#include "io/io.h"
#include "mono/mono.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <dirent.h>
#include "../src/omci_ngd/ngd_mod.h"   /* the supervisor's module host: scenario 7 runs its restarts */

#define MAXCALL_MS 250u         /* the longest slog() call allowed (qemu on a shared laptop; a 1 s wait is far above it) */

static int n_fail, n_broken;
static char g_dir[200];

#define FAIL(sc, ...) do { n_fail++; dprintf(1, "FAIL [slog-drop] %s: ", sc); dprintf(1, __VA_ARGS__); dprintf(1, "\n"); } while (0)
#define BROKEN(sc, ...) do { n_broken++; dprintf(1, "BROKEN PROBE [slog-drop] %s: ", sc); dprintf(1, __VA_ARGS__); dprintf(1, "\n"); } while (0)

/* ---- what the fake logd received ---- */
enum { K_LINE, K_REPORT, K_OTHER };
enum { SRC_SOCK, SRC_DEAD, SRC_KMSG };
struct item {
	char tag[16];
	int pid, pri, kind, src;
	char thr;
	u32 seq, n;
	u32 ms;                 /* a line: the producer's mono_ms() (low 32 bits) just before its slog() call */
};
#define MAXITEMS 40000
static struct item items[MAXITEMS];
static u32 nitems;

static void parse(const char *b, int src)
{
	if (nitems >= MAXITEMS) return;
	struct item *it = &items[nitems];
	memset(it, 0, sizeof *it);
	it->src = src;
	if (b[0] != '<') return;
	it->pri = (int)strtol(b + 1, NULL, 10);
	const char *p = strchr(b, '>');
	if (!p) return;
	p++;
	if (src != SRC_KMSG) {
		if (strlen(p) < 16 || p[15] != ' ') return;   /* the RFC 3164 stamp logd strips */
		p += 16;
	}
	const char *lb = strchr(p, '['), *rb = lb ? strstr(lb, "]: ") : NULL;
	if (!lb || !rb || (size_t)(lb - p) >= sizeof it->tag) return;
	memcpy(it->tag, p, (size_t)(lb - p));
	it->pid = (int)strtol(lb + 1, NULL, 10);
	const char *m = rb + 3;
	if (m[0] == 's' && m[1] == ' ' && m[2] && m[3] == ' ') {
		it->kind = K_LINE;
		it->thr = m[2];
		char *e;
		it->seq = (u32)strtoul(m + 4, &e, 10);
		if (*e == ' ') it->ms = (u32)strtoul(e + 1, NULL, 10);
	} else if (strstr(m, " log lines were dropped in ") && strstr(m, " s ago: the log daemon did not take them in time")) {
		it->kind = K_REPORT;
		it->n = (u32)strtoul(m, NULL, 10);
	} else {
		it->kind = K_OTHER;
	}
	nitems++;
}

static int bind_log(const char *path)
{
	unlink(path);
	int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (s < 0) return -1;
	if (io_unix_bind(s, path)) { close(s); return -1; }
	return s;
}

/* the producer's SYNC with the fake logd: one byte asks "read your whole queue now", one byte back answers "read" (the
 * producer waits for it — the test's pacing, never inside slog()) */
static int g_c2p[2] = { -1, -1 }, g_p2c[2] = { -1, -1 };
static void sync_daemon(void)
{
	u8 b = 1;
	(void)!write(g_c2p[1], &b, 1);
	(void)!read(g_p2c[0], &b, 1);
}

/* read every datagram the queue holds now */
static void drain(int s, int src)
{
	char b[1100];
	long n;
	while ((n = recv(s, b, sizeof b - 1, MSG_DONTWAIT)) > 0) {
		b[n] = 0;
		parse(b, src);
	}
}

/* a sync the producer asked for: the queue read whole, then the answer */
static bool serve_sync(int s, int src)
{
	u8 b;
	if (read(g_c2p[0], &b, 1) != 1) return false;
	drain(s, src);
	(void)!write(g_p2c[1], &b, 1);
	return true;
}

/* a FROZEN logd (bound, not reading) that reads only when the producer syncs: until `syncs` syncs were served (then 0), or
 * with syncs < 0 until the child exited (then its last datagrams read: 0). -1: the deadline passed first. */
static int frozen_until(int s, int syncs, u64 deadline, int child, int *status, int src)
{
	for (;;) {
		struct pollfd pf = { .fd = g_c2p[0], .events = POLLIN };
		if (poll(&pf, 1, 20) > 0 && serve_sync(s, src) && syncs > 0 && --syncs == 0) return 0;
		if (syncs < 0 && *status < 0) {
			int st;
			if (waitpid(child, &st, WNOHANG) == child) *status = st;
		}
		if (syncs < 0 && *status >= 0) {
			drain(s, src);
			return 0;
		}
		if (mono_ms() >= deadline) return -1;
	}
}

/* read datagrams until mono deadline (or, with child > 0, until the child has exited and the queue stays empty 200 ms);
 * slow: pause 1 ms every 20 datagrams (a logd slower than a burst). A sync the producer asks for is served meanwhile. */
static void recv_until(int s, u64 deadline, int child, int *status, bool slow, int src)
{
	char b[1100];
	u32 k = 0;
	u64 quiet_since = 0;
	for (;;) {
		u64 now = mono_ms();
		if (!child && now >= deadline) return;
		struct pollfd pf[2] = { { .fd = s, .events = POLLIN }, { .fd = g_c2p[0], .events = POLLIN } };
		int to = child ? 20 : (int)MIN(deadline - now, 20u);
		if (poll(pf, 2, to) > 0) {
			if (pf[1].revents & POLLIN) {
				(void)serve_sync(s, src);
				quiet_since = 0;
				continue;
			}
			long n = recv(s, b, sizeof b - 1, MSG_DONTWAIT);
			if (n > 0) {
				b[n] = 0;
				parse(b, src);
				quiet_since = 0;
				if (slow && ++k % 20 == 0) mono_sleep_ms(1);
			}
			continue;
		}
		if (child > 0) {
			if (*status < 0) {
				int st;
				if (waitpid(child, &st, WNOHANG) == child) *status = st;
			}
			if (*status >= 0) {
				if (!quiet_since) quiet_since = now;
				else if (now - quiet_since >= 200) return;
			}
			if (now >= deadline) return;               /* a hung producer: the caller sees status < 0 */
		}
	}
}

/* drain what a daemon still holds (a "killed" daemon: those datagrams are lost to the log, unseen by the sender) */
static u32 drain_dead(int s)
{
	char b[1100];
	long n;
	u32 k = 0;
	while ((n = recv(s, b, sizeof b - 1, MSG_DONTWAIT)) > 0) {
		b[n] = 0;
		parse(b, SRC_DEAD);
		k++;
	}
	return k;
}

static void read_kmsg(const char *path)
{
	static char b[1 << 20];
	long n = io_read_file(path, b, sizeof b - 1);
	if (n <= 0) return;
	b[n] = 0;
	for (char *p = b, *e; *p; p = e + 1) {
		e = strchr(p, '\n');
		if (!e) break;
		*e = 0;
		parse(p, SRC_KMSG);
	}
}

/* ---- the producer (a forked child) ---- */
#define RESTARTS 8
struct result { u32 produced[4]; u32 maxcall_ms; u32 fds[RESTARTS + 1], fds_none; };
static int g_res_fd;
static u32 g_maxcall;           /* atomic max over the producer's threads */

static void timed_line(char thr, u32 seq)
{
	u64 t0 = mono_us();
	slog(LOG_INFO, "s %c %u %u", thr, seq, (u32)(t0 / 1000u));
	u32 d = (u32)((mono_us() - t0) / 1000u);
	u32 cur = __atomic_load_n(&g_maxcall, __ATOMIC_SEQ_CST);
	while (d > cur && !__atomic_compare_exchange_n(&g_maxcall, &cur, d, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {}
}

static void put_result(struct result *r)
{
	r->maxcall_ms = __atomic_load_n(&g_maxcall, __ATOMIC_SEQ_CST);
	(void)io_write_all(g_res_fd, r, sizeof *r);
	close(g_res_fd);
}

static void producer_open(const char *sock, const char *kmsg)
{
	slog_set_socket(sock);
	slog_set_kmsg(kmsg);
	slog_open("drop", SLOG_PID, LOG_DAEMON);
}

/* ---- the checker ---- */
/* kmsg: lines in the kernel log, krep: reports there; late: gaps with no report in front of the line after them; held: such
 * gaps inside a report's hold (by design) */
struct acct { u32 lines, reports, reported, dead, kmsg, krep, late, held; bool order_ok; };
#define HOLD_MS 10000u          /* slog.c REPORT_HOLD_MS: after a report, lines that find room go out and drops keep counting */

/* one thread's lines (tag, pid, thr) in arrival order and its stream's reports; produced = that thread's count. strict (a
 * single-threaded stream): a report's N (two reports with no line between: their sum) covers every line missing since the
 * previous count up to the line before it, and at most the gap up to the line after it (a line dropped right AFTER a report
 * — the report took the last place — opens the next count: it is carried; a gap whose next line went out inside the previous
 * report's HOLD has no report in front of it by design: its count rides with the next report), and nothing is left
 * unreported at the end but what the PROCESS's last report said for it (`carried`: a module stream that ended with a count it
 * could not say, said at exit under the process's tag).
 * Not strict (a stream shared by threads): lines in order, the totals only. */
static struct acct check_stream_carried(const char *sc, const char *tag, int pid, char thr, u32 produced, bool strict, u32 carried)
{
	struct acct a = { .order_ok = true };
	u32 expect = 0, missing = 0;
	long pending = -1;                                       /* the last report's N, until the line after it */
	long told = -1;                                          /* the stamp of the line right after the last report: its hold */
	for (u32 i = 0; i < nitems; i++) {
		struct item *it = &items[i];
		if (strcmp(it->tag, tag) || (pid && it->pid != pid)) continue;
		if (it->kind == K_REPORT) {
			a.reports++;
			a.reported += it->n;
			if (it->src == SRC_KMSG) a.krep++;
			if (it->pri != (LOG_DAEMON | LOG_WARNING)) FAIL(sc, "report priority <%d>, want <%d>", it->pri, LOG_DAEMON | LOG_WARNING);
			if (!strict) continue;
			/* two reports with no line between: the line after the first was dropped (it took the last place) and the next
			 * report was not held (the hold ran out, or the stream's next run took the structure): together they cover the gap */
			pending = (pending >= 0 ? pending : 0) + it->n;
			continue;
		}
		if (it->kind != K_LINE || it->thr != thr) continue;
		a.lines++;
		if (it->src == SRC_DEAD) a.dead++;
		if (it->src == SRC_KMSG) a.kmsg++;
		if (it->seq < expect) { a.order_ok = false; FAIL(sc, "line %c %u after %u: out of order", thr, it->seq, expect); continue; }
		u32 gap = it->seq - expect;
		expect = it->seq + 1;
		if (!strict) continue;
		if (pending >= 0) {
			if ((u32)pending < missing || (u32)pending > missing + gap) {
				a.order_ok = false;
				FAIL(sc, "a report said %ld lines: %u were missing before it, %u more up to the line after it (%c %u)", pending,
				     missing, gap, thr, it->seq);
				missing = 0;
			} else {
				missing = missing + gap - (u32)pending;   /* dropped after the report: the next count's */
			}
			pending = -1;
			told = it->ms;
		} else if (gap) {
			missing += gap;
			if (told >= 0 && it->ms - (u32)told < HOLD_MS) a.held++;   /* inside the hold: by design */
			else a.late++;                             /* a gap with no report in front of the line after it */
		}
	}
	if (expect > produced) FAIL(sc, "received line %u of %u produced", expect - 1, produced);
	if (!strict) return a;
	missing += produced > expect ? produced - expect : 0;
	if (pending >= 0) {                                    /* the last item is a report (at exit): it closes the stream */
		if ((u32)pending != missing) {
			a.order_ok = false;
			FAIL(sc, "the last report said %ld lines, %u were missing", pending, missing);
		}
		missing = 0;
	}
	if (carried) {
		if (missing != carried)
			FAIL(sc, "the process's last report said %u lines for the stream, %u were left unreported at its end", carried, missing);
		missing = 0;
	}
	if (strict && missing) FAIL(sc, "%u lines lost and never reported", missing);
	return a;
}
static struct acct check_stream(const char *sc, const char *tag, int pid, char thr, u32 produced, bool strict)
{
	return check_stream_carried(sc, tag, pid, thr, produced, strict, 0);
}

static int run_producer(void (*fn)(void *), void *arg, int *res_fd, int daemon_fd)
{
	int p[2];
	if (pipe(p)) return -1;
	int c = fork();
	if (c == 0) {
		close(p[0]);
		if (daemon_fd >= 0) close(daemon_fd);         /* the daemon is the parent's alone: closing it there kills it */
		g_res_fd = p[1];
		fn(arg);
		exit(0);                                       /* exit(), not _exit(): slog's exit-time report runs */
	}
	close(p[1]);
	if (c < 0) { close(p[0]); return -1; }
	*res_fd = p[0];
	return c;
}

static bool get_result(int fd, struct result *r)
{
	memset(r, 0, sizeof *r);
	long n = io_read_full(fd, r, sizeof *r);
	close(fd);
	return n == (long)sizeof *r;
}

static void sp(char *out, size_t cap, const char *name) { snprintf(out, cap, "%s/%s", g_dir, name); }

static void summary(const char *sc, u32 produced, const struct acct *a, const struct result *r, const char *extra)
{
	dprintf(1, "%-9s produced=%u logd=%u held_by_killed_logd=%u kernel_log=%u reported=%u reports=%u (in the kernel log %u) maxcall=%ums held=%u %s\n",
		sc, produced, a->lines - a->dead - a->kmsg, a->dead, a->kmsg, a->reported, a->reports, a->krep, r->maxcall_ms, a->held,
		extra ? extra : "");
	if (r->maxcall_ms > MAXCALL_MS) FAIL(sc, "a slog() call took %u ms (bound %u): it waited", r->maxcall_ms, MAXCALL_MS);
	if (getenv("SLOG_DROP_DEBUG"))
		for (u32 i = 0; i < nitems; i++)
			dprintf(1, "  DBG %u src=%d kind=%d tag=%s pid=%d thr=%c seq=%u n=%u\n", i, items[i].src, items[i].kind, items[i].tag,
				items[i].pid, items[i].thr ? items[i].thr : '-', items[i].seq, items[i].n);
}

/* (1) a healthy but slower logd, a burst far above the queue */
struct pargs { const char *sock, *kmsg; u32 n; bool sync_exit; };
static void p_burst(void *v)
{
	struct pargs *a = v;
	struct result r = { 0 };
	producer_open(a->sock, a->kmsg);
	for (u32 i = 0; i < a->n; i++) timed_line('a', i);
	r.produced[0] = a->n;
	put_result(&r);
	if (a->sync_exit) sync_daemon();                       /* the daemon caught up: the exit report then fits */
}
static void sc_burst(void)
{
	const char *sc = "burst";
	char sock[256], km[256];
	sp(sock, sizeof sock, "b.sock");
	sp(km, sizeof km, "b.kmsg");
	nitems = 0;
	int s = bind_log(sock), fd, st = -1;
	struct pargs a = { sock, km, 3000, true };
	int c = run_producer(p_burst, &a, &fd, s);
	recv_until(s, mono_ms() + 60000, c, &st, true, SRC_SOCK);
	struct result r;
	if (!get_result(fd, &r) || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); close(s); return; }
	struct acct ac = check_stream(sc, "drop", c, 'a', 3000, true);
	summary(sc, 3000, &ac, &r, "");
	if (ac.lines >= 3000) BROKEN(sc, "the burst never overflowed the queue: nothing was dropped, nothing tested");
	if (ac.lines + ac.reported != 3000) FAIL(sc, "produced 3000 != received %u + reported %u", ac.lines, ac.reported);
	if (ac.reports > 2) FAIL(sc, "%u reports for one burst (the hold allows one + the exit report)", ac.reports);
	close(s);
	unlink(sock);
}

/* (2) logd reading, frozen (alive, not reading), then reading again; (3) reading, frozen, then killed, absent, restarted.
 * The PRODUCER moves the daemon from phase to phase (sync_daemon: the fake logd does the next step, then answers), so each
 * phase holds the same lines on a quiet or a busy machine: 10 lines (they fit), 100 against a full queue (11 fit, 89 dropped),
 * then — frozen: the daemon reads again, 10 lines, the first with the report in front; restart: the daemon killed with the 11
 * it held, 100 lines to the kernel log (the report in front of the first), the daemon restarted, 10 lines. */
#define PH_FIT 10u
#define PH_FULL 100u
static void p_phases(void *v)
{
	struct pargs *a = v;
	struct result r = { 0 };
	u32 seq = 0;
	producer_open(a->sock, a->kmsg);
	for (u32 i = 0; i < PH_FIT; i++) timed_line('a', seq++);
	sync_daemon();                                         /* read; then frozen */
	for (u32 i = 0; i < PH_FULL; i++) timed_line('a', seq++);
	sync_daemon();                                         /* frozen: reads again · restart: killed */
	if (a->n) {                                            /* restart: no logd — the kernel log */
		for (u32 i = 0; i < PH_FULL; i++) timed_line('a', seq++);
		sync_daemon();                                 /* restarted */
	}
	for (u32 i = 0; i < PH_FIT; i++) timed_line('a', seq++);
	r.produced[0] = seq;
	put_result(&r);
	sync_daemon();                                         /* read: the exit report (nothing left to say) would fit */
}
/* the fake logd's side of one sync: wait for the producer's ask (deadline), then the caller acts and answers (sync_answer) */
static bool sync_wait(u64 deadline)
{
	for (;;) {
		struct pollfd pf = { .fd = g_c2p[0], .events = POLLIN };
		u8 b;
		if (poll(&pf, 1, 20) > 0 && read(g_c2p[0], &b, 1) == 1) return true;
		if (mono_ms() >= deadline) return false;
	}
}
static void sync_answer(void)
{
	u8 b = 1;
	(void)!write(g_p2c[1], &b, 1);
}
static void sc_frozen(void)
{
	const char *sc = "frozen";
	char sock[256], km[256];
	sp(sock, sizeof sock, "f.sock");
	sp(km, sizeof km, "f.kmsg");
	nitems = 0;
	int s = bind_log(sock), fd, st = -1;
	struct pargs a = { sock, km, 0, true };
	int c = run_producer(p_phases, &a, &fd, s);
	u64 dl = mono_ms() + 60000;
	for (int step = 0; step < 2; step++) {                 /* 0: read, then frozen · 1: read, then reading */
		if (!sync_wait(dl)) { FAIL(sc, "the producer never reached its phase %d", step + 2); break; }
		drain(s, SRC_SOCK);
		sync_answer();
	}
	recv_until(s, dl, c, &st, false, SRC_SOCK);
	struct result r;
	u32 n = 2 * PH_FIT + PH_FULL;
	if (!get_result(fd, &r) || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); close(s); return; }
	struct acct ac = check_stream(sc, "drop", c, 'a', n, true);
	summary(sc, n, &ac, &r, "");
	if (ac.lines >= n) BROKEN(sc, "the freeze dropped nothing");
	if (ac.lines + ac.reported != n) FAIL(sc, "produced %u != received %u + reported %u", n, ac.lines, ac.reported);
	if (ac.reports != 1 || ac.reported != PH_FULL - 11)
		FAIL(sc, "%u reports saying %u lines, want exactly 1 (one freeze) saying %u", ac.reports, ac.reported, PH_FULL - 11);
	if (ac.late) FAIL(sc, "%u gaps without the report in front of the line after them", ac.late);
	close(s);
	unlink(sock);
}

static void sc_restart(void)
{
	const char *sc = "restart";
	char sock[256], km[256];
	sp(sock, sizeof sock, "r.sock");
	sp(km, sizeof km, "r.kmsg");
	nitems = 0;
	int fd0 = open(km, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd0 >= 0) close(fd0);
	int s = bind_log(sock), fd, st = -1;
	struct pargs a = { sock, km, 1, true };
	int c = run_producer(p_phases, &a, &fd, s);
	u64 dl = mono_ms() + 60000;
	u32 dead = 0, before_kmsg = 0, at_restart = 0;
	bool ok = sync_wait(dl);                               /* read, then frozen */
	if (ok) { drain(s, SRC_SOCK); sync_answer(); }
	if (ok && (ok = sync_wait(dl))) {                      /* killed: what it held is lost */
		dead = drain_dead(s);
		close(s);
		unlink(sock);
		before_kmsg = nitems;
		sync_answer();
	}
	if (ok && (ok = sync_wait(dl))) {                      /* restarted */
		s = bind_log(sock);
		at_restart = nitems;
		sync_answer();
	}
	if (!ok) { FAIL(sc, "the producer did not reach every phase"); if (c > 0) waitpid(c, &st, 0); close(s); return; }
	recv_until(s, dl, c, &st, false, SRC_SOCK);
	struct result r;
	u32 n = 2 * PH_FIT + 2 * PH_FULL;
	if (!get_result(fd, &r) || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); close(s); return; }
	/* arrival order across the three logs: the first daemon (incl. what it held), the kernel log, the second daemon */
	u32 n2 = nitems - at_restart;
	static struct item tail[MAXITEMS];
	memcpy(tail, items + at_restart, n2 * sizeof *tail);
	nitems = before_kmsg;
	read_kmsg(km);
	u32 nk = nitems - before_kmsg;
	if (nitems + n2 <= MAXITEMS) { memcpy(items + nitems, tail, n2 * sizeof *tail); nitems += n2; }
	struct acct ac = check_stream(sc, "drop", c, 'a', n, true);
	summary(sc, n, &ac, &r, NULL);
	if (!dead || !nk) BROKEN(sc, "the restart did not bite (dead %u, kernel-log lines %u)", dead, nk);
	if (ac.lines + ac.reported != n) FAIL(sc, "produced %u != received %u (%u held by the killed daemon, %u in the kernel log) + reported %u",
					     n, ac.lines, ac.dead, ac.kmsg, ac.reported);
	if (ac.reports != 1) FAIL(sc, "%u reports, want 1", ac.reports);
	bool rep_in_kmsg = false;
	for (u32 i = 0; i < nitems; i++)
		if (items[i].kind == K_REPORT && items[i].src == SRC_KMSG) rep_in_kmsg = true;
	if (!rep_in_kmsg) FAIL(sc, "the report did not ride in front of the first kernel-log line");
	if (ac.late) FAIL(sc, "%u gaps without the report in front of the line after them", ac.late);
	close(s);
	unlink(sock);
	unlink(km);
}

/* (4) no logd at all: every line to the kernel log, nothing counted, no report */
static void sc_nodaemon(void)
{
	const char *sc = "nodaemon";
	char sock[256], km[256];
	sp(sock, sizeof sock, "n.sock");
	sp(km, sizeof km, "n.kmsg");
	unlink(sock);
	nitems = 0;
	int fd0 = open(km, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd0 >= 0) close(fd0);
	int fd, st = -1;
	struct pargs a = { sock, km, 200, false };
	int c = run_producer(p_burst, &a, &fd, -1);
	struct result r;
	bool ok = get_result(fd, &r);
	if (c > 0) waitpid(c, &st, 0);
	if (!ok || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); return; }
	read_kmsg(km);
	struct acct ac = check_stream(sc, "drop", c, 'a', 200, true);
	summary(sc, 200, &ac, &r, "");
	if (ac.lines != 200 || ac.kmsg != 200) FAIL(sc, "%u of 200 lines in the kernel log", ac.kmsg);
	if (ac.reports) FAIL(sc, "%u reports: a kernel-log line was counted as dropped", ac.reports);
	unlink(km);
}

/* (5) two threads on the process's stream + one module thread with its own (slog_thread). The daemon is frozen until all three
 * threads logged 50 lines (each lost some: the queue holds 11), then reads at its own pace while they log 550 more each. The
 * module thread ends its stream as a module host does (slog_thread(NULL)) once the others are done and the daemon read its
 * queue (its end report then fits); the producer syncs before it exits (the process's exit report then fits). */
static int g_at50, g_plain_done;
static void *t_plain(void *v)
{
	char thr = (char)(long)v;
	for (u32 i = 0; i < 600; i++) {
		timed_line(thr, i);
		if (i == 49) __atomic_add_fetch(&g_at50, 1, __ATOMIC_SEQ_CST);
		mono_sleep_ms(3);
	}
	__atomic_add_fetch(&g_plain_done, 1, __ATOMIC_SEQ_CST);
	return NULL;
}
static void *t_mod(void *v)
{
	static struct slog_thread t = { .tag = "mod" };
	(void)v;
	slog_thread(&t);
	for (u32 i = 0; i < 600; i++) {
		timed_line('m', i);
		if (i == 49) {
			__atomic_add_fetch(&g_at50, 1, __ATOMIC_SEQ_CST);
			while (__atomic_load_n(&g_at50, __ATOMIC_SEQ_CST) < 3) mono_sleep_ms(1);
			sync_daemon();                         /* the daemon reads from now on */
		}
		mono_sleep_ms(3);
	}
	while (__atomic_load_n(&g_plain_done, __ATOMIC_SEQ_CST) < 2) mono_sleep_ms(1);
	sync_daemon();
	slog_thread(NULL);                                     /* its stream ends: its last count said */
	return NULL;
}
static void p_threads(void *v)
{
	struct pargs *a = v;
	struct result r = { 0 };
	producer_open(a->sock, a->kmsg);
	pthread_t ta, tb, tm;
	pthread_create(&ta, 0, t_plain, (void *)(long)'a');
	pthread_create(&tb, 0, t_plain, (void *)(long)'b');
	pthread_create(&tm, 0, t_mod, 0);
	pthread_join(ta, 0);
	pthread_join(tb, 0);
	pthread_join(tm, 0);
	r.produced[0] = r.produced[1] = r.produced[2] = 600;
	put_result(&r);
	sync_daemon();                                         /* the process's exit report then fits */
}
static void sc_threads(void)
{
	const char *sc = "threads";
	char sock[256], km[256];
	sp(sock, sizeof sock, "t.sock");
	sp(km, sizeof km, "t.kmsg");
	nitems = 0;
	int s = bind_log(sock), fd, st = -1;
	struct pargs a = { sock, km, 0, true };
	int c = run_producer(p_threads, &a, &fd, s);
	if (frozen_until(s, 1, mono_ms() + 60000, c, &st, SRC_SOCK)) FAIL(sc, "the threads never asked the frozen daemon to read");
	recv_until(s, mono_ms() + 60000, c, &st, false, SRC_SOCK);
	struct result r;
	if (!get_result(fd, &r) || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); close(s); return; }
	/* per thread: lines in order; per stream: the reports' sum is exactly what its threads lost */
	struct acct aa = check_stream(sc, "drop", c, 'a', 600, false), ab = check_stream(sc, "drop", c, 'b', 600, false);
	struct acct am = check_stream(sc, "mod", c, 'm', 600, true);
	/* check_stream counts the stream's reports once per call: aa and ab saw the same "drop" reports */
	u32 got_proc = aa.lines + ab.lines, rep_proc = aa.reported;
	summary("threads/p", 1200, &(struct acct){ .lines = got_proc, .reported = rep_proc, .reports = aa.reports }, &r, "(threads a+b, tag drop)");
	summary("threads/m", 600, &am, &r, "(module thread, tag mod)");
	if (got_proc >= 1200 || am.lines >= 600) BROKEN(sc, "a stream lost nothing (process received %u of 1200, module %u of 600)", got_proc, am.lines);
	if (got_proc + rep_proc != 1200) FAIL(sc, "process stream: produced 1200 != received %u + reported %u", got_proc, rep_proc);
	if (am.lines + am.reported != 600) FAIL(sc, "module stream: produced 600 != received %u + reported %u", am.lines, am.reported);
	if (aa.reports < 1 || am.reports < 1) FAIL(sc, "a stream said nothing (process %u reports, module %u)", aa.reports, am.reports);
	if (am.late) FAIL(sc, "module stream: %u gaps without the report in front of the line after them", am.late);
	if (aa.reports > 2 || am.reports > 2) FAIL(sc, "too many reports (process %u, module %u)", aa.reports, am.reports);
	close(s);
	unlink(sock);
}

/* (6) fork: the parent dropped lines, the child logs while the daemon reads again — the child must not report them. The
 * daemon is frozen until the child asks it to read (its 5 lines, then the parent's report + 5 lines: 11 places, all fit). */
static void p_fork(void *v)
{
	struct pargs *a = v;
	struct result r = { 0 };
	producer_open(a->sock, a->kmsg);
	for (u32 i = 0; i < 40; i++) timed_line('a', i);       /* the daemon is frozen: 29 of them dropped */
	int c = fork();
	if (c == 0) {
		sync_daemon();                                 /* the daemon reads again */
		for (u32 i = 0; i < 5; i++) timed_line('c', i);
		exit(0);                                       /* its exit-time report must say nothing either */
	}
	int st;
	if (c > 0) waitpid(c, &st, 0);
	for (u32 i = 40; i < 45; i++) timed_line('a', i);
	r.produced[0] = 45;
	r.produced[1] = (u32)c;                                /* the child's pid, for the checker */
	put_result(&r);
	sync_daemon();
}
static void sc_fork(void)
{
	const char *sc = "fork";
	char sock[256], km[256];
	sp(sock, sizeof sock, "k.sock");
	sp(km, sizeof km, "k.kmsg");
	nitems = 0;
	int s = bind_log(sock), fd, st = -1;
	struct pargs a = { sock, km, 0, true };
	int c = run_producer(p_fork, &a, &fd, s);
	if (frozen_until(s, 1, mono_ms() + 60000, c, &st, SRC_SOCK)) FAIL(sc, "the child never asked the frozen daemon to read");
	recv_until(s, mono_ms() + 60000, c, &st, false, SRC_SOCK);
	struct result r;
	if (!get_result(fd, &r) || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); close(s); return; }
	int child = (int)r.produced[1];
	struct acct ap = check_stream(sc, "drop", c, 'a', 45, true), ac = check_stream(sc, "drop", child, 'c', 5, true);
	summary("fork/par", 45, &ap, &r, "");
	summary("fork/chi", 5, &ac, &r, "");
	if (ap.lines >= 45) BROKEN(sc, "the parent lost nothing");
	if (ap.reports != 1 || ap.lines + ap.reported != 45) FAIL(sc, "parent: %u reports, received %u + reported %u != 45", ap.reports, ap.lines, ap.reported);
	if (ac.reports || ac.lines != 5) FAIL(sc, "child: %u reports (its parent's count), %u of 5 lines", ac.reports, ac.lines);
	close(s);
	unlink(sock);
}

/*@ (7) a supervisor's module thread (ngd_mod.c, as omci_ngd restarts the EEPROM monitor) ended and started again on the SAME
 * structure, RESTARTS times: the process's open descriptors stay flat (each run's own log socket is closed), and every line a
 * run dropped is said once — at its end, by the next run, or (the last run's) by the process's last report at exit. Run 0
 * finds the daemon frozen and syncs before it ends (its end report then fits: said at its end); runs 1..RESTARTS run against a
 * daemon that reads at its own pace (a busy machine makes them drop too); the producer syncs before it exits (the process's
 * last report then fits — what happens when it does not is exit()'s stated limit, slog.c). Then a bare slog_thread()
 * structure re-used by a second thread whose first never ended its stream: the re-use closes the earlier socket. */
static u32 count_fds(void)
{
	DIR *d = opendir("/proc/self/fd");
	u32 n = 0;
	if (!d) return 0;
	while (readdir(d)) n++;
	closedir(d);
	return n;
}
static u32 g_mseq;
static volatile int g_mod_sync;
static int mod_run(int ctl_fd)
{
	(void)ctl_fd;
	for (int i = 0; i < 30; i++) timed_line('m', g_mseq++);
	if (g_mod_sync) sync_daemon();                         /* the daemon reads its queue: the end report then fits */
	return 0;
}
static void mod_cycle(struct ngd_mod *m)
{
	if (ngd_mod_start(m)) return;
	struct pollfd pf = { .fd = ngd_mod_done_fd(m), .events = POLLIN };
	(void)poll(&pf, 1, 30000);
	(void)ngd_mod_stop(m, 5000);
}
static void *t_reuse(void *v)
{
	slog_thread(v);                                        /* never ended: the thread just returns */
	timed_line('r', 0);
	return NULL;
}
static void p_modules(void *v)
{
	struct pargs *a = v;
	struct result r = { 0 };
	static struct ngd_mod m = { .name = "mod", .run = mod_run, .stoppable = true };
	producer_open(a->sock, a->kmsg);
	ngd_mod_process_init();
	r.fds_none = count_fds();                              /* before any module ran: what an ENDED module leaves */
	g_mod_sync = 1;
	mod_cycle(&m);                                         /* run 0: the daemon is frozen for its 30 lines */
	g_mod_sync = 0;
	r.fds[0] = count_fds();
	for (int i = 1; i <= RESTARTS; i++) {                  /* runs 1..RESTARTS: the daemon reads */
		mod_cycle(&m);
		r.fds[i] = count_fds();
	}
	r.produced[0] = g_mseq;
	/* the bare structure: thread 1 logs and returns without ending its stream; thread 2 takes the same structure */
	static struct slog_thread t = { .tag = "reuse" };
	pthread_t th;
	pthread_create(&th, 0, t_reuse, &t);                  /* the first holds one socket in the structure ... */
	pthread_join(th, 0);
	u32 before = count_fds();
	for (int i = 0; i < 4; i++) { pthread_create(&th, 0, t_reuse, &t); pthread_join(th, 0); }   /* ... and so does the last */
	r.produced[1] = before;
	r.produced[2] = count_fds();
	put_result(&r);
	sync_daemon();                                         /* the process's last report (at exit) then fits */
}
/* the reports under `tag` from pid: how many, and the sum of their N */
static u32 reports_of(const char *tag, int pid, u32 *n)
{
	u32 k = 0;
	*n = 0;
	for (u32 i = 0; i < nitems; i++)
		if (items[i].kind == K_REPORT && !strcmp(items[i].tag, tag) && items[i].pid == pid) { k++; *n += items[i].n; }
	return k;
}
static void sc_modules(void)
{
	const char *sc = "modules";
	char sock[256], km[256];
	sp(sock, sizeof sock, "m.sock");
	sp(km, sizeof km, "m.kmsg");
	nitems = 0;
	int s = bind_log(sock), fd, st = -1;
	struct pargs a = { sock, km, 0, 0 };
	int c = run_producer(p_modules, &a, &fd, s);
	if (frozen_until(s, 1, mono_ms() + 120000, c, &st, SRC_SOCK)) FAIL(sc, "run 0 never asked the frozen daemon to read");
	recv_until(s, mono_ms() + 120000, c, &st, false, SRC_SOCK);
	struct result r;
	if (!get_result(fd, &r) || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); close(s); return; }
	u32 produced = r.produced[0], carried;
	u32 exit_reports = reports_of("drop", c, &carried);    /* the process's own stream logs nothing here: all for the module */
	struct acct am = check_stream_carried(sc, "mod", c, 'm', produced, true, carried);
	char fds[160];
	u32 o = 0;
	for (int i = 0; i <= RESTARTS && o < sizeof fds - 8; i++) o += (u32)snprintf(fds + o, sizeof fds - o, "%s%u", i ? "," : "", r.fds[i]);
	char extra[260];
	snprintf(extra, sizeof extra, "said at exit for it %u (%u reports); descriptors before any run %u, after each run: %s; bare re-use, after 1 thread -> after 4 more: %u -> %u",
		 carried, exit_reports, r.fds_none, fds, r.produced[1], r.produced[2]);
	summary(sc, produced, &am, &r, extra);
	if (am.lines >= produced) BROKEN(sc, "run 0 lost nothing");
	if (am.lines + am.reported + carried != produced)
		FAIL(sc, "produced %u != received %u + reported %u + said at exit %u", produced, am.lines, am.reported, carried);
	u32 first = 0;
	for (u32 i = 0; i < nitems; i++)
		if (items[i].kind == K_REPORT && !strcmp(items[i].tag, "mod") && items[i].pid == c) { first = items[i].n; break; }
	if (first != 30 - 11) FAIL(sc, "the module's first report said %u lines, run 0 dropped %u (30 lines, 11 places)", first, 30 - 11);
	if (exit_reports > 1) FAIL(sc, "%u reports at the process's exit, want at most 1", exit_reports);
	if (!r.fds[0]) BROKEN(sc, "/proc/self/fd could not be read");
	if (r.fds[0] != r.fds_none)
		FAIL(sc, "an ended module left its log socket open: descriptors %u before it ran, %u after it ended", r.fds_none, r.fds[0]);
	if (r.fds[RESTARTS] != r.fds[0])
		FAIL(sc, "the process's descriptors grew from %u to %u over %d module restarts: a log socket per run leaked", r.fds[0],
		     r.fds[RESTARTS], RESTARTS);
	if (r.produced[2] != r.produced[1])
		FAIL(sc, "a re-used slog_thread structure: descriptors %u after one thread, %u after 4 more", r.produced[1], r.produced[2]);
	close(s);
	unlink(sock);
}

/* (8) a module stream that ENDS while the daemon's queue is full keeps its count: the daemon is frozen (it reads only when the
 * producer syncs), so every step is the same on a quiet or a busy machine.
 *   moda run 0: 30 lines, 11 taken, 19 dropped; it ends with the queue full: its end report does not fit.
 *   modb run 0: 20 lines, all dropped (the queue is still full); it ends the same way — and is never run again.
 *   sync (the queue read). moda run 1: 5 lines — its first report says run 0's 19 under moda, in front of its first line.
 *   modc run 0: 10 lines, 5 fit beside moda's 6, 5 dropped; sync inside the run; it ends: its end report fits (said at ITS end).
 *   (after the first sync a forked child exits at once: its exit report must not say modb's 20 — they are its parent's.)
 *   sync; exit: the process's last report says modb's 20 (a structure never used again), under the process's tag, once. */
static u32 g_aseq, g_an, g_bseq, g_cseq;
static int mod_a(int ctl_fd)
{
	(void)ctl_fd;
	for (u32 i = 0; i < g_an; i++) timed_line('a', g_aseq++);
	return 0;
}
static int mod_b(int ctl_fd)
{
	(void)ctl_fd;
	for (int i = 0; i < 20; i++) timed_line('b', g_bseq++);
	return 0;
}
static int mod_c(int ctl_fd)
{
	(void)ctl_fd;
	for (int i = 0; i < 10; i++) timed_line('c', g_cseq++);
	sync_daemon();
	return 0;
}
static void p_modend(void *v)
{
	struct pargs *a = v;
	struct result r = { 0 };
	static struct ngd_mod ma = { .name = "moda", .run = mod_a, .stoppable = true }, mb = { .name = "modb", .run = mod_b, .stoppable = true },
			      mc = { .name = "modc", .run = mod_c, .stoppable = true };
	producer_open(a->sock, a->kmsg);
	ngd_mod_process_init();
	g_an = 30;
	mod_cycle(&ma);
	mod_cycle(&mb);
	sync_daemon();
	int k = fork();                                        /* a child that exits now: modb's kept count is its parent's */
	if (k == 0) exit(0);
	if (k > 0) waitpid(k, NULL, 0);
	g_an = 5;
	mod_cycle(&ma);
	mod_cycle(&mc);
	r.produced[0] = g_aseq;
	r.produced[1] = g_bseq;
	r.produced[2] = g_cseq;
	put_result(&r);
	sync_daemon();                                         /* the process's last report then fits */
}
static void sc_modend(void)
{
	const char *sc = "modend";
	char sock[256], km[256];
	sp(sock, sizeof sock, "e.sock");
	sp(km, sizeof km, "e.kmsg");
	nitems = 0;
	int s = bind_log(sock), fd, st = -1;
	struct pargs a = { sock, km, 0, 0 };
	int c = run_producer(p_modend, &a, &fd, s);
	if (frozen_until(s, -1, mono_ms() + 120000, c, &st, SRC_SOCK)) FAIL(sc, "the producer did not end");
	struct result r;
	if (!get_result(fd, &r) || st < 0 || !WIFEXITED(st)) { FAIL(sc, "producer failed (status %d)", st); close(s); return; }
	if (r.produced[0] != 35 || r.produced[1] != 20 || r.produced[2] != 10) BROKEN(sc, "the modules did not run (%u %u %u lines)",
										      r.produced[0], r.produced[1], r.produced[2]);
	u32 said_b;
	u32 exit_reports = reports_of("drop", c, &said_b);
	struct acct aa = check_stream(sc, "moda", c, 'a', 35, true), ab = check_stream(sc, "modb", c, 'b', 20, false),
		    ac = check_stream(sc, "modc", c, 'c', 10, true);
	summary("modend/a", 35, &aa, &r, "(ended with the queue full, run again)");
	summary("modend/b", 20, &ab, &r, "(ended with the queue full, never run again)");
	summary("modend/c", 10, &ac, &r, "(ended after the daemon read)");
	dprintf(1, "modend/x  the process's last report: %u report(s), %u lines\n", exit_reports, said_b);
	if (aa.lines < 11 || ab.lines)
		BROKEN(sc, "the frozen daemon took %u moda + %u modb lines before its first read, want 11 + 0 (11 places)", aa.lines, ab.lines);
	if (aa.reports != 1 || aa.reported != 19 || aa.late)
		FAIL(sc, "moda: %u reports saying %u lines (%u gaps with none in front), want 1 saying run 0's 19 at run 1's first line",
		     aa.reports, aa.reported, aa.late);
	if (ab.reports) FAIL(sc, "modb: %u reports under its own tag after it ended (it never ran again)", ab.reports);
	for (u32 i = 0; i < nitems; i++)
		if (items[i].kind == K_REPORT && items[i].pid != c)
			FAIL(sc, "a report of %u lines from pid %d under %s: a forked child said its parent's kept count", items[i].n, items[i].pid, items[i].tag);
	if (exit_reports != 1 || said_b != 20)
		FAIL(sc, "the process's last report: %u reports saying %u lines, want 1 saying modb's 20", exit_reports, said_b);
	if (ac.reports != 1 || ac.lines == 10) FAIL(sc, "modc: %u reports (%u of 10 lines taken), want 1 at its end", ac.reports, ac.lines);
	if (aa.lines + aa.reported != 35 || ab.lines + said_b != 20 || ac.lines + ac.reported != 10)
		FAIL(sc, "produced 35 / 20 / 10 != said %u / %u / %u", aa.lines + aa.reported, ab.lines + said_b, ac.lines + ac.reported);
	close(s);
	unlink(sock);
}

/* the queue must be the unit's: net.unix.max_dgram_qlen 10, and 11 datagrams fit */
static bool queue_is_units(void)
{
	char b[32] = "";
	long n = io_read_file("/proc/sys/net/unix/max_dgram_qlen", b, sizeof b - 1);
	b[n > 0 ? n : 0] = 0;
	long q = strtol(b, NULL, 10);
	if (q != 10) {
		dprintf(1, "BROKEN PROBE [slog-drop]: net.unix.max_dgram_qlen = %ld here, the unit's is 10 (run inside `unshare -rn`)\n", q);
		return false;
	}
	char sock[256];
	sp(sock, sizeof sock, "q.sock");
	int s = bind_log(sock), c = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	int fit = 0;
	if (s >= 0 && c >= 0 && io_unix_connect(c, sock) == 0)
		while (fit < 1000 && send(c, "x", 1, MSG_DONTWAIT) == 1) fit++;
	if (c >= 0) close(c);
	if (s >= 0) close(s);
	unlink(sock);
	if (fit != 11) {
		dprintf(1, "BROKEN PROBE [slog-drop]: %d datagrams fit in the queue, want 11 (qlen 10 + 1)\n", fit);
		return false;
	}
	dprintf(1, "queue: max_dgram_qlen=10, %d datagrams fit (the unit's)\n", fit);
	return true;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		dprintf(2, "usage: slog_drop_test <scratch-dir>   (inside unshare -rn)\n");
		return 2;
	}
	signal(SIGPIPE, SIG_IGN);
	snprintf(g_dir, sizeof g_dir, "%s", argv[1]);
	mkdir(g_dir, 0755);
	if (!queue_is_units()) return 2;
	if (pipe2(g_c2p, O_CLOEXEC) || pipe2(g_p2c, O_CLOEXEC)) {
		dprintf(1, "BROKEN PROBE [slog-drop]: no pipe for the producer's sync\n");
		return 2;
	}
	static const struct { const char *name; void (*fn)(void); } scs[] = {
		{ "burst", sc_burst }, { "frozen", sc_frozen }, { "restart", sc_restart }, { "nodaemon", sc_nodaemon },
		{ "threads", sc_threads }, { "fork", sc_fork }, { "modules", sc_modules }, { "modend", sc_modend },
	};
	const char *only = getenv("SLOG_DROP_ONLY");          /* diagnosis: one scenario by name */
	for (u32 i = 0; i < ARRAY_LEN(scs); i++)
		if (!only || !strcmp(only, scs[i].name)) scs[i].fn();
	dprintf(1, "slog_drop_test: %d failed, %d broken\n", n_fail, n_broken);
	return n_fail ? 1 : n_broken ? 2 : 0;           /* a failure outranks a probe that did not bite: neither passes */
}
