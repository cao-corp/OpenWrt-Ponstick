/******************************************************************************

                               Copyright (c) 2013
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/* attention, this file was automatically generated
   by update_sce.py at 31 Jan 2013 08:25:50 +000 */

/**
   \file drv_onu_resource_gpe_tables.h
*/

#ifndef _drv_onu_resource_gpe_tables_h_
#define _drv_onu_resource_gpe_tables_h_

/** \addtogroup ONU_MAPI_REFERENCE
   @{
*/

/** \addtogroup GPON_GPE_TABLES GPON Packet Engine Table Definitions
   @{
*/

/** Table identifier */
#define ONU_GPE_DS_GEM_PORT_TABLE_ID ((ONU_GPE_COP_TBL << GPE_TABLE_COP_OFFSET) | 1)
/** HW coprocessor identifier */
#define ONU_GPE_DS_GEM_PORT_TABLE_COP_ID ONU_GPE_COP_TBL
/** Table size */
#define ONU_GPE_DS_GEM_PORT_TABLE_SIZE 256
/** Table entry size */
#define ONU_GPE_DS_GEM_PORT_TABLE_ENTRY_SIZE 128

/** Table identifier */
#define ONU_GPE_US_GEM_PORT_TABLE_ID ((ONU_GPE_COP_MSF << GPE_TABLE_COP_OFFSET) | 1)
/** HW coprocessor identifier */
#define ONU_GPE_US_GEM_PORT_TABLE_COP_ID ONU_GPE_COP_EXT
/** Table size */
#define ONU_GPE_US_GEM_PORT_TABLE_SIZE 256
/** Table entry size */
#define ONU_GPE_US_GEM_PORT_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_FID_ASSIGNMENT_TABLE_ID ((ONU_GPE_COP_FID << GPE_TABLE_COP_OFFSET) | 1)
/** HW coprocessor identifier */
#define ONU_GPE_FID_ASSIGNMENT_TABLE_COP_ID ONU_GPE_COP_EXT
/** Table size */
#define ONU_GPE_FID_ASSIGNMENT_TABLE_SIZE 256
/** Table entry size */
#define ONU_GPE_FID_ASSIGNMENT_TABLE_ENTRY_SIZE 64

/** Table identifier */
#define ONU_GPE_FID_HASH_TABLE_ID ((ONU_GPE_COP_FID << GPE_TABLE_COP_OFFSET) | 2)
/** HW coprocessor identifier */
#define ONU_GPE_FID_HASH_TABLE_COP_ID ONU_GPE_COP_EXT
/** Table size */
#define ONU_GPE_FID_HASH_TABLE_SIZE 1024
/** Table entry size */
#define ONU_GPE_FID_HASH_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_BRIDGE_PORT_TABLE_ID (GPE_TABLE_PE_MIN_ID + 1)
/** HW coprocessor identifier */
#define ONU_GPE_BRIDGE_PORT_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
/*@ 7.5.1 oracle: BRIDGE_PORT table is 88 entries (4.5.0 carried 128 — divergence,
   pe_tbl_cfg[1].size=88 in mod_onu.ko .rodata+0x1e5e4; bounds/loops must match). */
#define ONU_GPE_BRIDGE_PORT_TABLE_SIZE 88
/** Table entry size */
#define ONU_GPE_BRIDGE_PORT_TABLE_ENTRY_SIZE 128

/** Table identifier */
#define ONU_GPE_TAGGING_FILTER_TABLE_ID ((ONU_GPE_COP_TAG << GPE_TABLE_COP_OFFSET) | 1)
/** HW coprocessor identifier */
#define ONU_GPE_TAGGING_FILTER_TABLE_COP_ID ONU_GPE_COP_TAG
/** Table size */
#define ONU_GPE_TAGGING_FILTER_TABLE_SIZE 128
/** Table entry size */
#define ONU_GPE_TAGGING_FILTER_TABLE_ENTRY_SIZE 64

