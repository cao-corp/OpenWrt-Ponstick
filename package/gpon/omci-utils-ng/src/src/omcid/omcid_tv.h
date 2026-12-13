/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_tv.h — THE TV / MULTICAST OVERVIEW, layer 1 (W1150; design ~/ma5671a_scratch_keep/agents/W1149 §1; the user,
 * 2026-11-07: the TV service as the OLT set it up + the channels the router watches, measured values shown and labelled).
 * PURE tier (host + mips). OURS: no stock omcid has it; it reads, never writes — no driver write, no OLT-visible change.
 *
 * ONE document, three origins, each section saying which (`source`):
 *   services[] — "olt": per multicast service of the Service Map (omcid_svc.h), by its id — the map keeps the service's
 *                delivery, VLAN pairs and bridge-port evidence (`traffic`: arrived / forwarded / seen), never repeated here —,
 *                what the OLT provisioned: its GEM ports, the
 *                ME 309 / 65531 profile (version, function, timers, the upstream / downstream TCI treatment as codes), the
 *                access control lists (dynamic + static: GEM, VID, source, group range, imputed bandwidth), the ME 281 address
 *                tables, the ME 310 subscriber (limits, service packages) — read from the MIB and omcid's multicast handler
 *                state (omcid_mcast.h), never decoded again elsewhere;
 *                its `monitor` (ME 311's three counts) is "module": the multicast core's, as the OLT reads them;
 *                its `traffic` is "measured": the GEM port's received totals, the LAN port's multicast frames toward the
 *                router, and rates from two reads (rx_kbps, to_router_pps over window_s);
 *   watching   — "router": the groups the multicast core holds now (omci_mcc_groups): what the router joined, with whom,
 *                since when — each said a TV channel or not, and why not (TASKS #750: link-local, a protocol's group, outside
 *                the OLT's channel list; omcid_tv_not_tv), `channels` the TV channels among them;
 *   igmp       — "module": what the multicast core did with each IGMP / MLD frame since omcid started (omci_mcc_stats):
 *                the frames it could not take by their reason, the module's own frames on the interface apart.
 *
 * COST (the brief: bounded; a zap updates it promptly; a quiet line costs nothing):
 *   - no multicast service in the map: NO driver read, ever (the document is written once per compile and says so);
 *   - a multicast service: the GEM totals (one GEM_TOTAL_COUNTER_GET per GEM, class NONE) and the LAN total (one
 *     LAN_TOTAL_COUNTER_GET, class MBX) every TV_READ_WATCHED_MS while somebody asked `ubus call omcid tv` in the last
 *     TV_WATCH_MS, else every TV_READ_IDLE_MS; nothing is cleared;
 *   - a join / leave / age-out (the core's change counter) or a new compile: the document at once, at most once a second.
 * The file is a BARE status document (STATUS_SCHEMA §41, like service_map §39); `ubus call omcid tv` answers the same members.
 */
#ifndef OMCID_TV_H
#define OMCID_TV_H
#include "base/base.h"

struct omci_ctx;
struct omcid_rb_ops;

/* is group da (the multicast core's address form: IPv4 in da[0..3], IPv6 whole) a TV channel? NULL = yes, else why
 * not: "link_local" · "protocol" · "outside_list" (the rules: omcid_tv.c). The OLT's channel lists are read from mib through
 * the Service Map's multicast services (their ME 309 / 65531 profiles and service packages); NULL mib = no list */ /*@ TASKS #750 */
struct mib;
const char *omcid_tv_not_tv(struct mib *mib, const u8 da[16]);
/* the TV channels among every group the core holds (the Service Map's services[].traffic.channels, tv.json watching.channels) */
u32 omcid_tv_channels(struct mib *mib);

/* once, after omcid_svc_init (the ctx whose MIB the document reads; the state starts over) */
void omcid_tv_init(struct omci_ctx *ctx);
/* every main-loop pass, after omcid_svc_tick (now = mono ms, truncated: compared by unsigned difference) */
void omcid_tv_tick(struct omci_ctx *ctx, u32 now_ms);
/* the ubus method `tv`: the members into the caller's open table; marks a reader (the counters are then read every 10 s) */
void omcid_tv_ubus(const struct omcid_rb_ops *rb);
/* the same members as one JSON object into buf: its length, 0 = it did not fit (OMCID_TV_DOC_CAP holds every bound filled:
 * omcid_test_place.c t_tv_doc_bound) */
u32  omcid_tv_doc(char *buf, u32 cap);
#define OMCID_TV_DOC_CAP 98304u      /* 96 KiB */
void omcid_tv_set_pid(u32 pid);      /* the document's header (unset = null) */
void omcid_tv_doc_at(const char *path);   /* NULL = not written (the unit tests) */
#define OMCID_TV_DOC "/var/run/omci-ng/tv.json"

/* the document's bounds (each list says its total beside it: `acl_total`, `ranges_total`, …) */
#define OMCID_TV_SVC_MAX   4u     /* multicast services */
#define OMCID_TV_ACL_MAX   32u    /* access-control rows per service (dynamic + static) */
#define OMCID_TV_RANGE_MAX 16u    /* ME 281 address rows per service */
#define OMCID_TV_PKG_MAX   8u     /* ME 310 service packages */
#define OMCID_TV_CHAN_MAX  64u    /* joined groups */
#define TV_READ_WATCHED_MS 10000u
#define TV_READ_IDLE_MS    60000u
#define TV_WATCH_MS        60000u
#define TV_WRITE_MIN_MS    1000u

#endif
