/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_misc.c — the misc group's omci_api layer (PURE tier, host + mips) — TASKS #375.
 *
 * Same seam as omcid_api_gem.c / omcid_api_bridge.c: every driver access goes through omci_api_issue -> ctx->dev_issue.
 * Each body was re-derived from STOCK2's shipped omcid (md5 5a40144b, MIPS16e; port_scoping/scripts/mips16_dis.py) — the
 * stock2 VA is cited per function and per decision; the decode is port_scoping/omcid_build/SPEC_misc_classes.md §2. Each
 * function carries CONFIRMED (stock2 == 4.5.0), CORRECTED (stock2 differs from 4.5.0 — stock2 followed) or OMCID-FIX (a
 * stock2 defect we do not copy). Table fields are {data word, shift, mask} from OUR mod_onu DWARF (omcid.h / omcid_misc.h).
 */
#include "omcid_misc.h"
#include "base/base.h"
#include <string.h>

/* ================================================================ shared bridge / bridge-port table helpers == */
/*@ stock2 @0x444934 (bridge_port -> bridge index): table_read(65 BRIDGE_PORT, bp, 16) (`li a1,65` @0x444940); the
 * bridge_index is data byte 13 & 7 (`lbu v1,61(v0)` on the entry at sp+32 @0x44494c) = BP_BRIDGE_INDEX; a failed read
 * -> -1 (@0x44495a). */
static int bp_bridge_index_get(struct omci_ctx *ctx, u32 bp, u32 *bridge_idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*bridge_idx = gte_get(&e, BP_BRIDGE_INDEX);
	return OMCI_API_SUCCESS;
}

/*@ stock2 omci_api_bridge_get @0x4447ac (the bridge group's CONFIRMED decode, omcid_api_bridge.c bridge_get — that one is
 * file-static there): the 16 egress bridge-port indexes of the bridge row (PE 76), bit 7 set where flooding is on. */
static int bridge_slots_get(struct omci_ctx *ctx, u32 bridge_idx, u8 slot[OMCID_BRIDGE_FLOOD_SLOTS])
{
	struct gpe_table_entry e;
	u32 en;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++)
		slot[i] = (u8)(gte_bridge_egress_get(&e, i) | ((en & (1u << i)) ? 0x80u : 0u));
	return OMCI_API_SUCCESS;
}

/*@ stock2 @0x444238: FIO_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY 0x801a0528 (literal @0x444274, dev_ctl data_sz 26 `li v0,26`)
 * {bridge_index (a1), port_map_index (a2), port_add (a3), fid 0 (`li v1,0; sw v1,44(sp)`), igmp (arg 5), mc_mac[6] (memcpy
 * of arg 6, 6 B @0x444258)}; returns dev_ctl's code. Also the bridge's well-known MAC entries (omcid_api_bridge.c,
 * flooding_modify @0x444314). */
int omci_api_mac_mc_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, const u8 mac[6])
{
	struct gpe_mac_mc_port_modify m;
	memset(&m, 0, sizeof m);
	m.bridge_index = bridge_idx & 0xffu;   /*@ `zeb a1` @0x44423c */
	m.port_map_index = slot & 0xffu;      /* `zeb a2` */
	m.port_add = port_add & 0xffu;        /* `zeb a3` */
	m.fid = 0;
	m.igmp = igmp & 0xffu;                /* `lbu v0,91(v1)` = arg 5's low byte */
	memcpy(m.mc_mac, mac, 6);
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY, &m, OMCID_SZ_MAC_MC_PORT_MODIFY);
}

/*@ stock2 @0x444e68 (bridge-port egress filter mask): table_read(65, bp, 16) — failure -1 (@0x444eb2); the half-word at
 * entry+52 (data word 1 bits 31..16): low 10 bits = BP_EGRESS_FILTER_MASK := ((old & 0x3ff) | set) & ~clear & 0x3ff
 * (`and v1,a0(0x3ff); not s1; or v1,a1; and s1,a0; and s1,v1` @0x444e8c-0x444e96), the 6 bits above kept (`neg 1024`);
 * table_write(16) -> its code. */
