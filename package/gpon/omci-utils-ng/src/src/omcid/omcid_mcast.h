/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_mcast.h — the MULTICAST handler group of our own omcid (TASKS #375): Multicast GEM interworking TP (281), Multicast
 * operations profile (309), Multicast subscriber config info (310), Multicast subscriber monitor (311), Extended multicast
 * operations profile (65531, the 7.5.1 vendor variant of 309 with 30-byte ACL rows), the omci_api calls they drive, and the
 * interface to the multicast control core (MCC, omcid_mcc.h / omcid_mcc.c) the classes feed.
 *
 * DATA vs INFERENCE: every ioctl id = OUR driver's live GE() id (port_scoping/snapshots/src_onu_r649/src/
 * drv_onu_abi751_tables.c) AND the literal stock2's omcid (md5 5a40144b) loads at the call site (VA cited); every struct
 * width/field = OUR mod_onu DWARF (./struct_offset.py --ko port_scoping/snapshots/src_onu_r649/mod_onu.ko --dump <name>) or,
 * where the driver parses raw bytes (the MC filter verbs), the byte offsets stock2 writes AND our driver reads (cited).
 * ME data offsets = the stock2 me_class records' attribute descriptors (offset at +4, size at +8: 281 @0x466e70, 309
 * @0x467718, 65531 @0x467f28, 310 @0x468848, 311 @0x468f68) — they equal the model JSON's sizes laid end to end.
 */
#ifndef OMCID_MCAST_H
#define OMCID_MCAST_H
#include "omcid.h"
#include "omcid_table.h"
#include "omcid_mcc.h"
#include "omcid_rows.h"
#include "base/base.h"

/* ============================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GPE_IPV4_MC_PORT_ADD       0x8014052cu /* GE nr 0x2c, gpe_ipv4_mc_port 20 B; stock2 pool 0x431708 */
#define OMCID_IOC_GPE_IPV4_MC_PORT_DELETE    0x8014052du /* GE nr 0x2d, 20 B; stock2 pool 0x431710 */
#define OMCID_IOC_GPE_IPV4_MC_PORT_ACTIVITY  0xc014052fu /* GE nr 0x2f, IOWR 20/20; stock2 pool 0x4317f4 */
#define OMCID_IOC_GPE_IPV4_MC_FILTER_ADD     0x80c00530u /* GE nr 0x30, 192 B; stock2 pool 0x4315b4 */
#define OMCID_IOC_GPE_IPV6_MC_PORT_ADD       0x80200536u /* GE nr 0x36, 32 B; stock2 pool 0x431704 */
#define OMCID_IOC_GPE_IPV6_MC_PORT_DELETE    0x80200537u /* GE nr 0x37, 32 B; stock2 pool 0x43170c */
#define OMCID_IOC_GPE_IPV6_MC_FILTER_ADD     0x80cc0539u /* GE nr 0x39, 204 B; stock2 pool 0x4315b8 */
#define OMCID_IOC_GPE_IPV6_MC_PORT_ACTIVITY  0xc020053au /* GE nr 0x3a, IOWR 32/32; stock2 pool 0x4317f0 */
#define OMCID_IOC_GPE_VLAN_FID_ADD           0xc0040529u /* GE nr 0x29, IOWR 4/4 {vlan_1} -> {fid}; stock2 pool 0x43185c */
#define OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET 0x80140543u /* GE nr 0x43, gpe_exception_queue_cfg 20 B; stock2 0x431284 */
/*@ GE nr 0x44, IOWR in 4 / out 20 (DATA: abi_onu_751.json gpe_table_function_table entry 68); 7.5.1 gpe_exception_queue_cfg_get
 * @0x32a94: index >= 32 refused, else table 0x49's row: out+0 the index, +4 queue (bits 7:0), +8 snooping_enable (bit 8), +0xc
 * no_exception_policer (bit 10), +0x10 remove_meta_data_header (bit 9). Read by the router-frame observer (omcid_untag.c) */