/** Table identifier */
#define ONU_GPE_VLAN_TABLE_ID ((ONU_GPE_COP_TAG << GPE_TABLE_COP_OFFSET) | 2)
/** HW coprocessor identifier */
#define ONU_GPE_VLAN_TABLE_COP_ID ONU_GPE_COP_TAG
/** Table size */
#define ONU_GPE_VLAN_TABLE_SIZE 1024
/** Table entry size */
#define ONU_GPE_VLAN_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_EXTENDED_VLAN_TABLE_ID ((ONU_GPE_COP_EXT << GPE_TABLE_COP_OFFSET) | 1)
/** HW coprocessor identifier */
#define ONU_GPE_EXTENDED_VLAN_TABLE_COP_ID ONU_GPE_COP_EXT
/** Table size */
#define ONU_GPE_EXTENDED_VLAN_TABLE_SIZE 128
/** Table entry size */
#define ONU_GPE_EXTENDED_VLAN_TABLE_ENTRY_SIZE 64

/** Table identifier */
#define ONU_GPE_VLAN_RULE_TABLE_ID ((ONU_GPE_COP_EXT << GPE_TABLE_COP_OFFSET) | 2)
/** HW coprocessor identifier */
#define ONU_GPE_VLAN_RULE_TABLE_COP_ID ONU_GPE_COP_EXT
/** Table size */
#define ONU_GPE_VLAN_RULE_TABLE_SIZE 1024
/** Table entry size */
#define ONU_GPE_VLAN_RULE_TABLE_ENTRY_SIZE 64

/** Table identifier */
#define ONU_GPE_VLAN_TREATMENT_TABLE_ID ((ONU_GPE_COP_EXT << GPE_TABLE_COP_OFFSET) | 3)
/** HW coprocessor identifier */
#define ONU_GPE_VLAN_TREATMENT_TABLE_COP_ID ONU_GPE_COP_EXT
/** Table size */
#define ONU_GPE_VLAN_TREATMENT_TABLE_SIZE 1024
/** Table entry size */
#define ONU_GPE_VLAN_TREATMENT_TABLE_ENTRY_SIZE 64

/** Table identifier */
#define ONU_GPE_PMAPPER_TABLE_ID (GPE_TABLE_PE_MIN_ID + 2)
/** HW coprocessor identifier */
#define ONU_GPE_PMAPPER_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_PMAPPER_TABLE_SIZE 32
/** Table entry size */
#define ONU_GPE_PMAPPER_TABLE_ENTRY_SIZE 96

/** Table identifier */
#define ONU_GPE_SHORT_FWD_HASH_TABLE_ID ((ONU_GPE_COP_FWD << GPE_TABLE_COP_OFFSET) | 1)
/** HW coprocessor identifier */
#define ONU_GPE_SHORT_FWD_HASH_TABLE_COP_ID ONU_GPE_COP_FWD
/** Table size */
#define ONU_GPE_SHORT_FWD_HASH_TABLE_SIZE 1024
/** Table entry size */
#define ONU_GPE_SHORT_FWD_HASH_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_ID ((ONU_GPE_COP_FWD << GPE_TABLE_COP_OFFSET) | 2)
/** HW coprocessor identifier */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_COP_ID ONU_GPE_COP_FWD
/** Table size */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_SIZE 1024
/** Table entry size */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_ENTRY_SIZE 128

/*@ #FAITHFUL-999zzzw8 (W132 §6.1) */
/*@ 7.5.1 oracle: COP id 12 is ONU_GPE_SHORT_FWD_TABLE_MAC_ALTERNATE (1024 rows, 128-bit
   entries, no key), served by the same formatter as id 10 — see W116 §3.1 / P2.12(b).
   4.5.0 carried the cop_tbl_cfg row but no id macro. */
