/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_net_ops.h — the shape of ONE runtime interface request to netifd, shared by the PURE UNI group (omcid_net_cfg.c builds
 * it from ME 134 / 347) and the daemon's libubus glue (sysglue/ubus_glue.c sends it). Plain C (stdint only): the glue is a libc
 * translation unit and never includes lib/ headers.
 *
 * TASKS #675 (W1019, port_scoping/a4_specs/W1019_iphost_netifd.md): the OLT's IP-host addressing reaches netifd as a DYNAMIC
 * interface — `ubus call network add_dynamic {"name": <name>, <option>: <value> | [<value>, …], …}` — and leaves it with
 * `ubus call network.interface.<name> remove`. Nothing is written to the UCI store. (Until #675 stock2's shape: a libuci write
 * of network.host / host6 saved as an uncommitted /tmp/.uci delta, which netifd loads, plus `ifup`.) */
#ifndef OMCID_NET_OPS_H
#define OMCID_NET_OPS_H
#include <stdint.h>

#define OMCID_NET_STR  0u     /* "name": "value"                  (netifd: BLOBMSG_TYPE_STRING) */
#define OMCID_NET_LIST 1u     /* "name": [ v[0], …, v[n-1] ]      (netifd: BLOBMSG_TYPE_ARRAY) */

/* THE OPTIONS omcid hands netifd — the ONE place their netifd form is known (r684 part IH3). netifd reads a dynamic interface's
 * options with blobmsg_parse over its own policy tables, and an option whose blobmsg type differs from the policy's is DROPPED
 * WITHOUT A WORD: until IH3 "ipaddr" went as a string, netifd's static proto reads an array, and an OLT's static address was
 * never applied (the interface came up with no address). So a request names its options by KEY and the glue takes the name
 * and the type from this table. `protos`: the protos the option rides ("*" = any: an interface option), space-separated.
 * The type of each row against netifd's own tables (interface.c iface_attrs, proto.c proto_ip_attributes for static, the
 * shipped proto scripts' proto_config_add_* lines for dhcp / dhcpv6), read from the build tree: src/omcid/test/netifd_box/netifd_box.py
 * --policy (make test-omcid-netifd); that every request uses its keys under a proto they list: omcid_test_uni.c. */
enum omcid_net_key {
	OMCID_NK_DEVICE, OMCID_NK_PROTO, OMCID_NK_IPADDR, OMCID_NK_NETMASK, OMCID_NK_GATEWAY, OMCID_NK_CLIENTID,
	OMCID_NK_IP6ADDR, OMCID_NK_IP6PREFIX, OMCID_NK_IP6GW, OMCID_NK_DNS,
	OMCID_NK_N
};
struct omcid_net_keydef {
	const char *name;
	uint8_t kind;              /* OMCID_NET_STR / OMCID_NET_LIST */
	const char *protos;
};
static const struct omcid_net_keydef omcid_net_keys[OMCID_NK_N] = {
	[OMCID_NK_DEVICE]    = { "device",    OMCID_NET_STR,  "*" },
	[OMCID_NK_PROTO]     = { "proto",     OMCID_NET_STR,  "*" },
	[OMCID_NK_IPADDR]    = { "ipaddr",    OMCID_NET_LIST, "static" },
	[OMCID_NK_NETMASK]   = { "netmask",   OMCID_NET_STR,  "static" },
	[OMCID_NK_GATEWAY]   = { "gateway",   OMCID_NET_STR,  "static" },
	[OMCID_NK_CLIENTID]  = { "clientid",  OMCID_NET_STR,  "dhcp dhcpv6" },
	[OMCID_NK_IP6ADDR]   = { "ip6addr",   OMCID_NET_LIST, "static" },
	[OMCID_NK_IP6PREFIX] = { "ip6prefix", OMCID_NET_LIST, "static" },
	[OMCID_NK_IP6GW]     = { "ip6gw",     OMCID_NET_STR,  "static" },
	[OMCID_NK_DNS]       = { "dns",       OMCID_NET_LIST, "*" },
};

struct omcid_net_opt {
	uint8_t key;               /* enum omcid_net_key: its name and kind are the table's */
	uint8_t n;                 /* values used: 1 for STR, 1..2 for LIST */
	const char *v[2];
};

/* the dynamic interfaces (each riding interface `host`'s device, as host6 and mgmt do: device "@host") */
#define OMCID_NET_IPHOST   "omci_host"       /* THE IP host (ME 134, omcid_me_uni.c), IPv4 */
#define OMCID_NET_IPHOST6  "omci_host6"      /* ME 347, IPv6 */
#define OMCID_NET_DEVICE   "@host"

#endif
