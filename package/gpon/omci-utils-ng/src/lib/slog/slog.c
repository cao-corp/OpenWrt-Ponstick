/* SPDX-License-Identifier: GPL-2.0-only */
/*@ slog.c — the syslog client over /dev/log, its /dev/kmsg fallback, and a logger(1)-compatible entry point (SYS).
 *
 * WIRE FORMAT, and why each byte is there (DATA: ubox 2025.10.30 log/syslog.c, the logd BOTH images run — stock2
 * ships /sbin/logd and procd too):
 *   · logd binds /dev/log as AF_UNIX SOCK_DGRAM (usock USOCK_UNIX|USOCK_UDP) and recv()s at most 1023 bytes
 *     (LOG_LINE_SIZE 1024) per message -> one datagram per line, capped at 1023.
 *   · it strips "^<([0-9]*)>" as the priority, then — iff the remainder is longer than 16 bytes and its byte 15 is a
 *     space — exactly SYSLOG_PADDING = 16 bytes of timestamp. So we always send the fixed 15-char RFC 3164 stamp
 *     "Mmm dd hh:mm:ss" + ' '. Sending no stamp would make logd eat the first 16 bytes of the tag whenever byte 15
 *     happened to be a space. busybox syslogd (the other /dev/log server this could meet) parses the same stamp.
 *   · the stamp is UTC (no TZ database here); both daemons replace it with their own receive time.
 *   · newlines inside a message are sent as-is; logd turns them into spaces.
 * Never blocks (MSG_DONTWAIT), never queues, reconnects once per message if logd restarted.
 *
 * A FULL QUEUE (EAGAIN: logd up, but its /dev/log queue of net.unix.max_dgram_qlen + 1 datagrams — 10 + 1 on the unit — is
 * full) DROPS the line, and the drop is COUNTED and SAID. The lesson of TASKS #812 (W1424): a sender that waits for a log
 * daemon that does not read is stopped by it — PID 1 was, and the hardware watchdog reset a tester's line; procd (patch 110) and
 * musl's syslog(3) (patch 960: a line waits at most 1 s) were fixed. We keep NEVER WAITING, not even musl's bounded second:
 * omcid answers the OLT on a deadline, and every program here logs from inside some exchange. What a drop costs instead:
 *   · the COUNT is per log STREAM: the process-wide stream of slog_open() — ONE count for all its threads (atomic; they share
 *     one tag and one socket, so their losses are one fact) — and each module thread's own stream (slog_thread(): it logs under
 *     the module's own tag, the name its lines had when it was a process, so its losses are said under that name). Exact for
 *     the stream: every line slog() was given and did not hand to logd or to the kernel log since the last report taken.
 *   · the REPORT, a warning under the stream's tag (the line's facility, [pid] as the stream's lines), with the words of
 *     procd's and musl's: "N log lines were dropped in S s, the last A s ago: the log daemon did not take them in time" (S
 *     from the first drop to the last, A from the last to the report). It is offered without waiting IN FRONT OF the next line,
 *     so it sits in the log right before the first line after the gap; when it does not fit, that line is not sent (it would
 *     jump the report) but dropped and counted too. The count ends when the report is taken.
 *   · at most ONE report per REPORT_HOLD_MS (10 s, procd's quiet time) per stream: a report takes one of the queue's 11
 *     places, and without the hold a program logging faster than logd drains would say "1 log lines were dropped" every other
 *     line (procd's first version flapped that way on the bench, 39 notices in 5 s). Inside the hold, lines that find room go
 *     out and drops keep counting; the report comes in front of the first line taken after it (S and A say when the losses were).
 *   · A COUNT IS NEVER DISCARDED WHILE THE PROCESS THAT MADE IT LIVES. A module thread's stream ends when the thread calls
 *     slog_thread(NULL) (omci_ngd's ngd_mod.c does, after the module's loop returns): its last report offered without waiting
 *     and without the hold, its socket closed. If logd's queue is still full, the count stays in the module's structure: the
 *     module's next run (the same structure, re-used at each restart) says it in its first report, under the module's tag,
 *     S and A counted from the first and last drop of the earlier run; for a structure never used again, the process's last
 *     report at exit() takes it (the ended streams that kept a count are on a list, each linked once; the count is MOVED into
 *     the process's stream, so it is said once). Until S2 (W1334) the re-use zeroed the count: a module restarted under log
 *     pressure lost its drops silently (measured: 18-50 of 270 lines on a busy laptop).
 *   · at exit() the process's stream offers what is left once more — its own count and what it took from the ended streams —
 *     without waiting and without the hold (a short program — an omng applet — would otherwise take its count with it); if that
 *     does not fit, nothing more can be done: the process ends, and its count with it (measured: 19 of 30 lines, no report).
 *     _exit() runs no report. A module thread still running at exit() is not an ended stream: its count ends with it.
 *   · a structure re-used without the end call has its old socket closed by slog_thread() itself (before the end call each
 *     restart of the EEPROM monitor leaked one: 8 -> 16 descriptors over 8 restarts); its count stays, as above.
 *   · a fork()ed child does not report its parent's count: a count belongs to the pid that made it (as musl's patch), and a
 *     report its parent's thread was sending at fork() does not keep the child's stream busy.
 *   · the KERNEL-LOG fallback below is NOT a drop: a line that goes there is taken (logd imports the kernel ring), so it is
 *     not counted, and the report rides in front of it the same way. If logd dies in the middle of a count, the next line
 *     finds no logd and goes to the kernel log with the report in front of it; the lines that sat in the dead daemon's queue are
 *     discarded by the kernel unseen (at most 11) and are not in the count. A line the kernel log refuses as well (no
 *     /dev/kmsg in a sandbox, not root) is lost uncounted, as before: no log is there to carry a count.
 *
 * No call waits: the most one slog() does is one report send() and one line send(), both MSG_DONTWAIT (or two kmsg writes,
 * O_NONBLOCK); tests/slog_drop_test.c bounds the longest call.
 *
 * WHEN /dev/log CANNOT BE REACHED (TASKS #591, W767): no socket file, nobody bound to it (ECONNREFUSED), or the send
 * failing again after one reconnect — the line goes to the KERNEL LOG instead, as one write() of "<PRI>TAG[PID]: MSG" to
 * /dev/kmsg. Why there (DATA, W767 §3): logd (S12) reads /proc/kmsg from the oldest record still in the ring, so a line
 * written at boot before it started (uci-defaults under S10boot, S11 scripts) shows in `logread` once it does, as
 * "FAC.LVL kernel: [uptime] TAG: MSG" — the facility and level are the kernel record's, which keeps the "<PRI>" we
 * write (devkmsg_write: level = PRI & 7, facility = PRI >> 3 unless 0, then user); and in `dmesg` and on the serial
 * console at once. Same format as libubox's ulog_kmsg (what procd uses before logd).
 *   · never blocks: O_NONBLOCK, one write, no retry; a failed open (not root, no /dev in a sandbox) drops the line.
 *     O_APPEND is a no-op on the device and makes a sandbox's REGULAR-file /dev/kmsg grow instead of being overwritten.
 *   · opened and closed per line: /dev/kmsg's rate limit (printk_devkmsg=ratelimit, 10 lines / 5 s) is per OPEN FILE
 *     and DROPS rather than waits, so a fresh open per line lets a boot-time burst through.
 *   · the stamp is left out (the kernel stamps the record), embedded newlines become spaces (logd's own rule for
 *     /dev/log; in the ring each would print as a separate line) and the line is cut at 992 bytes (LOG_LINE_MAX on
 *     3.10, which rejects a longer write whole; 6.12 takes 1024), a trailing newline included.
 *   · no state: the next line tries /dev/log first again, so a long-running program falls back only while logd is
 *     really unreachable (start of boot, a logd restart, after K89log at shutdown).
 */