#define OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_GET 0xc0140544u
#define OMCID_IOC_GPE_METER_CFG_GET          0xc01c0413u /* GE nr 0x13, IOWR 4/28; stock2 pool 0x445bdc */
/* the meter and SCE-constant ids come from omcid_qos.h / omcid_vlan.h (the same GE() ids) */

/*@ gpe_exception_queue_cfg (DATA: DWARF 20 B — exception_index, exception_queue, snooping_enable, no_exception_policer,
 * remove_meta_data_header); stock2 mcc_dev_onu_init @0x43123c writes {23, 176, 0, 0, 0} */
#define OMCID_MCC_EXC_INDEX  23u
#define OMCID_MCC_EXC_QUEUE  176u

/* ============================================================================================ ME data layouts (DATA) */
/* 281 Multicast GEM interworking TP: 48 B */
#define MGI_D_CTP        0   /* attr 1, 2 B */
#define MGI_D_IWOPT      2   /* attr 2, 1 B */
#define MGI_D_OPSTATE    8   /*@ attr 6, 1 B (get hook op_state_get @0x41bed0) */
#define MGI_D_V4ROW     12   /* attr 9, 12 B: GEM port id 2, secondary index 2, range start 4, range stop 4 */
#define MGI_D_V6ROW     24   /* attr 10, 24 B: GEM 2, secondary 2, start LSB 4, stop LSB 4, the 12 MSBs */
#define MGI_SIZE        48
/* 309 Multicast operations profile: 89 B */
#define MOP_D_VERSION    0
#define MOP_D_FUNCTION   1
#define MOP_D_IMMLEAVE   2
#define MOP_D_US_TCI     3   /* 2 B */
#define MOP_D_US_CTRL    5
#define MOP_D_US_RATE    6   /* 4 B */
#define MOP_D_DACL      10   /* 24 B */
#define MOP_D_SACL      34   /* 24 B */
#define MOP_D_LGL       58   /* 10 B */
#define MOP_D_ROBUST    68
#define MOP_D_QUERIER   69   /* 4 B */
#define MOP_D_QI        73   /* 4 B, seconds */
#define MOP_D_QMRT      77   /* 4 B, tenths */
#define MOP_D_LMQI      81   /* 4 B, tenths */
#define MOP_D_UNAUTH    85
#define MOP_D_DS_TCI    86   /* 3 B: control, TCI */
#define MOP_SIZE        89
#define MOP_ROW         24u
/* 65531 Extended multicast operations profile: 119 B (ACL rows 30 B, lost groups 16 B, querier 16 B) */
#define EMOP_D_DACL     10   /* 30 B */
#define EMOP_D_SACL     40   /* 30 B */
#define EMOP_D_LGL      70   /* 16 B */
#define EMOP_D_ROBUST   86
#define EMOP_D_QUERIER  87   /* 16 B */
#define EMOP_D_QI      103
#define EMOP_D_QMRT    107
#define EMOP_D_LMQI    111
#define EMOP_D_UNAUTH  115
#define EMOP_D_DS_TCI  116
#define EMOP_SIZE      119
#define EMOP_ROW        30u
/*@ 310 Multicast subscriber config info: 52 B (stock2's 30 + attribute 7, 22 B, from 8.19.3 — TASKS #629) */
#define MSC_D_TYPE       0
#define MSC_D_MOP        1   /* 2 B */
#define MSC_D_MAXGRP     3   /* 2 B */
#define MSC_D_MAXBW      5   /* 4 B */
#define MSC_D_BWENF      9
#define MSC_D_PKG       10   /* 20 B: control 2, VID(UNI) 2, max groups 2, max bandwidth 4, MOP ptr 2, reserved 8 */
#define MSC_D_PREVIEW   30   /* 22 B: attribute 7 Allowed preview groups table (one row's image; no rows are kept) */
#define MSC_SIZE        52
#define MSC_ROW         20u
/* 311 Multicast subscriber monitor: 95 B */
#define MSM_D_TYPE       0
#define MSM_D_CURBW      1
#define MSM_D_JOINS      5
#define MSM_D_BWEXC      9
#define MSM_SIZE        95

