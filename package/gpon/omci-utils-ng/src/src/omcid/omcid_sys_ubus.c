/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_sys_ubus.c - the ubus client (SYS tier, MIPS only): our side of sysglue/ubus_glue.c (libubus). It subscribes to
 * ubusd's "network.interface" events and hands each to omcid_ifevent (omcid_ifevent.c has the effect and stock2's
 * addresses), and carries the UNI group's netifd requests (the OLT's IP-host addressing as dynamic interfaces: omcid_sys_uni.c
 * -> omcid_glue_net_set / _remove, TASKS #675). TASKS #375.
 *
 * stock2: ubus_connect(NULL) + ubus_register_event_handler(…, "network.interface") inside omci_init, a uloop thread
 * (started by 0x446e08: uloop_init, uloop_fd_add(the ubus fd), IFXOS_ThreadInit "omciubus" 0x446ef0; 100-ms
 * uloop_run_events, then the queued events); ours: omcid_ubus_sys_start + the main loop's poll on the ubus fd
 * (omcid_ubus_sys_pollfd / omcid_ubus_sys_service). Without ubusd its init FAILS ("Failed to connect to ubus!" ->
 * "Ubus init failed!" -> no daemon: omcid_exec_diff README O3).
 * OMCID-FIX(ubus optional): ours starts without ubusd and (re)connects every RETRY_MS — an omcid that cannot start
 * because ubusd is late or restarting answers the OLT nothing; the events it misses meanwhile are only AVCs, and a netifd
 * request made meanwhile waits in the glue's queue until the connection is back.
 * The socket: /var/run/ubus/ubus.sock (OpenWrt's libubus since 2017), else /var/run/ubus.sock (the 14.07-era path stock2's
 * libubus uses; usock.sh keeps a symlink there for it) — ubus_glue.c tries both.
 * (2026-10-14: this file spoke the ubus wire protocol by hand until the libubus step, DECISIONS D32(b).)
 */
#include "omcid_cli.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include <poll.h>
#include <syslog.h>

#if defined(__mips__)
#include "sysglue/omcid_glue.h"
#include "omcid_ubusapi.h"     /*@ TASKS #632 N1.0: the API's side on our headers */

#define RETRY_MS 5000u

static struct {
	bool up, logged;
	u64 due;
	struct omci_ctx *ctx;      /* the loop's, for the event callback (events arrive inside omcid_glue_ubus_service) */
	struct mib *mib;
} U;

static void glue_log(int prio, const char *msg)
{
	slog(prio, "%s", msg);
}

static void on_event(void *user, const char *type, const char *iface, const char *action)
{
	char ifname[17];
	bool up = false;
	int fr;
	(void)user;
	if (!U.ctx || !U.mib || !omcid_ubus_iface_event(type, iface, action, ifname, sizeof ifname, &up))
		return;
	(void)omcid_ifevent(U.ctx, U.mib, ifname, up);
	/*@ OMCID-FIX(host mac follows the netdev): the host's `ifup` after netifd put a changed MAC on it (omcid_cli.h) */
	fr = omcid_ifevent_follow(U.ctx, U.mib, ifname, up);
	if (fr > 0)
		slog(LOG_NOTICE, "[omcid] The IP host's MAC filter now admits the host interface's new MAC address.");
	else if (fr == -2)
		slog(LOG_WARNING, "[omcid] The IP host's MAC filter keeps its MAC address: the host interface's MAC address could not "
		     "be read. It is read again when the host interface next comes up.");
	else if (fr < 0)
		slog(LOG_WARNING, "[omcid] The IP host's MAC filter did not follow the host interface's new MAC address: the driver "
		     "refused the change. Unicast to the module's IP host may be dropped until the host interface comes up again or "
		     "the OLT sets up its port again.");
}

static void try_connect(u64 now)
{
	int rc = omcid_glue_ubus_connect();
	if (rc == 0) {
		U.up = true;
		if (U.logged)
			slog(LOG_NOTICE, "[omcid] ubus: listening to network.interface");
		U.logged = false;
		return;
	}
	U.up = false;
	U.due = now + RETRY_MS;
	if (!U.logged) {
		slog(LOG_WARNING, "[omcid] ubus: %s; network.interface events and the OLT's interface requests off until it connects",
		          rc == -2 ? "ubusd refused the network.interface pattern" : "ubusd is not reachable");
		U.logged = true;
	}
}