/** Table identifier */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_ID ((ONU_GPE_COP_FWD << GPE_TABLE_COP_OFFSET) | 4)
/** HW coprocessor identifier */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_COP_ID ONU_GPE_COP_FWD
/** Table size */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_SIZE 1024
/** Table entry size */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_ENTRY_SIZE 128

/** Table identifier */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID ((ONU_GPE_COP_FWD << GPE_TABLE_COP_OFFSET) | 2)
/** HW coprocessor identifier */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_MC_COP_ID ONU_GPE_COP_FWD
/** Table size */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_MC_SIZE 0
/** Table entry size */
#define ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ENTRY_SIZE 128

/** Table identifier */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_ID ((ONU_GPE_COP_FWD << GPE_TABLE_COP_OFFSET) | 2)
/** HW coprocessor identifier */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_COP_ID ONU_GPE_COP_FWD
/** Table size */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_SIZE 0
/** Table entry size */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_ENTRY_SIZE 128

/** Table identifier */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID ((ONU_GPE_COP_FWD << GPE_TABLE_COP_OFFSET) | 2)
/** HW coprocessor identifier */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_COP_ID ONU_GPE_COP_FWD
/** Table size */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_SIZE 0
/** Table entry size */
#define ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ENTRY_SIZE 128

/*@ #FAITHFUL-999zzzzu1 (W327 §3.1, TASKS #403): the 4.5.0 LONG_FWD_HASH / LONG_FWD_TABLE_IPV6 / _IPV6_MC blocks are gone.
   They aliased ids 33 (US_GEM_PORT, a COP_VARRAY) and 34 (the live DS_MC_IP_SOURCE_FILTER LIST table);
   7.5.1 has no long-forwarding table at all -- its long-fwd verbs use the IPv6-reduction pair (26/27)
   and the short-forwarding pair (9/10) declared elsewhere in this file. */

/*@* #FAITHFUL-999zzzzs9 (W324 section 6): the ONE downstream multicast source-filter table of 7.5.1.
    cop_tbl_cfg row 34 = MSF table 2, type LIST, 512 rows of 128 bits, key 64 bits, named
    "ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE" in the oracle's .rodata (@+0x1eaac). 7.5.1 merged the
    4.5.0 IPv4 and IPv6 source-filter tables (parked below at the unused ids 7 and 13) into it;
    omcid adds and deletes its rows through gpe_table_entry_add/_delete, and the LIST handler
    keeps this table's NIL bits in row 0 of its bitmap (W324 section 2.3). Same id as the
    LONG_FWD_TABLE_IPV6(_MC) aliases above, which the oracle's long-fwd functions do NOT use
    (they address ids 9/10/11/26/27, W324 section 7) -- see TASKS #403. */
#define ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE_ID ((ONU_GPE_COP_MSF << GPE_TABLE_COP_OFFSET) | 2)

/*@ #FAITHFUL-999zzzzt6: the parked 4.5.0 id 7 is gone -- the only user (gpe_table_dsmcipv4) addresses the
   merged ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE_ID (34) above, as the oracle does. */
/** HW coprocessor identifier */
#define ONU_GPE_DS_MC_IPV4_SOURCE_FILTER_TABLE_COP_ID ONU_GPE_COP_MSF
/** Table size */
#define ONU_GPE_DS_MC_IPV4_SOURCE_FILTER_TABLE_SIZE 512
/** Table entry size */
#define ONU_GPE_DS_MC_IPV4_SOURCE_FILTER_TABLE_ENTRY_SIZE 64

/*@ #FAITHFUL-999zzzzt6: the parked 4.5.0 id 13 is gone with gpe_table_dsmcipv6 (absent from the oracle). */
/** HW coprocessor identifier */
#define ONU_GPE_DS_MC_IPV6_SOURCE_FILTER_TABLE_COP_ID ONU_GPE_COP_MSF
/** Table size */
#define ONU_GPE_DS_MC_IPV6_SOURCE_FILTER_TABLE_SIZE 128
/** Table entry size */
#define ONU_GPE_DS_MC_IPV6_SOURCE_FILTER_TABLE_ENTRY_SIZE 256