#include "base/base.h"
#include "slog/slog.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/socket.h>
#include <time.h>

static struct {
	char tag[48];
	int flags, facility, fd;
	const char *sock, *kmsg;
	struct slog_lost lost;                                  /* the process-wide stream's dropped lines (head comment) */
} L = { "rt", 0, LOG_USER, -1, "/dev/log", "/dev/kmsg", { 0 } };

/*@ TASKS #657 C6 (W933): the calling thread's own tag / socket / console, when it is a supervisor's module thread (slog.h) */
static __thread struct slog_thread *T;
/* the current stream's socket, -1 = none (a module thread keeps it + 1 in `sock`, so a zero-initialised structure holds none) */
static int sock_get(void) { return T ? T->sock - 1 : L.fd; }
static void sock_set(int fd)
{
	if (T) T->sock = fd + 1;
	else L.fd = fd;
}
static const char *cur_tag(void) { return T ? T->tag : L.tag; }
static struct slog_lost *cur_lost(void) { return T ? &T->lost : &L.lost; }

void slog_set_socket(const char *path) { slog_close(); L.sock = path; }
void slog_set_kmsg(const char *path) { L.kmsg = path; }

void slog_open(const char *tag, int flags, int facility)
{
	if (tag) strlcpy(L.tag, tag, sizeof L.tag);
	L.flags = flags;
	L.facility = facility & ~7;
}