/*@ ---- TASKS #632 N1.0: the ubus API (DESIGN_N1_UBUS_API; omcid_ubusapi.h) — the event sink and the inline answers are the
 * glue's / our side's, joined here */
static struct omcid_api_env g_api_env;

static bool sink_has(int obj) { return U.up && omcid_glue_ev_subscribed(obj) != 0; }
static const struct omcid_rb_ops *sink_begin(int obj) { return omcid_glue_ev_begin(obj); }
static void sink_send(int obj, const char *type) { omcid_glue_ev_send(obj, type); }
static const struct omcid_ev_sink g_sink = { sink_has, sink_begin, sink_send };

/*@ status / mib.state / services: answered inside the glue's handler (no getter, no driver call, DESIGN_N1 §2.1) */
static void api_inline(const struct omcid_api_req *r, const struct omcid_rb_ops *rb)
{
	omcid_api_run(U.ctx, U.mib, r, rb);
}

void omcid_ubus_api_setup(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_env *env)
{
	U.ctx = ctx;
	U.mib = mib;
	g_api_env = *env;
	g_api_env.ev_counts = omcid_glue_ev_counts;
	omcid_api_set_env(&g_api_env);
	omcid_api_set_sink(&g_sink);
	omcid_glue_api_setup(api_inline);
}

bool omcid_ubus_api_step(struct omci_ctx *ctx, struct mib *mib)
{
	static struct omcid_api_req r;
	const struct omcid_rb_ops *rb;
	u64 t0;
	if (!U.up || !omcid_glue_api_take(&r))
		return false;
	t0 = mono_ms();
	rb = omcid_glue_api_reply_begin();
	if (rb)
		omcid_api_run(ctx, mib, &r, rb);
	omcid_glue_api_send(r.slot);
	omcid_api_served(r.kind, (u32)(mono_ms() - t0));
	return omcid_glue_api_pending() != 0;
}

void omcid_ubus_sys_start(u64 now)
{
	omcid_glue_ubus_setup(on_event, NULL, glue_log);
	try_connect(now);
}

void omcid_ubus_sys_pollfd(struct pollfd *pf)
{
	pf->fd = U.up ? omcid_glue_ubus_fd() : -1;
	pf->events = POLLIN;
	pf->revents = 0;
}

u64 omcid_ubus_sys_next_due(void)
{
	return U.up ? omcid_glue_ubus_next_due() : U.due;
}

/*@ the exit (shutdown_daemon, after mib_destroy): the netifd requests the teardown queued — ME 134 / 347's shutdowns remove
 * omci_host / omci_host6 — sent and answered, for at most budget_ms. The loop that serves them has ended: without this the
 * removes were never sent, and netifd keeps a dynamic interface past its creator (its ubus.c netifd_add_dynamic; a reload
 * keeps it too), so the OLT's address or DHCP client stayed on @host after omcid stopped (W1030 F5). Events that arrive meanwhile
 * reach no MIB (it is gone) */
void omcid_ubus_sys_flush(u32 budget_ms)
{
	u64 end = mono_ms() + budget_ms;
	U.ctx = NULL;
	U.mib = NULL;
	while (omcid_glue_ubus_next_due() != 0) {
		struct pollfd pf;
		u64 now = mono_ms();
		int ev;
		if (!U.up || now >= end) {
			slog(LOG_WARNING, "[omcid] exit: %s: the OLT's IP host interfaces may still be set in netifd",
			     U.up ? "netifd did not answer in time" : "ubusd is not reachable");
			return;
		}
		omcid_ubus_sys_pollfd(&pf);
		ev = poll(&pf, 1, (int)(end - now < 100u ? end - now : 100u));
		omcid_ubus_sys_service(NULL, NULL, ev > 0 ? pf.revents : 0, mono_ms());
	}
}

void omcid_ubus_sys_service(struct omci_ctx *ctx, struct mib *mib, short revents, u64 now)
{
	U.ctx = ctx;
	U.mib = mib;
	if (!U.up) {
		if (now >= U.due)
			try_connect(now);
		if (!U.up)
			return;
	}
	if (omcid_glue_ubus_service(now, (revents & (POLLIN | POLLHUP | POLLERR)) != 0) != 0) {
		U.up = false;
		U.due = now + RETRY_MS;
		if (!U.logged) {
			slog(LOG_WARNING, "[omcid] ubus: ubusd closed the connection; retrying every %u ms", RETRY_MS);
			U.logged = true;
		}
	}
}

#endif
