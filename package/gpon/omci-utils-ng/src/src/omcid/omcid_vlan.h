/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_vlan.h — the VLAN handler group of our own omcid (TASKS #375): Extended VLAN tagging operation configuration data
 * (171), VLAN tagging filter data (84), VLAN tagging operation configuration data (78), and the ext-VLAN omci_api layer
 * the multicast group will reuse (ext-VLAN index allocation, the rule actions, the LAN-port / GEM-port ext-VLAN fields).
 *
 * DATA vs INFERENCE: every ioctl id = OUR driver's live GE() id (port_scoping/snapshots/src_onu_r649/src/
 * drv_onu_abi751_tables.c) AND the literal stock2's omcid (md5 5a40144b) loads at the call site (VA cited); every struct
 * width/field = OUR mod_onu DWARF (./struct_offset.py --ko port_scoping/snapshots/src_onu_r649/mod_onu.ko --dump <name>).
 */
#ifndef OMCID_VLAN_H
#define OMCID_VLAN_H
#include "omcid.h"
#include "omcid_table.h"
#include "base/base.h"

/* ============================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GPE_EXT_VLAN_GET        0xc4140508u /* GE nr 8, IOWR 1044 (in 4 = index, out 1042); stock2 pool 0x43aad4 */
#define OMCID_IOC_GPE_EXT_VLAN_SET        0x84120509u /* GE nr 9, IOW 1042; stock2 pool 0x43ab08 (passed a 1044-B buffer) */
#define OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET 0x80200514u /*@ GE nr 0x14, IOW 32 (the table's size_in is 84, but the driver copies
                                                         min(hdr.length, 84) and reads 32 — W874: 32 B, as stock2); 0x43aae4 */
#define OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET 0x4020051au /* GE nr 0x1a, IOR 32; stock2 pool 0x43aad8 */
#define OMCID_IOC_GPE_PARSER_CFG_SET      0x8014054bu /* GE nr 0x4b, IOW 20; stock2 pool 0x438fac */
#define OMCID_IOC_GPE_PARSER_CFG_GET      0x4014054cu /* GE nr 0x4c, IOR 20; stock2 pool 0x438fa8 */
#define OMCID_IOC_GPE_TAGGING_FILTER_CREATE 0xc118055bu /* GE nr 0x5b, IOWR 280 (out 4 = the new filter index); 0x442bfc */
#define OMCID_IOC_GPE_TAGGING_FILTER_DELETE 0x8004055cu /* GE nr 0x5c, IOW 4; stock2 pools 0x442bf0 / 0x442d0c */
#define OMCID_IOC_GPE_SCE_CONSTANTS_GET   0x40b00524u /* GE nr 0x24, IOR 176; stock2 pool 0x446be4 */
#define OMCID_IOC_GPE_SCE_CONSTANTS_SET   0x80b00525u /* GE nr 0x25, IOW 176; stock2 pool 0x446be8 */

/* GPE table ids + sizes the group reads/writes (DATA: `li a1,<id>` / `li a3,<size>` at the stock2 call sites; our
 * drv_onu_resource_gpe_tables.h) — the bridge-port (65), DS (25) and US (33) GEM-port tables are group 2's ids in omcid.h */
#define OMCID_GPE_TBL_LAN_PORT    67u   /* PE 64 + 3; stock2 0x44635e */
#define OMCID_GPE_SZ_LAN_PORT     32u
/* gpe_lan_port_table word 3 (DATA: DWARF) — the ext-VLAN fields stock2 0x446334 writes */
#define LP_EXT_VLAN_INCREMENTAL   3, 20, 0x1u
#define LP_EXT_VLAN_ENABLE_EGRESS 3, 15, 0x1u
#define LP_EXT_VLAN_INDEX_EGRESS  3,  8, 0x7fu
#define LP_EXT_VLAN_ENABLE_INGRESS 3, 7, 0x1u
#define LP_EXT_VLAN_INDEX_INGRESS 3,  0, 0x7fu
/*@ ... and its multicast ext-VLAN pair, words 2-4 (DATA: DWARF via stock2's byte stores @0x446494-0x4464f6; the multicast
 * group's omci_api_lan_port_ext_vlan_mc_set writes them, its omci_api_mcast_ext_vlan_check reads them back) */