void slog_close(void)
{
	int fd = sock_get();
	if (fd >= 0) close(fd);
	sock_set(-1);
}

static int log_connect(void)
{
	if (sock_get() >= 0) return 0;
	int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0) return -errno;
	int r = io_unix_connect(fd, L.sock);
	if (r) { close(fd); return r; }
	sock_set(fd);
	return 0;
}

static void stamp(char out[16])
{
	static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	time_t t = time(NULL);
	struct tm tm;
	if (!gmtime_r(&t, &tm)) memset(&tm, 0, sizeof tm);     /* 64-bit time_t: never fails before year 2^31 */
	snprintf(out, 16, "%.3s %2u %02u:%02u:%02u", mon + (unsigned)tm.tm_mon % 12u * 3, (unsigned)tm.tm_mday,
		    (unsigned)tm.tm_hour, (unsigned)tm.tm_min, (unsigned)tm.tm_sec);
}

#define KMSG_LINE_MAX 992      /* LOG_LINE_MAX on 3.10 (1024 - PREFIX_MAX 32); 6.12's PRINTKRB_RECORD_MAX is 1024 */

/* line = "<PRI>" (plen bytes) + 16 bytes of stamp + "TAG[PID]: MSG"; written as "<PRI>TAG[PID]: MSG". 0 = written. */
static int log_kmsg(const char *line, u32 plen, u32 len)
{
	char k[KMSG_LINE_MAX];
	u32 n = 0;
	if (!L.kmsg || len < plen + 16) return -ENOENT;
	for (u32 i = 0; i < len && n < sizeof k - 1; i++) {
		if (i >= plen && i < plen + 16) continue;
		k[n++] = line[i] == '\n' ? ' ' : line[i];
	}
	k[n++] = '\n';                                          /* the kernel drops it; a test's regular file keeps lines */
	int fd = open(L.kmsg, O_WRONLY | O_APPEND | O_NONBLOCK | O_NOCTTY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	long w = write(fd, k, n);
	int r = w < 0 ? -errno : 0;
	close(fd);
	return r;
}

/* "<PRI>Mmm dd hh:mm:ss TAG[PID]: " into sb; *plen = the length of "<PRI>" */
static void line_head(strbuf *sb, int pri, const char *ts, u32 *plen)
{
	sb_printf(sb, "<%d>", pri);
	*plen = sb->len;
	sb_printf(sb, "%s %s", ts, cur_tag());
	if (L.flags & SLOG_PID) sb_printf(sb, "[%d]", getpid());
	sb_puts(sb, ": ");
}

/* ---- dropped lines: counted per stream, said once (head comment) ---- */
#define REPORT_HOLD_MS 10000u           /*@ at most one report per stream in this time (procd patch 110's LOG_QUIET_MS) */

/* a count (or a report in flight) inherited across fork() belongs to the parent: the child starts its own */
static void lost_own(struct slog_lost *s, int pid)
{
	if (__atomic_load_n(&s->n, __ATOMIC_SEQ_CST) && __atomic_load_n(&s->pid, __ATOMIC_SEQ_CST) != pid)
		__atomic_store_n(&s->n, 0u, __ATOMIC_SEQ_CST);
	int b = __atomic_load_n(&s->busy, __ATOMIC_SEQ_CST);
	if (b && b != pid) __atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);
}

