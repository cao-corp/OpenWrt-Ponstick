/* SPDX-License-Identifier: GPL-2.0-only */
/*@ mp.h — `omng mgmt_probe`: does the management-VLAN IP-host path work, and if not, WHY (TASKS #604, W783/W784;
 * design: port_scoping/a4_specs/W779_cpu_bridge_port_datapath.md; document: port_scoping/omci_utils/STATUS_SCHEMA.md §22).
 *
 * When gpon.onu.mgmt_vlan = N is set, our stack self-provisions an IP-host path (ME 134 + an ME 47 TP-type-4 bridge
 * port + an ME 171 assoc-type-3 ext-VLAN stripping VID N to the CPU, W779 §5) and netifd runs udhcpc on `network.mgmt`
 * (device `host`). On some OLTs the DISCOVER goes out but no address comes back, and the MIB cannot say WHICH of two
 * opposite causes it is:
 *   (a) the provider does not carry VLAN N down to this ONU at all; or
 *   (b) VLAN N arrives but the BNG will not serve DHCP to the stick's MAC.
 * This tool distinguishes them from the ONE thing the chip tells us that the MIB does not: whether ANYTHING at all comes
 * back on the IP-host port. RX > 0 while we transmit ⇒ the VLAN IS carried (b); RX == 0 ⇒ it is not (a).
 *
 * PURE tier (host + MIPS): parse the counter view, parse the PLOAM state, decide the verdict, render. The program
 * (mgmt_probe.c) only reads files, one read-only socket ioctl and the clock.
 *
 * ⚠ COUNTER SOURCE (W779 §2.1, DATA): the `host` netdev's rx/tx from /proc/net/dev. The GPE netdev RX strips the outer
 * 0x8100 tag before netif_rx (W779 §2.2), so no counter on this port can see VID N — there is no true per-VID chip
 * counter here. The IP-host port carries ONLY the management path (W779 §5.1), so `host` rx is a sound PROXY for "frames
 * arriving for the management VLAN". That proxy is the one thing this tool cannot make exact without a fibre bench; the
 * verdict says which side of (a)/(b) the evidence points to, and the limitations say what only a fibre run can confirm.
 */
#ifndef MP_H
#define MP_H

#include "base/base.h"
#include "str/str.h"

#define MP_VERSION          "1"
#define MP_DEV_DEFAULT      "host"      /* mod_onu_netdev's ANI-side CPU netdev */ /*@ W779 §2.1 */
#define MP_IFACE_DEFAULT    "mgmt"      /* the dedicated netifd interface on device `host` */ /*@ W779 §5.1 */
#define MP_O5               5           /* the ranged/operational PLOAM state */
#define MP_WINDOW_MIN_MS    1000u
#define MP_WINDOW_MAX_MS    30000u

/* one /proc/net/dev row for a device */
struct mp_ctr {
	bool present;
	u64 rx_bytes, rx_packets, rx_errors, rx_dropped;
	u64 tx_bytes, tx_packets, tx_errors, tx_dropped;
};
/* parse the /proc/net/dev text for the device named `dev`; sets c->present. 0 found, -1 not found (c zeroed). */
int mp_parse_netdev(const char *text, const char *dev, struct mp_ctr *c);

/* the link/lease state of the device (one read-only SIOCGIF* query) */
struct mp_link {
	bool have;              /* the device exists (SIOCGIFFLAGS succeeded) */
	bool up, running;       /* IFF_UP, IFF_RUNNING */
	bool carrier_known;     /* /sys/class/net/<dev>/carrier was readable */
	bool carrier;           /* its value */
	bool leased;            /* an IPv4 address is assigned (SIOCGIFADDR) */
	char ipv4[16];          /* "a.b.c.d" or "" */
};

enum mp_verdict {
	MP_V_NOT_CONFIGURED = 0,   /* no mgmt_vlan set — nothing to probe */
	MP_V_NO_NETDEV,            /* the IP-host netdev is absent */
	MP_V_NOT_O5,               /* off fibre / not ranged — cannot judge */
	MP_V_PORT_DOWN,            /* netdev present but carrier/admin down */
	MP_V_WORKING,              /* an address is present */
	MP_V_NO_TX,                /* O5 + up, no address, nothing transmitted — OUR side not emitting */
	MP_V_VLAN_NOT_SERVED,      /* (b) frames arrive, no lease — BNG not serving DHCP */
	MP_V_VLAN_NOT_REACHING     /* (a) nothing arrives while we transmit — VLAN not carried to us */
};

#define MP_E_NO_NETDEV        0x0001u
#define MP_E_NO_STATUS        0x0002u   /* /proc/driver/onu/status unreadable/unparsable */
#define MP_E_NOT_O5           0x0004u
#define MP_E_NO_CARRIER       0x0008u   /* carrier down (fibre-less bench, or L1 down) */
#define MP_E_NO_UCI           0x0010u   /* gpon.onu.mgmt_vlan could not be read */
#define MP_E_LINK_UNREADABLE  0x0020u   /* the SIOCGIF* query failed for a reason other than "no such device" */
#define MP_E_INTERRUPTED      0x0040u   /* a signal ended the window early */
#define MP_E_WINDOW_TORN      0x0080u   /* a counter went backwards across the window (a reset): delta dropped */

struct mp_run {
	bool configured;           /* gpon.onu.mgmt_vlan is 1..4094 */
	int mgmt_vlan;             /* -1 unset */
	const char *iface;
	const char *device;
	int state;                 /* PLOAM, -1 unknown */
	struct mp_ctr c0;          /* the snapshot (always) */
	struct mp_ctr c1;          /* the window-end snapshot (only when windowed) */
	bool windowed;
	u32 window_ms;
	bool delta_ok;             /* a window ran and neither rx_packets nor tx_packets went backwards */
	struct mp_link link;
	u32 errors;
	u64 cost_ms;
};

/* the counters the verdict reads: window deltas when a window ran cleanly, else the cumulative snapshot */
u64 mp_rx(const struct mp_run *r);
u64 mp_tx(const struct mp_run *r);

enum mp_verdict mp_decide(const struct mp_run *r);
const char *mp_verdict_name(enum mp_verdict v);
/* "a" / "b" / "working" (the diagnosis the brief asks for), or NULL when no a/b answer is possible */
const char *mp_diagnosis(enum mp_verdict v);
/* a static plain-language sentence for the verdict */
const char *mp_reason(enum mp_verdict v);

/* the section's value: {"version":"1",…} */ /*@ STATUS_SCHEMA §22 */
void mp_render(strbuf *sb, const struct mp_run *r);
/* a short human summary (default output; --json gives mp_render) */
void mp_render_text(strbuf *sb, const struct mp_run *r);

#endif