#define LP_EXT_VLAN_MC_INDEX_EGRESS  2, 19, 0x7fu
#define LP_EXT_VLAN_MC_INDEX_INGRESS 2,  6, 0x7fu
#define LP_EXT_VLAN_MC_EN_INGRESS    3, 31, 0x1u
#define LP_EXT_VLAN_MC_EN_EGRESS     4, 27, 0x1u
/* gpe_us_gem_port_table word 0 (DATA: DWARF; stock2 0x445734 bytes data+1 bit 3, data+2) */
#define USG_EXT_VLAN_INCREMENTAL  0, 19, 0x1u
#define USG_EXT_VLAN_ENABLE       0, 15, 0x1u
#define USG_EXT_VLAN_INDEX        0,  8, 0x7fu
/* gpe_ds_gem_port_table word 2 (DATA: DWARF; stock2 0x445878 byte data+9 bit 4, word 2 bits 19..13) */
#define DSG_EXT_VLAN_ENABLE       2, 20, 0x1u
#define DSG_EXT_VLAN_INDEX        2, 13, 0x7fu
/*@ gpe_bridge_port_table word 1-3 tagging-filter fields (DATA: DWARF via W642 §1.4, positions confirmed by stock2 0x442afc-
 * 0x442bb6: byte data+7 = w1[7:0], data+9 = w2[23:16], data+15 = w3[7:0]) */
#define BP_TAGGING_FILTER_EGRESS  1,  0, 0x7fu
#define BP_TAGGING_FILTER_INGRESS 2, 16, 0x7fu
#define BP_EGRESS_UNTAGGED_DROP   3,  7, 0x1u
#define BP_TAGGING_EGRESS_EN      3,  6, 0x1u
#define BP_INGRESS_UNTAGGED_DROP  3,  2, 0x1u
#define BP_TAGGING_INGRESS_EN     3,  1, 0x1u

/* ============================================================================================== driver structs */
/*@ gpe_ext_vlan (DATA: DWARF byte_size 1042): index@0 max_vlans@4 extended_vlan_tbl@8 (8 B) vlan_rule_tbl[64]@0x10
 * vlan_treatment_tbl[64]@0x210 num_valid_rules (u16) @0x410. GET returns it in a 1044-B union (in = {u32 index}). Every
 * bitfield word is big-endian on the wire; we keep the struct as BYTES and address fields by byte (as stock does). */
#define OMCID_EXT_VLAN_BUF        1044u
#define OMCID_EXT_VLAN_RULES      64u     /*@ ONU_GPE_MAX_VLANS (DATA: max_vlans 64 written @0x439f6c; `sltiu 64` @0x43a138) */
#define OMCID_EXT_VLAN_ENTRIES    128u    /*@ ONU_GPE_EXTENDED_VLAN_TABLE_SIZE (DATA: the free-index scan `cmpi s0,128` @0x439ed2) */
#define EV_OFF_INDEX      0u
#define EV_OFF_MAX_VLANS  4u
#define EV_OFF_OUT_TPID   8u     /* u16: extended_vlan_tbl word0 bits 31..16 */
#define EV_OFF_IN_TPID    10u    /* u16: word0 bits 15..0 */
#define EV_OFF_W1         12u    /* word1: valid b31, rule pointer b29..16, dscp pointer b2..0 */
#define EV_OFF_RULE(i)    (16u + 8u * (i))
#define EV_OFF_TREAT(i)   (16u + 512u + 8u * (i))
#define EV_OFF_NUM_VALID  1040u

/* the 42-byte ext-VLAN ACTION stock2's filter2action builds and action_add packs into one rule + treatment (DATA: the
 * byte offsets read by 0x43a1e8-0x43a342 and their bit positions in the rule/treatment words, against our DWARF) */
#define EVA_SIZE 42u
enum {
	EVA_VALID = 0, EVA_DEF = 2, EVA_TWO = 3, EVA_ONE = 4, EVA_ZERO = 5,
	EVA_O_DE_FILTER = 6, EVA_O_DE_EN = 7, EVA_O_REG_TPID = 8, EVA_O_IN_TPID = 9,
	EVA_O_VID = 10 /* u16 */, EVA_O_VID_EN = 12, EVA_O_PRIO = 13, EVA_O_PRIO_EN = 14,
	EVA_I_DE_FILTER = 15, EVA_I_DE_EN = 16, EVA_I_REG_TPID = 17, EVA_I_IN_TPID = 18,
	EVA_I_VID = 20 /* u16 */, EVA_I_VID_EN = 22, EVA_I_PRIO = 23, EVA_I_PRIO_EN = 24,
	EVA_ETY1 = 25, EVA_ETY2 = 26, EVA_ETY3 = 27, EVA_ETY4 = 28, EVA_ETY5 = 29,
	EVA_TB_TPID = 30, EVA_TB_VID = 32 /* u16 */, EVA_TB = 34,
	EVA_TA_TPID = 35, EVA_TA_VID = 36 /* u16 */, EVA_TA = 38,
	EVA_INNER_NOT_GEN = 39, EVA_OUTER_NOT_GEN = 40, EVA_DISCARD = 41
};

