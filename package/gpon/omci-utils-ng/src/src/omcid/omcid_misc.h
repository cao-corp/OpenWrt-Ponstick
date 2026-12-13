/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_misc.h — the "misc" handler group of OUR omcid (TASKS #375): every model class no other group owns.
 *
 * Triage + decodes: port_scoping/omcid_build/SPEC_misc_classes.md (stock2 omcid md5 5a40144b, MIPS16e). Implemented here:
 * ME 47's children 48/49/50/79, 158 (accepted, never executed, logged — TASKS #622 / D35), 290, 298, 301, 302 (+303/304), 305, 349, 65530. STORE-ONLY
 * classes (138, 148, 160, 240, 241-255, 297, 299, 300, 306, 65529) are left to the framework's generated store-only
 * fallback; 53, 83, 65282, 65528, 65531 are DEFERRED (SPEC §3).
 *
 * DATA vs INFERENCE: every ioctl id is OUR driver's live GE() id AND the literal stock2 loads (both cited); every struct
 * width is OUR mod_onu DWARF (struct_offset.py --dump). The C shape (static pools, the table snapshot) is ours (INFERENCE).
 */
#ifndef OMCID_MISC_H
#define OMCID_MISC_H
#include "omcid.h"
#include "base/base.h"

/*@ ME 158's Set (omcid_me_rdebug.c, TASKS #622 / D35): dp_set's store + the OLT-requests record; never executes anything */
enum omci_result omcid_rdebug_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				  struct omci_rsp *rsp);

/* ================================================================================ ioctl ids (DATA) ========== */
/*@ FIO_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY: abi751 GPE_TABLE nr 40, _IOW 26 B (gpe_mac_mc_port_modify); stock2 literal
 * @0x444274 (ME 79's NetBEUI leg @0x444238) */
#define OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY 0x801a0528u
/*@ FIO_GPE_MAC_FILTER_ADD / _DELETE: abi751 GPE_TABLE nr 64 / 65, _IOWR 10 B in, 8 B out; stock2 literals @0x43d288 /
 * @0x43d324 (ME 49 entry_add @0x43d1f0 / entry_remove @0x43d28c) */
#define OMCID_IOC_GPE_MAC_FILTER_ADD    0xc00a0540u
#define OMCID_IOC_GPE_MAC_FILTER_DELETE 0xc00a0541u
/*@ FIO_GPE_TABLE_ENTRY_READ: abi751 GPE_TABLE nr 4, _IOWR 84 B (in 48); stock2 literal @0x43c240 (ME 50 walk @0x43bf38) */
#define OMCID_IOC_GPE_TABLE_ENTRY_READ  0xc0540504u
/*@ FIO_GPE_AGE_GET: abi751 GPE_TABLE nr 29, _IOWR (in 84 = gpe_table_entry, out 8 = sce_mac_entry_age {ticks, age});
 * stock2 literal @0x43c248 */
#define OMCID_IOC_GPE_AGE_GET           0xc008051du
/*@ FIO_LAN_PORT_802_1X_AUTH_CFG_SET: abi751 LAN nr 37, _IOW 8 B {lport, state}; stock2 literal @0x443600 (ME 290) */
#define OMCID_IOC_LAN_PORT_802_1X_AUTH_CFG_SET 0x80080725u

/* GPE table ids (DATA: our drv_onu_resource_gpe_tables.h, matched to stock2's `li`) */
#define OMCID_GPE_TBL_SHORT_FWD_MAC 10u   /*@ ONU_GPE_SHORT_FWD_TABLE_MAC_ID; stock2 `li v0,10` @0x43c032 (instance 1) */

/* ================================================================================ driver structs (DATA) ===== */
/*@ gpe_mac_mc_port_modify (26 B packed: DWARF bridge_index@0 port_map_index@4 port_add@8 fid@0xc igmp@0x10 mc_mac@0x14).
 * Declared with native u32s + the 6-byte MAC: the first 26 bytes are the driver's layout; we pass size 26. */
struct gpe_mac_mc_port_modify {
	u32 bridge_index;
	u32 port_map_index;
	u32 port_add;
	u32 fid;
	u32 igmp;
	u8  mc_mac[6];
	u8  pad_[2];          /* ours: alignment only, never passed (size 26) */
};
#define OMCID_SZ_MAC_MC_PORT_MODIFY 26u
/*@ MAC_FILTER_ADD/DELETE in: {u32 index; u8 mac[6]} (10 B; our drv_onu_gpe.c gpe_mac_filter_add: i[0], in+4); out: 8 B
 * {u32 index; u32 assigned} written over the same buffer (stock reads word 0 back, @0x43d26a / @0x43d306) */
struct gpe_mac_filter_io {
	u32 index;
	u8  mac[6];
	u8  pad_[2];          /* ours: alignment; the driver's 8-B reply fits in 12 */
};
#define OMCID_SZ_MAC_FILTER_IN 10u
/* LAN_PORT_802_1X_AUTH_CFG_SET in (8 B; our drv_onu_gpe.c lan_port_802_1x_auth_cfg_set: i[0] lport, i[1] state) */
struct lan_port_802_1x_auth_cfg {
	u32 lport;
	u32 state;
};
/* gpe_short_fwd_table_mac fields (DATA: struct_offset --dump gpe_short_fwd_table_mac, 16 B) */
#define SFM_MAC_LOW            0,  0, 0xffffffffu
#define SFM_KEY_CODE           1, 28, 0xfu
#define SFM_BRIDGE_INDEX       1, 24, 0x7u
#define SFM_MAC_HIGH           1,  0, 0xffffu
#define SFM_DYNAMIC_EN         2, 10, 0x1u
#define SFM_BRIDGE_PORT_INDEX  2,  0, 0x7fu
#define SFM_VALID              3, 31, 0x1u
/* gpe_bridge_port_table fields this group writes (DATA: struct_offset --dump gpe_bridge_port_table) */
#define BP_EGRESS_FILTER_MASK  1, 16, 0x3ffu
#define BP_DA_FILTER_POINTER   2,  8, 0xffu
#define BP_SA_FILTER_POINTER   2,  0, 0xffu
#define BP_DA_FILTER_MODE      3, 23, 0x3u
#define BP_SA_FILTER_MODE      3, 21, 0x3u

