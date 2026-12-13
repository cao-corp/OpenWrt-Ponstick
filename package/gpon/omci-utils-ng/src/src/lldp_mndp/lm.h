/* SPDX-License-Identifier: GPL-2.0-only */
/*@ lm.h — `omng lldp_mndp`, the module's announcements on its host link: LLDP and MNDP, TRANSMIT ONLY (TASKS #789, W1337).
 *
 * WHAT IT SAYS: the module's own hostname, model, firmware version and its LCT address / MAC — nothing about the line, the
 * operator or a credential. ONE SOURCE PER VALUE, the one `ubus call system board` (procd system.c) and LuCI's Status page read:
 * the hostname = uname's nodename; the model = /tmp/sysinfo/model (stick_id its one writer, W1291); the firmware = /usr/lib/os-release
 * (procd's file; PRETTY_NAME "Peter-Pon <label> (OpenWrt …)" as package/base-files writes it — the field lldpd announces too —
 * and NAME); the uptime = sysinfo(2); the MAC, IPv4 address and ifIndex = the kernel's own state of the device (netifd applied
 * network.lct there). A value that is absent is not announced: no fallback text. Every 30 s, on the LCT device only (lct0..lct3: the CPU's port on a LAN UNI). It receives nothing:
 * its one socket is an AF_PACKET socket of protocol 0, which the kernel hands no frame (packet(7)).
 *
 * WHY THE LCT DEVICE CANNOT REACH THE FIBRE (DATA, mod_onu 7.5.1, re-read 2026-11-17: port_scoping/oracle_751/ko/mod_onu.ko .rodata
 * +0x1E2A4, the 8-row netdev table; its decode: port_scoping/a4_specs/W146_NET_PDU_WRITE.md §2.4): rows 1-4 (lct0..lct3) are kind 2
 * with qsel 0x80 / 0x88 / 0x90 / 0x98 — net_pdu_write hands them to ssb_equeue_write, the EGRESS queue of LAN port 0..3, which
 * leaves the chip on that UNI (the SGMII lane to the router). Row 0 (`host`, the OMCI IP host) is kind 1, qsel 4: ssb_iqueue_write,
 * the INGRESS queue that enters the packet engine's bridge toward the GEM ports. Our driver's net_port_desc_tbl
 * (drv_onu_lan.c) carries the same rows. So the guard is the DEVICE NAME, enforced here (lm_dev_ok) for every frame: `host`,
 * `host6`, `mgmt`, a bridge or any other name is refused before a socket exists.
 *
 * LLDP — IEEE 802.1AB (-2016 §8, §9.2.7.1): 01:80:c2:00:00:0e (nearest bridge), Ethertype 0x88cc; TLVs Chassis ID (subtype 4,
 * the MAC), Port ID (subtype 5, the interface name), TTL (4 x 30 s = 120 s), System Name, System Description, Management Address
 * (the LCT's IPv4 when it has one, and its MAC: IANA address families 1 and 6, interface numbering subtype 2 = ifIndex), End.
 * The SHUTDOWN LLDPDU (Chassis, Port, TTL 0, End) is sent once when the sender stops, so a neighbour drops the entry at once.
 *
 * MNDP — MikroTik Neighbor Discovery, as Wireshark's dissector epan/dissectors/packet-mndp.c decodes it (DATA, re-read 2026-11-17):
 * a UDP datagram, source and destination port 5678, here to the IPv4 broadcast 255.255.255.255; a 4-byte header = 2 bytes the
 * dissector calls unknown (sent 0) + a 2-byte big-endian sequence number; then TLVs of a 2-byte type and a 2-byte length, both
 * big-endian, the length counting the value only. Its type table is exactly 1 MAC-Address, 5 Identity, 7 Version, 8 Platform,
 * 10 Uptime, 11 Software-ID, 12 Board, 14 Unpack, 15 IPv6-Address, 16 Interface name, 17 IPv4-Address; its heuristic accepts a
 * packet only when the FIRST TLV is type 1 with length 6, so the MAC address goes first. Sent here: 1 (the MAC), 5 (the hostname),
 * 7 (PRETTY_NAME), 8 (NAME), 10, 12 (the model), 16 (the device), 17 (the address, when there is one).
 * UNVERIFIED until a MikroTik shows them: the uptime's unit and byte order (sent as seconds, 32-bit little-endian — the dissector
 * passes its legacy little-endian flag for type 10 only) and how RouterOS displays each field.
 *
 * PURE tier (lm_core.c): no system call — the frame builders, compiled for the host tests too.
 */