/** Table identifier */
#define ONU_GPE_LEARNING_LIMITATION_TABLE_ID ((ONU_GPE_COP_FWD << GPE_TABLE_COP_OFFSET) | 3)
/** HW coprocessor identifier */
#define ONU_GPE_LEARNING_LIMITATION_TABLE_COP_ID ONU_GPE_COP_FWD
/** Table size */
#define ONU_GPE_LEARNING_LIMITATION_TABLE_SIZE 128
/** Table entry size */
#define ONU_GPE_LEARNING_LIMITATION_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_LAN_PORT_TABLE_ID (GPE_TABLE_PE_MIN_ID + 3)
/** HW coprocessor identifier */
#define ONU_GPE_LAN_PORT_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_LAN_PORT_TABLE_SIZE 8
/** Table entry size */
#define ONU_GPE_LAN_PORT_TABLE_ENTRY_SIZE 256

/** Table identifier */
#define ONU_GPE_PCP_DECODING_TABLE_ID (GPE_TABLE_PE_MIN_ID + 5)
/** HW coprocessor identifier */
#define ONU_GPE_PCP_DECODING_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_PCP_DECODING_TABLE_SIZE 32
/** Table entry size */
#define ONU_GPE_PCP_DECODING_TABLE_ENTRY_SIZE 8

/** Table identifier */
#define ONU_GPE_DSCP_DECODING_TABLE_ID (GPE_TABLE_PE_MIN_ID + 6)
/** HW coprocessor identifier */
#define ONU_GPE_DSCP_DECODING_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_DSCP_DECODING_TABLE_SIZE 512
/** Table entry size */
#define ONU_GPE_DSCP_DECODING_TABLE_ENTRY_SIZE 8

/** Table identifier */
#define ONU_GPE_PCP_ENCODING_TABLE_ID (GPE_TABLE_PE_MIN_ID + 7)
/** HW coprocessor identifier */
#define ONU_GPE_PCP_ENCODING_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_PCP_ENCODING_TABLE_SIZE 64
/** Table entry size */
#define ONU_GPE_PCP_ENCODING_TABLE_ENTRY_SIZE 8

/** Table identifier */
#define ONU_GPE_DSCP_ENCODING_TABLE_ID (GPE_TABLE_PE_MIN_ID + 8)
/** HW coprocessor identifier */
#define ONU_GPE_DSCP_ENCODING_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_DSCP_ENCODING_TABLE_SIZE 32
/** Table entry size */
#define ONU_GPE_DSCP_ENCODING_TABLE_ENTRY_SIZE 8

/** Table identifier */
#define ONU_GPE_EXCEPTION_TABLE_ID (GPE_TABLE_PE_MIN_ID + 14)
/** HW coprocessor identifier */
#define ONU_GPE_EXCEPTION_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_EXCEPTION_TABLE_SIZE 8
/** Table entry size */
#define ONU_GPE_EXCEPTION_TABLE_ENTRY_SIZE 64

/** Table identifier */
#define ONU_GPE_REDIRECTION_TABLE_ID (GPE_TABLE_PE_MIN_ID + 9)
/** HW coprocessor identifier */
#define ONU_GPE_REDIRECTION_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_REDIRECTION_TABLE_SIZE 32
/** Table entry size */
#define ONU_GPE_REDIRECTION_TABLE_ENTRY_SIZE 32

/*@ 7.5.1 oracle: pe idx 10 (id 74) is ONU_GPE_VLAN_START_ID_TABLE (ARRAY, 12 entries,
   16-bit entries). 4.5.0 carried an UNDEF slot here — this table is new in 7.5.1,
   handled by gpe_table_vlan_start_id@0x3d404. */
