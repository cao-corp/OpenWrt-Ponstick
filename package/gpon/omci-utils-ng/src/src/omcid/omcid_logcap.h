/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_logcap.h — the -l log file's SIZE BOUND (TASKS #636, W824, 2026-10-19). The file (/tmp/log/omcid_debug by default) lives
 * in tmpfs, i.e. in RAM that nothing can reclaim; until W824 it grew for the whole life of the process (rate-bound only: say()'s
 * lines). OMCID-FIX(log size bound): stock2's getopt fopen()s it "w" (omcid_startup.c's -l arm)
 * and every line, the trace printers' too, goes to it unbounded.
 * Ours keeps at most two generations of OMCID_LOG_CAP bytes each: when the next line would cross the cap the file is renamed to
 * <path>.1 (replacing the older one) and a fresh <path> is started with one line naming where the earlier lines went; if the
 * rename or the new open fails, the file is emptied in place (opened O_APPEND, so the next write lands at 0) — the bound holds
 * either way. Every line still goes to syslog first (say()), so nothing the file drops is lost from the system log.
 * PURE tier: the file operations come in through ops (the daemon's are open / write / rename / ftruncate; the unit
 * test's are an in-memory file system, test/omcid_test_logcap.c). */
#ifndef OMCID_LOGCAP_H
#define OMCID_LOGCAP_H
#include "omcid.h"
#include "base/base.h"
#include <stdio.h>
#include <unistd.h>

#define OMCID_LOG_CAP    65536u   /*@ bytes per generation: the live unit held one 16 KiB page after 19 h (W822 §3) */
#define OMCID_LOG_PATH_MAX 256u

struct omcid_logcap_ops {
	int  (*open_trunc)(void *user, const char *path);   /* a write-only, O_APPEND, O_TRUNC, created fd, or a negative errno */
	long (*write)(void *user, int fd, const void *p, u32 n);
	int  (*rename)(void *user, const char *from, const char *to);   /* 0 or < 0 */
	int  (*truncate)(void *user, int fd);                /* the file emptied: 0 or < 0 */
	void (*close)(void *user, int fd);
	void *user;
};

struct omcid_logcap {
	const struct omcid_logcap_ops *ops;
	int fd;                     /* -1 = no file */
	u32 bytes;                  /* in the current generation */
	u32 cap;
	u32 rotations;              /* generations started since open (renames + in-place restarts) */
	char path[OMCID_LOG_PATH_MAX];
	char old[OMCID_LOG_PATH_MAX + 2];   /* <path>.1 */
};

/* open (or reopen at another path: the previous fd closed only once the new one is open); 0, or a negative errno (the old file
 * kept) */
int  omcid_logcap_open(struct omcid_logcap *l, const struct omcid_logcap_ops *ops, const char *path, u32 cap);
/* one line (no newline in it: one is added); nothing when no file is open */
void omcid_logcap_line(struct omcid_logcap *l, const char *line);
void omcid_logcap_close(struct omcid_logcap *l);

#endif
