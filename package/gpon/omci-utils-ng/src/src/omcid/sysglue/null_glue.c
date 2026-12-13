/* SPDX-License-Identifier: GPL-2.0-only */
/*@ null_glue.c — omcid_glue.h answering "unavailable" (TASKS #375, 2026-10-14). Linked INSTEAD of uci_glue.c + ubus_glue.c
 * into the STATIC test programs that carry the daemon's SYS tier (src/omcid/tool.mk: omcid_hook_test, hub_inproc,
 * omcid_crash_fake): they test lib_hook's in-process routing and crash handling, run without ubusd or a UCI tree, and a
 * static program cannot link libubus (the toolchain's staging_dir has libubus.so only — API_TRANSPORT_MEASUREMENT.md).
 * The daemon and the exec-diff harness's build link the real glue. Every UCI read is "no such option", ubus never connects
 * (so no netifd request is ever queued). */
#include "omcid_glue.h"

long omcid_glue_uci_get(const char *path, char *out, uint32_t cap)
{
	(void)path;
	if (cap)
		out[0] = 0;
	return -1;
}

void omcid_glue_uci_batch_begin(void)
{
}

void omcid_glue_uci_batch_end(void)
{
}

int omcid_glue_uci_pkg_ok(const char *pkg)
{
	(void)pkg;
	return -1;
}

void omcid_glue_ubus_setup(omcid_glue_event_fn ev, void *user, omcid_glue_log_fn log)
{
	(void)ev; (void)user; (void)log;
}

int omcid_glue_ubus_connect(void) { return -1; }
int omcid_glue_ubus_fd(void) { return -1; }
int omcid_glue_ubus_service(uint64_t now_ms, int readable) { (void)now_ms; (void)readable; return -1; }
uint64_t omcid_glue_ubus_next_due(void) { return 0; }
int omcid_glue_net_set(const char *name, const struct omcid_net_opt *o, uint32_t n) { (void)name; (void)o; (void)n; return -1; }
int omcid_glue_net_remove(const char *name) { (void)name; return -1; }
int omcid_glue_net_device(const char *iface, char *out, uint32_t cap, int timeout_ms)
{
	(void)iface; (void)timeout_ms;
	if (cap)
		out[0] = 0;
	return -1;
}
int omcid_glue_ubus_take(struct omcid_glue_req *out) { (void)out; return 0; }
void omcid_glue_ubus_reply(uint32_t slot, const struct omcid_glue_reply *r) { (void)slot; (void)r; }
int omcid_glue_ubus_object(void) { return 0; }

/*@ TASKS #632 N1.0: the API answers nothing, no event has a subscriber */
void omcid_glue_api_setup(omcid_glue_api_inline_fn fn) { (void)fn; }
int omcid_glue_api_take(struct omcid_api_req *out) { (void)out; return 0; }
int omcid_glue_api_pending(void) { return 0; }
const struct omcid_rb_ops *omcid_glue_api_reply_begin(void) { return 0; }
void omcid_glue_api_send(uint32_t slot) { (void)slot; }
int omcid_glue_ev_subscribed(int obj) { (void)obj; return 0; }
const struct omcid_rb_ops *omcid_glue_ev_begin(int obj) { (void)obj; return 0; }
void omcid_glue_ev_send(int obj, const char *type) { (void)obj; (void)type; }
void omcid_glue_ev_counts(struct omcid_ev_counts out[OMCID_EV_OBJ_N])
{
	for (int i = 0; i < OMCID_EV_OBJ_N; i++)
		out[i].sent = out[i].dropped = out[i].failed = out[i].no_subscriber = out[i].outq_unknown = 0;
}
