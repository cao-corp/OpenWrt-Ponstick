/* SPDX-License-Identifier: GPL-2.0-only */
/*@ slog.h — the syslog client (/dev/log, AF_UNIX SOCK_DGRAM; /dev/kmsg when logd is unreachable) and a logger(1) entry.
 * Why ours, not musl's openlog/syslog (W833, DATA musl 1.2.6 src/misc/syslog.c): musl's send() has no MSG_DONTWAIT on a
 * blocking socket, so a stalled logd (net.unix.max_dgram_qlen 10, kernel 6.18 af_unix.c) STOPS the daemon that logs (our musl
 * patch 960 bounds that wait at 1 s — still a wait) — here a busy logd costs a dropped, COUNTED line; musl reports no failure, so the /dev/kmsg fallback for the lines before logd listens (#591, W767)
 * cannot be built on it; its LOG_PERROR copy has no tag; its ident is cut at 31 bytes. The formatting is musl's (vsnprintf,
 * gmtime_r).
 * Wire format (DATA: ubox logd log/syslog.c and busybox syslogd both parse it): "<PRI>Mmm dd hh:mm:ss TAG[PID]: MSG" — logd
 * strips "<PRI>" by regex and then exactly 16 bytes (SYSLOG_PADDING) iff byte 15 is a space, so the timestamp MUST be the fixed
 * 15-char form. Lines > 1023 bytes are cut (logd LOG_LINE_SIZE 1024). Priority: facility | severity (<syslog.h> LOG_*). When
 * /dev/log cannot be reached (before logd starts at boot, a logd restart, after K89log) the line goes to /dev/kmsg as
 * "<PRI>TAG[PID]: MSG" instead — logd imports the kernel ring, so a boot-time line still reaches logread; /dev/log is tried
 * first again on the next message. Lines are never queued and never block (MSG_DONTWAIT; kmsg O_NONBLOCK, one write).
 * A line that finds logd's queue FULL is dropped, COUNTED, and the count is said once, in front of the next line logd (or the
 * kernel log) takes: "N log lines were dropped in S s, the last A s ago: the log daemon did not take them in time" (a warning,
 * under the stream's tag) — at most one such report per 10 s per stream, plus one at exit() for what is left (slog.c's head). */
#ifndef LIB_SLOG_H
#define LIB_SLOG_H

#include "base/base.h"
#include <syslog.h>             /* LOG_* priorities and facilities */

#define SLOG_PID 1          /* append [pid] to the tag */
#define SLOG_STDERR 2       /* also copy to fd 2 ("TAG: MSG\n") */
void slog_open(const char *tag, int flags, int facility);
void slog(int pri, const char *fmt, ...) ATTR_PRINTF(2, 3);
void vslog(int pri, const char *fmt, va_list ap);
/* logger(1)-compatible entry: `logger -t TAG -p fac.sev MSG` == slog_logger("TAG", "fac.sev", "MSG") — no [pid] (logger
 * without -i), even in a process whose slog_open asked for one. */
int slog_logger(const char *tag, const char *prio_spec, const char *msg);
int slog_parse_priority(const char *spec, int *pri);         /* "daemon.info", "user.err", "6", ... */
void slog_close(void);
void slog_set_socket(const char *path);                      /* tests only; default "/dev/log" */

/*@ THREADS (TASKS #657 C6, W933). A MODULE THREAD of a supervisor (omci_ngd hosting the EEPROM monitor and ocal, ngd_mod.h)
 * calls slog_thread() once, first thing: from then on that thread logs under its OWN tag (the name procd gave the module's lines
 * when it was its own process) on its OWN /dev/log socket — no state shared between threads, no lock (a fork()ed child of any
 * thread, the reboot sequence, can still log). Every other thread, and every single-threaded program, keeps the process-wide
 * state of slog_open() exactly as before. Each of these streams counts and reports ITS OWN dropped lines under its own tag
 * (the process-wide one is shared by its threads: one count for all of them). `to_log` also sends the thread's CONSOLE (slog_cprintf below) to the log, as procd
 * did with the process's stdout / stderr: one line per '\n', stdout at LOG_INFO, stderr at LOG_ERR, the facility of
 * slog_open(); a partial line waits for its end (a full buffer is sent as it is). The caller owns the structure; it must
 * outlive the PROCESS's exit (every one is static: a module's struct ngd_mod, ocal's pipe_log[]), and serves one thread at a
 * time. slog_thread(NULL) at the thread's END ends its stream: its count of dropped lines offered once more, its socket closed
 * (a module host calls it after the module's loop returns); a count that report could not say stays in the structure — the
 * next thread that takes it says it in its first report, and at exit() the process's last report takes what is still there.
 * A structure taken again that still holds a socket has it closed then. */
/* the lines one log STREAM dropped on a full /dev/log queue and has not reported yet (slog.c); a module thread's is kept across
 * the re-use of its structure */
struct slog_lost {
	u32 n;                      /* lines dropped since the last report taken */
	u32 since, last;            /* mono_ms() (low 32 bits) of the first and the last of them */
	u32 told;                   /* mono_ms() (low 32 bits, never 0) of the last report taken; 0 = none yet */
	int pid;                    /* the process that counted them: a fork()ed child does not report its parent's */
	int busy;                   /* the pid of the process one of whose threads is sending the report; 0 = nobody */
};
struct slog_thread {
	const char *tag;
	bool to_log;
	int sock;                   /* its socket + 1; 0 = none (a zero-initialised structure holds none) */
	u32 len[2];                 /* the console's pending partial line, per stream (stdout, stderr) */
	char buf[2][1024];
	struct slog_lost lost;      /* this thread's own count of dropped lines: its own stream, its own report */
	struct slog_thread *kept_next;  /* slog.c's: the process's list of ended streams that kept a count (linked once) */
	int kept;                   /* slog.c's: on that list */
};
void slog_thread(struct slog_thread *t);
/* The CONSOLE of the calling thread: fd 1 / fd 2 as dprintf (every program, every thread without slog_thread or with
 * to_log false) — or, in a to_log module thread, its log lines as above. */
void slog_cprintf(int fd, const char *fmt, ...) ATTR_PRINTF(2, 3);
/* true in a to_log module thread: a module that prints through C stdio (ocal) sends its console through slog_vcprintf
 * there, and keeps its stdio (and its buffering) everywhere else */
bool slog_console_logs(void);
void slog_vcprintf(int fd, const char *fmt, va_list ap);
void slog_set_kmsg(const char *path);                        /* tests only; default "/dev/kmsg" (NULL = no fallback) */

#endif
