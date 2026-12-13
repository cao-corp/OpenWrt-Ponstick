/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_mod_host.c — TEST BUILDS ONLY: a sandbox's whole program on the supervisor's module host (ngd_mod.h ngd_mod_host_main).
 * The sandboxes that drive a module as the process it once was link it: ocal_test (ocal_main.c -DOCAL_HOSTED_TEST) and
 * sfp_i2c.sbx (sfp_i2c.c -DSFP_DAEMON_SBX: `-a`). The product's only host is omci_ngd's own loop (omci_ngd.c); W1352 moved this
 * out of ngd_mod.c so the shipped omng carries no test seam. */
#include "ngd_mod.h"
#include "evloop/evloop.h"
#include <poll.h>
#include <signal.h>

int ngd_mod_host_main(struct ngd_mod *m)
{
	static const int sigs[] = { SIGUSR1, SIGUSR2, SIGHUP, SIGTERM, SIGINT, SIGQUIT };
	int r;
	ngd_mod_process_init();
	signal(SIGTRAP, SIG_IGN);
	r = selfpipe_install(sigs, ARRAY_LEN(sigs));
	if (r) return r;
	r = ngd_mod_start(m);
	if (r) return r;
	for (;;) {
		struct pollfd p[2] = { { .fd = selfpipe_fd(), .events = POLLIN }, { .fd = m->done_fd[0], .events = POLLIN } };
		(void)poll(p, 2, -1);                           /* a signal, or the module's end: nothing else wakes this thread */
		for (int sig; (sig = selfpipe_next()) > 0;) {
			bool stop = sig == SIGTERM || sig == SIGINT || sig == SIGQUIT;
			if (stop && !m->stoppable) {
				signal(sig, SIG_DFL);                   /* the old process's end: killed by the signal */
				raise(sig);
				return 128 + sig;
			}
			(void)ngd_mod_signal(m, sig);
		}
		if (!ngd_mod_running(m)) break;
	}
	if (m->stoppable) {
		pthread_join(m->th, NULL);
		m->started = false;
	}
	return m->rc;
}
