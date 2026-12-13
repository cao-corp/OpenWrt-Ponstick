/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_mod.h — the module host of the supervisor (TASKS #657 C6, W933; DESIGN_657 §2 "Consolidation", W885 §7.5 / §8 item 3).
 *
 * omci_ngd hosts two former daemons as THREADS, each with its own state and its own loop: the EEPROM monitor (sfp_i2c's
 * daemon, sfp_daemon.c) and ocal's pipe server (ocal_server.c). A module:
 *   · runs on its own thread, started with EVERY signal blocked (the process's signals are the host's: omci_ngd's main loop, or
 *     a sandbox's ngd_mod_host_main below), named by prctl(PR_SET_NAME) after the module (/proc/<pid>/task/<tid>/comm);
 *   · gets what were its process signals as BYTES on a control pipe (`ctl_fd`, its read end, nonblocking): one byte = the
 *     signal number it used to receive (SIGHUP reload, SIGUSR1 / SIGUSR2 the EEPROM monitor's debug toggle / one dump,
 *     SIGTERM stop); EOF = stop. omci_ngd sends them for its own SIGHUP / SIGTERM and for its ubus methods;
 *   · logs under its own tag on its own socket and, in the supervisor, has its console (what it printed on stdout / stderr
 *     as a process, which procd put in the log as "<name>[<pid>]: …") turned into the same log lines — slog_thread().
 * A module that returns on SIGTERM (`stoppable`, the EEPROM monitor: it flushes its pending env saves) is joined at the host's
 * stop; one that does not (ocal: the vendor's server was killed, measured rc 143) ends with the process — or earlier by its own
 * end (ocal: /dev/optic0 did not open, or a client sent `quit`): its thread is detached, the host releases it (ngd_mod_release).
 * Each module's children are its own: the host reaps only the pids it started (omci_ngd's reap()), never waitpid(-1). */
#ifndef NGD_MOD_H
#define NGD_MOD_H

#include "base/base.h"
#include "slog/slog.h"
#include <pthread.h>

struct ngd_mod {
	const char *name;              /* the thread's name and the module's log tag ("sfp_i2c", "ocal") */
	int (*run)(int ctl_fd);        /* the module's loop: returns its exit code (a stoppable one after SIGTERM / EOF on ctl) */
	bool to_log;                   /* the module's console goes to the log (the supervisor) or to fd 1 / 2 (a sandbox) */
	bool stoppable;                /* run() returns on SIGTERM: joined at the stop */
	void (*reap)(void);            /* NULL, or: collect the module's own DETACHED children that exited (its loop does it while it
	                                * runs) — the host calls it through ngd_mod_reap_idle while the loop is NOT running */
	/* the host's, zero-initialised */
	int ctl[2];
	int done_fd[2];                /* one byte when run() returned: its read end is pollable (ngd_mod_done_fd) */
	pthread_t th;
	bool started;
	int done;                      /* __atomic: run() returned */
	int rc;
	struct slog_thread lt;
};

/* Start the module's thread (every signal blocked in it). 0, or -errno (logged by the caller). */
int ngd_mod_start(struct ngd_mod *m);
/* Hand the module one of its signals: 0, -EPIPE when it is not running, -EAGAIN when its control pipe is full. */
int ngd_mod_signal(struct ngd_mod *m, int sig);
/* Stop a stoppable module: SIGTERM, then wait up to wait_ms for its loop to return. Its exit code, or -ETIMEDOUT (the thread
 * is left; the process is about to end). A module that is not stoppable, or not running: 0 at once. */
int ngd_mod_stop(struct ngd_mod *m, u32 wait_ms);
/* A module that is not stoppable and whose loop returned: its (detached) thread is past its last use of m, so its four
 * descriptors are closed and it is no longer started (nothing left to poll or read). Anything else: nothing. */
void ngd_mod_release(struct ngd_mod *m);
/* a module's detached children (the EEPROM monitor's hand-over, its reboot) are reaped by the module's own loop
 * (kids[], sfp_io_rt.c) — so one still running when the loop ENDED (a crash, the stop, a module given up for the boot) stayed a
 * zombie until the process exited. The host calls this at each of its wake-ups (a child's SIGCHLD is one): while the loop is not
 * running, m->reap collects them (nothing else touches the module's kids[] then); while it runs, it does nothing.
 * (ngd_mod_reap_idle, below ngd_mod_running.) */ /*@ W1038 (R4 #8) */
/* readable once the module's loop returned (or ended: a module that failed to start) — a host polls it instead of waking up
 * to look; -1 when not started */
static inline int ngd_mod_done_fd(const struct ngd_mod *m) { return m->started ? m->done_fd[0] : -1; }
static inline bool ngd_mod_running(const struct ngd_mod *m)
{
	return m->started && !__atomic_load_n(&m->done, __ATOMIC_ACQUIRE);
}
static inline void ngd_mod_reap_idle(struct ngd_mod *m)    /*@ (the comment above: W1038) */
{
	if (m->reap && !ngd_mod_running(m)) m->reap();
}
/* The process-wide dispositions every host sets once, before starting a module: SIGPIPE ignored (a module writing to a FIFO
 * whose reader left — ocal's ack — gets EPIPE instead of ending the whole process). */
void ngd_mod_process_init(void);

/* A SANDBOX's whole program (TEST BUILDS ONLY, defined in test/ngd_mod_host.c: sfp_i2c.sbx -a, ocal_test): the process holds just this module, as it did when the
 * module was its own process — SIGUSR1 / SIGUSR2 / SIGHUP forwarded to it; SIGTERM / SIGINT / SIGQUIT forwarded and the module
 * joined (stoppable) or the signal taken with its default action (not stoppable: rc 143 / 130 / 131, the old process's);
 * SIGTRAP ignored as the EEPROM monitor's process did. Returns the module's exit code. The supervisor's host is omci_ngd's own
 * loop (omci_ngd.c); both use the start / signal / stop above and the same thread. */
int ngd_mod_host_main(struct ngd_mod *m);

#endif