/*@ =============================================================================== the group's own state (INFERENCE)
 * stock2 mallocs one internal_data per ME (281 60 B @0x41c89e, 309 52 B @0x41ce88, 65531 @0x41df76, 310 36 B @0x41f11e) and one node
 * per table row (281 IPv4 20 B @0x41c5d2, IPv6 32 B @0x41c768; 309 / 65531 @0x41d6ba / @0x41e3de; 310 28 B @0x41ed90), each failure
 * answered -4, with NO count limit (DATA: W871 §1, W874 §2.1 — no compare of a count in any of those spans). Ours, since W874 (TASKS
 * #648 (4)): no count bound either. The instances: a static first part of OMCID_MC_INST_BASE per class, then omcid_pool.h chunks
 * (instances are reached by pointer — they never move). Every table's rows: one omcid_rows.h mapping per list, grown under the
 * memory floor and given back when the list empties (W871's store). A refused growth = stock2's failed malloc, -4 (a Set answers
 * 3; a Create answers 1). OMCID-FIX(mc pools under the memory floor) (+ W871's `rows under the memory floor`). */
#define OMCID_MC_INST_BASE    8u    /* instances per multicast class held in the static part (was the bound: OMCID_MC_INST_MAX) */
/* the key spaces that bound a table now (INFERENCE from the row formats — a Set REPLACES the row of its key): 281 rows are keyed by
 * (GEM port id, secondary index), 32 bits — only memory bounds them; 310 package rows by a 10-bit key (1,024) */
#define OMCID_MSC_PKG_KEYS 1024u    /* 310: the 10-bit row key (byte 0 bits 1..0, byte 1) */
/*@ 309 / 65531 ACL nodes (one node = one row key, all its row parts): NO count bound — TASKS #648 (2), W871. stock2 mallocs a
 * node per row key with no limit (DATA: 309 @0x41d6ba, 65531 @0x41e3de); ours grows each table in omcid_rows.h's store under
 * the unit's memory floor (a refused growth = stock2's failed malloc, -4). The key space is what bounds a table (INFERENCE from
 * the row formats — the set dedupes by key): */
#define OMCID_MOP_KEYS      16384u  /* 309, non-extended rows: the 14-bit row key (byte 0 bits 5..0, byte 1) */
#define OMCID_MOP_EXT_KEYS   1024u  /* 309, OMCC 0x300 rows: the 10-bit row key (byte 0 bits 1..0, byte 1) */
#define OMCID_EMOP_KEYS       512u  /* 65531: the 9-bit row key (byte 0 bit 0, byte 1) */
#define OMCID_MCAST_ERR_MEM  (-4)   /* OMCI_ERROR_MEMORY (4.5.0 omci_types.h; stock2's "Memory allocation error" paths) */
#define OMCID_MCAST_ERR_INVAL (-14) /*@ the value stock2 returns for a delete miss / bad row (`li a1,14; neg` @0x41d632) */
#define OMCID_MCAST_ERR_DRV  (-13)  /* OMCI_ERROR_DRV ("DRV ERR(%d) ...") */
#define OMCID_MCAST_ERR_ATTR (-7)   /* OMCI_ERROR_INVALID_ME_ATTR (tbl_copy of a non-table attribute) */

/*@ A 309 ACL node: the three 24-byte row parts of one row key (DATA: stock2 node {part0*, part1*, part2*, next@12, prev@16},
 * each part a malloc'd 24-B copy of the received row, @0x41d5c2-0x41d6e4). */
struct omci_mop_node { u8 part[3][24]; u8 have[3]; };
/*@ A 65531 ACL node: four 30-byte row parts inline (DATA: stock2 node 128 B {part[4][30], next@120, prev@124},
 * @0x41e3de-0x41e4c4); each part's key bytes are preset at create */
struct omci_emop_node { u8 part[4][30]; };

