/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_fwzone.h — the module's network interfaces in OpenWrt's firewall zones, the ONE way (W1005, 2026-10-30), and where the
 * module's ssh and web ports can be reached from.
 *
 * WHY. The module's interfaces are named for the GPON programs, not for OpenWrt's defaults: `lct` (device lct0, the link to the
 * host router), `host` (device host, the PON-side IP host the OLT provisions), `host6` (its IPv6 alias, @host) and `mgmt`
 * (@host, a DHCP client for an operator management VLAN, made by config_onu). firewall4's stock /etc/config/firewall names
 * `lan` / `wan` / `wan6` — interfaces this board does not have. Until W1005 the images put ours in the zones with netifd's
 * interface-side `option zone` (90-gpon-network, config_onu's mgmt reconcile). fw4 honours that, so the ruleset was right, but
 * the zones' network lists — what LuCI's Interfaces and Firewall pages read and write — named interfaces that do not exist,
 * and an owner assigning a zone in LuCI put an interface in two zones.
 * THE ONE WAY NOW is OpenWrt's canonical one, the zone's network list: zone lan lists `lct`, zone wan lists `host` `host6`
 * (+ `mgmt` while it exists). omng_fw_homes[] below is THE table; config_onu's `fw_zones` (src/config_onu/config_onu.c
 * co_fw_zones) applies it, from three callers: the first boot of an image (target base-files uci-defaults/90-gpon-network —
 * fresh and kept-settings alike), a configuration restore (unit_env restore), and the management-VLAN reconcile (mgmt only).
 * Gate: port_scoping/scripts/gate_fw_zones.py (build_verify 2ku).
 *
 * THE RULES the plan applies (omng_fw_plan), each idempotent:
 *   1. in the zones lan and wan, an entry naming no interface of /etc/config/network is dropped (stock's lan / wan / wan6);
 *   2. an interface of the table that exists and that NO zone lists is added to its home zone (an owner who moved it into a
 *      zone of their own keeps that choice);
 *   3. an interface of the table listed in BOTH lan and wan is dropped from the one that is not its home;
 *   4. its interface-side `option zone` is deleted once a zone lists it (never while the list membership is missing: an
 *      interface with neither would fall to the defaults' input policy);
 *   an absent firewall package, or a missing home zone, changes nothing for the interfaces concerned (said in `why`).
 * Owner's zones, rules, redirects and interfaces outside the table are never touched.
 *
 * REACHABILITY (omng_fw_reach_*): for every interface of /etc/config/network but loopback, whether TCP 22 (dropbear: ssh and the
 * agent's ssh path) and 80 / 443 (uhttpd: LuCI and the agent's http path) are accepted on input — the model of fw4's input
 * chain from the same configuration fw4 loads: the zone of the interface's DEVICE (fw4 matches devices: host, host6 and mgmt
 * share device host) = the first enabled zone, in config order, whose network list (or a legacy interface-side zone, or its
 * `device` option) reaches that device; then the `src '*'` input rules, the zone's input rules in config order, the zone's
 * port redirections (fw4 accepts `ct status dnat`), the zone's input policy; an interface in no zone takes the defaults'
 * input policy; the firewall service disabled (no /etc/rc.d/S*firewall) = every interface reachable. A rule carrying any
 * match the model does not evaluate (source address / MAC / port, a family, a set, a mark, a time, a limit …) is CONDITIONAL:
 * a conditional accept makes the port "reachable from some sources", a conditional reject decides nothing.
 * LIMITS: it reads /etc/config (the committed configuration fw4 applies at its next reload), not the running nftables ruleset;
 * fw4 includes (/etc/nftables.d) and ubus-supplied rules (procd service data) are not seen; dropbear's / uhttpd's own
 * listen-address options are not read (a closed firewall port is the claim, not an open socket).
 */
#ifndef OMNG_FWZONE_H
#define OMNG_FWZONE_H

#include "base/base.h"
#include "str/str.h"
#include "ucf/ucf.h"

/* THE table: every interface this tree creates and the stock zone it belongs in. Only `lct` is in an input-ACCEPT zone. */
struct omng_fw_home { const char *iface, *zone; };
extern const struct omng_fw_home omng_fw_homes[];

/* ---- the plan (PURE) ---- */
#define OMNG_FW_OPS 48
enum omng_fw_opk { OMNG_FW_DELETE, OMNG_FW_ADD_LIST, OMNG_FW_DEL_LIST };   /* ucf's op enum is MIPS-only */
struct omng_fw_op { enum omng_fw_opk op; char sec[24], opt[16], val[64]; };
struct omng_fw_plan {
	u32 nfw, nnet;
	struct omng_fw_op fw[OMNG_FW_OPS], net[16];    /* uci ops on package firewall / network, in order */
	char done[512];                                /* what the ops do, one sentence per change ("" = nothing due) */
	char why[256];                                 /* what was left alone, and why ("" = nothing) */
};
/* only = NULL: every interface of the table (an image's first boot, a restore); "mgmt": that interface alone (config_onu's
 * management-VLAN reconcile). fw = NULL (no firewall package) -> no op at all. 0, or -E2BIG (more ops than the plan holds:
 * nothing to apply) */
int omng_fw_plan(const ucf_pkg *fw, const ucf_pkg *net, const char *only, struct omng_fw_plan *p);

/* ---- reachability (PURE compute + text / JSON, SYS read) ---- */
#define OMNG_FW_NPORTS 3
extern const u16 omng_fw_ports[OMNG_FW_NPORTS];          /* 22 80 443 */
enum { OMNG_FW_CLOSED = 0, OMNG_FW_OPEN = 1, OMNG_FW_OPEN_SOME = 2 };   /* OPEN_SOME: a conditional accept */
#define OMNG_FW_MAXIF 32
struct omng_fw_reach_if {
	char iface[32], device[32], zone[32];             /* zone "" = in no zone (the defaults' policy) */
	u8 port[OMNG_FW_NPORTS];
};
struct omng_fw_reach {
	bool fw_enabled, fw_read;                         /* fw_read: /etc/config/firewall could be read */
	u32 n;
	struct omng_fw_reach_if ifs[OMNG_FW_MAXIF];
};
void omng_fw_reach_compute(const ucf_pkg *fw, const ucf_pkg *net, bool fw_enabled, struct omng_fw_reach *r);
/* "reachable from: lct (lan zone) only" and its variants — one line, no newline */
void omng_fw_reach_text(const struct omng_fw_reach *r, strbuf *sb);
/* {"firewall":"on","reachable_from":"<the text>","interfaces":[{"interface":..,"device":..,"zone":..,"ssh":..,"http":..,
 * "https":..}]} — each port "open" / "some sources" / "closed" */
void omng_fw_reach_json(const struct omng_fw_reach *r, strbuf *sb);
/* SYS: read /etc/config/firewall + network (confdir NULL = /etc/config) and /etc/rc.d (rcdir NULL = /etc/rc.d), compute.
 * 0, or -errno when /etc/config/network cannot be read (r then says nothing). An unreadable firewall = fw_read false: the
 * text and the JSON say the reachability is unknown (no verdict per interface). */
int omng_fw_reach_read(const char *confdir, const char *rcdir, struct omng_fw_reach *r);

#endif