/** Table identifier */
#define ONU_GPE_VLAN_START_ID_TABLE_ID (GPE_TABLE_PE_MIN_ID + 10)
/** HW coprocessor identifier */
#define ONU_GPE_VLAN_START_ID_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_VLAN_START_ID_TABLE_SIZE 12
/** Table entry size */
#define ONU_GPE_VLAN_START_ID_TABLE_ENTRY_SIZE 16

/** Table identifier */
#define ONU_GPE_MAC_FILTER_TABLE_ID ((ONU_GPE_COP_TAG << GPE_TABLE_COP_OFFSET) | 3)
/** HW coprocessor identifier */
#define ONU_GPE_MAC_FILTER_TABLE_COP_ID ONU_GPE_COP_TBL
/** Table size */
#define ONU_GPE_MAC_FILTER_TABLE_SIZE 256
/** Table entry size */
#define ONU_GPE_MAC_FILTER_TABLE_ENTRY_SIZE 64

/** Table identifier */
#define ONU_GPE_ACL_FILTER_TABLE_ID (GPE_TABLE_PE_MIN_ID + 11)
/** HW coprocessor identifier */
#define ONU_GPE_ACL_FILTER_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_ACL_FILTER_TABLE_SIZE 32
/** Table entry size */
#define ONU_GPE_ACL_FILTER_TABLE_ENTRY_SIZE 256

/** Table identifier */
#define ONU_GPE_ACL_FILTER_TABLE_2_ID ((ONU_GPE_COP_FID << GPE_TABLE_COP_OFFSET) | 1)
/** HW coprocessor identifier */
#define ONU_GPE_ACL_FILTER_TABLE_2_COP_ID ONU_GPE_COP_FID
/** Table size */
#define ONU_GPE_ACL_FILTER_TABLE_2_SIZE 32
/** Table entry size */
#define ONU_GPE_ACL_FILTER_TABLE_2_ENTRY_SIZE 256

/*@* 7.5.1 GPE table ids recovered from the ORACLE's own procfs view stubs (#214, 2026-08-13).
    Each oracle stub is 12-16 B and does exactly `addiu $5,$zero,<id>` then tail-`j`s to the
    shared display body; the literal below reproduces that <id> through this header's algebra.

    ⭐ 7.5.1 REPLICATES THE ACL FILTER ONCE PER COP LANE.  The four lanes do NOT share a COP:
    lane0=COP_EXT|5 (0x2d), lane1=COP_TAG|4 (0x14), lane2=COP_TBL|4 (0x1c), lane3=COP_FID|4
    (0x04).  Reading them as four indices inside ONE cop would put every lane but one on the
    wrong table.

    ⚠ ONU_GPE_ACL_FILTER_TABLE_2_ID above evaluates to COP_FID|1 == 1, which COLLIDES with
    ONU_GPE_FID_ASSIGNMENT_TABLE_ID.  MEASURED: that macro has exactly ONE reference in the
    whole tree — its own #define — so the collision is an inert 4.5.0 leftover, not a live
    defect.  7.5.1's FID-lane ACL filter is index 4, which is LANE3 below.  Do not "fix" the
    old macro by repointing it here; it has no users to fix. */
#define ONU_GPE_ACL_FILTER_LANE0_TABLE_ID ((ONU_GPE_COP_EXT << GPE_TABLE_COP_OFFSET) | 5)
#define ONU_GPE_ACL_FILTER_LANE1_TABLE_ID ((ONU_GPE_COP_TAG << GPE_TABLE_COP_OFFSET) | 4)
#define ONU_GPE_ACL_FILTER_LANE2_TABLE_ID ((ONU_GPE_COP_TBL << GPE_TABLE_COP_OFFSET) | 4)
#define ONU_GPE_ACL_FILTER_LANE3_TABLE_ID ((ONU_GPE_COP_FID << GPE_TABLE_COP_OFFSET) | 4)

/** L4 filter — oracle gpe_table_l4filter, id 0x2c. */
#define ONU_GPE_L4_FILTER_TABLE_ID        ((ONU_GPE_COP_EXT << GPE_TABLE_COP_OFFSET) | 4)