/* a ME 171 table's program as its builder issues it, recorded instead of written (omcid_me_vlan.c: the placement's walk and
 * R5's judge, omcid_overlay.h omcid_ev_prog_*): the upstream and downstream actions in issue order */
struct omcid_ev_prog { u32 nus, nds; u8 us[OMCID_EXT_VLAN_RULES][EVA_SIZE], ds[OMCID_EXT_VLAN_RULES][EVA_SIZE]; };

/* the OMCI filter as stock's rule matcher sees it: the 16-byte RX VLAN table row split into 14 values (DATA: 0x415d28-
 * 0x415da2 / 0x416040-0x41610a) */
enum {
	EVF_O_PRIO, EVF_O_VID, EVF_O_TPID, EVF_I_PRIO, EVF_I_VID, EVF_I_TPID, EVF_ETYPE,
	EVF_T_REMOVE, EVF_T_O_PRIO, EVF_T_O_VID, EVF_T_O_TPID, EVF_T_I_PRIO, EVF_T_I_VID, EVF_T_I_TPID, EVF_NUM
};

/*@ the ext-VLAN index key of an ME: class << 16 | instance (DATA: 0x00ab0000 = 171 @0x438f88, 0x004e0000 = 78 @0x443304) */
static inline u32 omci_ext_vlan_key(u16 class_id, u16 me_id) { return (u32)class_id << 16 | me_id; }

/* ====================================================================== the ext-VLAN omci_api layer (PURE) ======
 * Return OMCI_API_SUCCESS (0), OMCI_API_ERROR (-1), OMCI_API_NOT_FOUND (-2) or an ioctl's -errno. */
void omci_vlan_api_reset(struct omci_ctx *ctx);   /* the group's maps + held DSCP references back to empty */
/*@ stock2 ext_vlan_idx_get @0x43a0e4: the ext-VLAN table entry of (key, direction 0 US / 1 DS), created on first use */
int omci_api_ext_vlan_idx_get(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx);
int omci_api_ext_vlan_delete(struct omci_ctx *ctx, u32 idx);                       /*@ @0x439fc4 */
int omci_api_ext_vlan_rule_clear(struct omci_ctx *ctx, u8 ds, u32 idx);            /*@ @0x438aa0 */
int omci_api_ext_vlan_rule_delete(struct omci_ctx *ctx, u32 key, u8 ds, u32 rule); /*@ @0x43ab10 */
/*@ stock2 omci_api_ext_vlan_filter2action @0x4390a0: OMCI filter (14 values) -> the US and DS actions (both may stay invalid) */
int omci_api_ext_vlan_filter2action(struct omci_ctx *ctx, u8 ds_mode, const u32 f[EVF_NUM], u8 ds[EVA_SIZE], u8 us[EVA_SIZE]);
/*@ stock2 omci_api_ext_vlan_action_add @0x43a130: pack one action into rule/treatment `entry` of the (key, dir) ext-VLAN */
int omci_api_ext_vlan_action_add(struct omci_ctx *ctx, u32 key, u8 ds, u32 entry, const u8 a[EVA_SIZE]);
int omci_api_ext_vlan_find_rule(const u32 f[EVF_NUM]);   /*@ @0x4394f4: rule index, -1 none, -2 several */
/*@ TASKS #730 (2) (W1160, ours): k rule slots opened at / closed from the HEAD of (key, dir)'s entry (omcid_api_vlan.c) */
int omci_api_ext_vlan_rules_open(struct omci_ctx *ctx, u32 key, u8 ds, u32 k, u32 *idx);
int omci_api_ext_vlan_rules_close(struct omci_ctx *ctx, u32 key, u8 ds, u32 k);
/* the owner's rows merged into ME 78 inst's own table (omcid_me_vlan.c vtocd_update): true = a merge is in force,
 * *rows the owner's rows it holds, *rc the last merge's result (0 = written) */ /*@ TASKS #730 (2) */
bool omcid_me78_merged(u16 inst, u32 *rows, int *rc);
/*@ LAN-port / GEM-port ext-VLAN fields (stock2 @0x446334 / @0x445734 / @0x445878) */
int omci_api_lan_port_ext_vlan_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				   u8 ingress_idx, u8 incremental);
int omci_api_us_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx, u8 incremental);
int omci_api_ds_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx);
/*@ the DSCP->P-bit profiles (stock2 @0x4330a0 / @0x4331a0 / @0x446af4; the same functions group 2 keeps static) */
u8   omci_api_dscp_profile_create(struct omci_ctx *ctx, const u8 map[24]);
void omci_api_dscp_profile_delete(struct omci_ctx *ctx, u8 profile);
int  omci_api_dscp_profile_add(struct omci_ctx *ctx, u8 profile);