#ifndef LM_H
#define LM_H

#include "base/base.h"

#define LM_INTERVAL_S   30u              /* the announcement period (802.1AB msgTxInterval's default) */
#define LM_TTL_S        120u             /* LLDP TTL = msgTxHold (4) x msgTxInterval */
#define LM_MNDP_PORT    5678u
#define LM_FRAME_MAX    1514u
#define LM_TEXT_MAX     128u             /* one announced text (hostname, model, version), bytes */
#define LM_IFNAME_MAX   16u              /* IFNAMSIZ */

/* what one round announces (lldp_mndp.c reads it from the system before each round) */
struct lm_info {
	u8 mac[6];                     /* the LCT device's MAC */
	bool has_ip;                   /* the LCT device has an IPv4 address */
	u8 ip[4];                      /* it, network order */
	u32 ifindex;                   /* the device's ifIndex (LLDP Management Address' interface number) */
	u32 uptime_s;                  /* the module's uptime (MNDP Uptime) */
	char ifname[LM_IFNAME_MAX];    /* the device: lct0..lct3 */
	char hostname[LM_TEXT_MAX];    /* the system's hostname (LLDP System Name, MNDP Identity) */
	char model[LM_TEXT_MAX];       /* /tmp/sysinfo/model ("" = absent) */
	char platform[LM_TEXT_MAX];    /* /usr/lib/os-release NAME ("" = absent) */
	char version[LM_TEXT_MAX];     /* /usr/lib/os-release PRETTY_NAME, the firmware and its revision ("" = absent) */
};

/* THE GUARD: is name an LCT device (exactly lct0, lct1, lct2 or lct3)? Every other name — host, host6, mgmt, br-*, eth*, … — is
 * refused: only the LCT rows of the driver's netdev table transmit on a LAN port's egress queue (the header above). */
bool lm_dev_ok(const char *name);

/* a text as it is announced: printable ASCII kept, every other byte '?', at most LM_TEXT_MAX - 1 bytes */
void lm_text_clean(char *dst, const char *src, u32 cap);

/* the LLDPDU frame (Ethernet header included, padded to 60 bytes) into buf; ttl_s 0 = the shutdown LLDPDU (mandatory TLVs only).
 * Returns its length, 0 when cap is too small. */
u32 lm_lldp_frame(const struct lm_info *in, u32 ttl_s, u8 *buf, u32 cap);

/* the MNDP payload (UDP data) into buf; returns its length, 0 when cap is too small */
u32 lm_mndp_payload(const struct lm_info *in, u16 seq, u8 *buf, u32 cap);

/* the whole MNDP frame: Ethernet broadcast, IPv4 (source = the LCT's address or 0.0.0.0, destination 255.255.255.255, TTL 64,
 * header checksum), UDP 5678 -> 5678 with its checksum, the payload above. Returns its length, 0 when cap is too small. */
u32 lm_mndp_frame(const struct lm_info *in, u16 seq, u8 *buf, u32 cap);

/* the one's-complement sum of RFC 1071 over len bytes, continuing from sum (fold and invert with lm_csum_fold) */
u32 lm_csum_add(u32 sum, const u8 *p, u32 len);
u16 lm_csum_fold(u32 sum);

#endif