/* the per-instance internal data (stock2 me->internal_data at me+12) */
struct omci_mgi_inst {    /* 281: two lists (DATA: internal 60 B, IPv4 head @0 / count @20, IPv6 head @24 / count @56) */
	bool used; u16 me_id;
	u32 n4, n6;
	u8 (*v4)[12];                     /*@ n4 rows in list order (= v4mem.p; NULL while empty) — W874 */
	u8 (*v6)[24];
	struct omcid_rows v4mem, v6mem;   /* their storage (omcid_rows.h): given back when the list empties or the ME goes */
};
struct omci_mop_inst {    /* 309 (DATA: internal 52 B: DACL head @0 rows @20, SACL head @24 rows @44, refresh timer @48) */
	bool used; u16 me_id;
	u32 nd, ns;                 /* nodes per list */
	u32 rows_d, rows_s;         /* stock's "rows num": row parts held (the tbl_copy size is rows * 24) */
	bool timer;                 /* the 1-s subscriber-refresh timer is pending */
	u64 timer_due;
	struct omci_mop_node *d, *s;      /* nd / ns nodes, in list order (= dmem.p / smem.p; NULL while empty) */
	struct omcid_rows dmem, smem;     /* their storage (omcid_rows.h): given back when the list is cleared or the ME deleted */
};
struct omci_emop_inst {   /* 65531 (DATA: internal 268 B: DACL head @0 count @128, SACL head @132 count @260, timer @264) */
	bool used; u16 me_id;
	u32 nd, ns;
	bool timer;
	u64 timer_due;
	struct omci_emop_node *d, *s;     /* as 309's */
	struct omcid_rows dmem, smem;
};
struct omci_msc_inst {    /* 310 (DATA: internal 36 B: lan @0 (-1 none), list head @4, count @32) */
	bool used; u16 me_id;
	s32 lan;
	u32 n;
	u8 (*pkg)[20];                    /*@ n rows in list order (= pkgmem.p; NULL while empty) — W874 */
	struct omcid_rows pkgmem;
	/* what the last msc_update programmed into the LAN port's multicast ext-VLAN — tags = it ran
	 * past the profile lookup (a profile, no ZTE ME 65282), owner = the controls were the placement's (the owner's TV choice,
	 * omcid_place_mc_tags) instead of the profile's, rc = omci_api_mcast_ext_vlan_set's answer */ /*@ TASKS #740 (W1160, ours) */
	bool tags, owner;
	u8 us_ctrl, ds_ctrl;
	u16 us_tci, ds_tci;
	int rc;
	/*@ TASKS #842, OMCID-FIX(a non-router subscriber binds nothing): this subscriber HOLDS its LAN port's one multicast pair — it
	 * programmed the pair (and its static flows) as the LAN's owner, and only it may undo them. At most one subscriber per LAN */
	bool bound;
};

/* the MCC's view of the ME tables (omcid_me_mcast.c): pointers into the group state, NULL when the ME has none.
 * These replace stock's me_class +0x614 tbl_ops iterators for the MCC (the ops slot below returns the same rows). */
const struct omci_mgi_inst  *omci_mcast_mgi(u16 me_id);
const struct omci_mop_inst  *omci_mcast_mop(u16 me_id);
const struct omci_emop_inst *omci_mcast_emop(u16 me_id);
const struct omci_msc_inst  *omci_mcast_msc(u16 me_id);

/*@ stock's tbl_ops shape, ours to define (omcid_table.h `ops`): `get(prev)` walks a table attribute's rows in list order —
 * NULL prev = the first row, the returned pointer is the row (the 309 node's three part pointers are the node itself; the
 * 65531 node its 120 inline bytes), NULL = past the last. data_size is the row size the caller expects (DATA: stock asserts
 * it: 12 for 309, 120 for 65531, 12/24 for 281, 20 for 310 @0x41cbc2/@0x41da72/@0x41bfce/@0x41bf8a/@0x41e74a). */
struct omci_mcast_tbl_ops {
	u32 data_size;
	const void *(*get)(const struct me *me, const void *prev);
};

/* ========================================================================== the omci_api layer (omcid_api_mcast.c)
 * Return OMCI_API_SUCCESS (0) or < 0 (OMCI_API_ERROR / OMCI_API_NOT_FOUND / an ioctl's -errno), as the other groups. */
/*@ 281 (stock2 omci_api_multicast_gem_interworking_tp_update @0x43dc90 / _destroy @0x43dd08 / the address-table add
 * @0x43dd48 and remove @0x43ddb0, which 7.5.1 reduced to a debug print) */