static int bp_egress_filter_modify(struct omci_ctx *ctx, u32 bp, u32 set, u32 clear)
{
	struct gpe_table_entry e;
	u32 old;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	old = gte_get(&e, BP_EGRESS_FILTER_MASK);
	gte_set(&e, BP_EGRESS_FILTER_MASK, (old | set) & ~clear & 0x3ffu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ stock2 @0x444ebc (bridge-port MAC filter assign): table_read(65, bp, 16) — failure -1 (@0x444f34); is_sa ->
 * sa_filter_mode = mode & 3 (byte 61 bits 5-6 = word 3 bits 21-22) + sa_filter_pointer = id (sb byte 59 = word 2 bits
 * 7-0); else da_filter_mode (half 60 bits 7-8 = word 3 bits 23-24) + da_filter_pointer (byte 58 = word 2 bits 15-8);
 * table_write(16) -> its code. */
static int bp_filter_assign(struct omci_ctx *ctx, u32 bp, u8 is_sa, u32 list_id, u8 mode)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	if (is_sa) {
		gte_set(&e, BP_SA_FILTER_MODE, mode);
		gte_set(&e, BP_SA_FILTER_POINTER, list_id);
	} else {
		gte_set(&e, BP_DA_FILTER_MODE, mode);
		gte_set(&e, BP_DA_FILTER_POINTER, list_id);
	}
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/* ====================================================== 79 MAC bridge port filter preassign table (stock2) == */
/*@ the egress_filter_mask bit of each attribute 1..10 (DATA: the u32 table @0x48d840 = {1,2,0,7,5,8,4,9,6,3}, walked in
 * attribute order @0x43d008-0x43d024) */
static const u8 preassign_bit[10] = { 1, 2, 0, 7, 5, 8, 4, 9, 6, 3 };
/*@ the NetBIOS multicast MAC the NetBEUI leg modifies (DATA: 6 bytes @0x490c20 = 03 00 00 00 00 01) */
static const u8 netbios_mac[6] = { 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 };

/*@ CORRECTED vs 4.5.0 (which RMWs the EXCEPTION table + a redirection-table snooping bit through an id_map'd exception
 * index): stock2 omci_api_mac_bridge_port_filter_preassign_table_update @0x43ce0c —
 *   index_get(MACBRIDGEPORT, me_id) (@0x43ceea; miss -> -1 @0x43cf0a) -> the port's bridge (@0x444934; failure -> -1)
 *   -> bridge_get (@0x4447ac; failure -> its code @0x43cf66) -> the first flooding slot holding this port (bit 7 and
 *   `& 0x7f == bp`, @0x43cf38-0x43cf4c) -> MC_PORT_MODIFY(bridge, slot, port_add = NetBEUI == 0 (`sltiu s0,1` @0x43cf52),
 *   fid 0, igmp 0, 03:00:00:00:00:01) — its error is returned and the mask leg skipped (@0x43cf68); no slot -> a debug
 *   line only (@0x43cf9e-0x43cfd4) -> index_get again (@0x43cfdc; miss -> -1) -> nonzero attr = set bit, zero = clear
 *   (@0x43d008-0x43d024) -> @0x444e68 (egress_filter_mask RMW). */
int omci_api_mac_bridge_port_filter_preassign_table_update(struct omci_ctx *ctx, u16 me_id, const u8 f[10])
{
	u32 bp = 0, bridge_idx = 0, set = 0, clear = 0;
	u8 slot[OMCID_BRIDGE_FLOOD_SLOTS];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (bp_bridge_index_get(ctx, bp, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = bridge_slots_get(ctx, bridge_idx, slot);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		if (!(slot[i] & 0x80u) || (u32)(slot[i] & 0x7fu) != bp)
			continue;
		rc = omci_api_mac_mc_port_modify(ctx, bridge_idx, i, f[5] == 0, 0, netbios_mac);
		if (rc != 0)
			return rc;
		break;
	}
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	for (u32 k = 0; k < 10; k++) {
		if (f[k])
			set |= 1u << preassign_bit[k];
		else
			clear |= 1u << preassign_bit[k];
	}
	return bp_egress_filter_modify(ctx, bp, set, clear);
}

/*@ CORRECTED vs 4.5.0 (exception-table cleanup + id_remove): stock2 @0x43d060 = update(me_id, ten zeros) (@0x43d09a-
 * 0x43d0b2). Quirk KEPT: NetBEUI 0 means port_add = 1 — the port is re-added to the NetBIOS entry on teardown. */
int omci_api_mac_bridge_port_filter_preassign_table_destroy(struct omci_ctx *ctx, u16 me_id)
{
	static const u8 zero[10];
	return omci_api_mac_bridge_port_filter_preassign_table_update(ctx, me_id, zero);
}

/* =========================================================== 49 MAC bridge port filter table data (stock2) == */
/*@ CORRECTED vs 4.5.0 (bridge-table rows via the 4.5.0 API): stock2 omci_api_mac_bridge_port_filter_table_entry_add
 * @0x43d1f0 — {u32 index = list_in; mac[6]} (memcpy 6 @0x43d24e) -> FIO_GPE_MAC_FILTER_ADD 0xc00a0540 (literal @0x43d288,
 * data_sz 10 `li v0,10`); success -> *list_out = reply word 0 (@0x43d26a-0x43d26e); an error is returned untouched. */
int omci_api_mac_bridge_port_filter_table_entry_add(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
						     u32 *list_out)
{
	struct gpe_mac_filter_io io;
	int rc;
	(void)me_id;   /*@ printed only (@0x43d22e) */
	memset(&io, 0, sizeof io);
	io.index = list_in;
	memcpy(io.mac, mac, 6);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_MAC_FILTER_ADD, &io, OMCID_SZ_MAC_FILTER_IN);
	if (rc != 0)
		return rc;
	*list_out = io.index;
	return OMCI_API_SUCCESS;
}

/*@ stock2 omci_api_mac_bridge_port_filter_table_entry_remove @0x43d28c: the same with FIO_GPE_MAC_FILTER_DELETE
 * 0xc00a0541 (literal @0x43d324); success -> *list_out = reply word 0 (@0x43d304-0x43d30a).
 * OMCID-FIX(mac filter delete not found): the driver answers a MAC it did not delete with {0, 0} and success (DATA, 7.5.1
 * gpe_mac_filter_delete @0x3ae00-0x3ae10: the search failed -> out[0] = out[1] = 0, return 0; the same after a failed delete
 * command, @0x3ae38). Word 0 alone reads that as "the list moved to 0", and both callers (ME 47 TP type 4's filter, ME 49's
 * rows) then re-point the port's filter at list 0 — another list, or none. A real delete never answers {0, 0} for a list
 * other than 0 (its word 1 is the row it found, and a found row 0 that was not the head keeps the list's id: @0x3ae48-0x3ae50),
 * so ours reads {0, 0} as "nothing deleted, the list as it was"; for list 0 both readings are list 0. Our driver answers the
 * same (drv_onu_gpe.c gpe_mac_filter_delete). */
int omci_api_mac_bridge_port_filter_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
							u32 *list_out)
{
	struct gpe_mac_filter_io io;
	u32 row;
	int rc;
	(void)me_id;
	memset(&io, 0, sizeof io);
	io.index = list_in;
	memcpy(io.mac, mac, 6);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_MAC_FILTER_DELETE, &io, OMCID_SZ_MAC_FILTER_IN);
	if (rc != 0)
		return rc;
	memcpy(&row, io.mac, 4);         /* the reply's word 1 (bytes 4-7 of the buffer): the row the MAC was found at */
	*list_out = io.index == 0 && row == 0 ? list_in : io.index;
	return OMCI_API_SUCCESS;
}