/* ================================================================================ omcid_api_misc.c ========== */
/*@ stock2 @0x444238: FIO_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY {bridge, port map index, port_add, fid 0, igmp, mac} (26 B);
 * ME 79's NetBEUI leg and the bridge's well-known MAC entries (flooding_modify @0x444314) */
int omci_api_mac_mc_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, const u8 mac[6]);
/*@ omcid_me_bridge.c: ME 47 TP type 4's filter list (stock2 .data @0x4a27a0, process-lifetime) — the unit test's seam */
u32  omcid_bridge_iphost_list_get(void);
void omcid_bridge_iphost_list_set(u32 v);
/*@ OMCID-FIX(host mac follows the netdev) (N4, N5): the IP host's destination-MAC filter follows the host netdev's MAC with no OLT
 * message — called at netifd's `ifup` of interface host (omcid_ifevent.c omcid_ifevent_follow: netifd brings host down and up
 * to put a changed MAC on the netdev, the `ifup` after it is on) and before an IP-host port joins a held list. While the filter
 * list holds a host MAC and the netdev now carries another (omcid_uni.h omcid_iphost_netdev_mac, ME 134's): the new one added to
 * the list, then the held one deleted (the list never lacks the host MAC); a list id the delete moved (or emptied: -1) is
 * re-pointed on every IP-host port. 1 followed, 0 nothing to do (no filter made, the same MAC), -1 a driver call failed (the
 * held MAC is kept: the next `ifup` tries again), -2 the netdev's MAC could not be read (no host netdev, SIOCGIFHWADDR failed):
 * nothing changes — the list keeps the MAC it holds, never a zero MAC nobody read; the next `ifup` reads again. */
int  omcid_bridge_iphost_follow(struct omci_ctx *ctx, struct mib *mib);
/*@ 79 (stock2 @0x43ce0c / @0x43d060): f = attrs 1-10 (IPv4 MC, IPv6 MC, IPv4 BC, RARP, IPX, NetBEUI, AppleTalk, bridge
 * management, ARP, PPPoE); 0 forward, else filter. */
int omci_api_mac_bridge_port_filter_preassign_table_update(struct omci_ctx *ctx, u16 me_id, const u8 f[10]);
int omci_api_mac_bridge_port_filter_preassign_table_destroy(struct omci_ctx *ctx, u16 me_id);
/*@ 49 (stock2 @0x43d1f0 / @0x43d28c / @0x43d0d0): *list_out = the driver's reply word 0 — for the remove, list_in where the
 * driver deleted nothing (OMCID-FIX(mac filter delete not found), omcid_api_misc.c) */
int omci_api_mac_bridge_port_filter_table_entry_add(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
						     u32 *list_out);
int omci_api_mac_bridge_port_filter_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
							u32 *list_out);
int omci_api_mac_bridge_port_filter_assign(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id, u32 list_id, u8 is_sa,
					   u8 mode);
/*@ 50 (stock2 @0x43bf38): out = count rows of 8 B {info BE16, mac[6]}, at most cap/8 rows (stock's 8192-B buffer =
 * 1024 rows = the whole walk) */
#define OMCID_BRIDGE_TABLE_ROWS 1024u
int omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id,
								u8 *out, u32 cap, u32 *count);
int omci_api_mac_bridge_port_bridge_table_data_destroy(struct omci_ctx *ctx, u16 me_id);   /* stock: print, 0 */
/*@ 290 (stock2 @0x4434f0) */
int omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(struct omci_ctx *ctx, u16 me_id, u8 enable, u8 action,
						   u8 admin_dirs, u16 quiet, u16 server_timeout);
/*@ 298 (stock2 @0x436700 / @0x436704): no driver */
int omci_api_dot1_rate_limiter_update(struct omci_ctx *ctx, u16 me_id);

/* ================================================================================ omcid_me_misc.c =========== */
/*@ 65530: the U-Boot env reader (stock2 cfg->uboot_get @0x40383c, W752 §2.1): 0 = value copied (NUL-padded strncpy),
 * -16 = absent/empty, any other negative = the reader failed. NULL (the default) = every read answers -16. The daemon
 * wires its env reader here (INFERENCE: integration). */
typedef int (*omcid_uboot_get_fn)(const char *name, char *out, u32 len);
void omcid_misc_set_uboot_get(omcid_uboot_get_fn fn);
/*@ the command pipe's dumps: a class's get hook applied to a copy of its data (false: none) — the misc_classes[] entries the
 * group's Get uses (its table copies are each class's `.tbl`, omcid_table.h, since W878) */
bool omcid_misc_read_hook(struct mib *mib, const struct me *me, u8 *data);
/*@ 65530 attr 4 mirror (stock2 ctx+0x1551, written by 65530's update, read by its init; survives a MIB-Reset) */
u8 omcid_misc_credentials_status(void);

#endif /* OMCID_MISC_H */
