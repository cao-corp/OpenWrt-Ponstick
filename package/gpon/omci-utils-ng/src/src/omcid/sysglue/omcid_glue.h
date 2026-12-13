/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_glue.h — OUR omcid's door to OpenWrt's libuci and libubus (TASKS #375, the libuci / libubus step, 2026-10-14;
 * DECISIONS D32(b)). The rest of omcid is built on the rt runtime (rt.h); these translation units are ordinary musl C that
 * include <uci.h> / <libubus.h>, so the two header worlds never meet: this header uses stdint only.
 *
 *   uci_glue.c   — libuci in-process (what stock2 did itself; ours used to spawn `uci` through the usock shell bridge)
 *   ubus_glue.c  — libubus: the "network.interface" event listener + netifd's `ifup` as ubus calls, both on OUR loop's fd
 *   null_glue.c  — the same API answering "unavailable", for the static test programs that link the daemon's SYS tier
 *                  (hook tests, crash fake, hub harness) but have no libuci / libubus to link
 *
 * RUNTIME COEXISTENCE (INFERENCE from lib/README.md + the libraries' code, each point checked in the source):
 *   - ONE C library: since W833 (TASKS #608 (2)) the programs call musl directly and lib/ holds only what no library has, so
 *     malloc/free, errno and stdio are musl's for both sides. lib/'s own code never uses the heap; libuci/libubus do
 *     (musl malloc). No allocator crosses the boundary: every string handed out is copied into the caller's buffer.
 *   - errno: every caller reads it right after its own musl call (tools/syscall_lint.py, make check); the glue likewise.
 *   - signals: libubus's context init calls uloop_init() (libubus.c __ubus_ctx_init), which installs handlers ONLY where
 *     the disposition is still SIG_DFL (libubox uloop.c uloop_install_handler / uloop_ignore_signal): omcid sets SIGINT /
 *     SIGTERM (selfpipe_install) and SIGPIPE (SIG_IGN) first, so uloop leaves them alone; SIGCHLD would get a handler
 *     with sa_flags 0 (EINTR on every child exit) — ubus_glue sets uloop_handle_sigchld = false before connecting.
 *   - uloop is never RUN: see ubus_glue.c's head (what libubus needs from it, and what this file does instead). */
#ifndef OMCID_GLUE_H
#define OMCID_GLUE_H
#include <stdint.h>
#include "../omcid_net_ops.h"

/* ------------------------------------------------------------------------------------------------------- libuci */
/* `uci -q get <path>` in-process: the value (a list: its items joined by one space, the CLI's output), a section's type
 * for "pkg.section"; >= 0 = the length written to out (NUL-terminated, cut to cap - 1), < 0 = no such option / section. */
long omcid_glue_uci_get(const char *path, char *out, uint32_t cap);
/* a BATCH of reads (one configuration resolve): between begin and end every omcid_glue_uci_get shares one context —
 * each package loaded once, the values of one moment of its file; nested calls count, the outermost end frees it */ /*@ W1230 */
void omcid_glue_uci_batch_begin(void);
void omcid_glue_uci_batch_end(void);
/*@ (TASKS #675: omcid writes nothing to the UCI store — the OLT's IP-host addressing goes to netifd, below) */
/* /etc/config/<pkg> loads (0) or not (-1) — a reload refuses an unreadable gpon file */ /*@ TASKS #620 */
int  omcid_glue_uci_pkg_ok(const char *pkg);

/* ------------------------------------------------------------------------------------------------------ libubus */
typedef void (*omcid_glue_event_fn)(void *user, const char *type, const char *iface, const char *action);
typedef void (*omcid_glue_log_fn)(int prio, const char *msg);      /* prio: syslog's (4 warning, 5 notice, 6 info) */

void     omcid_glue_ubus_setup(omcid_glue_event_fn ev, void *user, omcid_glue_log_fn log);
int      omcid_glue_ubus_connect(void);           /* 0 = connected + the event handler registered; < 0 = not (retry) */
int      omcid_glue_ubus_fd(void);                /* the ubusd socket, or -1 while down */
/* read what ubusd sent (readable != 0), deliver the events, drain libubus's pending queue, send the next netifd request
 * and run its timeout. 0 = still connected, -1 = the connection is gone (the caller retries omcid_glue_ubus_connect later;
 * a queued request stays queued, and one netifd had not carried out goes back to the queue's head: r684 RV2). */
int      omcid_glue_ubus_service(uint64_t now_ms, int readable);
uint64_t omcid_glue_ubus_next_due(void);          /* absolute ms of the netifd request's next timer, 0 = none */
/*@ queue `ubus call network add_dynamic {"name": <name>, <options>}` / `ubus call network.interface.<name> remove` (TASKS
 * #675, omcid_net_ops.h), sent from the loop: 0 queued (a request still waiting for that name is replaced), -1 the queue is
 * full */
int      omcid_glue_net_set(const char *name, const struct omcid_net_opt *o, uint32_t n);
int      omcid_glue_net_remove(const char *name);
/* the device netifd reports for interface `iface` (`network.interface.<iface> status` "device"), synchronous within
 * timeout_ms — on the loop's connection, or one of its own before the loop connects: 0 = in out, -1 = none */ /*@ W1035 */
int      omcid_glue_net_device(const char *iface, char *out, uint32_t cap, int timeout_ms);

/* ------------------------------------------------------------------------------------- the ubus object "omcid"
 * `ubus call omcid reload {"by"?, "dry_run"?, "credentials"?}` and
 * `ubus call omcid reregister {"by"?, "reason"?}`. A call is DEFERRED (ubus_defer_request): the handler only checks and queues
 * it; omcid's loop takes it (omcid_glue_ubus_take), does the work outside libubus's dispatch and answers it
 * (omcid_glue_ubus_reply). The object is added at the first connection (libubus re-adds it on a reconnect); calls still
 * queued when the connection goes are dropped. */ /*@ TASKS #620 (DESIGN_NATIVE_CONFIG §4.1) */
enum { OMCID_GLUE_REQ_RELOAD = 1, OMCID_GLUE_REQ_REREGISTER = 2 };
struct omcid_glue_req {
	int      kind;            /* OMCID_GLUE_REQ_* */
	char     by[33];          /* the caller's label ([A-Za-z0-9._-], at most 32; "ubus" when absent or not that) */
	char     reason[65];      /* reregister's free text (printable ASCII, cut at 64), "" when none */
	int      dry_run;         /* reload: the plan only */
	int      credentials;     /* reload: apply a changed GPON serial / PLOAM password inside the re-registration */
	uint32_t slot;            /* the handle omcid_glue_ubus_reply answers */
};
struct omcid_glue_reply {
	const char *result;                        /* ok · partial · refused · failed */
	int dry_run, reregistered;
	const char *line, *mib, *credentials;      /* NULL = not in the reply */
	uint32_t took_ms;
	uint32_t nreasons, nlive, nref;
	const char *const *reasons, *const *live, *const *ref_key, *const *ref_why;
};
int  omcid_glue_ubus_take(struct omcid_glue_req *out);                    /* 1 = one taken (oldest first), 0 = none */
void omcid_glue_ubus_reply(uint32_t slot, const struct omcid_glue_reply *r);
int  omcid_glue_ubus_object(void);                                        /* 1 = "omcid" is registered with ubusd */

/*@ ---------------------------------------------- TASKS #632 N1.0: the API methods and the events (sysglue/omcid_rb.h)
 * The methods of DESIGN_N1_UBUS_API §2.2 on the same object. status / mib.state / services are answered inside the handler
 * through the rt side's inline callback (no getter, no driver call); the others are DEFERRED with the reload requests
 * (8 slots; a full queue answers {"ok": false, "error": "busy"}): omcid's loop takes ONE (omcid_glue_api_take), builds the
 * reply into omcid_glue_api_reply_begin()'s builder and sends it (omcid_glue_api_send). Events: omcid_glue_ev_subscribed
 * (a subscriber on the object: "omcid" = OMCID_EV_OBJ_MAIN, "omcid.omci" = OMCID_EV_OBJ_OMCI), omcid_glue_ev_begin (a
 * fresh event builder), omcid_glue_ev_send (R1: dropped and counted when ubusd's socket lacks the headroom). */
#include "omcid_rb.h"
typedef void (*omcid_glue_api_inline_fn)(const struct omcid_api_req *r, const struct omcid_rb_ops *rb);
void omcid_glue_api_setup(omcid_glue_api_inline_fn fn);
int  omcid_glue_api_take(struct omcid_api_req *out);                      /* 1 = one taken (oldest first), 0 = none */
int  omcid_glue_api_pending(void);                                        /* 1 = a deferred API request waits */
const struct omcid_rb_ops *omcid_glue_api_reply_begin(void);
void omcid_glue_api_send(uint32_t slot);
int  omcid_glue_ev_subscribed(int obj);
const struct omcid_rb_ops *omcid_glue_ev_begin(int obj);
void omcid_glue_ev_send(int obj, const char *type);
void omcid_glue_ev_counts(struct omcid_ev_counts out[OMCID_EV_OBJ_N]);

#endif
