/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_yield.h — ASK THE LOGGER FOR MEMORY BEFORE A BIG /tmp WRITE (TASKS #643, W857; port_scoping/a4_specs/W857_reactive_yield.md).
 *
 * The logger (pon_watch, gpon-pon-watch) keeps its history in RAM (tmpfs) and gives it back REACTIVELY: it reads MemAvailable once a
 * second and deletes history while a reading is under OMNG_MEM_YIELD_KB (omng_mem.h) — so at rest it keeps its history, and a burst
 * takes it. A program about to take a lot of /tmp at once (today: OUR omcid's capture of an OLT-pushed image, omcid_swimage.h) asks
 * FIRST, and the logger gives the memory back before the program decides:
 *
 *   the requester   writes <dir>/<name>.req  ("pon_watch-yield 1 <id> <kB>\n"; temp + rename, so the logger never reads half a file)
 *   the logger      (inotify on <dir>, at every point it waits: its tick's sleep and every child it waits for) deletes up to <kB>
 *                   of its HISTORY in its rotation order — never its pins, the dark baseline, BUILD/PLAN, the newest snapshot or
 *                   the run's .log files — then writes <dir>/<name>.ack ("pon_watch-yield 1 <id> <asked> <freed> <avail>\n", temp
 *                   + rename) and removes the .req
 *   the requester   reads the .ack with ITS id (another id = an earlier request's answer: ignored), removes it, and decides on a
 *                   FRESH MemAvailable reading (the logger's <avail> is information).
 * WHY FILES + INOTIFY, not ubus (DATA/INFERENCE in W857 §3): the logger is a plain C program with no libubus and no event loop — its
 * waits are poll() on its children's pipes; an inotify descriptor joins those polls with no new library, works while ubusd is busy
 * or restarting (a burst is when LuCI's rpcd calls load ubusd), and a dead logger leaves only a file behind.
 * BOUNDED (the logger may be dead, stopped, or packing): the requester waits at most wait_ms; it answers -ESRCH at once when no
 * logger runs (no lock file, its pid gone, a zombie, or not a pon_watch: /proc/<pid>/stat) and re-checks that every
 * OMNG_YIELD_LIVE_MS while it waits, so a logger killed mid-request ends the wait early. Either way its request file is removed.
 * The paths and the format are a DOCUMENTED DUPLICATE in pon_watch.c (YIELD_*: it builds alone from its src/);
 * tools/mem_budget_check.py fails when the copies differ. */
#ifndef OMNG_YIELD_H
#define OMNG_YIELD_H

#include "base/base.h"

#define OMNG_YIELD_DIR     "/var/run/pon_watch.yield"
#define OMNG_YIELD_LOCK    "/var/run/pon_watch.lock"      /* pon_watch's lock file: flock'd for life, its pid inside */ /*@ W854 */
#define OMNG_YIELD_MAGIC   "pon_watch-yield 1"
#define OMNG_YIELD_WAIT_MS 1000u                          /* omcid's bound: see omcid_swimage.h (the OLT's Start is waiting) */
#define OMNG_YIELD_LIVE_MS 100u                           /* the logger's liveness re-checked this often while waiting */
#define OMNG_YIELD_POLL_MS 10u                            /* the answer file looked for this often */

struct omng_yield_ans {
	u32 id;
	long asked_kb, freed_kb, avail_kb;
	u32 waited_ms;                                       /* how long the requester waited (also filled on -ETIMEDOUT / -ESRCH) */
};

/* Ask the logger under `dir` (its lock file `lock`, `proc` the /proc root — "/proc" on the unit, a fake one in tests) for `kb` kB.
 * `name` names the request files: [a-z0-9_]{1,15}. 0 = answered (*ans filled) · -ESRCH no logger runs (or it died while we
 * waited) · -ETIMEDOUT no answer within wait_ms · -EINVAL bad arguments · another -errno: the request could not be written. */
int omng_yield_ask(const char *dir, const char *lock, const char *proc, const char *name, u32 kb, u32 wait_ms,
		   struct omng_yield_ans *ans);
/* the logger's pid when one runs (the lock file's pid; /proc/<pid>/stat names pon_watch and the process is not a zombie), else 0 */
long omng_yield_logger_pid(const char *lock, const char *proc);
/* parse an answer line; 0 ok, -EINVAL otherwise (exposed for the tests) */
int omng_yield_parse_ack(const char *s, struct omng_yield_ans *ans);

#endif