/*@ stock2 omci_api_mac_bridge_port_filter_assign @0x43d0d0: index_get(MACBRIDGE (stock type 10), bridge_me_id) (@0x43d134;
 * miss -> -1, the index itself unused) -> index_get(MACBRIDGEPORT, me_id) (@0x43d17a; miss -> -1) -> @0x444ebc(bp,
 * is_sa, list_id, mode). */
int omci_api_mac_bridge_port_filter_assign(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id, u32 list_id, u8 is_sa,
					   u8 mode)
{
	u32 bridge_idx = 0, bp = 0;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	return bp_filter_assign(ctx, bp, is_sa, list_id, mode);
}

/* ============================================================ 50 MAC bridge port bridge table data (stock2) == */
/*@ the six well-known MACs a bridge-table read never reports (DATA: 36 bytes @0x48d280, memcpy @0x43bf4c, compared per
 * row @0x43c134-0x43c14a) */
static const u8 bridge_table_skip[6][6] = {
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 }, { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x03 },
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e }, { 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 },
	{ 0x09, 0x00, 0x1b, 0xff, 0xff, 0xff }, { 0x09, 0x00, 0x4e, 0x00, 0x00, 0x02 },
};

/*@ CORRECTED vs 4.5.0 (a stub): stock2 omci_api_mac_bridge_port_bridge_table_data_bridge_table_get @0x43bf38 —
 * index_get(MACBRIDGE, bridge) / (MACBRIDGEPORT, me_id) (misses -> -1, @0x43bf94 / @0x43bfdc); then for i = 0..1023
 * (`cmpi a0,1024` @0x43c1fe): FIO_GPE_TABLE_ENTRY_READ 0xc0540504 {id 10, instance 1, index i}, exchange length 32 (`li v0,32`
 * @0x43c04c, the dev_ctl's 5th argument; @0x43c032-0x43c054) — an
 * error ends the walk with the error, count 0 (@0x43c20c); a row is kept when bridge_index == bridge (byte 4 & 7
 * @0x43c090), bridge_port_index == bp (byte 11 & 0x7f @0x43c0a0), valid (byte 12 bit 7 @0x43c0b2) and NOT (byte 4 & 0xd0)
 * == 0x40 (@0x43c0bc-0x43c0c2 = key_code & 0xd == 4); MAC = bytes 6,7,0,1,2,3 (@0x43c0ce-0x43c11a); one of the six
 * well-known MACs -> dropped; info bit 0 cleared, bit 2 = dynamic_enable (byte 10 bit 2, @0x43c14c-0x43c17a); then
 * FIO_GPE_AGE_GET 0xc008051d on the same entry, length 84 (id/instance/index re-set, `li v0,84` @0x43c18e; @0x43c17c-0x43c194;
 * error -> as above) and
 * info = (info & 0xf) | min(age, 4095) << 4 (@0x43c1de-0x43c1f2).
 * ⛔ OMCID-FIX(bridge table info bits): stock2's 8-KB row buffer comes from malloc (@0x43c024) and info bits 1 and 3 are
 * never written, so every row it returns carries two bits of heap garbage to the OLT. Ours writes them 0 (G.988 9.3.8
 * reserved). Same rows, same order, same ioctls otherwise. Ours clears the entry before each READ where stock2 re-uses its
 * stack entry (word 3 and the data area: the stack's bytes on the first READ, the previous reply's after); none of it reaches
 * the table — DATA (7.5.1 mod_onu, W878 §3): gpe_table_entry_read 0x35180 copies the 0x30-byte input into its entry and
 * calls gpe_table_entry_intresp 0x32d28 with command 3; a COP table (id < 0x40) goes to 0x309d4, whose `beq a1,3` @0x30aac
 * calls cop_read 0x4f624 for EVERY cop_tbl_cfg type (the GET's command 5 searches types 2..4 by the data), and cop_read
 * loads the entry's words 0x0, 0x4, 0x8 only (its `lw 0xc` @0x4f674 is cop_tbl_cfg's). The exec-diff ledger's
 * `table-read-data-unread` masks those bytes. Until W878 ours exchanged the whole 84-B entry, not stock2's 32 B. */
int omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id,
								u8 *out, u32 cap, u32 *count)
{
	u32 bridge_idx = 0, bp = 0, n = 0;
	struct gpe_table_entry e;
	*count = 0;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < OMCID_BRIDGE_TABLE_ROWS && (n + 1u) * 8u <= cap; i++) {
		u8 mac[6];
		u32 hi, lo, age, info;
		bool skip = false;
		int rc;
		memset(&e, 0, sizeof e);
		e.id = OMCID_GPE_TBL_SHORT_FWD_MAC;
		e.instance = 1;
		e.index = i;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_READ, &e, 32u);   /*@ stock2's length (@0x43c04c) */
		if (rc != 0)
			return rc;
		if (gte_get(&e, SFM_BRIDGE_INDEX) != bridge_idx || gte_get(&e, SFM_BRIDGE_PORT_INDEX) != bp ||
		    !gte_get(&e, SFM_VALID) || (gte_get(&e, SFM_KEY_CODE) & 0xdu) == 0x4u)
			continue;
		hi = gte_get(&e, SFM_MAC_HIGH);
		lo = gte_get(&e, SFM_MAC_LOW);
		mac[0] = (u8)(hi >> 8); mac[1] = (u8)hi;
		mac[2] = (u8)(lo >> 24); mac[3] = (u8)(lo >> 16); mac[4] = (u8)(lo >> 8); mac[5] = (u8)lo;
		for (u32 k = 0; k < ARRAY_LEN(bridge_table_skip) && !skip; k++)
			skip = memcmp(mac, bridge_table_skip[k], 6) == 0;
		if (skip)
			continue;
		info = gte_get(&e, SFM_DYNAMIC_EN) << 2;   /*@ OMCID-FIX(bridge table info bits): bits 0, 1, 3 = 0 */
		e.id = OMCID_GPE_TBL_SHORT_FWD_MAC;
		e.instance = 1;
		e.index = i;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_AGE_GET, &e, (u32)sizeof e);
		if (rc != 0)
			return rc;
		age = e.instance;   /* the 8-B reply {ticks, age} lands on the entry's first two words: age = word 1 (`lw v0,36(sp)`) */
		if (age >= 4096u)
			age = 4095u;
		info = (info & 0xfu) | (age << 4);
		out[n * 8u + 0] = (u8)(info >> 8);
		out[n * 8u + 1] = (u8)info;
		memcpy(out + n * 8u + 2, mac, 6);
		n++;
	}
	*count = n;
	return OMCI_API_SUCCESS;
}