int omci_api_multicast_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 ctp_ptr);
int omci_api_multicast_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_multicast_gem_interworking_tp_mc_addr_add(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx,
						       u32 start, u32 stop);
int omci_api_multicast_gem_interworking_tp_mc_addr_remove(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx);
/*@ attribute 6 (stock2 omci_api_gem_interworking_tp_op_state_get @0x43b378): 0 enabled / 1 disabled in *state */
int omci_api_gem_interworking_tp_op_state_get(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 *state);
/*@ the stock map type 22 (multicast GEM IWTP -> GEM port network CTP), which the VLAN group's ext-VLAN association type 6
 * and the bridge group's TP type 6 resolve through (stock2 @0x438da8 / @0x43ca78) */
int omci_mcast_map22_get(u16 mc_iwtp_me_id, u32 *ctp_me_id);
/*@ 309 / 65531: the ANI exception meter (stock2 omci_api_start's creation @0x432f2e-0x432fe6, the MIB-Reset restore
 * @0x432124, the US IGMP rate update @0x432a1c). create = the omci_api_start step; reset = the MIB-Reset step. */
int omci_api_ani_exception_meter_create(struct omci_ctx *ctx);
int omci_api_ani_exception_meter_reset(struct omci_ctx *ctx);
int omci_api_ani_exception_meter_rate_update(struct omci_ctx *ctx, u32 rate);
/*@ TASKS #634: omci_api_start's step with the line already enabled — the record re-established from the meter the boot's first
 * start created (the SCE constants name it), else the create (omcid_api_mcast.c, OMCID-FIX(start adopts the exception meter)) */
int omci_api_ani_exception_meter_adopt(struct omci_ctx *ctx);
bool omci_api_ani_exception_meter_avail(u32 *idx);   /* the record (tests, the state audit): available, its meter index */
/*@ stock2 omci_api_multicast_operations_profile_static_acl_table_entry_add @0x43e270 / _remove @0x43e318: 7.5.1 reduced them to
 * a debug print and no ME handler calls them — ours has neither (omcid_api_mcast.c) */
/*@ 310: the MC ext-VLAN of a subscriber's LAN port (stock2 @0x43e058 set / @0x43e200 clear; rules @0x43dee0 / @0x43df9c) */
/* upstream control 4 = the outer tag of the router's IGMP / MLD frames removed — no G.988 control
 * (attribute 5 has 0-3); the owner's TV choice needs it where the OLT expects the joins untagged and the router sends them tagged */ /*@ TASKS #740 (W1160, ours) */
#define OMCID_MC_US_STRIP 4u
int omci_api_mcast_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u16 us_tci, u8 ds_ctrl, u16 ds_tci);
int omci_api_mcast_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan);
/* the pair READ BACK from the LAN port's row — 1 = its four fields are what the set above with these
 * controls leaves for key 309 << 16 | me_id (the pair is this subscriber's), 0 = not, < 0 = the row could not be read */ /*@ TASKS #842 (ours) */
int omci_api_mcast_ext_vlan_check(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u8 ds_ctrl);
/*@ 310's shutdown, right after the clear above (stock2 @0x443d48, 2026-10-14): the ZTE (ME 65282) DS MC ext-VLAN of the
 * subscriber — key 0xff02 << 16 | me_id in map 40: a mapped entry unmapped and deleted (its error returned) — then the LAN
 * port's EGRESS MC ext-VLAN pair set to (0, 0) (@0x44650c), whether or not a ZTE entry existed */
int omci_api_mcast_zte_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan);
/*@ 310's update, after the MC ext-VLAN set, when a ZTE ME 65282 of the profile's instance exists (stock2 @0x4438f0): that ME's
 * control mode (1 / 2 = a template; else the LAN port's egress pair (0, 0)), its n translation rows (4 B each) as the DS MC
 * ext-VLAN entry of key 0xff02 << 16 | me_id, then the egress pair (1, index). -1 = no index / n >= 7 / n rows do not fit. */