/*@ ME 171 (stock2 @0x438b4c / @0x438fc0 / @0x439364 / @0x439408) */
int omci_api_ext_vlan_cfg_data_update(struct omci_ctx *ctx, u8 assoc, u16 me_id, u16 ptr, u16 in_tpid, u16 out_tpid,
				      const u8 dscp_map[24], u8 ds_mode);
int omci_api_ext_vlan_cfg_data_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_ext_vlan_tag_oper_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 entry, u8 ds_mode);
int omci_api_ext_vlan_tag_oper_table_clear(struct omci_ctx *ctx, u16 me_id, u8 ds_mode);
/*@ ME 84 (stock2 @0x44293c / @0x442c04) */
/* the forward operation's TCI mask (the return) and flag byte (*flags; NULL = not wanted) from the update's own
 * table (two by OMCC version: omcc_mask bit 0x380): flags bit 2 untagged frames pass, 3 / 4 ingress / egress filtering, 5
 * pass on a list match, 6 tagged frames dropped, 7 tagged frames passed. PURE */ /*@ W998 (G5) */
u16 omcid_tf_op_mask(u8 fwd_op, u32 omcc_mask, u8 *flags);
int omci_api_vlan_tagging_filter_data_update(struct omci_ctx *ctx, u16 me_id, const u8 *tci_be, u8 count, u8 fwd_op,
					     u32 omcc_mask);
int omci_api_vlan_tagging_filter_data_destroy(struct omci_ctx *ctx, u16 me_id);
/*@ ME 78 (stock2 @0x4430dc / @0x443320) */
int omci_api_vlan_tagging_operation_conf_data_update(struct omci_ctx *ctx, u16 me_id, u8 us_mode, u16 us_tci,
						     u8 ds_mode, u8 assoc, u16 ptr);
int omci_api_vlan_tagging_operation_conf_data_destroy(struct omci_ctx *ctx, u16 me_id);
/* stock2 0x446ba0: SCE constants common_ip_handling_en = en, meter_l2_only_enable = 1 (ME 171 me_init, IOP 0x20) */
int omci_api_sce_common_ip_handling(struct omci_ctx *ctx, u8 en);

/*@ (framework merge, 2026-10-13: ONE store each — the group-local OMCC version, IOP mask and OLT vendor copies are gone)
 * the OMCC version / its bit: the equipment group's omcid_omcc_version() / omcid_omcc_bit() / omcid_omcc_supports()
 * (omcid_equip.h; set by the daemon's omcid_omcc_set from -o). It picks ME 84's forward-operation table and gates its
 * operations 0x15..0x21. The IOP mask: ctx->iop_mask through omcid_iop_isset (omcid_qos.h; -i).
 * the OLT vendor id stock keeps at ctx+2 (DATA: ME 131 OLT-G me_update @0x41f6f0 copies attribute 1 there when the Set mask
 * has bit 0x8000, @0x41f71e; ME 84 / ME 171 compare it with ALCL / HWTC (omcid_kb_ids.h) through 0x408bf8) = attribute 1 of
 * this session's OLT-G row (W1344: omcid_olt_row of ctx->mib — no cache); this predicate reads it. */
bool omci_olt_vendor_is(struct omci_ctx *ctx, const char *four);

/* the ME 171 group state (omcid_me_vlan.c) */
#define OMCID_EV_INST_MAX  16u    /*@ ME 171 instances (stock2 mallocs each; the bound is unreachable: 16 ext-VLAN entries in
                                   * all, two per Create — W874, omcid_me_vlan.c struct ev_inst) */
/*@ (W874: no RX VLAN table row bound — stock2's list is unbounded (DATA, omcid_me_vlan.c struct ev_inst) and its hardware takes
 * OMCID_EXT_VLAN_RULES rules per direction, which the program enforces; until W874 a 129th row was refused like a failed malloc) */

/*@ the IOP option mask (stock2 ctx+0x154c, set from `omcid -i` = gpon.onu.omci_iop_mask / U-Boot omci_iop_mask — DATA:
 * omcid.sh l.183-187; isset @0x408cec) = ctx->iop_mask, read through omcid_iop_isset (omcid_qos.h). Bits used here: 0x04,
 * 0x08, 0x20. */

#endif