/*@ stock2 @0x43bee4: a debug print, `return 0` (no driver). */
int omci_api_mac_bridge_port_bridge_table_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx; (void)me_id;
	return OMCI_API_SUCCESS;
}

/* ======================================================================== 290 Dot1X port extension (stock2) == */
/*@ 7.5.1-only (no 4.5.0 source; stock2 omci_api_dotx_port_ext_pkg_pptp_eth_uni_update @0x4434f0): index_get(type 27 =
 * PPTP Ethernet UNI -> LAN port, me_id) (@0x443568; a miss returns its code @0x443570); enabled with an action register
 * outside {1, 2, 3} -> -1, no ioctl (@0x443580-0x443586 -> @0x4435e0); otherwise FIO_LAN_PORT_802_1X_AUTH_CFG_SET
 * 0x80080725 {lan, state} (literal @0x443600, data_sz 8). ⚠ state is the literal 0 on every path (`li v0,0` @0x44357c and
 * @0x443588 before `sw v0,44(sp)`) — kept: stock2's bytes are the reference (INFERENCE: the community "802.1x disable"
 * patch). admin_dirs / quiet / server_timeout are printed only. */
int omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(struct omci_ctx *ctx, u16 me_id, u8 enable, u8 action,
						   u8 admin_dirs, u16 quiet, u16 server_timeout)
{
	struct lan_port_802_1x_auth_cfg cfg;
	u32 lan = 0;
	int rc;
	(void)admin_dirs; (void)quiet; (void)server_timeout;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (enable && action != 3 && (u8)(action - 1u) >= 2u)
		return OMCI_API_ERROR;
	cfg.lport = lan;
	cfg.state = 0;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_802_1X_AUTH_CFG_SET, &cfg, (u32)sizeof cfg);
}

/* ===================================================================== 298 Dot1 rate limiter (stock2) ====== */
/*@ stock2 omci_api_dot1_rate_limiter_update @0x436700 = `jr ra; li v0,0`; _destroy @0x436704 = a debug print, 0 (no caller in
 * ours: nothing to port). No driver. */
int omci_api_dot1_rate_limiter_update(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx; (void)me_id;
	return OMCI_API_SUCCESS;
}