/* one line dropped on a full queue */
static void lost_count(struct slog_lost *s)
{
	int pid = getpid();
	u32 now = (u32)mono_ms();
	lost_own(s, pid);
	__atomic_store_n(&s->pid, pid, __ATOMIC_SEQ_CST);       /* before the count: a thread that sees n != 0 sees our pid */
	if (__atomic_fetch_add(&s->n, 1u, __ATOMIC_SEQ_CST) == 0) __atomic_store_n(&s->since, now, __ATOMIC_SEQ_CST);
	__atomic_store_n(&s->last, now, __ATOMIC_SEQ_CST);
}

enum { REP_SOCKET, REP_KMSG };
/* Offer the stream's report, without waiting, in front of a line (pri: the line's; the report is a warning of its facility).
 * 0: nothing to say, or the report was taken (the count is over) · 1: held (a report went out less than REPORT_HOLD_MS ago:
 * the line goes as usual) · -EAGAIN: no room (the caller drops and counts the line) · -EBUSY: another thread of the process
 * is sending it (the same) · another -errno: the socket is gone (the caller reconnects). at_exit: no hold. */
static int lost_report(struct slog_lost *s, int pri, const char *ts, int sink, bool at_exit)
{
	if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST)) return 0;
	int pid = getpid();
	lost_own(s, pid);
	if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST)) return 0;
	int idle = 0;
	if (!__atomic_compare_exchange_n(&s->busy, &idle, pid, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return -EBUSY;
	u32 now = (u32)mono_ms(), told = __atomic_load_n(&s->told, __ATOMIC_SEQ_CST);
	int r = 1;
	if (at_exit || !told || now - told >= REPORT_HOLD_MS) {
		u32 n = __atomic_load_n(&s->n, __ATOMIC_SEQ_CST);
		u32 last = __atomic_load_n(&s->last, __ATOMIC_SEQ_CST);
		u32 span = last - __atomic_load_n(&s->since, __ATOMIC_SEQ_CST), ago = now - last;
		char line[320];
		strbuf sb;
		u32 plen;
		sb_init(&sb, line, sizeof line);
		line_head(&sb, (pri & ~7) | LOG_WARNING, ts, &plen);
		sb_printf(&sb, "%u log lines were dropped in %u.%u s, the last %u.%u s ago: the log daemon did not take them in time",
			  n, span / 1000u, span / 100u % 10u, ago / 1000u, ago / 100u % 10u);
		if (sink == REP_KMSG) {
			r = log_kmsg(line, plen, sb.len);
		} else {
			long w = send(sock_get(), line, sb.len, MSG_DONTWAIT | MSG_NOSIGNAL);
			r = w < 0 ? -errno : 0;
		}
		if (r == 0) {
			/* lines other threads dropped while it went out start the next count */
			if (__atomic_sub_fetch(&s->n, n, __ATOMIC_SEQ_CST))
				__atomic_store_n(&s->since, __atomic_load_n(&s->last, __ATOMIC_SEQ_CST), __ATOMIC_SEQ_CST);
			__atomic_store_n(&s->told, now ? now : 1u, __ATOMIC_SEQ_CST);
		}
	}
	__atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);
	return r;
}