int omci_api_mcast_zte_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 ctrl, u8 n, const u8 *rows);
/*@ the LAN port's MC ext-VLAN fields (stock2 @0x446460: table 67 word 2 bits 25..19 / 12..6, word 3 bit 31, word 4 bit 27) */
int omci_api_lan_port_ext_vlan_mc_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				      u8 ingress_idx);
/*@ the EGRESS pair only (stock2 @0x44650c: table_read(67, lan, 32), word 4 bit 27 = en, word 2 bits 25..19 = idx, write) */
int omci_api_lan_port_ext_vlan_mc_egress_set(struct omci_ctx *ctx, u32 lan, u8 en, u8 idx);
void omci_api_mcast_reset(void);   /* map 22 + the ANI exception meter state back to empty (process start / tests) */

/*@ ======================================================= the ext-VLAN index release the MC clear needs (omcid_api_vlan.c)
 * stock2 @0x43e200 drops the US (map 39) and DS (map 40) entries of key 309<<16|me_id and deletes them: the VLAN group's maps.
 * Returns OMCI_API_NOT_FOUND when (key, dir) holds no entry; else the index, the map entry removed. */
int omci_api_ext_vlan_idx_release(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx);
/*... its read-only look-up: the index mapped for (key, dir), nothing created; OMCI_API_NOT_FOUND = none */ /*@ TASKS #842 */
int omci_api_ext_vlan_idx_lookup(u32 key, u8 ds, u32 *idx);

/*@ ============================================================== the group's daemon hooks (omcid_me_mcast.c)
 * The 1-s subscriber-refresh timers of 309/65531 (stock timeout_event_add(1000, @0x41cf84 / @0x41e07c)). The MCC's timer
 * tick (omci_mcc_tick) runs them; the daemon needs no separate call. */
void omci_mcast_timers_run(struct omci_ctx *ctx, u64 now_ms);
/* run ME 310 inst's update again with an empty mask (as the profile's refresh timer does: the SACL
 * re-applied, the LAN port's multicast ext-VLAN set again — the TV choice the placement names now), no port reset. 0, or the
 * update's error; -11 no such ME 310 */ /*@ TASKS #740 (W1160) */
int omci_mcast_msc_retag(struct omci_ctx *ctx, struct mib *mib, u16 inst);
void omci_mcast_owner_vlan_set(struct omci_ctx *ctx, struct mib *mib, u16 router_vid, s8 router_pcp, u16 olt_vid);
void omci_mcast_owner_igmp_ver_set(u8 ver);
u8   omci_mcast_owner_igmp_ver_get(void);
/*@ TASKS #842, OMCID-FIX(a non-router subscriber binds nothing): after a placement compile (omcid_place_compile, as R1 re-runs the
 * LAN owner's bridge port there) — every ME 310 whose binding no longer matches the LAN owner rule (omcid_place_lan_owner) runs
 * its update again with an empty mask: the owner's subscriber programs the pair, a former owner gives it up */
void omci_mcast_lan_owner_sync(struct omci_ctx *ctx, struct mib *mib);
/*@ TASKS #841, OMCID-FIX(tv choice): the owner's TV delivery on a router port with NO subscriber (ME 310) — the LAN port's
 * multicast EGRESS set alone (downstream control ds_ctrl / TCI ds_tci, the ingress set off), keyed as an OLT subscriber of bridge
 * port bp would be (309 << 16 | bp); one holder of the LAN's pair with the subscribers. set: 0 or the driver's error (written
 * again only when what it holds differs or the row no longer reads it back); clear: the entry and the LAN's four fields released
 * (0 when nothing is held) */
int  omci_mcast_port_tv_set(struct omci_ctx *ctx, struct mib *mib, u16 bp, u16 lan, u8 ds_ctrl, u16 ds_tci);
int  omci_mcast_port_tv_clear(struct omci_ctx *ctx);
/* ... the LAN port's PLAIN egress set read back from its row: 1 on, 0 off, < 0 the row could not be read (omcid_api_mcast.c) */
int  omci_api_lan_port_plain_egress_on(struct omci_ctx *ctx, u16 lan);
s64  omci_mcast_timers_next(void);   /* the earliest due time, -1 = none */

#endif