/*@* IPv6 reduction hash / table — oracle gpe_table_ipv6reducthash 0x1a, ipv6reduct 0x1b.
    #FAITHFUL-999zzzzu1 (W327 §2.6/§2.7): this pair IS what 7.5.1's gpe_long_fwd_add/_delete/_forward resolve the
    IPv6 group in (word-reversed 128-bit key, probe mode 0xb) before programming SHORT_FWD 9/10; the
    4.5.0 LONG_FWD_* macros that used to sit above were aliases of 33/34 and are deleted. */
#define ONU_GPE_IPV6_REDUCT_HASH_TABLE_ID ((ONU_GPE_COP_TBL << GPE_TABLE_COP_OFFSET) | 2)
#define ONU_GPE_IPV6_REDUCT_TABLE_ID      ((ONU_GPE_COP_TBL << GPE_TABLE_COP_OFFSET) | 3)

/** Table identifier */
#define ONU_GPE_BRIDGE_TABLE_ID (GPE_TABLE_PE_MIN_ID + 12)
/** HW coprocessor identifier */
#define ONU_GPE_BRIDGE_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_BRIDGE_TABLE_SIZE 8
/** Table entry size */
#define ONU_GPE_BRIDGE_TABLE_ENTRY_SIZE 256

/** Table identifier */
#define ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ID (GPE_TABLE_PE_MIN_ID + 15)
/** HW coprocessor identifier */
#define ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_SIZE 8
/** Table entry size */
#define ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ENTRY_SIZE 16

/** Table identifier */
#define ONU_GPE_ETHERTYPE_FILTER_TABLE_ID ((ONU_GPE_COP_FID << GPE_TABLE_COP_OFFSET) | 3)
/** HW coprocessor identifier */
#define ONU_GPE_ETHERTYPE_FILTER_TABLE_COP_ID ONU_GPE_COP_TAG
/** Table size */
#define ONU_GPE_ETHERTYPE_FILTER_TABLE_SIZE 64
/** Table entry size */
#define ONU_GPE_ETHERTYPE_FILTER_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_ENQUEUE_TABLE_ID (GPE_TABLE_PE_MIN_ID + 4)
/** HW coprocessor identifier */
#define ONU_GPE_ENQUEUE_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_ENQUEUE_TABLE_SIZE 8
/** Table entry size */
#define ONU_GPE_ENQUEUE_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_COUNTER_TABLE_ID ((ONU_GPE_COP_MSF << GPE_TABLE_COP_OFFSET) | 3)
/** HW coprocessor identifier */
#define ONU_GPE_COUNTER_TABLE_COP_ID ONU_GPE_COP_TAG
/** Table size */
#define ONU_GPE_COUNTER_TABLE_SIZE 704
/** Table entry size */
#define ONU_GPE_COUNTER_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_STATUS_TABLE_ID (GPE_TABLE_PE_MIN_ID + 13)
/** HW coprocessor identifier */
#define ONU_GPE_STATUS_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_STATUS_TABLE_SIZE 25
/** Table entry size */
#define ONU_GPE_STATUS_TABLE_ENTRY_SIZE 32

/** Table identifier */
#define ONU_GPE_CONSTANTS_TABLE_ID (GPE_TABLE_PE_MIN_ID + 0)
/** HW coprocessor identifier */
#define ONU_GPE_CONSTANTS_TABLE_COP_ID ONU_GPE_COP_NONE
/** Table size */
#define ONU_GPE_CONSTANTS_TABLE_SIZE 51
/** Table entry size */
#define ONU_GPE_CONSTANTS_TABLE_ENTRY_SIZE 32

#ifndef SWIG
static inline uint32_t a2x_table_id(uint32_t table_id)
{
	switch (table_id) {
		default:
			return table_id;
	}
}
#endif

/** @} */

/** @} */

#endif