/* the current stream's count, offered once more without the hold: its end (head comment) */
static void last_report(void)
{
	struct slog_lost *s = cur_lost();
	if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST)) return;
	char ts[16];
	stamp(ts);
	int r = log_connect() ? -ENOTCONN : lost_report(s, L.facility, ts, REP_SOCKET, true);
	if (r < 0 && r != -EAGAIN && r != -EBUSY) (void)lost_report(s, L.facility, ts, REP_KMSG, true);
}

/* The module streams that ENDED with a count their last report could not say (head comment): each structure linked once and
 * never unlinked (a structure outlives the process's exit, slog.h). Its next run says the count; at exit() the process's last
 * report takes what is still there. */
static struct slog_thread *kept;

static void keep_ended(struct slog_thread *t)
{
	if (!__atomic_load_n(&t->lost.n, __ATOMIC_SEQ_CST) || __atomic_exchange_n(&t->kept, 1, __ATOMIC_SEQ_CST)) return;
	struct slog_thread *h = __atomic_load_n(&kept, __ATOMIC_SEQ_CST);
	do t->kept_next = h;
	while (!__atomic_compare_exchange_n(&kept, &h, t, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
}

/* exit(): every count an ended stream still holds MOVES to the process's stream (taken from the structure as lost_report takes
 * a count: under its busy mark, so it is said once), with its first and last drop, so S and A stay true */
static void take_kept(void)
{
	int pid = getpid();
	struct slog_lost *d = &L.lost;
	for (struct slog_thread *t = __atomic_load_n(&kept, __ATOMIC_SEQ_CST); t; t = t->kept_next) {
		struct slog_lost *s = &t->lost;
		int idle = 0;
		lost_own(s, pid);                               /* a fork()ed child does not say its parent's */
		if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST) ||
		    !__atomic_compare_exchange_n(&s->busy, &idle, pid, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
			continue;
		u32 n = __atomic_load_n(&s->n, __ATOMIC_SEQ_CST);
		u32 since = __atomic_load_n(&s->since, __ATOMIC_SEQ_CST), last = __atomic_load_n(&s->last, __ATOMIC_SEQ_CST);
		lost_own(d, pid);
		__atomic_store_n(&d->pid, pid, __ATOMIC_SEQ_CST);
		u32 had = __atomic_fetch_add(&d->n, n, __ATOMIC_SEQ_CST);
		if (!had || (s32)(since - __atomic_load_n(&d->since, __ATOMIC_SEQ_CST)) < 0) __atomic_store_n(&d->since, since, __ATOMIC_SEQ_CST);
		if (!had || (s32)(last - __atomic_load_n(&d->last, __ATOMIC_SEQ_CST)) > 0) __atomic_store_n(&d->last, last, __ATOMIC_SEQ_CST);
		__atomic_sub_fetch(&s->n, n, __ATOMIC_SEQ_CST);
		__atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);
	}
}

/* exit(): the process-wide stream's end */
__attribute__((destructor)) static void slog_exit_report(void)
{
	struct slog_thread *t = T;
	T = NULL;                                               /* the process's stream, whichever thread calls exit() */
	take_kept();
	last_report();
	T = t;
}

/* A module thread's stream: the one it ends (its last report, its socket closed — the stream's owner closes what it
 * opened; a count the report could not say kept), then the one it takes. A structure that still holds a socket (a thread that
 * never ended its stream) has it closed here: one structure serves one thread at a time. */
void slog_thread(struct slog_thread *t)
{
	if (T) {
		last_report();
		slog_close();
		keep_ended(T);
	}
	T = NULL;
	if (t) {
		if (t->sock > 0) close(t->sock - 1);
		t->sock = 0;
		t->len[0] = t->len[1] = 0;
		__atomic_store_n(&t->lost.told, 0u, __ATOMIC_SEQ_CST);   /* a new run, no hold; the count it kept stays for its report */
	}
	T = t;
}

void vslog(int pri, const char *fmt, va_list ap)
{
	char line[1024];
	char ts[16];
	strbuf sb;
	u32 plen;
	if (!(pri & ~7)) pri |= L.facility;
	stamp(ts);
	sb_init(&sb, line, sizeof line);
	line_head(&sb, pri, ts, &plen);
	u32 hdr = sb.len;
	/* the message: formatted into the remaining room; truncation keeps the head. A failed format (-1: EOVERFLOW, EILSEQ) is
	 * an empty message — cast to u32 it read as the whole room, unwritten stack bytes sent as the line */
	int n = vsnprintf(line + sb.len, sizeof line - sb.len, fmt, ap);
	if (n < 0) n = 0;
	u32 len = sb.len + (u32)MIN((u32)n, (u32)(sizeof line - 1 - sb.len));
	while (len > hdr && line[len - 1] == '\n') len--;
	if (len > 1023) len = 1023;
	if (L.flags & SLOG_STDERR) {
		io_write_all(2, cur_tag(), strlen(cur_tag()));
		io_write_all(2, ": ", 2);
		io_write_all(2, line + hdr, len - hdr);
		io_write_all(2, "\n", 1);
	}
	struct slog_lost *lost = cur_lost();
	for (int attempt = 0; attempt < 2; attempt++) {
		if (log_connect()) break;                        /* no /dev/log, or nobody bound to it */
		long r = lost_report(lost, pri, ts, REP_SOCKET, false);  /* the count of earlier drops goes first */
		if (r == -EAGAIN || r == -EBUSY) {
			lost_count(lost);                       /* no room for the report: none for the line either */
			return;
		}
		if (r < 0) {
			slog_close();                           /* ECONNREFUSED/ENOTCONN: logd restarted */
			continue;
		}
		r = send(sock_get(), line, len, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (r < 0) r = -errno;
		if (r >= 0) return;
		if (r == -EAGAIN) {
			lost_count(lost);                       /* logd's queue full: drop and count, never wait */
			return;
		}
		slog_close();                                   /* ECONNREFUSED/ENOTCONN: logd restarted */
	}
	/* logd unreachable: the kernel log. Not a drop — the line is taken there; an earlier count rides in front of it. */ /*@ #591 */
	(void)lost_report(lost, pri, ts, REP_KMSG, false);
	(void)log_kmsg(line, plen, len);
}

void slog(int pri, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vslog(pri, fmt, ap);
	va_end(ap);
}

/* the console of a to_log module thread: complete lines out, a partial one kept (procd's instance_stdio: one log line per '\n',
 * a full buffer sent as it is) */
static void con_lines(int s, int pri)
{
	char *b = T->buf[s];
	u32 start = 0;
	for (u32 i = 0; i < T->len[s]; i++) {
		if (b[i] != '\n') continue;
		slog(pri, "%.*s", (int)(i - start), b + start);
		start = i + 1;
	}
	if (start == 0 && T->len[s] == sizeof T->buf[s]) {    /* no newline in a full buffer: send it as one line */
		slog(pri, "%.*s", (int)T->len[s], b);
		start = T->len[s];
	}
	memmove(b, b + start, T->len[s] - start);
	T->len[s] -= start;
}

void slog_vcprintf(int fd, const char *fmt, va_list ap)
{
	if (!T || !T->to_log || (fd != 1 && fd != 2)) {
		vdprintf(fd, fmt, ap);
		return;
	}
	char tmp[1024];
	int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
	if (n <= 0) return;
	u32 left = MIN((u32)n, (u32)sizeof tmp - 1), off = 0;
	int s = fd == 2;
	while (left) {
		u32 k = MIN(left, (u32)sizeof T->buf[s] - T->len[s]);
		memcpy(T->buf[s] + T->len[s], tmp + off, k);
		T->len[s] += k;
		off += k;
		left -= k;
		con_lines(s, (s ? LOG_ERR : LOG_INFO));
	}
}

bool slog_console_logs(void) { return T && T->to_log; }

void slog_cprintf(int fd, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	slog_vcprintf(fd, fmt, ap);
	va_end(ap);
}

static const struct { const char *n; int v; } facs[] = {
	{ "kern", 0 }, { "user", 1 }, { "mail", 2 }, { "daemon", 3 }, { "auth", 4 }, { "syslog", 5 }, { "lpr", 6 },
	{ "news", 7 }, { "uucp", 8 }, { "cron", 9 }, { "authpriv", 10 }, { "ftp", 11 }, { "local0", 16 },
	{ "local1", 17 }, { "local2", 18 }, { "local3", 19 }, { "local4", 20 }, { "local5", 21 }, { "local6", 22 },
	{ "local7", 23 },
};
static const struct { const char *n; int v; } sevs[] = {
	{ "emerg", 0 }, { "panic", 0 }, { "alert", 1 }, { "crit", 2 }, { "err", 3 }, { "error", 3 }, { "warning", 4 },
	{ "warn", 4 }, { "notice", 5 }, { "info", 6 }, { "debug", 7 },
};

static int lookup(const char *s, u32 n, int which)
{
	u32 cnt = which ? ARRAY_LEN(sevs) : ARRAY_LEN(facs);
	for (u32 i = 0; i < cnt; i++) {
		const char *name = which ? sevs[i].n : facs[i].n;
		if (strlen(name) == n && strncmp(name, s, n) == 0) return which ? sevs[i].v : facs[i].v;
	}
	u32 v;
	char tmp[12];
	if (n == 0 || n >= sizeof tmp) return -1;
	memcpy(tmp, s, n);
	tmp[n] = 0;
	return parse_u32_full(tmp, 10, &v) ? -1 : (int)v;
}

/* busybox logger -p: "facility.level" or "level" (facility user) or a number */
int slog_parse_priority(const char *spec, int *pri)
{
	const char *dot = strchr(spec, '.');
	int fac = 1, sev;
	if (dot) {
		fac = lookup(spec, (u32)(dot - spec), 0);
		sev = lookup(dot + 1, (u32)strlen(dot + 1), 1);
		if (fac < 0 || fac > 23 || sev < 0 || sev > 7) return -EINVAL;
		*pri = fac << 3 | sev;
		return 0;
	}
	u32 v;
	if (!parse_u32_full(spec, 10, &v)) { *pri = (int)v; return 0; }
	sev = lookup(spec, (u32)strlen(spec), 1);
	if (sev < 0 || sev > 7) return -EINVAL;
	*pri = fac << 3 | sev;
	return 0;
}

int slog_logger(const char *tag, const char *prio_spec, const char *msg)
{
	int pri = LOG_USER | LOG_NOTICE;                 /* busybox logger default */
	if (prio_spec && slog_parse_priority(prio_spec, &pri)) return -EINVAL;
	char saved[48];
	int flags = L.flags;
	const char *ttag = T ? T->tag : NULL;                  /* a module thread logs under its own tag */ /*@ W933 */
	strlcpy(saved, L.tag, sizeof saved);
	if (tag) strlcpy(L.tag, tag, sizeof L.tag);
	if (T && tag) T->tag = L.tag;
	L.flags &= ~SLOG_PID;      /* logger(1) without -i: no [pid], whatever the calling process opened its log with */
	slog(pri, "%s", msg);
	L.flags = flags;
	strlcpy(L.tag, saved, sizeof L.tag);
	if (T) T->tag = ttag;
	return 0;
}
