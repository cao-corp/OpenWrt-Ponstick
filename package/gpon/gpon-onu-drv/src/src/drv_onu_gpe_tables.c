/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_gpe.c
   This is the Packet Engine program file, used for Lantiq's FALCON GPON Modem
   driver.
*/

#if (defined (LINUX) && !defined(ONU_SIMULATION) && defined(__KERNEL__))
#  include <linux/kernel.h>
#  include <linux/uaccess.h>
#endif

#include "drv_onu_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_resource_gpe.h"
#include "drv_onu_register.h"
#include "drv_onu_timer.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_gpearb.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_tables_interface.h"
#include "drv_onu_abi751.h"	/*@ #71: prototypes for the gpe_vlan_segment_ family and
				   gpe_meter_block_create, used in gpe_sce_pe_init.
				   ⚠ #B9-INCLUDE(999zzzzf5): this comment used to read
				   "gpe_vlan_segment_" followed immediately by a star and a
				   slash, which CLOSED THE COMMENT and left the rest as stray
				   tokens after the #include. Do not reintroduce a star-slash
				   pair inside a comment, not even inside a wildcard. */
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_ll_sce.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_tmu.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_tse_config.h"
#include "drv_onu_tse.h"
#include "drv_onu_ethertypes.h"

#include "drv_onu_register.h"

extern onu_lock_t mailbox_lock;
extern tse_interface_t tse_interface[ONU_GPE_COP_LABEL_MAX];
/*@ #FAITHFUL-FIX(999zzzze8): this said ONU_GPE_NUMBER_OF_COP*ONU_GPE_COP_LABEL_MAX =
   8*64 = 512 entries, while drv_onu_ll_cop.c:44 DEFINES 256
   (ONU_GPE_ALL_COP_LABEL_MAX) and drv_onu_gpe.c declares 256. A mismatched extern array
   bound is not diagnosable across translation units without LTO, so nothing caught it.
   Harmless in practice TODAY only because both loops here and in drv_onu_gpe.c bound on
   IF_LABEL_MAX (19), not on the declared extent -- but a `sizeof` or a full-extent walk
   in this TU would have read 10,240 bytes past the object. Made to agree. */
extern labelmapping_t labelmapping[ONU_GPE_ALL_COP_LABEL_MAX];

extern uint8_t timestamp_now;
static uint16_t prescale = 0;
extern uint8_t raw_mode;

/** Maximum ID for HW table */
/*@ #FAITHFUL-AUDIT (2026-07-18, wf_7be6e93c completeness verifier + objdump-verified):
   the 4.5.0 macros below (+ patch 300's partial 7.5.1 COP renumber) expanded to
   {0x00,0x0b,0x23,0x13,0x0d,0x2b} — 6/6 WRONG vs the oracle. gpe_table_entry_set gates
   every write on `table_id > gpe_hw_table_id_max[cop_id]`, so the FID/MSF/EXT-VLAN COP
   writes omcid issues to BUILD the L2 datapath were silently rejected
   (GPE_STATUS_VALUE_RANGE_ERR) -> "omcid loads MIB but builds nothing / no RX". Hardcode
   the oracle geometry: mod_onu.ko `gpe_hw_table_id_max` @.rodata 0x1b8a8 = 6x u32 BE
   {06,0c,15,1d,24,2e}. Positional (cop_id 0-5), matches oracle order. */
uint32_t gpe_hw_table_id_max[ONU_GPE_NUMBER_OF_COPWMC] = {
		0x06, /* cop0 FID  (was 0x00 -> ALL FID tables rejected) */
		0x0c, /* cop1 FWD / learning-limitation */
		0x15, /* cop2 TAG / counter */
		0x1d, /* cop3 MAC-filter */
		0x24, /* cop4 MSF (US_GEM_PORT / counter / long-fwd-hash) */
		0x2e  /* cop5 EXT (extended-VLAN-treatment) */
};

#define ONU_COP_BUGFIX
#define ONU_COP_FLIP_DUMPS

#define UNUSED_PARAM_DEV (void)p_dev
#define UNUSED_PARAM (void)param

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_GPE_INTERNAL
   @{
*/

/** Convert hardware coprocessor status to error code

   \param[in] st    Hardware coprocessor status
   \param[in] entry Table entry which will contain COP status as a result
*/
static INLINE enum onu_errorcode
cop_to_onu_errorcode(enum cop_errorcode st,
		     struct gpe_table_entry *entry)
{
	entry->result = st;

	/*@ 🔴 #FAITHFUL 999zzzo — THE 7.5.1 MAPPER IS GENERIC, NOT A CASE LIST, AND THE
	   4.5.0 `default: return ONU_STATUS_OK` WAS REPORTING FAILURES AS SUCCESS.
	   Eight inlined copies in the oracle (first at mod_onu.ko .text+0x2c7e8) all
	   compute exactly this, delay slots included:
	       2c7e8  addiu $3,$zero,-0x9     ; ~COP_STATUS_SUCCESS, printed signed
	       2c7ec  and   $3,$4,$3
	       2c7f0  beqz  $3,<ret>
	       2c7f4  move  $2,$zero          ; DELAY SLOT: the success return
	       2c7f8  addiu $2,$zero,-0xfa0   ; -4000
	       2c7fc  j     <ret>
	       2c800  subu  $2,$2,$4          ; DELAY SLOT: -4000 - st
	   i.e. only st == 0 and st == COP_STATUS_SUCCESS(8) are success, and EVERY
	   other status becomes its own code. Our ten `case` arms happen to enumerate
	   -(4000 + st) for st in {1..7,16,32,64} — the same function over a subset —
	   but everything outside that subset fell through to OK, including:
	     · st = 128, whose oracle code -4128 is the GPE_STATUS_COP_ENTRY_NOT_FOUND
	       sentinel that 14 sites in this driver BRANCH ON;
	     · bit COMBINATIONS such as 16|32 (-4048) and 16|64 (-4080);
	     · st = 256, the alignment status added beside this change.
	   ⛔ Do NOT re-narrow this to a switch. The enumerators above stay — userland
	   reads them by name — they are simply no longer the mechanism.
	   ⚠ Cast to int before negating: `st` is an enum and an unsigned promotion
	   would turn the subtraction into a huge positive. Same class as the
	   `(uint64_t)(2*x + y)` truncation defect.
	   ⚠ NOT PORTED DELIBERATELY: the oracle's copy at .text+0x2c7d8 guards the
	   `entry->result` store with `beqz $16` (a NULL check). That belongs to the
	   context of the copy inlined into gpe_gem_port_counters_dump; all SEVEN of
	   our call sites pass either `&entry` (a local) or the dispatcher's `param`,
	   so a NULL guard here would be dead code imported from another function's
	   situation. */
	if ((st & ~COP_STATUS_SUCCESS) == 0)
		return ONU_STATUS_OK;

	return (enum onu_errorcode)(-4000 - (int)st);
}

/** Convert SCE status to error code

   \param[in] st SCE status
*/
static INLINE enum onu_errorcode sce_to_onu_errorcode(int st)
{
	switch (st) {
	case PE_STATUS_OK:
		return ONU_STATUS_OK;

		break;

	default:
		return (enum onu_errorcode) - (5000 + (int) st);

		break;
	}
}

static enum onu_errorcode sce_pe_table_init(struct onu_control *ctrl,
					    const uint32_t table_id)
{
	struct sce_fw_pe_message msg;
	uint32_t idx, pe_idx;
	uint32_t table_size;
	enum pe_errorcode ret;

	memset(msg.message, 0, sizeof(msg.message));

	if (pe_tbl_cfg[table_id].type == ONU_GPE_COP_UNDEF ||
	    pe_tbl_cfg[table_id].type == ONU_GPE_COP_STRUCT)
		return ONU_STATUS_OK;

	msg.table_id = table_id;
	msg.entry_width = pe_tbl_cfg[table_id].entry_width / 32;
	table_size = pe_tbl_cfg[table_id].size;

	if (msg.entry_width == 0)
		msg.entry_width = 1;

	switch (pe_tbl_cfg[table_id].type) {
	case ONU_GPE_COP_BITVECT:
	case ONU_GPE_COP_ARRAY:
	case ONU_GPE_COP_VARRAY:
		msg.message[0] = 0;
		break;

	case ONU_GPE_COP_LIST:
		msg.message[0] = (1 << 30);
		break;

	case ONU_GPE_COP_LLIST:
	case ONU_GPE_COP_HASH:
	case ONU_GPE_COP_UNDEF:
		/* not handled; return error */
		return GPE_STATUS_NO_SUPPORT;
	};

	for (idx = 0; idx < table_size; idx++) {
		msg.table_idx = idx;

		for (pe_idx = 0; pe_idx < ctrl->num_pe; pe_idx++) {
			if (!is_pe_table_supported(pe_idx,
					&(ctrl->pe_fw[pe_idx]), table_id))
				continue;

			msg.pe_index = pe_idx;
			ret = sce_fw_pe_message_send(&msg);
			if (ret != 0)
				return ONU_STATUS_FW_TABLES_INIT_ERR;
		}
	}

	return 0;
}

STATIC enum cop_errorcode cop_list_handle(struct gpe_table_entry *param,
		struct gpe_table_entry *entry,
		struct onu_control *ctrl,
		uint32_t cmd)
{
	uint32_t bitpos, wordpos, slot, nil, nwords;
	uint32_t *ptmp, *pTableTmp;
	enum cop_errorcode cop_ret;
	struct gpe_table_entry table;
	uint32_t list_ctrl;
	bool end_of_loop = false;
	bool end_of_list = false;

	/*@ #FAITHFUL-999zzzzs9 (W324 section 2.1): ORACLE anon@0x32d58 tests the INDEX before the table id --
	   `srl $4,$3,0x5; sltiu $5,$4,0x10; beqz $5' @0x32d94-0x32d9c with `addiu $2,$zero,1' in the
	   delay slot: an entry index >= 512 (past the 16-word bitmap row) returns literal 1, silently. */
	if ((param->index >> ONU_GPE_LIST_NIL_SHIFTFACTOR) >= 16)
		return COP_STATUS_INVALID_INDEX;

	/* get NIL bit position in the corresponding word */
	bitpos = param->index % ONU_GPE_LIST_NIL_WORDSIZE;
	/* get corresponding word for actual index */
	wordpos = param->index >> ONU_GPE_LIST_NIL_SHIFTFACTOR;

	/*@ #FAITHFUL-999zzzzs9 (W324 sections 2.3, 2.6) -- THE ORACLE'S ACCEPT LIST, AND WHY OURS PRINTED
	   "COP LIST error (table id 34 ...)" TWELVE TIMES ON FIBRE (wake_logs/bootlog_nand_09.15.txt).
	   7.5.1 dispatches `id - 3' through a 43-word jump table at .rodata+0x1a3c0 (`sltiu $8,$5,0x2b'
	   @0x32dfc) and accepts EIGHT ids, each with its own row of the NIL bitmap (`$23' = slot):
	       34 -> 0   19 -> 1   3 -> 2   18 -> 3   45 -> 4   20 -> 5   28 -> 6   4 -> 7
	   Table 34 is cop_tbl_cfg's "ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE" (type LIST, 512 rows of 128
	   bits, key 64): 7.5.1 MERGED the 4.5.0 IPv4/IPv6 source-filter tables into it, and omcid deletes
	   its rows through gpe_table_entry_delete (no constant-id caller inside mod_onu, W324 section 7).
	   Our switch still carried the two 4.5.0 ids (parked at 7 and 13, both UNDEF in cop_tbl_cfg --
	   dead arms) and knew neither 34 nor the four ACL lanes nor the VLAN table. Every id the oracle
	   rejects we reject with the same print and the same literal 1 (@0x32e2c-0x32e50).
	   The VALID/END control word is the LAST word of the entry, data[entry_width/32 - 1], bits
	   [31:30] (`lw $2,0($20)' @0x32ecc, `srl $2,$2,0x1e' @0x32ed4, $20 = &scratch + (nwords+3)*4) --
	   one rule for every table, so it is computed from cop_tbl_cfg instead of per-id constants.
	   ⚠ id 19 (MAC_FILTER) is type LLIST in cop_tbl_cfg, so the dispatcher never routes it here --
	   slot 1 is dead in 7.5.1 as well; kept so the bitmap rows line up with the oracle's. */
	switch (param->id) {
	case ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE_ID:	slot = 0; break;	/* 34 */
	case ONU_GPE_MAC_FILTER_TABLE_ID:		slot = 1; break;	/* 19 */
	case ONU_GPE_ETHERTYPE_FILTER_TABLE_ID:		slot = 2; break;	/* 3 */
	case ONU_GPE_VLAN_TABLE_ID:			slot = 3; break;	/* 18 */
	case ONU_GPE_ACL_FILTER_LANE0_TABLE_ID:		slot = 4; break;	/* 45 */
	case ONU_GPE_ACL_FILTER_LANE1_TABLE_ID:		slot = 5; break;	/* 20 */
	case ONU_GPE_ACL_FILTER_LANE2_TABLE_ID:		slot = 6; break;	/* 28 */
	case ONU_GPE_ACL_FILTER_LANE3_TABLE_ID:		slot = 7; break;	/* 4 */
	default:
		ONU_DEBUG_ERR("COP LIST error "
			      "(table id %d, "
			      "instance %d, "
			      "cmd 0x%08x\n",
			      param->id,
			      param->instance,
			      cmd);

		return COP_STATUS_INVALID_INDEX;		/*@ literal 1 @0x32e50 */
	}
	nwords = cop_tbl_cfg[param->id].entry_width >> 5;
	pTableTmp = &(table.data.message.data[nwords - 1]);
	ptmp = &(ctrl->cop_list_info[slot][wordpos]);

	/* get the corresponding NIL bit position */
	nil = (ctrl->cop_list_info[slot][wordpos] >> bitpos) & 0x1;

	if(cmd == ONU_GPE_COP_ADD) {
		/* sequence for protection of subsequent list */
		table.id = param->id;
		table.index = param->index;

		while(!end_of_loop &&
			table.index < cop_tbl_cfg[param->id].size) {
			cop_ret = (enum cop_errorcode)gpe_table_entry_intresp(ctrl, &table, ONU_GPE_COP_READ);

#ifdef ONU_COP_DEBUG_LL
			ONU_DEBUG_MSG("index: %d, table: 0x%08x", table.index, *pTableTmp);
#endif
			/* get VALID and END ctrl bits from command response
			 * VALID = 31....1
			 * END = 30 ....0
			 * */
			if(cop_ret)
				return cop_ret;

			list_ctrl = ((*pTableTmp) >> 30) & 0x3;

			if(end_of_list) {
				end_of_loop = true;
				if(list_ctrl == 2 || list_ctrl == 3)
					return COP_STATUS_OUT_OF_MEMORY;
			}
#ifdef ONU_COP_DEBUG_LL
			ONU_DEBUG_MSG("valid: %d, end %d", (list_ctrl&0x2) >> 1, list_ctrl&0x1);
#endif
			switch(list_ctrl) {
				case 0:/*  not VALID, no END -> empty entry or empty list */
					end_of_loop = true;
					break;
				case 1: /* not VALID, END bit set -> ignore */
					table.index++;
					break;
				case 2: /* VALID, no END -> get next entry */
					table.index++;
					break;
				case 3: /* VALID, END -> end of list found */
					table.index++;
					end_of_list = true;
					break;
			}
		}

		/*@ #FAITHFUL-999zzzzs9 (W324 section 3.2): with the NIL bit SET and a table narrower than four
		   words, the oracle requires the REQUEST index to be a multiple of 4/nwords --
		   `divu 4,nwords' @0x32f68, `divu index,quot' @0x32f70, `bnez $6' @0x32f78 -- and
		   returns literal 0x100 otherwise. Table 34 has four words, so it skips the check. */
		if (nil && nwords < 4 && (entry->index % (4 / nwords)) != 0)
			return COP_STATUS_LIST_INDEX_ALIGN;

		/*@ #FAITHFUL-999zzzzu7 (W324 §3.2 @0x32f80, W348 §3.6 A3): the NIL bit goes into
		   request word3 (desc+0x0c) right before cop_add -- `swl/swr $3,0xc/0xf($21)' --
		   and cop_add reads it there. After the alignment test, as in the oracle, so a
		   rejected ADD leaves word3 alone. */
		entry->nil = nil;
		cop_ret = cop_table_entry_add(entry,
				cop_tbl_cfg[param->id].key_len);
	}
	else /* ONU_GPE_COP_DELETE */
		cop_ret = cop_table_entry_delete(entry,
				cop_tbl_cfg[param->id].key_len);

	if(cop_ret == COP_STATUS_SUCCESS) {
		/*@ #FAITHFUL-999zzzzu7 (W324 §4.1 @0x32fb0/@0x32fc0, W348 §3.6 A3, W353 row 3.c):
		   the new bit is request word3 AS THE COP WROTE IT (cop_add/cop_delete store reply
		   bit 11 there), and request->result is cleared. Ours read the bit out of ->result,
		   where cop_add parked it. */
		nil = entry->nil;
		entry->result = 0;

		/* update the NIL bit data structure */
		*ptmp &= ~(1 << bitpos);
		*ptmp |= (nil << bitpos);
	}

	return cop_ret;
}

/** Hardware Programming Details:

	All tables that are not microcode supported and operate on
	HASH maintained tables need to mimic hardware coprocessor microcode via
	software access.

	Required procedure for ADD:
	1.) first part of table holds the key (see excel)
	2.) key length can be delivered from global struct sce_table_cfg
	3.) read from hash table with key (use SEARCHR command with key)
	4.) If hash entry exists, extract start pointer from response
	5.) then perform add command with idx=startpointer (key, data),
		this will append the new entry to the end of list which starts
		at startpointer
	6.) If hash not exists, get a new element by reading AUX field from
		TABLE0 (config space shows the beginning of free list)
	7.) then idx=auxpointer and perform an add (on the table)
	8.) create hash entry for first element (hash did not exist until now),
		by issuing add command to hash table with key and data for hash
		table (data= has table entry)

	For more detailed information see microcode documentation !
*/
/*@ #FAITHFUL-PORT(999zzzzy6) (W417 §4.1/§5, W421 §1 C5/C10, §2 D1): GLOBAL, not STATIC. The software hash+list
   INSERT (anon@0x35208) and UNLINK (anon@0x359e4 with a2 != 0xb) each have TWO oracle callers: gpe_fid_add @0x356ac /
   gpe_fid_delete @0x35e50 (pair 2/1) and the IPv6-reduction use body anon@0x360e0 @0x36244 / unuse body anon@0x37540
   @0x375fc (pair 26/27). general_add and general_delete are our ports; until 999zzzzy6 only the FID pair reached them,
   while the (26,27) pair went through drv_onu_gpe.c's sub359e4_insert (a raw list ADD with no key, a hash keyed on the
   un-reversed group) and sub359e4_delete (a raw list DELETE at the matched row, no hash unlink). Prototypes in
   drv_onu_abi751.h. `in->data' carries the key; `in->index' is published by the add (its two write-backs) and ignored
   by the delete, exactly as the oracle's bodies treat a1+0x8. */
enum onu_errorcode general_add(struct onu_device *p_dev,
				      struct gpe_table_entry *in,
				      uint32_t hash_id,
				      uint32_t table_id)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	uint16_t hash_found;
	uint32_t tbl_pointer, base_pointer, entry_width, tbl_index;
#ifdef ONU_COP_BUGFIX
#endif
	enum onu_errorcode ret;
	enum cop_errorcode cop_ret;

	/* search if HASH exists already */
	entry.id = hash_id;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	/*@ #FAITHFUL-PORT (oracle general_add @0x352d8-0x352e0 two-stage guard):
	 * GPE_STATUS_COP_ENTRY_NOT_FOUND (-4128) is the "hash-not-present,
	 * proceed-to-allocate" SENTINEL that TABLE_GET/gpe_table_entry_intresp
	 * (FN_309d4 @0x30b00) returns WITH entry.result=0 on an empty HASH search.
	 * The oracle EXCEPTS -4128 from the error bail (beqz ret / bne ret,-0x1020)
	 * so the entry.result!=COP_STATUS_SUCCESS test below (@0x352f0 bne result,8)
	 * routes to the allocate path; only OTHER nonzero rets propagate verbatim.
	 * The 4.5.0 scaffold's bare `if (ret) return ret` bailed on the sentinel =>
	 * gpe_fid_add -4128 => gpe_sce_pe_init -101 => gpei fails (boot_20260723_102324;
	 * GENADD-DBG empty proved the free-list read was never reached). intresp:1421
	 * already returns -4128+result=0 faithfully; the divergence is HERE. .ko-verified.
	 * NB: general_delete has the same bare bail (~line 1809) — delete-not-found
	 * semantics differ, so that is deferred to the #76 sibling sweep (own oracle check). */
	if (ret && ret != GPE_STATUS_COP_ENTRY_NOT_FOUND)
		return ret;

	if (entry.result == COP_STATUS_SUCCESS) {
		/* if HASH is found, extract start index */
		tbl_index = (entry.data.message.data[0] >> ONU_GPE_COP_NEXT_POS)
							& ONU_GPE_COP_NEXT_MSK;
		hash_found = 1;

		/*@ search for table entry -- #FAITHFUL-PORT(999zzzzy6) (W421 §1 C10): ON THIS ARM ONLY. The
		   oracle's list GET @0x35370 sits on the hash-FOUND path; its hash-MISS path goes from the
		   free-list cop_read straight to cop_add (@0x353b4 -> @0x35450) with no search at all. Ours
		   searched after the if/else, i.e. on both arms: an extra COP GET on every fresh FID and
		   IPv6-reduction insert, and a stale key match at the free-list head returned OK without
		   adding the row or its hash link. */
		entry.id = table_id;
		entry.index = tbl_index;
		memcpy( &(entry.data.message.data[0]),
			&(in->data.message.data[0]),
			sizeof(entry.data.message));

		ret = TABLE_GET(ctrl, &entry);

		/*@ #FAITHFUL (W42 §8.1a, oracle general_add @0x35378-0x35384): the row index is
		   the ONLY thing the oracle writes back into its `in'. This one is placed BEFORE
		   the bail on purpose -- the oracle's write-back executes ahead of its own
		   -4128 test at 0x3547c, so it lands even on the sentinel path. That is also
		   what makes the ALREADY-EXISTS case report the right FID. */
		in->index = entry.index;

		if (ret && ret != GPE_STATUS_COP_ENTRY_NOT_FOUND)
			return ret;

		if (entry.result == COP_STATUS_SUCCESS)
			return ONU_STATUS_OK;	/*@ table entry found, entry exists already (@0x35498) */
	} else {
		/* HASH not found */
		/* read from address config space */
		entry.id = 0;
		entry.instance = GPE_TABLE_COP(table_id);

		/*@ #FAITHFUL-PORT(999zzzzy6) (W42 §8.3 item 2, W421 §1 C10): NO switch on hash_id. The
		   oracle stores `$19' (hash_id) and never compares it (`sw $19,0x10($sp)' @0x352a0/0x35524
		   only), so the free-list read below is the same for every table. Ours had a switch whose
		   default was ERR "cop: unknown hash id" (0 hits in the oracle's strings) and -1 -- inert while
		   gpe_fid_add was the only caller, and a -1 on EVERY fresh (26,27) insert once 999zzzzy6 routed
		   the IPv6-reduction create here.
		   #FAITHFUL-PORT (oracle general_add @0x35398 sll $3,$3,2 + @0x353a4
		   ori $3,$3,2 => entry.index = (table_id & 7) * 4 + 2): the free-list-head
		   register is word 2 (AUX) of the ASSIGNMENT table's OWN descriptor,
		   COMPUTED from table_id — NOT the hard-coded COPLINK_COP_TABLE22 (idx 10)
		   the 4.5.0 scaffold used (idx 10 is a DIFFERENT local table's AUX and never
		   matches the slot cop_table_init arms). FID table_id=1 -> 6 (== the armed
		   COPLINK_COP_TABLE12); IPV6-reduction table_id=27 -> 0xe. When wrong, cop_read
		   fails COP_ENTRY_NOT_FOUND => gpe_fid_add -4128 => gpe_sce_pe_init -101 =>
		   gpei fails => datapath never builds (boot_20260722_233829). Oracle disasm
		   .ko-verified 2026-07-23; instance stays GPE_TABLE_COP(table_id)=table_id>>3
		   (oracle clamps >=0x40 to 0xff, moot here as both table_ids, 1 and 27, are < 0x40). */
		entry.index = (table_id & 0x7) * 4 + 2;

		cop_ret = cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);

		/* get AUX field from corresponding table and calculate
		   new index */
		if (cop_ret == COP_STATUS_SUCCESS) {
			/*@ #FAITHFUL (W42 §7.2, oracle general_add @0x353c4-0x353d0):
			   an EMPTY COP LLIST has bit 31 (VALID) clear, and stock tests it
			   BEFORE the arithmetic -- `lw $2,0x20($sp)' / `bgez $2,0x35574'
			   with the AUX mask in the delay slot, returning -0xfa3 = -4003.
			   Without this guard the pointer bits are meaningless, we derive a
			   garbage row index, and then cop_add into a row we DO NOT OWN and
			   report success. Both the code and the side effect diverged. */
			if (!(entry.data.message.data[0] &
			      (1u << ONU_GPE_COP_VALID_POS)))
				return GPE_STATUS_COP_OUT_OF_MEMORY;

			tbl_pointer = entry.data.message.data[0] &
							   COP_TABLE12_AUX_MASK;
			base_pointer = cop_tbl_cfg[table_id].base;
			entry_width = cop_tbl_cfg[table_id].entry_width / 32;

			/* points to beginning of a new list */
			tbl_index = (tbl_pointer-base_pointer) / entry_width;
		} else {
			return cop_to_onu_errorcode(cop_ret, &entry);
		}

		hash_found = 0;
	}

	/*@ table entry not found: add it -- oracle 4g intcmd ADD nil 0 @0x355ec on the hash-found arm, 5f
	   cop_add (anon@0x31378) nil 1 @0x35450 on the hash-miss arm (#FAITHFUL-PORT(999zzzzy6)). */
	/* add FID ASSIGNMENT table entry */
	entry.id = table_id;
	entry.index = tbl_index;
	memcpy( &(entry.data.message.data[0]),
		&(in->data.message.data[0]),
		sizeof(entry.data.message));

	if(is_falcon_chip_a1x() || hash_found) {
		/*@ #FAITHFUL-999zzzzu7 (W42 §4 step 4g @0x355f0, W348 §3.6 A7): entry.nil =
		   0 before this add. The local was never initialised, and cop_add now reads
		   +0x0c as its NIL selector. */
		entry.nil = 0;
		ret = gpe_table_entry_add(p_dev, &entry);
	}
	else { /* GPONC-178 */
		ret = gpe_table_entry_nil_add(p_dev, &entry, 1);
	}

	if (ret || entry.result != COP_STATUS_SUCCESS)
		return ret;

	/*@ #FAITHFUL (W42 §8.1a, oracle @0x354b8-0x354c4): write-back 2, after a
	   successful add and BEFORE the hash-link step -- the oracle's order is
	   0x354b0 -> 0x354b8 (write-back) -> 0x354c0 (bnez hash_found). */
	in->index = entry.index;

	if (!hash_found) {
		/* HASH was not found, also HASH needs to be created */

		/* add FID HASH entry */
		entry.id = hash_id;
		entry.index = 0;
		memcpy( &(entry.data.message.data[0]),
			&(in->data.message.data[0]),
			sizeof(entry.data.message));

		entry.hashdata.message.data[0] =
		   (ONU_GPE_COP_VALID_MSK << ONU_GPE_COP_VALID_POS) |
			((tbl_index & ONU_GPE_COP_NEXT_MSK) <<
						ONU_GPE_COP_NEXT_POS);
		/*@ #FAITHFUL-999zzzzu7 (W42 §4 step 8, W348 §3.6 A7): the hash-link add is
		   NIL 0 -- and entry.nil now holds the previous add's reply bit, written
		   back by the dispatcher. */
		entry.nil = 0;
		ret = gpe_table_entry_add(p_dev, &entry);

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;
	}

	return ONU_STATUS_OK;
}

/** Hardware Programming Details:

	All tables that are not microcode supported and operate on
	HASH maintained tables need to mimic hardware coprocessor microcode via
	software access.

    Required procedure for DELETE:
    1.) fetch bucket pointer (index) from hash table with key
    2.) check existence, otherwise exit
    3.) make search, if entry exists, store index
    4.) get next field (address)
    5.) delete entry
	6.) check end field at stored index

	For more detailed information see microcode documentation !
*/
/*@ #FAITHFUL D-wave8e: `rb_expect` carries the oracle's READ-BACK consistency check down to the
   point where the entry has actually been read. NULL means "no check", which is what every caller
   but gpe_long_fwd_delete passes -- the oracle performs this comparison ONLY in that function
   (@0x38d5c), not in the shared delete path, so making it unconditional would reject requests
   stock accepts. */
/*@ #FAITHFUL-PORT(999zzzzy6): GLOBAL, not STATIC -- see the note above general_add. The second oracle caller of
   this arm is anon@0x37540 @0x375fc = drv_onu_gpe.c ipv6_reduction_unuse_entry, which passes rb_expect NULL. */
enum onu_errorcode general_delete(struct onu_device *p_dev,
					 struct gpe_table_entry *in,
					 uint32_t hash_id,
					 uint32_t table_id,
					 const uint32_t *rb_expect)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t tbl_idx;
	uint32_t hash_idx;
	uint32_t delete_idx;
	uint32_t next_idx;
	uint32_t next_addr;
	uint32_t end;
	uint32_t pos;

	uint32_t prev_idx;
	uint32_t prev_next_idx;
	uint32_t prev_next_addr;
	uint32_t prev_corr_idx;
	uint32_t prev_corr_flag;
	uint32_t delete_fields;

	/* 1.) fetch bucket pointer (index) from hash table with key */
	entry.id = hash_id;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	/* 2.) check existence, otherwise exit */
	/*@ #FAITHFUL-999zzzzt5 (W325 S-§3): ORACLE anon@0x359e4 leaves both existence checks through `addiu
	   $18,$zero,-0x1020' @0x35ae0 (reached from @0x35ad4 here and @0x35b98 below) -- the COP
	   entry-not-found sentinel, not -1. Live for every ARRAY/VARRAY table_id; for the LLIST/HASH
	   ids the FID delete passes, intresp cannot return 0 with result != 8, so the arm is dead
	   there. */
	if (entry.result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;		/*@ -0x1020 @0x35ae0 */

	hash_idx = entry.index;
	/* extract start index */
	tbl_idx = (entry.data.message.data[0] >> ONU_GPE_COP_NEXT_POS) &
							   ONU_GPE_COP_NEXT_MSK;

	/* 3.) search read the entry which shall be deleted */
	entry.id = table_id;
	entry.index = tbl_idx;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);

	if (ret) {
		/*@ #FAITHFUL-PORT(999zzzzy6) (W417 §4.1, W421 §1 C4): anon@0x359e4 prints this on search #2's
		   failure on BOTH its arms (`onu_debug_print(0, $LC279)' @0x35b84) -- level 0, silent at ERR. */
		ONU_DEBUG_MSG("Error occoured: %d", ret);
		return ret;
	}

	/* check existence, otherwise exit */
	if (entry.result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;		/*@ #FAITHFUL-999zzzzt5: @0x35b98 -> @0x35ae0, -0x1020 */

	/* save delete index */
	delete_idx = entry.index;

	/* 4.) get next field (address) and end field */
	/* do low level read to obtain the next address field */
	entry.id = table_id;
	entry.index = delete_idx;

	ret = TABLE_READ(ctrl, &entry);
	/* entry must exist, therefore no check here */

	/*@ #FAITHFUL D-wave8e: the oracle's READ-BACK consistency check, ORACLE
	   gpe_long_fwd_delete @0x38d40-0x38d9c, decoded instruction by instruction:

	     38d40  jal gpe_table_entry_intresp   ; $5 = &entry, $6 = 3 (READ) in the DELAY SLOT
	     38d48  bnez $2, ...                  ; propagate a read failure
	     38d4c  lw   $3, 0x30($sp)            ; (delay slot) entry base is sp+0x18, so this is
	                                          ;   entry + 0x18 = data.message.data[2]
	     38d50  lwl  $2, 0x1c($16)            \  UNALIGNED 32-bit load of the WIRE payload at
	     38d54  lwr  $2, 0x1f($16)            /  param_in + 0x1c = data.message.data[3]
	     38d58  ext  $3, $3, 0x15, 0x1        ; bit 21 of data[2]
	     38d5c  bne  $3, $2, 0x38d9c          ; mismatch -> 0x38d9c
	     38d9c  addiu $2, $zero, -0xbc4       ; = -3012, GPE_STATUS_CONFIG_MISMATCH

	   ⛔ THE COMPARISON IS `bit == field`, NOT `bit == !!field`. `$3` is a single extracted
	   bit (0 or 1) and `$2` is the RAW wire u32 -- so a wire value of 2 does NOT match a set
	   bit. Normalising either side with `!!` changes behaviour and is the one way to get this
	   wrong while looking correct. */
	if (rb_expect &&
	    ((entry.data.message.data[2] >> 21) & 1u) != *rb_expect)
		return GPE_STATUS_CONFIG_MISMATCH;	/*@ -3012, oracle @0x38d9c */

	pos = (cop_tbl_cfg[table_id].entry_width / 32) - 1;
	next_addr = (entry.data.message.data[pos] >>
				ONU_GPE_COP_NEXT_POS) & ONU_GPE_COP_NEXT_MSK;
	end 	  = (entry.data.message.data[pos] >>
				ONU_GPE_COP_END_POS) & ONU_GPE_COP_END_MSK;

#ifdef ONU_COP_BUGFIX
	delete_fields = entry.data.message.data[pos];
#endif

	/*@ #FAITHFUL-999zzzzt3 (W325 salvage wave, gpe_fid_delete): ORACLE anon@0x359e4 (the shared delete
	   body) issues ONE COP READ of the assignment table's own descriptor word before the
	   delete command -- `andi $3,$17,0x7; sll $3,$3,2; ori $3,$3,2' = index (table_id & 7)
	   * 4 + 2 (@0x35bd8/0x35bf0/0x35bfc), instance = table_id >> 3 or 0xff when table_id
	   >= 0x40 (`sltiu; srl; addiu 0xff; movn' @0x35bdc-0x35bf8), id 0 (@0x35c10, delay
	   slot), `jal cop_read' @0x35c0c. Its rc is never tested and every field it fills is
	   overwritten at 0x35c14-0x35c68 -- the only effect is the COP transaction itself, the
	   same free-list-head probe our general_add already carries (@0x35390-0x353b4). We
	   skipped it, so our COP traffic around every FID/VLAN-FID delete differed from stock. */
	entry.id = 0;
	entry.instance = (table_id < 0x40) ? GPE_TABLE_COP(table_id) : 0xff;
	entry.index = (table_id & 0x7) * 4 + 2;
	(void)cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);	/*@ @0x35c0c, rc discarded */

	/* 5.) delete table entry */
	entry.id = table_id;
	entry.index = tbl_idx;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	if(is_falcon_chip_a1x()) { /* GPONC-81, GPONC-189 */
		if (hash_id == ONU_GPE_FID_HASH_TABLE_ID &&
			table_id == ONU_GPE_FID_ASSIGNMENT_TABLE_ID) {
			ONU_DEBUG_MSG("cop: using bugfix for errata no10");

			entry.index = tbl_idx;
			ret = gpe_table_entry_do(p_dev, &entry, IF_FID_GET_PREVIOUS);
			if (ret)
				return ret;

			prev_next_addr = (entry.data.message.data[pos] >>
					 ONU_GPE_COP_NEXT_POS) & ONU_GPE_COP_NEXT_MSK;
			prev_next_idx = (prev_next_addr - cop_tbl_cfg[table_id].base) /
					(cop_tbl_cfg[table_id].entry_width / 32);

			prev_corr_flag = 0;
			prev_idx = entry.index;
			prev_corr_idx = prev_idx;

			if (tbl_idx != delete_idx) {

				if ((prev_next_idx != delete_idx) &&
							(prev_idx != tbl_idx)) {
					prev_corr_flag = 1;
					prev_corr_idx = prev_idx + 1;
				}

				if ((prev_next_idx == delete_idx) &&
							(prev_idx == tbl_idx)) {
					prev_corr_flag = 1;
					prev_corr_idx = prev_idx;
				}

				if ((prev_next_idx != delete_idx) ||
							(prev_corr_flag == 1)) {
					prev_corr_flag = 1; /* if not set */

					entry.index = prev_corr_idx;
					ret = TABLE_READ(ctrl, &entry);
					if (ret)
						return ret;

					prev_next_addr =
						(entry.data.message.data[pos] >>
							ONU_GPE_COP_NEXT_POS) &
								   ONU_GPE_COP_NEXT_MSK;
					prev_next_idx =
					   (prev_next_addr -
						cop_tbl_cfg[table_id].base) /
						(cop_tbl_cfg[table_id].entry_width /
						   32);

					/* check again the correct previous */
					if (prev_next_idx != delete_idx) {
						/* we need manual fixing (search for previous */
						ONU_DEBUG_MSG("Manual prev search required");
						while (prev_next_idx != delete_idx) {
							entry.index = prev_next_idx;
							ret = TABLE_READ(ctrl, &entry);
							prev_next_addr = (entry.data.message.data[pos] >>
									ONU_GPE_COP_NEXT_POS) &
									ONU_GPE_COP_NEXT_MSK;
							prev_next_idx = (prev_next_addr -
									 cop_tbl_cfg[table_id].base) /
									(cop_tbl_cfg[table_id].entry_width / 32);
						}
						prev_corr_idx = entry.index;
					}
				}
			}

			if (prev_corr_flag == 0) {
				entry.id = table_id;
				entry.index = tbl_idx;
				memcpy(&(entry.data.message.data[0]),
					   &(in->data.message.data[0]),
					   sizeof(entry.data.message));
				ret = gpe_table_entry_delete(p_dev, &entry);
				if (ret)
					return ret;

				if (end && (tbl_idx != delete_idx)) {
					entry.index = prev_idx;
					ret = TABLE_READ(ctrl, &entry);
					if (ret)
						return ret;
					entry.data.message.data[pos] |=
								 (1 << ONU_GPE_COP_END_POS);
					ret = gpe_table_entry_write(p_dev, &entry);
				}

			} else {
				ONU_DEBUG_MSG("cop: using bugfix for errata no10 "
						  "special delete");
				entry.index = delete_idx;
				entry.data.message.data[0] = in->data.message.data[0];
				entry.data.message.data[1] = delete_fields;
				entry.data.message.data[2] =
					(prev_corr_idx & ONU_GPE_COP_NEXT_MSK) <<
								   ONU_GPE_COP_NEXT_POS;
				ret = gpe_table_entry_do(p_dev, &entry, IF_FID_REMOVE);
				if (ret)
					return ret;
			}
		} else { /* LONG FWD table */
			ret = gpe_table_entry_delete(p_dev, &entry);
			if (ret)
				return ret;
		}
	}
	else {
		ret = gpe_table_entry_delete(p_dev, &entry);
		if (ret)
			return ret;
	}

	/* check if delete succeeded */
	if (entry.result != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	/* 6.) check end field at stored index */
	if (tbl_idx == delete_idx) { /* was the entry the first one ? */
		if (end) {
			/* was the entry the only one */
			/* delete also hash entry */
			entry.id = hash_id;
			entry.index = hash_idx;
			memcpy( &(entry.data.message.data[0]),
				&(in->data.message.data[0]),
				sizeof(entry.data.message));
			ret = gpe_table_entry_delete(p_dev, &entry);
			/* check if has delete succeeded */
			if (ret)
				return ret;
		} else {
			/* update start pointer */
			/* calculate index from address
			   formula is: next_idx =
					(next_addr - base_addr) / entry_width */
			next_idx =
			  (next_addr - cop_tbl_cfg[table_id].base) /
			  (cop_tbl_cfg[table_id].entry_width / 32);

			entry.id = hash_id;
			entry.index = hash_idx;

			entry.hashdata.message.data[0] =
			   (ONU_GPE_COP_VALID_MSK << ONU_GPE_COP_VALID_POS) |
				((next_idx & ONU_GPE_COP_NEXT_MSK) <<
							ONU_GPE_COP_NEXT_POS);
			ret = gpe_table_entry_set(p_dev, &entry);
			if (ret)
				return ret;

			/* check if search write succeeded */
			if (entry.result != COP_STATUS_SUCCESS)
				return ONU_STATUS_ERR;
		}
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_cnt_get(struct onu_control *ctrl,
			       struct gpe_table_entry *entry,
			       uint32_t idx)
{
	enum onu_errorcode ret;

	entry->id = ONU_GPE_COUNTER_TABLE_ID;
	entry->instance = 1;
	entry->index = idx;
	ret = TABLE_GET(ctrl, entry);
	if (ret)
		return ret;

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_pe_table_entry_write(const struct pe_fw_info *fw_info,
					    const uint8_t num_pe,
					    const struct gpe_table_entry *entry)
{
	enum pe_errorcode ret;
	struct sce_fw_pe_message msg;
	uint8_t pe_idx;
	uint16_t tmp16;
	uint32_t size_in_bytes = pe_tbl_cfg[entry->id].entry_width / 8;
	uint32_t size = size_in_bytes / 4;
	int shift;
	bool wr = false;

	if (size == 0)
		size = 1;

	msg.table_id = entry->id;
	msg.entry_width = size;

	for (pe_idx = 0; pe_idx < num_pe; pe_idx++)
		if (is_pe_table_supported(pe_idx, &fw_info[pe_idx], entry->id))
			break;

	if (pe_idx >= num_pe)
		return ONU_STATUS_ERR;

	if (size_in_bytes == 1) {
		msg.table_idx = entry->index / 4;
		msg.pe_index = pe_idx;

		ret = sce_fw_pe_message_receive(&msg);
		if (ret != PE_STATUS_OK) {
			/*@ #FAITHFUL-PORT(473 sce receive texts) — 999zzzzzzzzz88993, W577 §29: $LC251 @0x315e0 (size 1) */
			ONU_DEBUG_ERR("sce_fw_pe_message_receive err %d",ret);
			return sce_to_onu_errorcode(ret);
		}

		shift = (3 - entry->index % 4) * 8;

		msg.message[0] &= ~(0xFF << shift);
		msg.message[0] |= *(uint8_t *)&entry->data << shift;
	} else if (size_in_bytes == 2) {
		msg.table_idx = entry->index / 2;
		msg.pe_index = pe_idx;

		ret = sce_fw_pe_message_receive(&msg);
		if (ret != PE_STATUS_OK) {
			/*@ #FAITHFUL-PORT(473 sce receive texts): $LC252 @0x31674 (size 2) */
			ONU_DEBUG_ERR("message receive err %d",ret);
			return sce_to_onu_errorcode(ret);
		}

		shift = (1 - entry->index % 2) * 16;
		memcpy(&tmp16, &entry->data, size_in_bytes);
		msg.message[0] &= ~(0xFFFF << shift);
		msg.message[0] |= tmp16 << shift;
	} else if (size_in_bytes < 4) {
		ONU_DEBUG_ERR("PE: WR unsupported table size "
			      "(%u bytes, id %u)!", size_in_bytes, entry->id);

		return ONU_STATUS_ERR;
	} else {
		msg.table_idx = entry->index;
		memcpy(msg.message, &entry->data, msg.entry_width * 4);
	}

	for (pe_idx = 0; pe_idx < num_pe; pe_idx++) {
		/* PE instance selected */
		if (entry->instance & (1 << pe_idx)) {
			if (!is_pe_table_supported(pe_idx, &fw_info[pe_idx],
						   entry->id))
				continue;

			msg.pe_index = pe_idx;

			ret = sce_fw_pe_message_send(&msg);
			if (ret != PE_STATUS_OK) {
				ONU_DEBUG_ERR("sce_fw_pe_message_send error %d",
									   ret);
				return sce_to_onu_errorcode(ret);
			}
			wr = true;
		}
	}

	return wr ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_pe_table_entry_read(const struct pe_fw_info *fw_info,
					   const uint8_t num_pe,
					   struct gpe_table_entry *entry)
{
	enum pe_errorcode ret;
	struct sce_fw_pe_message msg;
	uint8_t pe_idx;
	uint16_t tmp16;
	uint32_t size_in_bytes = pe_tbl_cfg[entry->id].entry_width / 8;
	uint32_t size = size_in_bytes / 4;
	int shift;

	if (size == 0)
		size = 1;

	msg.table_id = entry->id;
	msg.entry_width = size;

	if (size_in_bytes == 1) {
		msg.table_idx = entry->index / 4;
	} else if (size_in_bytes == 2) {
		msg.table_idx = entry->index / 2;
	} else if (size_in_bytes < 4) {
		ONU_DEBUG_ERR("PE: RD unsupported table size "
			      "(%u bytes, id %u)!", size_in_bytes, entry->id);

		return ONU_STATUS_ERR;
	} else {
		msg.table_idx = entry->index;
	}

	for (pe_idx = 0; pe_idx < num_pe; pe_idx++) {
		if (entry->instance & (1 << pe_idx)) {

			if (!is_pe_table_supported(pe_idx, &fw_info[pe_idx],
						   entry->id))
				continue;

			msg.pe_index = pe_idx;

			ret = sce_fw_pe_message_receive(&msg);
			if (ret != PE_STATUS_OK)
				return sce_to_onu_errorcode(ret);

			if (size_in_bytes == 1) {

				shift = (3 - entry->index % 4) * 8;

				*(uint8_t *)&entry->data =
					(uint8_t)(msg.message[0] >> shift);
			} else if (size_in_bytes == 2) {
				shift = (1 - entry->index % 2) * 16;

				tmp16 = (msg.message[0] >> shift) & 0xFFFF;
				memcpy(&entry->data, &tmp16, size_in_bytes);
			} else {
				memcpy(&entry->data, msg.message,
				       msg.entry_width * 4);
			}

			/* return first selected PE data */
			return ONU_STATUS_OK;
		}
	}

	return ONU_STATUS_ERR;
}

/** The gpe_table_entry_set function is used to set an entry of a selected
    configuration table.
*/
/** Hardware Programming Details:

	Do NOT operate with this function on following tables:
	Use dedicated API functions therefore!

	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
	ONU_GPE_SHORT_FWD_HASH_TABLE_ID
	ONU_GPE_LEARNING_LIMITATION_TABLE_ID

	ONU_GPE_FID_ASSIGNMENT_TABLE_ID
	ONU_GPE_FID_HASH_TABLE_ID

	ONU_GPE_VLAN_TABLE_ID
	ONU_GPE_TAGGING_FILTER_TABLE_ID
	ONU_GPE_EXTENDED_VLAN_TABLE_ID
	ONU_GPE_VLAN_RULE_TABLE_ID
	ONU_GPE_VLAN_TREATMENT_TABLE_ID
*/
enum onu_errorcode gpe_table_entry_set(struct onu_device *p_dev,
				       struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/* was a raw printk(KERN_ERR) — ours-only RX-chase instrumentation that
	   shipped in every image at unconditional error level. Kept as a diagnostic
	   but now runtime-gated on onu_debug_lvl (ONU_DBG_ERR at init), so it is
	   silent by default and re-enablable without a rebuild. */ /*@ #130 */
	/*@ #FAITHFUL-999zzzzhc: removed. The oracle's gpe_table_entry_add resolves NO .rodata
	   string reference in its whole span, and neither literal occurs anywhere in the
	   module. Gating it on onu_debug_lvl made it silent by default but left the string in
	   .rodata and the id-comparison chain in the hot table path. */
	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_SET);
}

/** The gpe_table_entry_add function is used to add an entry to a selected
    configuration table.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_add(struct onu_device *p_dev,
				       struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/* see gpe_table_entry_set above — same ours-only instrumentation,
	   same downgrade from raw printk(KERN_ERR) to the gated ONU_DEBUG_MSG. */ /*@ #130 */
	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_ADD);
}

enum onu_errorcode gpe_table_entry_nil_add(struct onu_device *p_dev,
				       struct gpe_table_entry *param,
				       const bool nil)
{
	struct gpe_table_entry entry;
	uint32_t cop_id, table_id;
	enum cop_errorcode cop_ret;

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	entry.id = table_id;
	entry.index = param->index;
	/*@ 7.5.1 +4B ABI field. The explicit `nil` argument is authoritative (this is the
	   FID-add-with-nil path). #FAITHFUL-999zzzzu7 (W348 §3.6 A5): the struct field is now the
	   ONLY carrier -- cop_table_entry_add reads entry->nil (desc+0x0c) as the oracle's cop_add
	   does; the oracle's anon@0x31378 stores 1 there unconditionally (`addiu $4,$zero,1'
	   @0x313f8, W355 §1.3). */
	entry.nil = nil;
	memcpy(&entry.data, &param->data, sizeof(entry.data));
	memcpy(&entry.hashdata, &param->hashdata, sizeof(entry.hashdata));

	/* COP table */
	entry.instance = cop_id;

	/*@ #FAITHFUL-999zzzzw4 (W393 §1a): 7.5.1's body anon@0x31378 has NO check and NO print — it copies param into
	   a local entry, calls cop_add on the local (@0x314a0) and writes back ONLY the result (`swl/swr $2,0x50($16)'
	   @0x314b0). Its one caller, general_add, then publishes the index IT sent (`lw 0x18($sp)' @0x354b8), which
	   the body never wrote. Ours printed a level-0 line, ran two ours-only guards and copied the COP reply's
	   index/nil back into param — the 999zzzzu7 reading of @0x354b8 took the caller's own stack slot for the
	   reply. The only caller passes a constant table id, so the guards were dead. */
	cop_ret = cop_table_entry_add(&entry, cop_tbl_cfg[param->id].key_len);

	return cop_to_onu_errorcode(cop_ret, param);
}

/** The gpe_table_delete function is used to delete an
	complete table.
*/
/** Hardware Programming Details:
*/
enum onu_errorcode gpe_table_reinit(struct onu_device *p_dev,
				    const struct gpe_reinit_table *reinit_table)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t id;
	enum onu_errorcode ret = ONU_STATUS_OK;

	id = reinit_table->table_id;

	if (GPE_IS_PE_TABLE(id)) {
		/*@ #FAITHFUL-DEVIATION(pe table reinit bound) — DEVIATIONS §A (W401 GPE-19): the oracle
		   (`sltiu $2,$5,0x40' @0x2cc28, then `addiu $5,$5,-0x40' @0x2cc38) has no upper bound, and
		   sce_pe_table_init reads pe_tbl_cfg[id - 64] (sce_table_cfg_size rows) and loops on its size.
		   In range: identical. */
		if (id - GPE_TABLE_PE_MIN_ID >= sce_table_cfg_size)
			return ONU751_VALUE_RANGE_ERR;
		ret = sce_pe_table_init(ctrl, id - GPE_TABLE_PE_MIN_ID);
	} else {
		if (cop_table_init(id, id) != COP_STATUS_SUCCESS)
			return ONU_STATUS_ERR;
	}

	return ret;
}


/** The gpe_table_entry_delete function is used to delete an
	entry from the selected configuration table.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_delete(struct onu_device *p_dev,
					  struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_DELETE);
}

/** The gpe_table_entry_search function is used to search an
	entry from the selected configuration table.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_search(struct onu_device *p_dev,
					  struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_SEARCH);
}

/** The gpe_table_entry_do function is used to perform a sequence of microcode.
*/
/** Hardware Programming Details:

	The gpe_table_entry_do function shall not be used as an API function.
	It is used internally only if dedicated microcode labels needs to be
	accessed from software driver.
*/
enum onu_errorcode gpe_table_entry_do(struct onu_device *p_dev,
				      struct gpe_table_entry *param,
				      uint32_t instruction_id)
{
	struct gpe_table_entry entry;
	uint32_t cop_id, table_id;
	enum cop_errorcode cop_ret;

	/*@ #FAITHFUL-DEVIATION(raw_do request zeroing) — 999zzzx1, W133 §4.3(2).
	   🔴 #PHASE2-VERIFIED(2026-09-05) — W212 REFUTED THIS ENTRY'S PREMISE AND RELOCATED THE
	   BUG ONE FRAME DEEPER. The entry used to say `entry.hashdata` (+0x30) "is written on NO
	   path here". IT IS: the oracle's `gpe_table_raw_do` MEMSETS ITS OWN OBJECT —
	   `jal memset` @0x32cd0 with a0 = sp+0x18 (delay slot of the `j` @0x32c68) and
	   a2 = 0x54 (delay slot @0x32cd4). 0x30 < 0x54, so entry+0x30 IS zeroed.
	   ⇒ THE UNINITIALISED READ IS REAL BUT IT IS NOT HERE. `raw_do` calls `anon@0x2c6a4`,
	     which RE-MARSHALS the entry into a fresh 13-word request at its own sp+0x10 and never
	     copies entry+0x30. A 95/95 store census over [0x2c6a4, 0x2c820) — every store mnemonic,
	     any base, 35 hits — shows that request's +0x30 (its sp+0x40) is NEVER STORED. The read
	     is `addiu $5,$16,0x30` @0x51044 / `addiu $6,$zero,0x4` @0x51048 into memcpy @0x50f34.
	   ⇒ SO OUR memset IS STILL CORRECT AND STILL A DEVIATION — stock does have the bug — but it
	     is defending against a callee's marshalling gap, not against this function failing to
	     initialise its own stack object.
	   ⚠ AND THE EXPOSURE IS NOT raw_do-SPECIFIC: `anon@0x2c6a4` has FIVE callers (0x2c89c,
	     0x2c92c, 0x2c9bc, 0x32cfc, 0x35f4c), all relocated `R_MIPS_26 .text` and therefore
	     INVISIBLE TO A NAME GREP. Our memset covers only the path through raw_do.
	   ✅ The HASH ids {2, 9, 26} are CONFIRMED exactly, and the discriminator is now known:
	     cop_tbl_cfg[id].+0x00 == 4 (`beq $4,$2` @0x50e44). Reading all 64 rows gives the +0x00
	     histogram {0:2, 1:5, 2:14, 3:4, 4:3, 15:36}, with == 4 at exactly 2, 9 and 26.
	   ORACLE ADDRESS FOR THIS MECHANISM: mod_onu.ko @0x51044. */
	memset(&entry, 0, sizeof(entry));

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	entry.id = table_id;
	entry.instance = cop_id;
	entry.index = param->index;
	/*@ 7.5.1 +4B ABI field. This is the LIST/instruction exec path; callers
	   pass internal locals whose param->nil is unset, so default 0 rather
	   than propagate stack garbage (GPE_TABLE_ENTRY_ABI_DRAFT.md §5.2). */
	entry.nil = 0;
	memcpy(&entry.data, &param->data, sizeof(entry.data));

	cop_ret = cop_table_entry_exec(&entry, cop_tbl_cfg[param->id].key_len,
				       instruction_id);

	param->index = entry.index;
	memcpy(&(param->data.message.data[0]), &(entry.data.message.data[0]),
		sizeof(entry.data.message.data));

	return cop_to_onu_errorcode(cop_ret, param);
}

/*@* #FAITHFUL-PORT gpe_table_raw_swap — ORACLE mod_onu.ko @0x32b3c, 192 B, [0x32b3c,0x32bfc).
    Instruction-complete decode: W118 §1.2; semantics: W118 §Q4.  A LEAF: 0 callees, 0 jalr.

    Arithmetic, exactly (W118 §Q4):
        n = a2 & 0xFF
        tmp[i] = src[n-1-i]   for i in [0,n)
        tmp[i] = 0            for i in [n,8)     <- THE ZERO TAIL IS PART OF THE CONTRACT
        dst[0..7] = tmp[0..7]                    <- ALWAYS 32 BYTES OUT, never n words

    ⚠ THE DESTINATION MAY BE UNALIGNED and the source may not.  The oracle reads the source with
    plain aligned `lw` @0x32b80 but writes the destination through eight `swl`/`swr` PAIRS
    @0x32b94-0x32bf0 (W118 §1.2, and §"strongest ways this could be wrong" item 4 confirms all
    eight pairs are the ordinary big-endian unaligned-store idiom with ASCENDING byte offsets —
    no pair reverses bytes).  ⇒ `dst` is `void *` and the copy-out is a memcpy; do NOT type it
    `uint32_t *`.

    ⚠ NO RETURN VALUE.  W118 §1.2: `$2` at `jr $ra` holds `tmp[7]` — register residue, not a
    result. Both `raw_do` call sites prove the caller does not read it (each reuses `$2` in the
    jal's delay slot for an unrelated store).

    🔴 #FAITHFUL-DEVIATION(raw_swap n bound) — ONE SITE, and it prevents caller-frame corruption.
    W118 §1.2 makes a bounded absence claim with a stated method and a positive control
    (`grep -cE '(slti|sltiu|slt|sltu)'` over [0x32b3c,0x32bfc) = 0; controls: raw_do 2,
    anon@0x2c6a4 1, cop_exec 2): `n` IS UNBOUNDED in the oracle.  For n > 8 the loop writes
    tmp[8..n-1] at sp+0x20 upward, i.e. INTO THE CALLER'S FRAME — up to 988 bytes at n = 255 —
    and reads src[8..n-1] past the end of an 8-word source.
    🔴 #PHASE2-VERIFIED(2026-09-05) — W212 RE-DERIVED THIS ENTRY AND REFUTED ITS SUPPORTING
    SENTENCE. It used to read: "Both oracle call sites pass the LITERAL 8 (`addiu $6,$zero,0x8`
    @0x32ce4 and @0x32c80), so n > 8 is unreachable in 7.5.1."  BOTH HALVES ARE WRONG.
      · There are FOUR R_MIPS_26 call sites, not two: 0x1cf30, 0x1d0c0, 0x32c8c, 0x32cf0.
        Four independent probes agree (two relocation forms, a resolved-target grep, the
        `<sym+0xNN>` annotation grep, and a raw address-word scan of .rodata/.data with a
        33-hit positive control).
      · Only the two inside `raw_do` pass a literal. The other two live in an ANONYMOUS
        1152-byte function [0x1ccf4, 0x1d174) — no FUNC symbol exists anywhere in
        [0x1bd5c, 0x1e63c) — and set a2 IN THE `jal`'s OWN DELAY SLOT from a register:
            1cf30: jal gpe_table_raw_swap
            1cf34: andi $6,$23,0xff        ; $23 = onu_strtoul(<userland string>, base 10)
    ⇒ WHAT KEEPS n <= 8 THERE IS `sltiu $2,$2,0x9` @0x1ce38 IN THE CALLER, not anything in
      raw_swap. The fourth site's count is max(cop_tbl_cfg[id].+0x0c >> 5, 1), whose value set
      over all 64 rows is {0,1,2,4,8}.
    ⇒ n > 8 IS STILL UNREACHABLE, so the clamp remains invisible and the conclusion stands — but
      the safety of HALF the sites lives in a DIFFERENT FUNCTION that a future edit could change
      without touching raw_swap or raw_do. That is why the clamp stays.
    ⭐ The absence claim itself was UPGRADED, not merely repeated: from a 4-mnemonic grep to a
      48/48 mnemonic census over the true span (0 slt-family, 0 movz/movn, 0 traps, 1 conditional
      branch = the loop test @0x32b8c), with four non-zero positive controls.
    ORACLE ADDRESS FOR THIS MECHANISM: mod_onu.ko @0x32b3c (`andi $6,$6,0xff`, the only
    operation performed on n).
    ⇒ We clamp n to 8.  IN-RANGE (n <= 8) BEHAVIOUR IS BYTE-IDENTICAL.  Residual, stated rather
    than hidden: for n > 8 stock produces tmp[i] = src[n-1-i] and smashes its caller's stack,
    while we produce tmp[i] = src[7-i] and do not.  Same class as the two sanctioned bound
    deviations already in this tree (`#FAITHFUL-DEVIATION(sfp_i2c bound)` and `(gainbank bound)`).
    ⛔ Do NOT "restore faithfulness" here.
*/
void gpe_table_raw_swap(const uint32_t *src, void *dst, uint8_t n)
{
	uint32_t tmp[8];
	uint32_t i;

	/*@ ORACLE @0x32b3c `andi $6,$6,0xff` — the only masking the oracle performs. Ours is
	   implicit in the uint8_t parameter; kept as a comment, not as dead code. */
	if (n > 8)
		n = 8;				/*@ #FAITHFUL-DEVIATION(raw_swap n bound) */

	/*@ ORACLE @0x32b58-0x32b74: eight explicit `sw $zero` — all 8 scratch words, by hand. */
	for (i = 0; i < 8; i++)
		tmp[i] = 0;

	/*@ ORACLE @0x32b80-0x32b90: src cursor DESCENDS from &src[n-1], dst cursor ASCENDS. */
	for (i = 0; i < n; i++)
		tmp[i] = src[n - 1 - i];

	/*@ ORACLE @0x32b94-0x32bf0: all EIGHT words stored, unaligned-safe. */
	memcpy(dst, tmp, sizeof(tmp));
}

/*@* #FAITHFUL-PORT gpe_table_raw_do — ORACLE mod_onu.ko @0x32bfc, 300 B, [0x32bfc,0x32d28).
    Instruction-complete decode: W118 §1.3; the helper it calls is W118 §Q2; reachability §Q5;
    the concurrency it inherits is §Q6.

    ⚠ ITS OWN BODY IS CLEAN BUT THE CALL IS NOT.  W118 §6.1 corrects W105 on exactly this: the
    300 bytes take no lock, do no MMIO and contain no loop, but four levels down `cop_message`
    takes global_onu_locks+0xa8 at MODE 4 (= local_bh_disable — NOT a spinlock; no atomic
    anywhere in its 80 bytes) and busy-polls link+0x220 for up to 2 x 1000 MMIO reads with
    softirqs off.  ⇒ this is an MMIO-touching, lock-taking, busy-waiting call.  Do NOT put a
    mutex above it and do NOT call it from hard IRQ context expecting bounded latency.
    ✅ No board-hang shape: both polls are counter-bounded at 1000 and return 32 (W118 §6.3
    L4/L8), which the verb turns into 0x200 -> -4512 since 999zzzzu7 (rx_len stays 0, W348 §5.3).
    The one residual is cop_message_receive's UNCOUNTED trace-drain loop
    (§6.4) — a livelock, not a deadlock, gated on the COP being in trace mode.  That loop is in
    the shared COP layer, not here, and capping it is a separate row.

    ⚠ a0 IS IGNORED BY THE ORACLE (W118 §1.3: `$4` is never read in the 300-byte span).  Ours
    needs p_dev only to reach gpe_table_entry_do; nothing else uses it.
*/
enum onu_errorcode gpe_table_raw_do(struct onu_device *p_dev,
				    const struct gpe_table_raw *in,
				    struct gpe_table_raw *out)
{
	/*@ THE ORACLE'S IF_LABEL_MAX IS 26, and since #FAITHFUL-999zzzzu7 (W348 §1.5 L1)
	   so is ours; at the 4.5.0 value 19 the macro WOULD REJECT SEVEN LABEL IDS STOCK ACCEPTS.
	   W118 §1.3 is DATA: the emitted check is
	   `addiu $2,$2,-0x1` @0x32c14 + `sltiu $2,$2,0x19` @0x32c18, i.e. accept label_id in
	   [1,25], and the oracle's own error string names the source expression
	   "in->label_id >= IF_LABEL_MAX || in->label_id == IF_NONE" ⇒ its IF_LABEL_MAX == 26.
	   The local literal below stays because it IS the oracle's emitted bound. The warning that
	   stood here -- that the shared macro's other users walk a 19-entry NAME list and would run
	   off the end -- was wrong: its one code user, gpe_cop_table_display, walks labelmapping[],
	   which has 26 rows, and drv_onu_gpe.c's use went with 999zzzze8. */
#define GPE_TABLE_RAW_IF_LABEL_MAX	26	/* ORACLE, NOT our IF_LABEL_MAX */
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	/*@ ORACLE @0x32c10-0x32c50, LINE 924.  The print is level 2 through the module-wide
	   "%s [%d] : %s" format; mod_onu runs at ONU_DBG_ERR, so ERR is the level that reaches
	   the log — same convention as patch 999zzzr's gpe_exception_profile_cfg_set print. */
	if ((in->label_id - 1u) >= (GPE_TABLE_RAW_IF_LABEL_MAX - 1u)) {
		ONU_DEBUG_ASSERT751("gpe_table_raw_do", 924, "in->label_id >= IF_LABEL_MAX || in->label_id == IF_NONE");
		return ONU751_VALUE_RANGE_ERR;	/*@ literal -5, ORACLE @0x32c50 */
	}

	/*@ ORACLE @0x32c54-0x32cc4, LINE 925: `sltiu $2,$2,0x40`.  The oracle's own error string
	   names the source expression, and our GPE_TABLE_COP() IS that function — it returns
	   ONU_GPE_COP_NONE (255) for id >= GPE_TABLE_PE_MIN_ID (64), which is also the exact
	   value the oracle's PE arm stuffs into req+0x04 (W118 §3.1).  So this is the oracle's
	   source line, not a re-encoding of its constant. */
	if (GPE_TABLE_COP(in->id) == ONU_GPE_COP_NONE) {
		ONU_DEBUG_ASSERT751("gpe_table_raw_do", 925, "GPE_TABLE_COP(in->id) == ONU_GPE_COP_NONE");
		return ONU751_VALUE_RANGE_ERR;	/*@ literal -5, ORACLE @0x32cc4 */
	}

	/*@ ORACLE @0x32cd0: memset(&entry, 0, 0x54).  sizeof == 84 is _Static_assert'ed in
	   drv_onu_gpe_tables.h and W118 §1.3 forces it from two independent sites (the memset
	   length, and the callee's `result` store at entry+0x50 == data[16]).
	   The memset is what leaves entry+0x04 (instance) and entry+0x0c (nil) at 0, matching
	   W118 §1.3's table ("only the memset (stays 0)"). */
	memset(&entry, 0, sizeof(entry));
	entry.id    = in->id;			/*@ ORACLE @0x32cec, entry+0x00 */
	entry.index = in->index;		/*@ ORACLE @0x32cf4 — IN A DELAY SLOT, see below */

	/*@ ORACLE @0x32ce8-0x32cf0: raw_swap(&in->tbl_raw_data[0], &entry.data[0], 8). */
	gpe_table_raw_swap(&in->tbl_raw_data[0], &entry.data.message.data[0], 8);

	/*@ ORACLE @0x32cfc: jal anon@0x2c6a4 — OUR gpe_table_entry_do (identity established field
	   for field in W133's opening table).  Its rc is PROPAGATED VERBATIM, no rewrite
	   (@0x32d08 `move $17,$2`), and it already implements the `st == 8 IS A SUCCESS` mapper
	   via cop_to_onu_errorcode — W118 §2.4 calls that "the single most easily-mis-ported line
	   in the function", and we get it by reuse rather than by re-writing it. */
	ret = gpe_table_entry_do(p_dev, &entry, in->label_id);
	if (ret != ONU_STATUS_OK)
		return ret;

	/*@ ORACLE @0x32c6c-0x32c90, reached ONLY when rc == 0.
	   🔴 TWO DELAY SLOTS IN THIS BLOCK CARRY PRE-CALL VALUES AND MIS-READING EITHER SWAPS A
	   FIELD (W118 §1.3): `sw $2,0x20($sp)` @0x32cf4 stores in->index, NOT raw_swap's return;
	   `sw $2,0x8($18)` @0x32c90 stores in->label_id, NOT the 2nd raw_swap's return.
	   ⇒ out->label_id comes from *in*, not from entry. */
	out->id       = entry.id;		/*@ @0x32c78 — unchanged from in->id; see §4.3(1) */
	out->index    = entry.index;		/*@ @0x32c84 — UPDATED by the COP reply */
	out->label_id = in->label_id;		/*@ @0x32c90 — FROM `in` */
	gpe_table_raw_swap(&entry.data.message.data[0], &out->tbl_raw_data[0], 8);

	return ONU_STATUS_OK;
#undef GPE_TABLE_RAW_IF_LABEL_MAX
}

/** The gpe_table_entry_write function is used to write an
	entry to a selected configuration table,
	It shall be used for debugging purposes only.
*/
/** Hardware Programming Details:

	The gpe_table_entry_write directly writes to the given table.
*/
enum onu_errorcode gpe_table_entry_write(struct onu_device *p_dev,
					 struct gpe_table_entry *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return gpe_table_entry_intcmd(ctrl, param, ONU_GPE_COP_WRITE);
}

/** The gpe_table_entry_intcmd function is an internal function used by
    gpe_table_entry_set
    gpe_table_entry_add
    gpe_table_entry_delete
    gpe_table_entry_write
    and called with different commands dependent of function.
*/
/** Hardware Programming Details:

	The gpe_table_entry_intcmd is used for all set-like functions.
*/
enum onu_errorcode gpe_table_entry_intcmd(struct onu_control *ctrl,
					  struct gpe_table_entry *param,
					  uint32_t cmd)
{
	struct gpe_table_entry entry;
	uint32_t cop_id, table_id;
	enum onu_errorcode ret;
	enum cop_errorcode cop_ret = 0;
	unsigned long flags = 0;

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	entry.id = table_id;
	entry.index = param->index;
	entry.nil = param->nil;	/*@ 7.5.1 +4B ABI field, opaque passthrough
				   (GPE_TABLE_ENTRY_ABI_DRAFT.md §5.2) */
	memcpy(&entry.data, &param->data, sizeof(entry.data));
	memcpy(&entry.hashdata, &param->hashdata, sizeof(entry.hashdata));

	if (GPE_IS_PE_TABLE(param->id)) {
		/* PE table */
		entry.instance = param->instance;

		if (table_id > ONU_GPE_FW_TABLE_ID_MAX) {
			/*@ #FAITHFUL-999zzzzgt oracle $LC255 @0x319d4, printed @0x319d8 at
			   LEVEL 2 with a2 = table_id (`move $6,$7' @0x319cc) and a3 = the
			   MAX in the jal's DELAY SLOT (`addiu $7,$zero,0xf' @0x319dc).
			   We printed the id and not the bound it was measured against. */
			ONU_DEBUG_ERR("Invalid PE table entry ID %d (max %d)",
				      table_id, ONU_GPE_FW_TABLE_ID_MAX);
			return ONU751_VALUE_RANGE_ERR;
		}

		/*@ #FAITHFUL-999zzzzhl THE `!= 0xff' EXEMPTION HERE WAS OURS-ONLY AND IS
		   GONE. The oracle's WRITE dispatcher (unnamed body 0x317d4..0x31a88,
		   reached from the 36-byte gpe_table_entry_intcmd stub @0x33524) holds
		   ZERO 0xff immediates; `beqz $2,0x31a0c' @0x319f0 is the only escape,
		   so 7.5.1 REJECTS instance 0xFF on a PE WRITE with -5 (@0x319e4, in the
		   j's delay slot) and performs no write. Safe to restore only because
		   this patch also fixed every internal caller that passed 0xFF here.
		   WARNING: THE READ PATH IS THE OPPOSITE AND ITS EXEMPTION STAYS -- see
		   gpe_table_entry_intresp below. Do not "unify" the two arms. */
		if (entry.instance & (~ONU_GPE_ALL_PE_MASK)) {
			ONU_DEBUG_ERR(	"Invalid table entry instance %d, "
					"table id %d", 	entry.instance,
							table_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		/*@ #FAITHFUL-999zzzzgt THE ORACLE HAS A SECOND, SOFTER ARM AND WE HAD
		   ONLY THE FIRST. sce_pe_table_entry_write @0x314f8, immediately after
		   the rejection above:
		     319e8  addiu $2,$zero,-0x40   ~0x3F
		     319ec  and   $2,$6,$2         instance & ~0x3F
		     319f0  beqz  $2,0x31a0c       clean -> fall to the SECOND check
		     319fc  jal   onu_debug_print  $LC256, the rejection message
		     31a04  j     0x31a74          and RETURN
		     31a08    addiu $2,$zero,-0x5  DELAY SLOT: -5
		     31a0c  addiu $2,$zero,0x3f
		     31a10  beq   $6,$2,0x31a24    == ALL_PE -> say nothing
		     31a1c  jal   onu_debug_print  $LC257, LEVEL 2
		     31a24  ... and PROCEEDS with the write
		   ⇒ any instance that is a legal subset but not the all-PE value gets a
		   warning and the write still happens. Ours was silent on that case.
		   ⚠ NOT A REJECTION — no return here, deliberately. */
		if (entry.instance != ONU_GPE_ALL_PE_MASK)
			ONU_DEBUG_ERR(	"Possible wrong table entry instance %d, "
					"table id %d", 	entry.instance,
							table_id);

		/*@ #FAITHFUL-DEVIATION(pe row bound) -- W643, DEVIATIONS A71. 7.5.1's PE write arm (anon@0x317d4)
		   bounds the table id and the PE mask and never the row: sce_pe_table_entry_write stores it in the
		   mailbox request's u8 (`sb' @0x315d4/0x31668/0x31724) and sce_fw_pe_message_send sends offset
		   row*len*4 -- so an ioctl row past the table has the firmware write up to 8 KiB beyond its base,
		   and a row >= 256 lands on row & 0xff. Refuse a row outside pe_tbl_cfg's own count (the counts the
		   typed handlers bound to: bridge port `sltiu 0x58' @0x350c4, enqueue 8, redirection 0x20, ...)
		   with this arm's range literal -5 (@0x319e4), before the lock and before the read-modify-write.
		   `size - 1u' wraps for the 0-row UNDEFINED slots, which keep 7.5.1's own -1 path. In-range: identical.
		   ⛔ Reads are NOT bounded, deliberately: 7.5.1's multicast path reads bridge-port rows out of a
		   bridge row's 16 egress slots, empty ones included, and aborts on a failed read (W643 §3).
		   ⛔ Do NOT remove it to "match stock". */
		if (entry.index > pe_tbl_cfg[table_id].size - 1u)
			return ONU751_VALUE_RANGE_ERR;

		/*@ #FAITHFUL-DEVIATION(lan exception policer) -- TASKS #567, DEVIATIONS B45. Every write of a LAN-port row
		   (the typed gpe_lan_exception_cfg_set, the generic table-entry ioctls, the driver's own read-modify-writes)
		   passes here, and only here: it leaves with the module's policer policy in its two exception-meter fields.
		   Off (the default): uni_except_meter_enable 0 whatever the writer asked; the caller's copy is untouched. */
		if (param->id == ONU_GPE_LAN_PORT_TABLE_ID)
			gpe_lan_exc_policer_row(&entry.data.lan_port);

		onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);
		ret = sce_pe_table_entry_write(ctrl->pe_fw, ctrl->num_pe,
					       &entry);
		/*@ #FAITHFUL-999zzzzk1: the oracle's a3 here is the literal "pe_entry_cmd"
		   (.rodata+0x1ab9c, resolved from the HI16/LO16 pair feeding $7 at the
		   `jal onu_spin_lock_release' @0x31a68).  __func__ would emit OUR name. */
		(onu_spin_lock_release)(&mailbox_lock, ONU_LOCK_MODE_NONE, flags,
					"pe_entry_cmd");

		return ret;
	} else {
		/* COP table */
		entry.instance = cop_id;

		/*@ #FAITHFUL-999zzzzw2 (W384 §4): 7.5.1's dispatcher anon@0x33024 prints $LC224 @0x3317c
		   (cop_id >= 6, `sltiu 6' @0x3312c) and $LC225 @0x331bc (table_id > max; a2 table_id,
		   a3 max, stack cop_id), both at level 2, then returns -5. It prints no
		   "FIO_GPE_TABLE_ENTRY_CMD" line on either arm (0 occurrences in the module). */
		if (cop_id >= ONU_GPE_NUMBER_OF_COPWMC) {
			ONU_DEBUG_ERR("Invalid COP ID %u", cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		if (table_id > gpe_hw_table_id_max[cop_id]) {
			ONU_DEBUG_ERR("Invalid COP table entry ID, table_id: %d, "
				      "table_id max: %d, cop_id: %d",
				      table_id, gpe_hw_table_id_max[cop_id], cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		/* For documentation of this switch see excel sheet
		   "SCE table access functions.xls"
		*/
		switch (cmd) {
		case ONU_GPE_COP_SET:
			switch (cop_tbl_cfg[param->id].type) {
			case ONU_GPE_COP_ARRAY:
			case ONU_GPE_COP_VARRAY:
			case ONU_GPE_COP_HASH:
				cop_ret = cop_table_entry_write(
						&entry, LINKC1_WRITE);
				break;
			case ONU_GPE_COP_LIST:
			case ONU_GPE_COP_LLIST:
				/*@ #FAITHFUL-999zzzzu7 (W347 §2.5 SET row, W348 §6 ADJ-D3): on the
				   types-2/3 arm ORACLE anon@0x33024 tests the FLAT id
				   (`beq $2,$3(=3)', $2 unwritten since 0x3304c): for id 3
				   (ETHERTYPE_FILTER) it issues cop_search FIRST (@0x3323c) and,
				   when that returns 0, FORCES status 2 (@0x333d0: $4 = $17 = 2) and
				   takes the common exit -- write-back and -4000 - 2 = -4002 --
				   without the SEARCHW. Every other search status, and every other
				   id, goes to cop_searchw (@0x33220) on the same descriptor. */
				if (param->id == ONU_GPE_ETHERTYPE_FILTER_TABLE_ID &&
				    cop_table_entry_search(&entry,
						cop_tbl_cfg[param->id].key_len) == COP_STATUS_OK)
					cop_ret = COP_STATUS_END_OF_TABLE;	/* the forced literal 2 */
				else
					cop_ret = cop_table_entry_searchw(&entry,
							cop_tbl_cfg[param->id].key_len);
				break;

			default:
				ONU_DEBUG_ERR("COP type %u error "
					      "(table id %d, "
					      "instance %d, "
					      "cmd 0x%08x\n",
					      cop_tbl_cfg[param->id].type,
					      param->id,
					      param->instance,
					      cmd);

				return GPE_STATUS_COP_ERR;
			}
			break;
		case ONU_GPE_COP_ADD:
			/*@ #FAITHFUL-999zzzzs9 (W324 section 5): 7.5.1 routes on cop_tbl_cfg[id].type == LIST alone --
			   `beq $23,$2' @0x33288 -- with no chip-version test anywhere on the path
			   (gpe_chip_version is referenced only by gpe_device_capability_get and onu_mod_open). */
			if (cop_tbl_cfg[param->id].type != ONU_GPE_COP_LIST) {
				/*@ #FAITHFUL-999zzzzu7 (W348 §3.6 A4, W353 A1, W355 §1.3):
				   cop_add(desc, klen) @0x33294 -- the NIL selector is entry.nil =
				   param->nil (desc+0x0c = entry+0x0c, W347 §2.1 @0x33128), which
				   cop_add tests itself. This call passed a literal 0, so
				   999zzzzb1's auto-index MAC-filter ADD (entry.nil = 1) went out as
				   "write row 0". */
				cop_ret = cop_table_entry_add(&entry,
						cop_tbl_cfg[param->id].key_len);
			}
			else {
				/* GPONC-178 Mgmt for LIST type */
				cop_ret = cop_list_handle(param, &entry, ctrl, cmd);
			}
			break;
		case ONU_GPE_COP_DELETE:
			/*@ #FAITHFUL-999zzzzs9: type-only routing, `beq $23,$2' @0x332d0 (W324 section 5). */
			if (cop_tbl_cfg[param->id].type != ONU_GPE_COP_LIST) {

				/* workaround for GPONSYS-188 / GPONSW-895 */
				if (cop_tbl_cfg[param->id].type == ONU_GPE_COP_HASH) {
					cop_table_entry_search(&entry,
						    cop_tbl_cfg[param->id].key_len);
					/* we always have only 32 bit hash-data*/
					entry.hashdata.message.data[0] = 0x0;
					/*@ #FAITHFUL-999zzzzu7 (W348 §6 ADJ-D2, W347 §2.5 DELETE
					   row): ORACLE cop_write @0x332f0 (desc+0x30 = 0 in its
					   delay slot) -- ITS status is the arm's status; the
					   search's @0x332e4 is discarded. Ours discarded both, so a
					   failed write returned 0. The oracle has no -4128 test on
					   this arm, and neither do we. */
					cop_ret = cop_table_entry_write(&entry, LINKC1_WRITE);
				} else {
					cop_ret = cop_table_entry_delete(&entry,
						    cop_tbl_cfg[param->id].key_len);
					/*@ #FAITHFUL-999zzzzu7 (W348 §6 ADJ-D1, W347 §2.5 DELETE
					   row): cop_delete returning 0 takes `j 0x334f8' with
					   -0x1020 in the delay slot -- -4128, and the common exit's
					   write-back of index / word3 / status is SKIPPED. */
					if (cop_ret == COP_STATUS_OK)
						return GPE_STATUS_COP_ENTRY_NOT_FOUND;
				}
			}
			else {
				/* GPONC-178 Mgmt for LIST type */
				cop_ret = cop_list_handle(param, &entry, ctrl, cmd);
				/*@ #FAITHFUL-999zzzzu7 (W353 D3, W351 §5.2): the LIST helper
				   returning 0 on DELETE takes the same exit -- 0x33334 `bnez' falls
				   to 0x3333c `j 0x334f8' with -0x1020 in the delay slot: -4128 and
				   NOTHING written back (param->result included). The helper returns
				   0 only from cop_delete's status 0; its reject and index exits
				   return 1 or 8+. The ADD arm's 0 stays 0. */
				if (cop_ret == COP_STATUS_OK)
					return GPE_STATUS_COP_ENTRY_NOT_FOUND;
			}
			break;
		case ONU_GPE_COP_SEARCH:
			cop_ret = cop_table_entry_search(&entry,
					cop_tbl_cfg[param->id].key_len);
			/*@ #FAITHFUL-999zzzzhk: 7.5.1 traces the search result here, twice, and we
			   traced neither. Decoded from the 1,996-byte anon at 0x32d58 (the body
			   after gpe_table_entry_intresp), whose other FIVE strings we already carry
			   -- so this was the one gap in that function's message set:
			     33348  jal cop_search        (our cop_table_entry_search)
			     33350  lw  $7,0x20($sp)      &entry+8 == entry.index; our struct agrees
			                                  (id +0, instance +4, index +8)
			     33360  ext $6,$2,0x3,0x1     bit 3 of the search return
			     33364  jal onu_debug_print   $LC265, level 0 (`move $4,$zero' @0x33358)
			     33368  move $17,$2           DELAY SLOT: captures the RETURN before the
			                                  call clobbers $2 -- which is why the second
			                                  print's $6 is the cop_ret and not the
			                                  print's own result
			     33378  jal onu_debug_print   $LC266, level 0
			   ⚠ LEVEL 0 IS THE MOST VERBOSE TIER AND IS SILENT ON STOCK: onu_debug_print
			   emits only when level >= onu_debug_lvl, and onu_init sets that to 2. These
			   cost two .rodata literals and print nothing until the level is lowered. */
			ONU_DEBUG_MSG("result: %x index:%d",
				      ((uint32_t)cop_ret >> 3) & 1u, entry.index);
			ONU_DEBUG_MSG("cop_ret: %d", cop_ret);
			/*@ #FAITHFUL-999zzzzu7 (W348 §6 ADJ-D1, W347 §2.5 SEARCH row): after the two
			   level-0 prints, status 0 returns -4128 @0x3338c, past the common exit's
			   write-back. */
			if (cop_ret == COP_STATUS_OK)
				return GPE_STATUS_COP_ENTRY_NOT_FOUND;
			break;
		case ONU_GPE_COP_WRITE:
			cop_ret = cop_table_entry_write(&entry, LINKC1_WRITE);
			break;
		/*@ #FAITHFUL-999zzzzu6 (W347 §2.2/§2.3, TASKS #402): NO EXEC ARM. The oracle's dispatcher anon@0x33024 bounds
		   cmd with `sltiu ...,0x9` and its callee closure has no cop_exec, so cmd 0xC takes the
		   default arm below ("COP error ...", -4016). The 4.5.0 arm that stood here sent the EXEC
		   opcode through the WRITE engine -- [15:12] = table id, write payload, constant expected
		   reply 2 -- and was the only request in our tree whose opcode and expected length came from
		   different sources. Every oracle EXEC carries a per-verb LABEL: gpe_table_entry_do. */
		default:
			ONU_DEBUG_ERR("COP error (table id %d, instance %d, "
				      "cmd 0x%08x\n",	param->id,
							param->instance, cmd);

			return GPE_STATUS_COP_ERR;
		}

		/*@ #FAITHFUL-999zzzzu7 (W347 §2.5 return convention, W324 §4.3, W348 §3.6 A6):
		   ORACLE anon@0x33024's common exit 0x333d8..0x333f8 copies desc.index ->
		   entry+0x08 and desc+0x0c -> entry+0x0c on EVERY arm that reaches it (the raw
		   status -> entry+0x50 is the mapper's store below). Ours worked on a local copy
		   and dropped both, so each caller that reads the COP-assigned row after an ADD
		   (mac_filter_use, general_add via the plain add, and the (26,27) create that
		   999zzzzy6 moved onto general_add) read its own
		   request back. The -5, -4016 and -4128 returns above skip this, as the oracle's
		   `j 0x334f8' exits do. */
		param->index = entry.index;
		param->nil = entry.nil;
		return cop_to_onu_errorcode(cop_ret, param);
	}
}

/*@* #FAITHFUL-PORT the `cop_write_masked` dispatch arm.  ORACLE anon@0x36640 calls
    `cop_write_masked(&entry, 0x200)` DIRECTLY at the COP layer with the SPLIT-form entry
    (entry+0x00 = table, entry+0x04 = cop) and then applies the `& ~8` / `-4000 - rc` mapper
    itself (W125 §1.4, §1.6).  This wrapper is that arm: it does the id split our
    gpe_table_entry_intcmd() does, issues the masked write, and returns through the single
    copy of the mapper.  It deliberately does NOT extend gpe_table_entry_intcmd()'s cmd
    switch — that would change a 7-caller signature to serve one call site.
    ⚠ No mask value other than 0xFFFFFFFF and 0x200 exists in 7.5.1 (W125 §3.4). This
    function is not a general-purpose masked-write API; it has one caller. */
enum onu_errorcode gpe_table_entry_intcmd_masked(struct onu_control *ctrl,
						 struct gpe_table_entry *param,
						 uint32_t mask)
{
	struct gpe_table_entry entry;
	enum cop_errorcode cop_ret;

	if (GPE_IS_PE_TABLE(param->id)) {
		/*@ #FAITHFUL-999zzzzhd: silent. The literal occurs zero times in the oracle and
		   gpe_table_entry_intcmd_masked has no FUNC symbol there at all, so nothing in
		   7.5.1 can emit it. A bound that must never fire in correct operation does not
		   need a voice (999zzzzg0), and a print that is the only cold code in an arm is
		   also what invites GCC to outline the hot body into a `.part' clone. */
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry, 0, sizeof(entry));
	entry.id       = GPE_TABLE_ID(param->id);
	entry.instance = GPE_TABLE_COP(param->id);
	entry.index    = param->index;
	entry.nil      = param->nil;
	memcpy(&entry.data, &param->data, sizeof(entry.data));
	memcpy(&entry.hashdata, &param->hashdata, sizeof(entry.hashdata));

	cop_ret = cop_table_entry_write_masked(&entry, LINKC1_WRITE, mask);

	/*@ ORACLE engine @0x4f470-0x4f480 writes the reply's low 10 bits back into the
	   caller's entry+0x08; our cop_table_entry_write_masked() already does that. */
	param->index = entry.index;

	return cop_to_onu_errorcode(cop_ret, param);
}

/*@* The gpe_table_entry_read function is used to read back a selected table
    entry. It shall be used only for debugging purposes only.
*/
/** Hardware Programming Details:

	The gpe_table_entry_read directly reads from the given table.
*/
enum onu_errorcode gpe_table_entry_read(struct onu_device *p_dev,
					const struct gpe_table *in,
					struct gpe_table_entry *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(out, in, sizeof(struct gpe_table));
	out->result = 0;

	return TABLE_READ(ctrl, out);
}

/** The gpe_table_entry_get function is used to get a selected table entry.
*/
/** Hardware Programming Details:

	See gpe_table_entry_set for details.
*/
enum onu_errorcode gpe_table_entry_get(struct onu_device *p_dev,
				       const struct gpe_table *in,
				       struct gpe_table_entry *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(out, in, sizeof(struct gpe_table));
	out->result = 0;

	return TABLE_GET(ctrl, out);
}

/** The gpe_table_entry_intresp function is an internal function used by
    gpe_table_entry_get
    gpe_table_entry_read
    and called with different commands dependent of function.
*/
/** Hardware Programming Details:

	The gpe_table_entry_intresp is used for all get-like functions.
*/
enum onu_errorcode gpe_table_entry_intresp(struct onu_control *ctrl,
					   struct gpe_table_entry *param,
					   uint32_t cmd)
{
	uint32_t cop_id, table_id, key_len, orig_id, orig_instance;
	enum onu_errorcode ret;
	enum cop_errorcode cop_ret;
	unsigned long flags = 0;

	cop_id = GPE_TABLE_COP(param->id);
	table_id = GPE_TABLE_ID(param->id);

	orig_id = param->id;
	orig_instance = param->instance;

	if (GPE_IS_PE_TABLE(param->id)) {
		/* PE table */
		if (table_id > ONU_GPE_FW_TABLE_ID_MAX) {
			/*@ #FAITHFUL-999zzzzgt oracle $LC255 @0x319d4, printed @0x319d8 at
			   LEVEL 2 with a2 = table_id (`move $6,$7' @0x319cc) and a3 = the
			   MAX in the jal's DELAY SLOT (`addiu $7,$zero,0xf' @0x319dc).
			   We printed the id and not the bound it was measured against. */
			ONU_DEBUG_ERR("Invalid PE table entry ID %d (max %d)",
				      table_id, ONU_GPE_FW_TABLE_ID_MAX);
			return ONU751_VALUE_RANGE_ERR;
		}

		if ((param->instance & (~ONU_GPE_ALL_PE_MASK)) &&
		     param->instance != 0xff) {
			ONU_DEBUG_ERR(	"Invalid table entry instance %d, "
					"table id %d", 	param->instance,
							table_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		/*@ #FAITHFUL-999zzzzhl NO WARN ARM ON THE READ PATH -- 999zzzzgt
		   over-ported it here from the WRITE dispatcher. The oracle's read
		   dispatcher (unnamed body 0x31c78..0x31dcc, from the 48-byte
		   gpe_table_entry_intresp stub @0x32d28) references $LC255, $LC256 and
		   $LC259 but NOT $LC257, and holds ZERO 0x3f immediates; it exempts
		   0xff instead (`addiu $2,$zero,0xff' @0x31d00 + `beq $6,$2,0x31d24'
		   @0x31d04), which is exactly why the reject above keeps its exemption
		   while the write arm loses it. POSITIVE CONTROL on the same probe: the
		   write dispatcher reads 0x3f=1 with $LC257 PRESENT.
		   Cost of the over-port: 300 of the 404 `Possible wrong table entry
		   instance' lines in r475_OOM_EVIDENCE_20260907-004436.txt, every one of
		   them instance 1/2/4/8 emitted by gpe_pe_table_display's per-PE /proc
		   dump (entry.instance = 1 << pe_idx) -- the capture tool's own reads,
		   warned about by a line stock never prints. */

		param->id = table_id;

		onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);
		ret = sce_pe_table_entry_read(ctrl->pe_fw, ctrl->num_pe, param);
		/*@ #FAITHFUL-999zzzzk1: oracle a3 = "pe_entry_rsp" (.rodata+0x1ab8c, $7 at @0x31d6c). */
		(onu_spin_lock_release)(&mailbox_lock, ONU_LOCK_MODE_NONE, flags,
					"pe_entry_rsp");

		param->id = orig_id;
		if (ret != 0)
			ONU_DEBUG_ERR(	"sce error %d, table ID %d, index %u",
				ret, table_id, param->index);
		return ret;
	} else {
		/*@ #FAITHFUL-999zzzzw4 (W393 §1c): 7.5.1's COP body anon@0x309d4 prints $LC224 @0x30a2c and $LC225
		   @0x30a70 (level 2, -5), then splits param->id/instance to table_id/cop_id ONCE, before the type and
		   cmd tests (@0x30a8c-0x30ab0). It restores them only on the COP exits (@0x30ae4, @0x30b58), so the two
		   -0xfb0 error exits below leave them split — and print the split values. */
		if (cop_id >= ONU_GPE_NUMBER_OF_COPWMC) {
			ONU_DEBUG_ERR("Invalid COP ID %u", cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		/* COP table */
		if (table_id > gpe_hw_table_id_max[cop_id]) {
			ONU_DEBUG_ERR("Invalid COP table entry ID, table_id: %d, "
				      "table_id max: %d, cop_id: %d",
				      table_id, gpe_hw_table_id_max[cop_id], cop_id);
			return ONU751_VALUE_RANGE_ERR;
		}

		param->id = table_id;
		param->instance = cop_id;

		/* For documentation of this switch see excel sheet
		   "SCE table access fucntions.xls"
		*/
		switch (cmd) {
		case ONU_GPE_COP_GET:
			switch (cop_tbl_cfg[orig_id].type) {
			case ONU_GPE_COP_ARRAY:
			case ONU_GPE_COP_VARRAY:
				cop_ret = cop_table_entry_read(	param,
								LINKC1_READ);
				break;
			case ONU_GPE_COP_LIST:
			case ONU_GPE_COP_LLIST:
			case ONU_GPE_COP_HASH:
				key_len = cop_tbl_cfg[orig_id].key_len;

				cop_ret = cop_table_entry_searchr(param,
								  key_len);

				if (cop_ret == COP_STATUS_OK) {
					param->id = orig_id;
					param->instance = orig_instance;
					param->result = 0;
					return GPE_STATUS_COP_ENTRY_NOT_FOUND;
				}

				break;

			default:
				ONU_DEBUG_ERR("COP type %u error (table id %d, "
					      "instance %d, cmd 0x%08x\n",
					      cop_tbl_cfg[orig_id].type,
					      param->id, param->instance, cmd);

				return GPE_STATUS_COP_ERR;
			}
			break;
		case ONU_GPE_COP_READ:
			cop_ret = cop_table_entry_read(param, LINKC1_READ);
			break;
		default:
			ONU_DEBUG_ERR("COP error (table id %d, instance %d, "
				      "cmd 0x%08x\n", 	param->id,
							param->instance,
							cmd);

			return GPE_STATUS_COP_ERR;
		}

		param->id = orig_id;
		param->instance = orig_instance;

		return cop_to_onu_errorcode(cop_ret, param);
	}
}

/*@* The gpe_bridge_cnt_get function is used to read the bridge-based counters
    within the GPE hardware module. For each of the supported bridges, an
    individual set of counters is provided.
*/

/** Hardware Programming Details
    Input parameter:
    - bridge_index:     Selects one of the bridges.
    Output parameter:
    - learning_discard: Number of learning events that were not
                        successful, either due to learning limitation
                        or because the MAC table was full.

    The number of learning discard events is counted per bridge port. To deliver
    the bridge-related number, the counters of all bridge ports that are
    connected to the bridge must be accumulated.

    The relationship between bridge and bridge ports is held in the
    ONU_GPE_BRIDGE_PORT_TABLE. Scan all valid entries and check the
    given bridge_index against the table entries.

    For faster handling, the software should hold a reference list for each of
    the bridges that holds the associated bridge_port_index values. This table
    must be maintained each time the ONU_GPE_BRIDGE_PORT_TABLE is modified.
    This should be part of the generic table access routine.

    The firmware counters are wrapping around when the maximum counter value is
    reached.
*/
enum onu_errorcode gpe_bridge_cnt_get(struct onu_control *ctrl,
				      const uint32_t bridge_index,
				      struct gpe_cnt_bridge_val *counter)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	struct gpe_bridge_port_index bridgeportindex;
	struct gpe_bridge_port bridgeport;
	uint16_t portidx;

	counter->learning_discard = 0;

	/* search through all bridge ports since currently no
	   faster handling available yet */
	for (portidx = 0; portidx < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; portidx++) {
		bridgeportindex.index = portidx;

		ret = gpe_bridge_port_config_get(ctrl, &bridgeportindex,
						 &bridgeport);
		if (ret)
			return ret;
		/* scan all valid entries and check the
		   given bridge_index against the table entries. */
		if (bridgeport.gpe_bridge_port_tbl.valid &&
		    bridgeport.gpe_bridge_port_tbl.bridge_index ==
								bridge_index) {

			ret = sce_cnt_get(ctrl, &entry,
					  COP_COUNT_BASE_LIM + portidx);
			if (ret)
				return ret;

			/* the counters of all bridge ports that are
			   connected to the bridge must be accumulated */
			counter->learning_discard +=
				entry.data.counter.counter_value;
		}
	}

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-DEVIATION(counter sweep once per tick) (#425, W437). PERFORMANCE, not a restoration.
	   The oracle's periodic sweep (onu_interval_counter_update @0x20820-0x2084c) calls
	   gpe_bridge_cnt_update 8x; each calls gpe_bridge_cnt_get (@0x3b828), which re-reads all 88
	   bridge-port entries through gpe_bridge_port_config_get (@0x3b75c): 1 PE mailbox receive
	   (table 0x41, @0x3b79c) + 1 COP read of the learning-limitation table (0xb, @0x3b7fc) whose
	   result gpe_bridge_cnt_get never loads (it tests only lbu 0x68 & 0x80 = valid and ext 16,3 of
	   lw 0x74 = bridge_index, @0x3b89c-0x3b8b0). 704 PE + 704 COP transactions per tick.
	   Here the 88 entries are read ONCE per tick and the learning-limitation read is skipped;
	   the per-(bridge,port) counter reads (table 0x23, index 0xb0+port, @0x3b8b4-0x3b8cc) are
	   issued unchanged, in the oracle's bridge-major / port-ascending order. Safe because the
	   oracle itself issues these reads 0x per tick (onu_counters_cfg_set @0x1ea90 -> ctrl+0xe7fc
	   gates onu_counter_update @0x21e00) and re-reads each entry 9x per tick relying on equal
	   answers; both reads touch no driver state (W437 §2). Only difference: on a FAILED read the
	   whole tick's bridge sums fall back to the shadow (oracle: the bridge whose scan failed), and
	   a failing learning-limitation read no longer aborts a sum. DEVIATIONS §B.
   Pass 1 reads each bridge-port entry once (the same TABLE_GET, id 0x41, instance 0x3f, that
   gpe_bridge_port_config_get issues). Pass 2 issues the counter reads in the oracle's order.
   A pass-1 failure is what every one of the oracle's eight scans would have hit at that port,
   so every bridge reports it; a pass-2 failure is charged to its own bridge, as in the oracle.
   #438 (W451): pass 1's result is also the bridge-port loop's validity input (snap->member[],
   snap->n_read = how many entries were read before a failure), so that loop does not re-read the
   table either -- see gpe_bridge_port_cnt_update_snap (drv_onu_gpe.c). */
void gpe_bridge_cnt_get_sweep(struct onu_control *ctrl,
			      struct gpe_cnt_bridge_val *counter,
			      enum onu_errorcode *status,
			      struct gpe_bridge_port_snapshot *snap)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	uint8_t *member = snap->member;
	uint16_t portidx;
	uint8_t b;

	for (b = 0; b < ONU_GPE_MAX_BRIDGES; b++) {
		counter[b].learning_discard = 0;
		status[b] = ONU_STATUS_OK;
	}

	for (portidx = 0; portidx < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; portidx++) {
		entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
		entry.index = portidx;
		entry.instance = ONU_GPE_ALL_PE_MASK;
		ret = TABLE_GET(ctrl, &entry);
		if (ret) {
			snap->n_read = portidx;	/* entries [0, portidx) were read */
			for (b = 0; b < ONU_GPE_MAX_BRIDGES; b++)
				status[b] = ret;
			return;
		}
		/* 0xFF matches no bridge: bridge_index is a 3-bit field */
		member[portidx] = entry.data.bridge_port.valid ?
				  (uint8_t)entry.data.bridge_port.bridge_index : 0xFF;
	}
	snap->n_read = ONU_GPE_BRIDGE_PORT_TABLE_SIZE;

	for (b = 0; b < ONU_GPE_MAX_BRIDGES; b++) {
		for (portidx = 0; portidx < ONU_GPE_BRIDGE_PORT_TABLE_SIZE;
		     portidx++) {
			if (member[portidx] != b)
				continue;
			ret = sce_cnt_get(ctrl, &entry,
					  COP_COUNT_BASE_LIM + portidx);
			if (ret) {
				status[b] = ret;
				break;
			}
			counter[b].learning_discard +=
				entry.data.counter.counter_value;
		}
	}
}

/*@* The gpe_bridge_port_cnt_get function is used to read the SCE-based counters
    within the GPE hardware module based on bridge port id.
*/

/** Hardware Programming Details
    These are the counters that are provided by the SCE firmware
    and bridge port dependent:

	cnt_ibp_good			Ingress Bridge port good count
	cnt_ibp_discard 		Ingress Bridge port discard count
	learning_discard		Bridge port learning entry discard count
	cnt_ebp_good			Egress Bridge port good count
	cnt_ebp_discard			Egress Bridge port discard count
*/
enum onu_errorcode
gpe_bridge_port_cnt_get(struct onu_control *ctrl,
			const uint32_t index,
			struct gpe_cnt_bridge_port_val *out)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	uint32_t idxmax,i;
	uint64_t *dst_addr;

	static const int off[]={
		offsetof(struct gpe_cnt_bridge_port_val,ibp_good),
		offsetof(struct gpe_cnt_bridge_port_val,ibp_discard),
		offsetof(struct gpe_cnt_bridge_port_val,learning_discard),
		offsetof(struct gpe_cnt_bridge_port_val,ebp_good),
		offsetof(struct gpe_cnt_bridge_port_val,ebp_discard)
	};

	static const uint32_t src_addr[]={
		COP_COUNT_BASE_IBP_GOOD,
		COP_COUNT_BASE_IBP_DISCARD,
		COP_COUNT_BASE_LIM,
		COP_COUNT_BASE_EBP_GOOD,
		COP_COUNT_BASE_EBP_DISCARD
	};

	memset(out, 0, sizeof(*out));

	/*@ #FAITHFUL-999zzzzt5 (W325 S-§4, TASKS #406): ORACLE gpe_bridge_port_cnt_get @0x3b58c-0x3b674 is the memset
	   above and the read loop below -- NO index bound and NO gpe_bridge_port_valid() gate. Both
	   lived in the CALLERS: gpe_bridge_port_cnt_update tests the bound @0x29dd4 and the validity
	   @0x29e84 (falling back to the shadow), gpe_bridge_port_total_counter_get @0x28e74. Ours had
	   copied both into the leaf, where the bound was dead behind the callers' own 0x58 and the
	   validity gate changed the leaf's return set. Memory-safe without them: `index' only feeds
	   the COP counter address src_addr[i] + index, and every store goes through off[] into out. */
	idxmax = sizeof(src_addr) / sizeof(uint32_t);

	/* read cnt_ibp_good */
	for (i = 0; i < idxmax; i++) {
		ret = sce_cnt_get(ctrl, &entry, src_addr[i] + index);
		if (ret)
			return -(i+3);

		dst_addr = (uint64_t*)((uint8_t*)out + off[i]);
		*dst_addr = (uint64_t)entry.data.counter.counter_value;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_lan_cnt_get(struct onu_control *ctrl,
				   const uint8_t uni_idx,
				   struct sce_lan_counter *cnt)
{
	/*@ ⚠ Table-driven exactly like the 7.5.1 oracle (sce_lan_cnt_get @0x3b674), whose loop
	   bound 0x1c = 28 bytes = SEVEN u32 entries. The oracle keeps two parallel .rodata
	   tables — COP counter base @+0x1AAE8 and destination byte offset @+0x1AACC — and its
	   destination offsets 0x00/08/10/18/20/28/30 are an independent confirmation that
	   struct sce_lan_counter is 7 u64 (see onu patch 640).
	   4.5.0 read only the FOUR ingress counters, open-coded, and its COP bases were the
	   4.5.0 map — 11 of 13 of which are wrong for the 7.5.1 GPE firmware we run.
	   Full derivation: port_scoping/COP_COUNTER_MAP_ORACLE_SPEC.md */
	static const struct {
		uint32_t base;		/* COP counter base, 7.5.1 values */
		uint8_t  off;		/* byte offset into struct sce_lan_counter */
	} cop[] = {
		{ COP_COUNT_BASE_UC,        0x10 },	/* rx_uc_frames        */
		{ COP_COUNT_BASE_MC,        0x08 },	/* rx_mc_frames        */
		{ COP_COUNT_BASE_BC,        0x00 },	/* rx_bc_frames        */
		{ COP_COUNT_BASE_PPPOE,     0x18 },	/* rx_non_pppoe_frames */
		{ COP_COUNT_BASE_MC_EGRESS, 0x20 },	/* tx_egruni_mc        */
		{ COP_COUNT_BASE_BC_EGRESS, 0x28 },	/* tx_egruni_bc        */
		{ COP_COUNT_BASE_UC_EGRESS, 0x30 },	/* tx_egruni_uc        */
	};
	enum onu_errorcode ret;
	struct gpe_table_entry entry;
	uint8_t i;

	if (uni_idx >= ONU_GPE_MAX_ETH_UNI)
		return ONU_STATUS_ERR;

	/*@ The oracle does not memset; it writes all 7 slots unconditionally. Keep the memset
	   anyway so an early error return leaves zeros rather than caller stack / stale io_buf
	   (the ioctl path hands us a raw p_dev->io_buf pointer at ob+0x74). */
	memset(cnt, 0, sizeof(struct sce_lan_counter));

	for (i = 0; i < ARRAY_SIZE(cop); i++) {
		ret = sce_cnt_get(ctrl, &entry, cop[i].base + uni_idx);
		if (ret)
			return ret;
		/* u64 slot, MIPS big-endian: high word 0, low word = the COP value. The oracle
		   does exactly this (sw $zero at dest+0, sw value at dest+4) — the COP counter
		   is 32-bit, so the upper half is always zero. */
		*(uint32_t *)((uint8_t *)cnt + cop[i].off)     = 0;
		*(uint32_t *)((uint8_t *)cnt + cop[i].off + 4) =
			entry.data.counter.counter_value;
	}

	return ONU_STATUS_OK;
}

/** The gpe_bridge_port_cfg_set function is used to configure the
 *  bridge port table and the learning limitation table
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_bridge_port_cfg_set(struct onu_device *p_dev,
					   const struct gpe_bridge_port *param)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (param->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE) {	/*@ #FAITHFUL D-wave4: oracle @0x350c4 sltiu 0x58 else -5 */
		ONU_DEBUG_ASSERT751("gpe_bridge_port_cfg_set", 1867, "param->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* first write limitation limits */
	entry.id = ONU_GPE_LEARNING_LIMITATION_TABLE_ID;
	entry.index = param->index;
	entry.instance = 0;	/*@ #FAITHFUL D-wave4: oracle @0x35100 (was uninitialized stack garbage as the PE-write mask) */

	memcpy(&entry.data.learning_limitation,
	       &param->gpe_learning_limitation_tbl,
	       sizeof(entry.data.learning_limitation));

	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret)
		return ret;

	/* second write bridge port itself */
	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.index = param->index;
	entry.instance = ONU_GPE_ALL_PE_MASK;	/*@ #FAITHFUL D-wave4: oracle @0x35148 =0x3f (was uninitialized) */

	memcpy(&entry.data.bridge_port,
	       &param->gpe_bridge_port_tbl,
	       sizeof(entry.data.bridge_port));

	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret)
		return ret;

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_port_config_get(struct onu_control *ctrl,
			   const struct gpe_bridge_port_index *in,
			   struct gpe_bridge_port *out)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	out->index = in->index;

	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.index = in->index;
	entry.instance = ONU_GPE_ALL_PE_MASK;	/*@ #FAITHFUL D-wave7: oracle GET reads BRIDGE_PORT with 0x3f (matches _set); reads PE0 either way */

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	memcpy(&out->gpe_bridge_port_tbl,
	       &entry.data.bridge_port,
	       sizeof(entry.data.bridge_port));

	entry.id = ONU_GPE_LEARNING_LIMITATION_TABLE_ID;
	entry.index = in->index;
	entry.instance = 1;

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	memcpy(&out->gpe_learning_limitation_tbl,
	       &entry.data.learning_limitation,
	       sizeof(entry.data.learning_limitation));

	return ONU_STATUS_OK;
}

bool
gpe_bridge_port_valid(struct onu_control *ctrl,
			   const uint32_t index)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.index = index;
	/*@ #FAITHFUL D-wave8: oracle @0x3b9ac stores 0x3f into entry.instance
	   (sw $2,0x14($sp), $2 = addiu $zero,0x3f), NOT 1. This matches the
	   instance both gpe_bridge_port_config_get and _set already use, so all
	   three bridge-port accessors now agree with each other and with 7.5.1.
	   The read is believed to return PE0 either way (see D-wave7 on _get),
	   so this is a faithfulness fix rather than an observable behaviour
	   change -- but the oracle's constant is the oracle's constant. */
	entry.instance = ONU_GPE_ALL_PE_MASK;

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	return entry.data.bridge_port.valid;
}

/*@* The gpe_bridge_port_cfg_get function is used to read the
 *  bridge port table and the learning limitation table
*/
enum onu_errorcode
gpe_bridge_port_cfg_get(struct onu_device *p_dev,
			const struct gpe_bridge_port_index *in,
			struct gpe_bridge_port *out)
{
	if (in->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE) {	/*@ oracle @0x3b954: sltiu 0x58 else -5 (D-wave1) */
		ONU_DEBUG_ASSERT751("gpe_bridge_port_cfg_get", 1961, "in->index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	return gpe_bridge_port_config_get(p_dev->ctrl, in, out);
}

/** The gpe_fid_add function is used to add an entry to the FID table.
*/
/** Hardware Programming Details:
    The FID table is not microcode supported.
   	See hardware coprocessor microcode documentation.
*/
/*@* #FAITHFUL D-wave8i: gpe_fwd_tables_cleanup — ORACLE @0x3571c, 0x234 (564 B), ioctl nr 49
    (FIO_GPE_FWD_TABLES_CLEANUP, _IO, no payload). Decoded TWICE and independently, by
    a4_specs/W147 and a4_specs/W149, which agree on every comparable claim.

    THE ALGORITHM, in the oracle's own order:
      lock                                    _onu_lock_get(&ctrl->gpe_fwd_lock) — return DISCARDED
      STEP 1  quiesce all bridge ports        88 == pe_tbl_cfg[1].w2 == ONU_GPE_BRIDGE_PORT_TABLE_SIZE
              read PE table 0x41, inst 0x3f, index i; bit 31 of data[0] is `valid`
              record which were valid in a 12-BYTE (96-bit) STACK bitmap, THEN clear
      STEP 2  wipe seven COP tables IN THIS ORDER   { 9, 10, 26, 27, 2, 1, 34 }
              cop_table_init(id, id) — BOTH ARGS EQUAL (`move $5,$4` in the jal's DELAY SLOT
              @0x35834). rc == 8 IS SUCCESS; rc == 0 is a SILENT early exit leaving err = 0;
              anything else is err = -4000 - rc
      STEP 3  clear the learning-limitation table  128 == cop_tbl_cfg[11].w2, COP table 11, inst 1
              read cmd 3, data[0] &= ~0xFFFF, write cmd 4
      STEP 4  re-add the default FID          all-zero entry; if rc == 0 and index != 0 -> -3099
      restore put the recorded bridge ports back; ABORTS the remainder on first failure
      return  `movn $22,$17,$17` @0x35924 == early error if any, else the late (restore) error

    ⛔ rc == 8 IS SUCCESS. Treating cop_table_init's 8 as a failure aborts the wipe half-done and
       leaves the forwarding tables in a state neither stock nor we ever produce.
    ⛔ THE BITMAP IS RECORDED BEFORE THE CLEAR, not after: a port that clears first and reads back
       restores nothing, because every port then reads invalid.
    ⚠ The oracle DISCARDS _onu_lock_get's return (W149 §7). We keep that — a signal leaves the body
       running unlocked, which is faithful; it is recorded as a hazard rather than silently fixed.
    ⚠ This is the EIGHTEENTH gpe_fwd_lock acquire site, the one 999zzzy8/999zzzy9 could not take
       because this function was still a stub. With it, we match the oracle's 18. */
/*@* #FAITHFUL-PORT(473 bridge port valid set) — 999zzzzzzzzz873, W561 §5 / W578 §30: oracle anon@0x33ef8 (144 B),
    gpe_fwd_tables_cleanup's two callers (@0x3580c with v = 0, @0x358ec with v = 1). It re-reads the row itself:
    memset, {0x41, 0x3f, i}, PE read @0x33f44 (rc -> returned, @0x33f4c), d0 bit31 := v (`ins` @0x33f60),
    intcmd(ctrl, &e, 0) = SET @0x33f68. */
static enum onu_errorcode gpe_bridge_port_valid_set(struct onu_device *p_dev, const uint32_t i,
						    const uint32_t v)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	memset(&entry, 0, sizeof(entry));
	entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3f */
	entry.index = i;
	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;
	entry.data.bridge_port.valid = v & 1;
	return gpe_table_entry_set(p_dev, &entry);
}

enum onu_errorcode gpe_fwd_tables_cleanup(struct onu_device *p_dev)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct gpe_table_entry entry;
	uint32_t bitmap[3] = { 0, 0, 0 };	/* 96 bits, oracle: 12 B on the stack */
	enum onu_errorcode err = ONU_STATUS_OK;
	enum onu_errorcode late = ONU_STATUS_OK;
	enum onu_errorcode ret;
	uint32_t i;
	static const uint32_t cop_ids[7] = { 9, 10, 26, 27, 2, 1, 34 };

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");

	/* STEP 1 — record, then quiesce. */
	for (i = 0; i < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; i++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;
		entry.instance = ONU_GPE_ALL_PE_MASK;	/*@ 0x3f, oracle @0x3b9ac */
		entry.index = i;
		ret = TABLE_GET(ctrl, &entry);
		if (ret) { err = ret; goto restore; }

		if (entry.data.bridge_port.valid) {
			bitmap[i >> 5] |= 1u << (i & 31);
			/*@ @0x3580c: the setter RE-READS the row (999zzzzzzzzz873) */
			ret = gpe_bridge_port_valid_set(p_dev, i, 0);
			if (ret) { err = ret; goto restore; }	/*@ @0x35814-0x35820 */
		}
	}

	/* STEP 2 — wipe the seven forwarding COP tables, in the oracle's order. */
	for (i = 0; i < 7; i++) {
		enum cop_errorcode crc = cop_table_init(cop_ids[i], cop_ids[i]);

		if (crc == 8)			/* 8 IS SUCCESS */
			continue;
		if (crc == 0)			/* silent early exit, err stays OK */
			goto restore;
		err = (enum onu_errorcode)(-4000 - (int)crc);
		goto restore;
	}

	/* STEP 3 — clear the learning-limitation table. */
	for (i = 0; i < ONU_GPE_LEARNING_LIMITATION_TABLE_SIZE; i++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = ONU_GPE_LEARNING_LIMITATION_TABLE_ID;	/* 11 */
		entry.instance = 1;
		entry.index = i;
		ret = TABLE_READ(ctrl, &entry);			/* cmd 3 */
		if (ret) { err = ret; goto restore; }

		entry.data.message.data[0] &= ~0xFFFFu;
		ret = gpe_table_entry_write(p_dev, &entry);	/* cmd 4 */
		if (ret) { err = ret; goto restore; }
	}

	/* STEP 4 — re-add the default FID; it MUST land at index 0. */
	memset(&entry, 0, sizeof(entry));
	ret = gpe_fid_add(p_dev, &entry);
	if (ret == ONU_STATUS_OK && entry.index != 0)
		ret = (enum onu_errorcode)(-3099);
	if (ret) {
		ONU_DEBUG_ERR("Default FID add failed, ret=%d", ret);
		err = ret;
	}

restore:
	for (i = 0; i < ONU_GPE_BRIDGE_PORT_TABLE_SIZE; i++) {
		if (!(bitmap[i >> 5] & (1u << (i & 31))))
			continue;
		/*@ @0x358ec, v = 1; its rc (a failed READ included — ours used to answer -1 there) is `late`
		   (`move $22,$2` @0x358f8), and a failure ABORTS the rest, as the oracle does */
		ret = gpe_bridge_port_valid_set(p_dev, i, 1);
		if (ret) { late = ret; break; }
	}

	onu_lock_release(&ctrl->gpe_fwd_lock);
	return err ? err : late;
}

enum onu_errorcode gpe_fid_add(	struct onu_device *p_dev,
				struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	memcpy(&(entry.data.message.data[0]), &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	ret = general_add(p_dev, &entry,
			  ONU_GPE_FID_HASH_TABLE_ID,
			  ONU_GPE_FID_ASSIGNMENT_TABLE_ID);
	/*@ #FAITHFUL (W42 §8.1b, oracle gpe_fid_add @0x356b4-0x356bc): UNCONDITIONAL --
	   those instructions sit between the `jal' at 0x356ac and the epilogue at
	   0x356c0 and nothing branches over them, so the index is published on EVERY
	   return path. ⚠ The `const' had to go for this: `entry.index' does not exist
	   as a value at this level otherwise, which is exactly WHY the 4.5.0 scan in
	   gpe_vlan_fid_add was never removable.
	   ⚠ ABI-safe: FIO_GPE_FID_ADD (0x8054050b) is _IOW with size_out 0, so nothing
	   is copied back to userland, and the handler tables cast through
	   (onu_function1_t), so the const drop is invisible to the wiring. */
	in->index = entry.index;
	return ret;
}

/** The gpe_fid_delete function is used to delete an entry of the FID table.
*/
/** Hardware Programming Details:
	The FID table is not microcode supported.
	See hardware coprocessor microcode documentation.
*/
enum onu_errorcode gpe_fid_delete(struct onu_device *p_dev,
				  const struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	memcpy(&(entry.data.message.data[0]), &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	return general_delete(p_dev, &entry,
			      ONU_GPE_FID_HASH_TABLE_ID,
			      ONU_GPE_FID_ASSIGNMENT_TABLE_ID,
			      NULL);	/*@ #FAITHFUL D-wave8e: oracle checks only in long_fwd_delete */
}

/** The gpe_fid_get function is used to get an entry of the FID table.
*/
/** Hardware Programming Details:
	The FID table is not microcode supported.
	See hardware coprocessor microcode documentation.
*/
enum onu_errorcode gpe_fid_get(struct onu_device *p_dev,
			       const struct gpe_table_entry *in,
			       struct gpe_table_entry *out)
{
	struct gpe_table_entry entry;
	uint32_t tbl_index;
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret;

	/* search if HASH exists */
	entry.id = ONU_GPE_FID_HASH_TABLE_ID;
	entry.index = 0;
	memcpy(&(entry.data.message.data[0]),
	       &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	if (entry.result == COP_STATUS_SUCCESS) {
		/* if HASH is found, extract start index */
		tbl_index = (entry.data.message.data[0] >> ONU_GPE_COP_NEXT_POS)
							& ONU_GPE_COP_NEXT_MSK;
	} else {
		return ONU_STATUS_ERR;
	}

	/* search for table entry */
	entry.id = ONU_GPE_FID_ASSIGNMENT_TABLE_ID;
	entry.index = tbl_index;
	memcpy(&(entry.data.message.data[0]), &(in->data.message.data[0]),
	       sizeof(entry.data.message));

	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	if (entry.result == COP_STATUS_SUCCESS) {
		/* table entry found, entry exists  */
		memcpy(&(out->data.message.data[0]),
		       &(entry.data.message.data[0]),
		       sizeof(entry.data.fwd_id));
		/*@ #FAITHFUL (W42 §8.2, oracle gpe_fid_get @0x3bb2c/0x3bb30): the oracle
		   publishes the ROW INDEX beside the 8 data bytes. The memcpy half was
		   already faithful (both sides move 8 bytes); only this was missing, and
		   without it gpe_vlan_fid_get has nothing correct to report. */
		out->index = entry.index;

		return ONU_STATUS_OK;
	} 

	return GPE_STATUS_NOT_AVAILABLE;
}


/** The gpe_ext_vlan_set function is used to set an entry to the tables:
 	extended_vlan_tbl
	vlan_rule_tbl
	vlan_treatment_tbl
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_set(struct onu_device *p_dev,
				    const struct gpe_ext_vlan *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint16_t vlan, vlan_idx;

	if (param->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_set", 2070, "param->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->max_vlans > ONU_GPE_MAX_VLANS) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_set", 2071, "param->max_vlans > ONU_GPE_MAX_VLANS");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->num_valid_rules > param->max_vlans) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_set", 2072, "param->num_valid_rules > param->max_vlans");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ #FAITHFUL 999zzzo — the VLAN RULE table pointer must START a 4-word COP
	   block. Oracle gpe_ext_vlan_set @0x336a8-0x336dc:
	       336a8  sltiu $6,$5,0x4        ; $5 = entry_width>>5; skip if >= 4
	       336c8  divu  $zero,4,$5       ; entries per block
	       336d0  divu  $zero,$7,$5      ; pointer / entries-per-block
	       336d4  mfhi  $3
	       336d8  bnez  $3,<err>
	       336dc  addiu $2,$zero,-0x10a0 ; DELAY SLOT: -4256, and NO debug print
	   The checked value is assembled at 0x33684-0x336c0 as
	   `lbu(param+0xc) & 0x3f) << 8 | lbu(param+0xd)` — verified against our own
	   layout: extended_vlan_tbl is at +8, its word 1 at +0xc holds
	   {valid:1, unused2:1, vlan_rule_table_pointer:14, ...} big-endian, so the
	   0x3f mask is exactly "drop valid and unused2" and the pair is the 14-bit
	   pointer. The table is cop_tbl_cfg+0x3fc = entry 42 = ONU_GPE_VLAN_RULE_TABLE_ID
	   ((5 << 3) | 2), field +12 = entry_width, with sizeof(struct sce_table_cfg) 24.
	   ⚠ `ew != 0` IS AN ADDITION TO THE ORACLE, deliberately: its `divu 4, ew`
	   would divide by zero if cop_table_init ever left entry_width at 0. Stated
	   as a non-faithfulness rather than hidden. */
	{
		uint32_t ew = cop_tbl_cfg[ONU_GPE_VLAN_RULE_TABLE_ID].entry_width / 32;

		if (ew != 0 && ew < 4 &&
		    (param->extended_vlan_tbl.vlan_rule_table_pointer % (4 / ew)) != 0)
			return GPE_STATUS_COP_INDEX_ALIGNMENT;
	}

	/*@ #FAITHFUL-DEVIATION(ext vlan rule ptr bound) — DEVIATIONS §A (W677 item 2, W673 §1.2): the rule/treatment rows written below are
	   ptr .. ptr + max_vlans - 1 (+ one padding row at ptr + max_vlans when that is odd) of two 1024-row tables
	   (ids 42/43). 7.5.1 (@0x33584) never bounds the 14-bit pointer against them; the COP layer's row bound (A70,
	   <= 0x3FF) then fails a row write half way, after the extended-VLAN row and the rows below 1024 are written.
	   Rejected here, before any write, with this function's own range literal; silent, like A70. In range identical. */
	if (param->extended_vlan_tbl.vlan_rule_table_pointer >= ONU_GPE_VLAN_RULE_TABLE_SIZE ||
	    (uint32_t)param->extended_vlan_tbl.vlan_rule_table_pointer + param->max_vlans >
							ONU_GPE_VLAN_RULE_TABLE_SIZE)
		return ONU751_VALUE_RANGE_ERR;

	/* 1.) table entry set with idx on extended vlan table */
	entry.id = ONU_GPE_EXTENDED_VLAN_TABLE_ID;
	entry.index = param->index;
	memcpy(&entry.data.extended_vlan, &param->extended_vlan_tbl,
	       sizeof(entry.data.extended_vlan));

	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret || entry.result != COP_STATUS_SUCCESS)
		return ret;

	/* 2.) perform multiple table entry set on VLAN rule and treatment
		table starting with index vlan_table_index and increment */
	entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer;
	for (vlan = 0; vlan < param->max_vlans; vlan++) {
		/* write VLAN rule table */
		entry.id = ONU_GPE_VLAN_RULE_TABLE_ID;

		if (vlan < param->num_valid_rules) {
			memcpy(&entry.data.vlan_rule,
			       &(param->vlan_rule_tbl[vlan]),
			       sizeof(entry.data.vlan_rule));

			entry.data.vlan_rule.valid = 1; /* always valid */
			entry.data.vlan_rule.end = 0;
		} else {
			memset(&entry.data.vlan_rule, 0,
			       sizeof(entry.data.vlan_rule));
		}

		if (vlan >= param->num_valid_rules - 1)
			entry.data.vlan_rule.end = 1;

#ifdef ONU_COP_BUGFIX
		/*@ #FAITHFUL-999zzzzhf: the WORKAROUND stays, its announce goes -- ours-only, 0
		   occurrences in the oracle. */
		entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer +
			      vlan;
		ret = gpe_table_entry_write(p_dev, &entry);
#else
		ret = gpe_table_entry_add(p_dev, &entry);
#endif

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;

		/* write VLAN treatment table */
		entry.id = ONU_GPE_VLAN_TREATMENT_TABLE_ID;
		entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer;

		if (vlan < param->num_valid_rules) {
			memcpy(&entry.data.vlan_treatment,
			       &(param->vlan_treatment_tbl[vlan]),
			       sizeof(entry.data.vlan_treatment));

			entry.data.vlan_treatment.valid = 1; /* always valid */
		} else {
			memset(&entry.data.vlan_treatment, 0,
			       sizeof(entry.data.vlan_treatment));
		}

#ifdef ONU_COP_BUGFIX
		/*@ #FAITHFUL-999zzzzhf: the WORKAROUND stays, its announce goes -- ours-only, 0
		   occurrences in the oracle. */
		entry.index = param->extended_vlan_tbl.vlan_rule_table_pointer +
			      vlan;
		ret = gpe_table_entry_write(p_dev, &entry);
#else
		ret = gpe_table_entry_add(p_dev, &entry);
#endif

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;
	}

	entry.id = ONU_GPE_VLAN_RULE_TABLE_ID;
	entry.index ++;
	vlan_idx = 2 - (entry.index & 0x1);
	if (vlan_idx < 2) {
		for (vlan = 0; vlan < vlan_idx; vlan++) {
			entry.data.vlan_rule.valid = 0; /* not valid */
			entry.data.vlan_rule.end = 0;
			ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_WRITE);
			entry.index++;

			if (ret || entry.result != COP_STATUS_SUCCESS)
				return ret;
		}
	}

	/* Store max VLANs track for the specified entry. */
	ctrl->vlan_max_track[param->index] = param->max_vlans;

	return ONU_STATUS_OK;
}

/** The gpe_ext_vlan_get function is used to get an entry from the tables:
 	extended_vlan_tbl
	vlan_rule_tbl
	vlan_treatment_tbl
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_get(struct onu_device *p_dev,
				    const struct gpe_ext_vlan_index *in,
				    struct gpe_ext_vlan *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint16_t vlan;
	uint16_t valid_vlan;
	uint32_t end, valid, max_vlans;
	uint16_t vlan_rule_table_pointer;

	if (in->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_ext_vlan_get", 2185, "in->index >= ONU_GPE_EXTENDED_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	max_vlans = ctrl->vlan_max_track[in->index];

	/* 1.) table entry get with idx on extended VLAN table */
	entry.id = ONU_GPE_EXTENDED_VLAN_TABLE_ID;
	entry.index = in->index;
	ret = TABLE_GET(ctrl, &entry);


	if (ret || entry.result != COP_STATUS_SUCCESS)
		return ret;

	memcpy( &out->extended_vlan_tbl, &entry.data.extended_vlan,
		sizeof(entry.data.extended_vlan));

	memset(out->vlan_rule_tbl, 0, sizeof(out->vlan_rule_tbl));
	memset(out->vlan_treatment_tbl, 0, sizeof(out->vlan_treatment_tbl));

	out->num_valid_rules = 0;

	if (entry.data.extended_vlan.valid == 0)
		return ONU_STATUS_OK;

	vlan_rule_table_pointer =
		entry.data.extended_vlan.vlan_rule_table_pointer;

	/* 2.) perform multiple table entry get on VLAN rule and treatment table
	       and check for valid bits, stop at end bit */
	valid_vlan = 0;
	for (vlan = 0; vlan < max_vlans; vlan++) {

		entry.id = ONU_GPE_VLAN_RULE_TABLE_ID;
		entry.index = vlan_rule_table_pointer + vlan;

#ifdef ONU_COP_BUGFIX
		/*@ #FAITHFUL-999zzzzhf: the WORKAROUND stays, its announce goes -- ours-only, 0
		   occurrences in the oracle. */
		ret = TABLE_READ(ctrl, &entry);
#else
		ret = TABLE_GET(ctrl, &entry);
#endif

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;

		end = entry.data.vlan_rule.end;
		valid = entry.data.vlan_rule.valid;

		/* vlan_rule and vlan_treatment is always in sync */
		if (valid) {

			valid_vlan++;

			memcpy(	&(out->vlan_rule_tbl[vlan]),
				&entry.data.vlan_rule,
				sizeof(entry.data.vlan_rule));

			entry.id = ONU_GPE_VLAN_TREATMENT_TABLE_ID;
			entry.index = vlan_rule_table_pointer + vlan;

#ifdef ONU_COP_BUGFIX
			/*@ #FAITHFUL-999zzzzhj: the FOURTH site of this ours-only announce, missed by
			   999zzzzhf because it is indented THREE tabs where the other three use two,
			   so an exact-text edit with count=3 matched only those. Workaround kept,
			   announce removed, same as the others.
			   ⚠ The lesson is about the EDIT, not the code: a whitespace-exact anchor is
			   the right tool for patch generation and the wrong tool for a SWEEP. When
			   removing every instance of something, count the instances with a
			   whitespace-insensitive grep FIRST and check the number against what the
			   edit consumed. */
			ret = TABLE_READ(ctrl, &entry);
#else
			ret = TABLE_GET(ctrl, &entry);
#endif

			if (ret || entry.result != COP_STATUS_SUCCESS)
				return ret;

			memcpy(	&(out->vlan_treatment_tbl[vlan]),
				&entry.data.vlan_treatment,
				sizeof(entry.data.vlan_treatment));

			if (end)
				break;
		}
	}

	out->num_valid_rules = valid_vlan;
	out->max_vlans = max_vlans;

	return ONU_STATUS_OK;
}

/** The gpe_ext_vlan_do function is used to perform a microcode sequence
	on the table:
 	extended_vlan_tbl
	vlan_rule_tbl
	vlan_treatment_tbl
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_do(struct onu_device *p_dev,
				   const struct gpe_table_entry *in,
				   struct gpe_table_entry *out)
{
	struct gpe_table_entry entry;
	enum cop_errorcode cop_ret;
	uint32_t cop_id;

	cop_id = GPE_TABLE_COP(ONU_GPE_EXTENDED_VLAN_TABLE_ID),

	entry.id = GPE_TABLE_ID(ONU_GPE_EXTENDED_VLAN_TABLE_ID);
	entry.instance = cop_id;
	entry.index = in->index;
	memcpy(&(entry.data.message.data[0]),
	       &(in->data.message.data[0]),
	       sizeof(entry.data.extended_vlan_in));

	ONU_DEBUG_MSG("[TSE5] SingleTagged:   0x%1x",
			entry.data.extended_vlan_in.SingleTagged);
	ONU_DEBUG_MSG("[TSE5] MultipleTagged: 0x%1x",
			entry.data.extended_vlan_in.MultipleTagged);

	ONU_DEBUG_MSG("[TSE5] rETY:           0x%04x",
			entry.data.extended_vlan_in.rETY);
	ONU_DEBUG_MSG("[TSE5] riPCP:          0x%1x,    riDEI: 0x%1x, "
		      "riVID: 0x%03x, riTPID: 0x%04x",
			entry.data.extended_vlan_in.riPCP,
			entry.data.extended_vlan_in.riDEI,
			entry.data.extended_vlan_in.riVID,
			entry.data.extended_vlan_in.riTPID);
	ONU_DEBUG_MSG("[TSE5] roPCP:          0x%1x,    roDEI: 0x%1x, "
		      "roVID: 0x%03x, roTPID: 0x%04x",
			entry.data.extended_vlan_in.roPCP,
			entry.data.extended_vlan_in.roDEI,
			entry.data.extended_vlan_in.roVID,
			entry.data.extended_vlan_in.roTPID);

	cop_ret = cop_table_entry_exec(&entry, 96, IF_VLAN_TRANSLATE);

	memcpy(	&(out->data.message.data[0]),
			&(entry.data.message.data[0]),
			sizeof(entry.data.extended_vlan_out));

	out->index = entry.index;

	if (cop_ret != COP_STATUS_SUCCESS)
		return cop_to_onu_errorcode(cop_ret, &entry);

	ONU_DEBUG_MSG("[TSE5] DSCP_TablePtr:   0x%1x",
			entry.data.extended_vlan_out.DSCP_TablePointer);
	ONU_DEBUG_MSG("[TSE5] discard:         0x%1x",
			entry.data.extended_vlan_out.discard);

	ONU_DEBUG_MSG("[TSE5] tatag:           0x%1x,       tbtag: 0x%1x,    "
		      "totag: 0x%1x,     titag: 0x%1x",
			entry.data.extended_vlan_out.tatag,
			entry.data.extended_vlan_out.tbtag,
			entry.data.extended_vlan_out.totag,
			entry.data.extended_vlan_out.titag);

	ONU_DEBUG_MSG("[TSE5] tbdscptopcp:  0x%1x",
			entry.data.extended_vlan_out.tbdscptopcp);
	ONU_DEBUG_MSG("[TSE5] tadscptopcp:  0x%1x",
			entry.data.extended_vlan_out.tadscptopcp);

	ONU_DEBUG_MSG("[TSE5] taVID:        0x%03x, taDEI:  0x%1x, "
		      "taPCP: 0x%1x, taTPID: 0x%04x",
			entry.data.extended_vlan_out.taVID,
			entry.data.extended_vlan_out.taDEI,
			entry.data.extended_vlan_out.taPCP,
			entry.data.extended_vlan_out.taTPID);

	ONU_DEBUG_MSG("[TSE5] tbVID:        0x%03x, tbDEI:  0x%1x, "
		      "tbPCP: 0x%1x, tbTPID: 0x%04x",
			entry.data.extended_vlan_out.tbVID,
			entry.data.extended_vlan_out.tbDEI,
			entry.data.extended_vlan_out.tbPCP,
			entry.data.extended_vlan_out.tbTPID);

	return ONU_STATUS_OK;
}

/** The gpe_ext_vlan_cfg_set function is used to configure the custom match.
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_custom_set(struct onu_device *p_dev,
					   const struct gpe_ext_vlan_custom *in)
{
	struct gpe_table_entry entry;
	enum cop_errorcode ret;
	uint32_t reg_cnt, cop_id;
	uint32_t *temp;

	entry.id = 0;

	cop_id = GPE_TABLE_COP(ONU_GPE_EXTENDED_VLAN_TABLE_ID);
	temp = (uint32_t *)in;

	for (reg_cnt = 0; reg_cnt < 8; reg_cnt++) {

		entry.index = (uintptr_t)COPLINK_COP_CUSTOM0 + reg_cnt;
		entry.instance = cop_id;

		memcpy(	&(entry.data.message.data[0]), temp, 4);
		temp++;

		ret = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);

		if (ret != COP_STATUS_SUCCESS)
			return ONU_STATUS_ERR;
	}

	return ONU_STATUS_OK;
}


/** The gpe_ext_vlan_cfg_get function is used to get the
    configuration for the custom match.
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_ext_vlan_custom_get(struct onu_device *p_dev,
					   struct gpe_ext_vlan_custom *out)
{
	struct gpe_table_entry entry;
	enum cop_errorcode ret;
	uint32_t reg_cnt, cop_id;
	uint32_t *temp;

	entry.id = 0;

	cop_id = GPE_TABLE_COP(ONU_GPE_EXTENDED_VLAN_TABLE_ID);
	temp = (uint32_t *)out;

	for (reg_cnt = 0; reg_cnt < 8; reg_cnt++) {

		entry.index = (uintptr_t)COPLINK_COP_CUSTOM0 + reg_cnt;
		entry.instance = cop_id;

		ret = cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);

		if (ret != COP_STATUS_SUCCESS)
			return ONU_STATUS_ERR;

		memcpy(	temp, &(entry.data.message.data[0]), 4);
		temp++;
	}

	return ONU_STATUS_OK;
}

/** The gpe_short_fwd_add function is used to add
	an entry to the short forwarding table.

	Use this function to add an entry to any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
/*@ #FAITHFUL D-wave8g TIER A (W148 §7.1 A1): the LOCK-FREE inner worker. Its non-handler caller,
   the 4.5.0 `gpe_short_fwd_mc_port_add_modify', is gone since 999zzzzy4 (the multicast create now
   goes through drv_onu_gpe.c sub36c24_full, which calls gpe_table_entry_do(IF_FWD_ADD) itself, as
   the oracle's anon@0x36c24 calls anon@0x2c820). The split is kept: the oracle's gpe_short_fwd_add
   @0x2cefc is a lock around ONE call, and nothing is gained by folding it. W148 C1 still applies to
   any future non-handler caller: it must call THIS, never the acquiring handler. */
STATIC enum onu_errorcode gpe_short_fwd_add_nolock(struct onu_device *p_dev,
						   struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_SHORT_FWD_TABLE_MAC_ID;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	return gpe_table_entry_do(p_dev, &entry, IF_FWD_ADD);
}

/*@ #FAITHFUL D-wave8g: the ioctl HANDLER. ORACLE gpe_short_fwd_add @0x2cefc (92 B):
   acquire @0x2cf24, release @0x2cf38, with the return code captured in the release's
   DELAY SLOT @0x2cf3c. The acquire lives at exactly ONE level -- the handler -- and
   nothing reachable below it may acquire (W148 §7.4). */
enum onu_errorcode gpe_short_fwd_add(struct onu_device *p_dev,
				     struct gpe_table_entry *in)
{
	enum onu_errorcode ret;

	_onu_lock_get(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = gpe_short_fwd_add_nolock(p_dev, in);
	onu_lock_release(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock);
	return ret;
}

/** The gpe_short_fwd_delete function is used to delete
	an entry from the short forwarding table.

	Use this function to delete an entry from any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
/*@ #FAITHFUL D-wave8g: the ioctl HANDLER. ORACLE gpe_short_fwd_delete @0x35f60 (108 B):
   acquire @0x35f90, release @0x35fa8.
   #FAITHFUL-PORT(999zzzzy6) (W417 S4, W421 §1 C1/C2): between them the oracle calls anon@0x35ea8 with the
   ioctl's own entry (`move $5,$18' in the delay slot @0x35fa0) -- drv_onu_gpe.c short_fwd_row_delete: the
   (9,10) probe on the entry's key words, its rc on a miss, then label 5 at the MATCHED index with the WIRE id
   (bounded there: DEVIATIONS §A `short fwd delete id bound'). The lock-free inner that stood here,
   gpe_short_fwd_delete_nolock, forced id 10 and sent label 5 with index 0 and no probe (W145 §B.4, W420 F2);
   its other caller left with 999zzzzy4, and it is gone. */
enum onu_errorcode gpe_short_fwd_delete(struct onu_device *p_dev,
					struct gpe_table_entry *in)
{
	enum onu_errorcode ret;

	_onu_lock_get(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_row_delete(p_dev, in);
	onu_lock_release(&((struct onu_control *)p_dev->ctrl)->gpe_fwd_lock);
	return ret;
}

/** The gpe_short_fwd_relearn function is used to relearn
	an entry to the short forwarding table.

	Use this function to relearn an entry to any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
enum onu_errorcode gpe_short_fwd_relearn(struct onu_device *p_dev,
					 struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_SHORT_FWD_TABLE_MAC_ID;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	return gpe_table_entry_do(p_dev, &entry, IF_FWD_RELEARN);
}


/** The gpe_short_fwd_forward function is used to forward
	an entry to the short forwarding table.

	Use this function to relearn an entry to any of these tables:
	ONU_GPE_SHORT_FWD_TABLE_MAC_ID
	ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_ID
	ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID
*/
/** Hardware Programming Details:
	The short forwarding tables are microcode supported.
*/
enum onu_errorcode gpe_short_fwd_forward(struct onu_device *p_dev,
					 struct gpe_table_entry *in)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_SHORT_FWD_TABLE_MAC_ID;
	entry.index = 0;
	memcpy( &(entry.data.message.data[0]), &(in->data.message.data[0]),
		sizeof(entry.data.message));

	return gpe_table_entry_do(p_dev, &entry, IF_FWD_FORWARD);
}

/*@ #FAITHFUL-PORT(999zzzzy4) (W401 GPE-20 + W402 CLI-13; spec W416, implementation W420): the six short-forward
   MULTICAST PORT handlers (gpe_short_fwd_{mac,ipv4}_mc_port_{add,delete,modify}) and the 4.5.0 engine they ran on
   (is_mac_mc, gpe_short_fwd_mc_match, gpe_short_fwd_mc_port_add_modify, gpe_short_fwd_mc_port_delete) are GONE
   from this file. The handlers live in drv_onu_gpe.c §7b on the oracle-derived bodies they share with the
   long-forward and filter verbs (sub367c0_lookup = anon@0x367c0, mc_capability_bitmask = anon@0x32280,
   sub36c24_full = anon@0x36c24) plus a port of the oracle's short delete worker anon@0x38838. §7b's header lists
   what the deleted copy did differently; the one-line version is that its worker's port-map formals were swapped,
   three of its four structs were 4.5.0's, and MODIFY could never remove a port. is_mac_mc moved verbatim. */

enum onu_errorcode gpe_aging_trigger_set(struct onu_control *ctrl)
{
	uint8_t cmd[SSB_CMD_AGING_SIZE] = {0};

	cmd[0] = (uint8_t)GPE_SCE_CMD_AGING;

	if (ssb_cmd_write(ctrl->gpe_aging_trigger.lsa, sizeof(cmd), cmd) != 0)
		return GPE_STATUS_ERR;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_aging_time_set_debug(struct onu_device *p_dev,
					    const struct sce_aging_time *in)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	enum cop_errorcode cop_ret;
	struct gpe_table_entry entry;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	entry.id = 0;
	entry.instance = ONU_GPE_COP_FWD;
	entry.index = (uintptr_t)COPLINK_COP_GLOBAL3;
	/* Prescale value calculation:
	 *
	 * Formula:
	 * time_tick = aging_time [s] / 128
	 * base_tick = 0.006711 s
	 * prescale_factor = time_tick / base_tick
	 *
	 * Implementation:
	 * time_tick = aging_time / 128
	 * prescale_factor = aging_time / 128 / 0.006711 = aging_time * 1.1641
	 *
	 * Nearest integer with shift:
	 * 1.1641 * 2^8 = 298,0...
	 * prescale_factor = aging_time * 298 >> 8
	 */

	/* check max range: 15,6 [h] * 3600 */
	if (in->aging_time > ONU_GPE_COP_AGE_MAX) {
		ONU_DEBUG_ASSERT751("gpe_aging_time_set_debug", 4228, "in->aging_time > ONU_GPE_COP_AGE_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	ONU_DEBUG_MSG("age time: %u", in->aging_time);

	prescale = (uint16_t)onu_round_div(
				((uint32_t)in->aging_time) *
					ONU_GPE_COP_PSCALE_FAC_SET,
				ONU_GPE_COP_PSCALE_DIV_SET);

	entry.data.message.data[0] = prescale;

	cop_ret = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);
	if (cop_ret != COP_STATUS_SUCCESS)
		return GPE_STATUS_ERR;

#ifdef ONU_COP_BUGFIX
	if (is_falcon_chip_a12()) {
#endif

		if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL) {
			ctrl->gpe_aging_trigger.lsa = fsqm_segment_alloc();
			/*@ #FAITHFUL-999zzzzhc: DOUBLE REPORTING, and the oracle reports it ONCE --
			   inside the allocator. 7.5.1's own message is "ooops, can't get enough
			   segments" and it is emitted by fsqm_segment_alloc @0x53b6c itself, so a
			   call-site print here is an ours-only second line for one failure. Same
			   shape as 999zzzzc6, which removed the ours-only half of this exact
			   message elsewhere; ours also spelt it differently ("segment", no
			   "enough"), which is why it read as a separate literal. */
			if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL)
				return GPE_STATUS_ERR;
		}

		ret = gpe_aging_trigger_set(ctrl);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("Aging Process Trigger failed!");
			return ret;
		}

		fsqm_segment_free(ctrl->gpe_aging_trigger.lsa,
				  ctrl->gpe_aging_trigger.lsa, 1, 0);
		ctrl->gpe_aging_trigger.lsa = ONU_GPE_LLT_NIL;

#ifdef ONU_COP_BUGFIX
	}
#endif

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-PORT (task #132 residue): the 7.5.1 aging-time pair, SPLIT as the oracle splits it.
   4.5.0 had ONE function; 7.5.1 has gpe_aging_time_set@0x3bdd0 (validate + store + GATED apply) and
   gpe_aging_time_modify@0x3bc8c (the COP write + trigger/timer work), and the split point IS the
   deferred-apply mechanism #132's callee diff found missing from gpe_low_level_modules_enable.

   THE STORED AGING TIME = oracle onu_control+0x12FF8. Access set enumerated EXHAUSTIVELY with
   ./ctx_access.py --ctrl 0x12ff8 (5 accesses, every addressing form):
       gpe_low_level_modules_enable  @0x228d4 READ   @0x228e0 CLEAR
       gpe_cfg_get                   @0x22b6c READ          <- it is REPORTED to userspace
       gpe_aging_time_set            @0x3be54 READ   @0x3be70 WRITE
   so it is NOT merely a "pending" flag as the #132 note called it: it is the configured aging time
   that `onu gpecg` reports, and gpellme consumes-and-clears it as the apply-on-enable trigger.
   ctrl+0x1xxxx does not map in our layout, so it lives here -- module-global rather than file-static
   because gpe_cfg_get in drv_onu_gpe.c is one of the oracle's own three readers.

   THE APPLY GATE = oracle onu_control+0xE938, and WE ALREADY HAVE IT: ./ctx_access.py --ctrl 0xe938
   gives exactly 3 accesses -- onu_is_initialized (read), gpe_low_level_modules_enable (write 1),
   gpe_aging_time_set (read) -- and the oracle's onu_is_initialized is `lbu $2,-0x16c8($2)` off
   onu_control, byte-for-byte our `onu_control[0].init`. So this uses ctrl->init and does NOT invent
   a second name for one piece of state (#124's lesson). */
uint32_t gpe_aging_time_stored;		/*@ oracle onu_control+0x12FF8 */

/*@* Apply an aging time to the hardware. #FAITHFUL-PORT: oracle gpe_aging_time_modify@0x3bc8c, 324 B.

    ⚠ THE ARITHMETIC LOOKS DIFFERENT FROM THE ORACLE'S AND IS IDENTICAL -- do not "fix" it. The
    oracle emits `(aging*125) >> 4` (sll 7 / sll 2 / subu / addu / ext 4,25 at 0x3bd04-0x3bd18); our
    source says `(aging*1000) >> 7`. 1000/128 == 125/16 == 7.8125, and since a*1000 = a*125*8,
    floor(8x/128) == floor(x/16) for every non-negative integer, so they agree on ALL inputs -- GCC
    strength-reduced the vendor's constant. The prescale likewise: the oracle's
    onu_round_div(aging*298, 0x100) is exactly ONU_GPE_COP_PSCALE_FAC_SET=298 / _DIV_SET=256, and
    `prescale` (line 56 of this file) is already the oracle's u16 shadow at .bss+0x5780 (`sh $2,
    0x5780($5)` @0x3bcec), written before the COP write on both sides.
    ⚠ NOT CHANGED HERE, deliberately, so this image tests one variable: the oracle returns -3099
    where we return GPE_STATUS_ERR on a failed COP write and a failed fsqm_segment_alloc; and the
    ONU_COP_BUGFIX / is_falcon_chip_a11() bracket below is 4.5.0-ONLY (the oracle has no chip guard
    here at all). Removing that bracket is an errata decision of task #39's kind, on its own. */
static enum onu_errorcode gpe_aging_time_modify(struct onu_device *p_dev,
						uint32_t aging_time)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	enum cop_errorcode cop_ret;
	struct gpe_table_entry entry;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	entry.id = 0;
	entry.instance = ONU_GPE_COP_FWD;
	entry.index = (uintptr_t)COPLINK_COP_GLOBAL3;
	/* Prescale value calculation:
	 *
	 * Formula:
	 * time_tick = aging_time [s] / 128
	 * base_tick = 0.006711 s
	 * prescale_factor = time_tick / base_tick
	 *
	 * Implementation:
	 * time_tick = aging_time / 128
	 * prescale_factor = aging_time / 128 / 0.006711 = aging_time * 1.1641
	 *
	 * Nearest integer with shift:
	 * 1.1641 * 2^8 = 298,0...
	 * prescale_factor = aging_time * 298 >> 8
	 */

	/*@ The range check lives in gpe_aging_time_set now, exactly as the oracle splits it: only the
	   SETTER validates (@0x3bdf8 `sltu $2,$6,0xdb61`), and _modify is also reached from gpellme,
	   where the value was already validated on its way into the store.
	   #FAITHFUL-999zzzzt2: the "age time: %u" MSG belongs to the SETTER (oracle @0x3be34-0x3be40); the
	   oracle's _modify @0x3bc8c carries exactly one literal, $LC349 "Aging Process Trigger
	   failed!". */

	prescale = (uint16_t)onu_round_div(
				aging_time * ONU_GPE_COP_PSCALE_FAC_SET,
				ONU_GPE_COP_PSCALE_DIV_SET);

	entry.data.message.data[0] = prescale;

	cop_ret = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);
	if (cop_ret != COP_STATUS_SUCCESS)
		return GPE_STATUS_ERR;

#ifdef ONU_COP_BUGFIX
	if (!is_falcon_chip_a11()) {
#endif
	onu_timer_stop(ONU_TIMER_AGING_TRIG);

	ctrl->gpe_aging_trigger.ttrig = (aging_time * 1000) >> 7;

	if (ctrl->gpe_aging_trigger.ttrig) {
		if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL) {
			ctrl->gpe_aging_trigger.lsa = fsqm_segment_alloc();
			/*@ #FAITHFUL-999zzzzhc: DOUBLE REPORTING, and the oracle reports it ONCE --
			   inside the allocator. 7.5.1's own message is "ooops, can't get enough
			   segments" and it is emitted by fsqm_segment_alloc @0x53b6c itself, so a
			   call-site print here is an ours-only second line for one failure. Same
			   shape as 999zzzzc6, which removed the ours-only half of this exact
			   message elsewhere; ours also spelt it differently ("segment", no
			   "enough"), which is why it read as a separate literal. */
			if (ctrl->gpe_aging_trigger.lsa == ONU_GPE_LLT_NIL)
				return GPE_STATUS_ERR;
		}

		ret = gpe_aging_trigger_set(ctrl);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("Aging Process Trigger failed!");
			return ret;
		}

		onu_timer_start(ONU_TIMER_AGING_TRIG,
				ctrl->gpe_aging_trigger.ttrig);
	} else {
		fsqm_segment_free(ctrl->gpe_aging_trigger.lsa,
				  ctrl->gpe_aging_trigger.lsa, 1, 0);
		ctrl->gpe_aging_trigger.lsa = ONU_GPE_LLT_NIL;
	}

#ifdef ONU_COP_BUGFIX
	}
#endif

	return ONU_STATUS_OK;
}
/*@* Configure the SCE aging time. #FAITHFUL-PORT: oracle gpe_aging_time_set@0x3bdd0, 224 B.

    The oracle does FOUR things and only the last touches hardware:
      1. RANGE  `aging_time < 0xDB61` (56161) else **literal -5** (@0x3bdf8 / @0x3be30). Our
                ONU_GPE_COP_AGE_MAX is 56160 -- the same boundary -- and ONU751_VALUE_RANGE_ERR is -5.
      2. DEDUPE if the stored value already equals the request, return 0 having done NOTHING
                (@0x3be54 lw / @0x3be58 bne / @0x3be60 return 0).
      3. STORE  the new value ⚠ **UNCONDITIONALLY**: @0x3be70 `sw $2,0x2ff8($3)` sits in the DELAY
                SLOT of @0x3be6c `beqz $4` (the gate test), so the value is recorded whether or not
                it can be applied yet. Getting this wrong in either direction changes what
                gpe_cfg_get reports and whether gpellme has anything to drain.
      4. APPLY  only if the gate byte is set (`lbu $4,-0x16c8($3)` = ctrl->init), by TAIL-CALLING
                gpe_aging_time_modify (@0x3be90 `j`). Otherwise return 0 with the value merely
                stored, for gpellme to apply when the low-level modules come up.

    ⇒ OUR OLD CODE HAD NEITHER HALF: it applied immediately and unconditionally and stored nothing.
      An aging time set BEFORE the modules were enabled was pushed at hardware that was not ready and
      then never re-applied; one set after was never recorded, so gpe_cfg_get had nothing to report. */
enum onu_errorcode gpe_aging_time_set(struct onu_device *p_dev,
				      const struct sce_aging_time *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	/* check max range: 15,6 [h] * 3600 */
	if (in->aging_time > ONU_GPE_COP_AGE_MAX) {
		/*@ #FAITHFUL-999zzzzt2 (W325 wave 2): ORACLE @0x3be04-0x3be28 prints the violated condition at
		   level 2 (onu_debug_print(2, "%s [%d] : %s", "gpe_aging_time_set", 4318, $LC228))
		   before the -5 in the j's delay slot @0x3be30. Ours was silent. */
		ONU_DEBUG_ASSERT751("gpe_aging_time_set", 4318, "in->aging_time > ONU_GPE_COP_AGE_MAX");
		return ONU751_VALUE_RANGE_ERR;		/*@ oracle @0x3be30: literal -5 */
	}

	/*@ #FAITHFUL-999zzzzt2: `move $4,$zero' + onu_debug_print($LC229 "age time: %u", in->aging_time)
	   @0x3be34-0x3be40 -- level 0, UNCONDITIONAL, before the dedupe compare @0x3be58; the
	   oracle's gpe_aging_time_modify has no such line (its only literal is $LC349). We had
	   moved it into _modify, i.e. printed only when the value reached the COP. */
	ONU_DEBUG_MSG("age time: %u", in->aging_time);

	if (gpe_aging_time_stored == in->aging_time)	/*@ oracle @0x3be58 */
		return ONU_STATUS_OK;			/* unchanged -> total no-op */

	/* Recorded even when it cannot be applied: the oracle's store is in the gate's delay slot. */
	gpe_aging_time_stored = in->aging_time;		/*@ oracle @0x3be70 */

	if (!ctrl->init)				/*@ oracle @0x3be68 lbu ctrl+0xE938 */
		return ONU_STATUS_OK;			/* deferred; gpellme will drain it */

	return gpe_aging_time_modify(p_dev, in->aging_time);	/*@ oracle @0x3be90 tail call */
}

/** Non-static shim so gpe_low_level_modules_enable can drain the deferred value without
    gpe_aging_time_modify having to become global (the oracle keeps it local too). */
enum onu_errorcode gpe_aging_time_modify_apply(struct onu_device *p_dev, uint32_t aging_time)
{
	return gpe_aging_time_modify(p_dev, aging_time);
}

enum onu_errorcode gpe_aging_time_get(	struct onu_device *p_dev,
					struct sce_aging_time *out)
{

	enum cop_errorcode cop_ret;
	struct gpe_table_entry entry;

	entry.id = 0;
	entry.instance = ONU_GPE_COP_FWD;
	entry.index = (uintptr_t)COPLINK_COP_GLOBAL3;
	/* Prescale value calculation:
	 *
	 * Formula:
	 * first part see set function
	 * => aging_time = time_tick * 128
	 * => aging_time = prescale_factor * base_tick * 128
	 * => aging_time = prescale_factor * 0.85888
	 *
	 * Nearest integer with shift:
	 * 0.859008 * 2^7 = 109,95 ~110
	 * => t_age [s] = prescale_factor * 110 >> 7
	 */
	cop_ret = cop_table_entry_read(&entry, ONU_GPE_COP_TABLE0R);

	if (cop_ret != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	prescale = entry.data.message.data[0];

	out->aging_time = (uint16_t)onu_round_div(
					((uint32_t)prescale) *
						ONU_GPE_COP_PSCALE_FAC_GET,
					ONU_GPE_COP_PSCALE_DIV_GET);

	return ONU_STATUS_OK;
}
enum onu_errorcode gpe_age_get(	struct onu_device *p_dev,
				struct gpe_table_entry *in,
				struct sce_mac_entry_age *out)
{

	enum cop_errorcode cop_ret;
	uint32_t cop_id, table_id, key_len, orig_id, orig_instance;
	uint8_t t_learn;
	uint16_t t_now, time_tick;

	/* aging is supported for MAC unicast short forwarding only */
	if (in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID) {
		ONU_DEBUG_ASSERT751("gpe_age_get", 4380, "in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID");
		return ONU751_VALUE_RANGE_ERR;	/*@ oracle @0x2cdac returns -5, not -1 (D-wave1) */
	}

	cop_id = GPE_TABLE_COP(in->id);
	table_id = GPE_TABLE_ID(in->id);
	orig_id = in->id;
	orig_instance = in->instance;

	in->id = table_id;
	in->instance = cop_id;
	key_len = cop_tbl_cfg[orig_id].key_len;

	cop_ret = cop_table_entry_searchr(in, key_len);

	in->id = orig_id;
	in->instance = orig_instance;

	out->ticks = 0;
	out->age = 0;

	if (cop_ret != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	/* Age calculation:
	 *
	 * Formula:
	 * t_age = (t_now - t_learn) * time_tick
	 * time_tick = base_tick * prescale_factor
	 * base_tick = 0.006711 s
	 *
	 * t_age = (t_now - t_learn) * 0.006711 * prescale_factor

	 * Implementation:
	 * details see function above ...
	 * t_age = (t_now - t_learn) * prescale_factor * 110 >> 14
	 */
	t_learn = (in->data.message.data[2] >> LINKC2_TIMESTAMP_OFFSET) &
							  LINKC2_TIMESTAMP_MASK;

	t_now = timestamp_now < t_learn ? timestamp_now + 256 : timestamp_now;

	time_tick = (prescale * ONU_GPE_COP_PSCALE_FAC_GET) >> 14;
	ONU_DEBUG_MSG("prescale: %i, time_tick: %i, t_now: %i, t_learn: %i",
			prescale, time_tick, t_now, t_learn);

	out->ticks = (uint16_t)(t_now - t_learn);
	if (time_tick)
		out->age = 1 + (uint16_t)(t_now - t_learn) * time_tick;
	else
		out->age = 4095;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_age(struct onu_device *p_dev,
			   struct gpe_table_entry *in)
{

	enum cop_errorcode cop_ret;
	uint32_t cop_id, table_id, orig_id, orig_instance;

	/*@ aging is supported for MAC unicast short forwarding only.
	   #FAITHFUL-999zzzzt0 (W325 §6): ORACLE gpe_age @0x30918 -- `addiu $2,$zero,0xa; beq $17,$2' @0x30930/
	   0x30938, then onu_debug_print(2, "%s [%d] : %s", "gpe_age", 4441, $LC14) @0x30960 and
	   `addiu $2,$zero,-0x5' in the j's delay slot @0x3096c. We returned -1 (ONU_STATUS_ERR)
	   silently; FIO_GPE_AGE (nr 30) hands this code straight to userland. */
	if (in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID) {
		ONU_DEBUG_ASSERT751("gpe_age", 4441, "in->id != ONU_GPE_SHORT_FWD_TABLE_MAC_ID");
		return ONU751_VALUE_RANGE_ERR;		/*@ literal -5 @0x3096c */
	}

	cop_id = GPE_TABLE_COP(in->id);
	table_id = GPE_TABLE_ID(in->id);
	orig_id = in->id;
	orig_instance = in->instance;

	in->id = table_id;
	in->instance = cop_id;

	cop_ret = cop_table_entry_exec(in, 0, IF_FWD_AGE);

	in->id = orig_id;
	in->instance = orig_instance;

	if (cop_ret != COP_STATUS_SUCCESS)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}


/** The gpe_cop_debug_set function is used to set/reset
	the debug mode on one specific COP.
	This function is used for debugging only.
*/
enum onu_errorcode gpe_cop_debug_set(struct onu_device *p_dev,
				     const struct gpe_cop_tracing *in)
{
	UNUSED_PARAM_DEV;
	if (in->cop_idx >= ONU_GPE_NUMBER_OF_COP) {
		ONU_DEBUG_ASSERT751("gpe_cop_debug_set", 4471, "in->cop_idx >= ONU_GPE_NUMBER_OF_COP");
		return ONU751_VALUE_RANGE_ERR;
	}

#ifdef INCLUDE_COP_DEBUG
	return (enum onu_errorcode)cop_debug_set(in->cop_idx, in->trace_enable ? 1 : 0);
#else
	return ONU_STATUS_OK;
#endif
}

/*@* The gpe_cop_debug_server function is used to read executed microcode
	steps in single step mode during debugging.
	This function is used for debugging only.
*/
enum onu_errorcode gpe_cop_debug_server(struct onu_device *p_dev,
					const struct gpe_cop_debug *in)
{
	UNUSED_PARAM_DEV;
#ifdef INCLUDE_COP_DEBUG
	cop_debug_server(in->stepcnt, in->copmsk);
#endif

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzu1 (W327, TASKS #403): gpe_long_fwd_add / _delete / _forward now live in drv_onu_gpe.c next to the
   MC-engine helpers they use (ipv6_reduction_lookup, commit_long_fwd_row, sub36c24_full, sub359e4_*).
   7.5.1 has no long-forwarding table: those three verbs resolve the IPv6 group in the IPv6-reduction
   pair (hash 26 -> table 27) and program the short-forwarding pair (hash 9 -> table 10). The W123
   bridge_index bound and its -5 are carried over unchanged (both prints are the oracle's $LC285). */


enum onu_errorcode gpe_cop_table0_read(struct onu_device *p_dev,
				       struct gpe_table_entry *entry)
{
	return (enum onu_errorcode)cop_table0_read(entry);
}

enum onu_errorcode gpe_sce_constant_set(struct onu_control *ctrl,
					const uint32_t idx,
					const uint32_t val)
{
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = idx;
	entry.data.constants.entry_data = val;
	
	return gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
}

enum onu_errorcode gpe_sce_constant_get(struct onu_control *ctrl,
					const uint32_t idx,
					uint32_t *val)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;

	entry.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = idx;

	ret = gpe_table_entry_intresp(ctrl, &entry, ONU_GPE_COP_READ);
	if (ret == ONU_STATUS_OK)
		*val = entry.data.constants.entry_data;

	return ret;
}

/** Put all PEs in packet mode (sync = 0) */
enum onu_errorcode gpe_sce_process_mode_set(struct onu_control *ctrl,
					    enum sce_process_mode mode)
{
	enum onu_errorcode ret;

	ret = gpe_sce_constant_set (ctrl,
		ONU_GPE_CONST_PACKET_ENABLE,
		(mode == SCE_MODE_PACKET ? 1 : 0));
	if (ret != 0) {
		return ONU_STATUS_FW_PACKET_ERR;
	}

	return ONU_STATUS_OK;
}

static enum onu_errorcode gpe_sce_pcp_decoding_init(struct onu_control *ctrl)
{
	struct gpe_table_entry entry;
	enum pe_errorcode error;
	/* PCP decoding table according to IEEE802.1ad*/
	uint8_t priority[ONU_GPE_PCP_DECODING_TABLE_SIZE] = {
		0, 1, 2, 3, 4, 5, 6, 7,
		0, 1, 2, 3, 4, 4, 6, 7,
		0, 1, 2, 2, 4, 4, 6, 7,
		0, 0, 2, 2, 4, 4, 6, 7
	};
	uint8_t de[ONU_GPE_PCP_DECODING_TABLE_SIZE] = {
		0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 1, 0, 0, 0,
		0, 0, 1, 0, 1, 0, 0, 0,
		1, 0, 1, 0, 1, 0, 0, 0
	};
	uint8_t i;

	memset(&entry, 0, sizeof(entry));

	entry.instance = ONU_GPE_ALL_PE_MASK;  /*@ #FAITHFUL-999zzzzhl see drv_onu_gpe.c */
	entry.id = ONU_GPE_PCP_DECODING_TABLE_ID;

	for (i = 0; i < ONU_GPE_PCP_DECODING_TABLE_SIZE; i++) {
		entry.index = i;

		entry.data.pcp_decoding.priority = priority[i];
		entry.data.pcp_decoding.color = 0;
		entry.data.pcp_decoding.de = de[i];

		error = (enum pe_errorcode)gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
		if (error)
			return (enum onu_errorcode)error;
	}

	return 0;
}

static enum onu_errorcode gpe_sce_pcp_encoding_init(struct onu_control *ctrl)
{
	struct gpe_table_entry entry;
	enum pe_errorcode error;
	uint32_t i;

	memset(&entry, 0, sizeof(entry));

	entry.instance = ONU_GPE_ALL_PE_MASK;  /*@ #FAITHFUL-999zzzzhl see drv_onu_gpe.c */
	entry.id = ONU_GPE_PCP_ENCODING_TABLE_ID;

	for (i = 0; i < ONU_GPE_PCP_ENCODING_TABLE_SIZE; i++) {
		entry.index = i;
		entry.data.pcp_encoding.pcp = i % 8;

		error = (enum pe_errorcode)gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
		if (error)
			return (enum onu_errorcode)error;
	}

	return 0;
}


/*@ #FAITHFUL-999zzzzo1 (#365): the ORACLE's ctrl+0x12FAC word, promoted from "write-only,
   intentionally omitted" to real state — see the two REWRITTEN comments below. */
uint32_t gpe_vinax_tag_word;		/*@ oracle ctrl+0x12FAC */

enum onu_errorcode gpe_sce_pe_init(struct onu_device *p_dev)
{
	/*@ #FAITHFUL-PORT (task #71): oracle gpe_sce_pe_init@0x3c718 takes the raw onu_device
	   and derives ctrl_sub = *(dev+0x2d94); our onu_device->ctrl is that same control. */
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t table_id, i;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	for (table_id = 0; table_id < sce_table_cfg_size; table_id++) {
		ret = sce_pe_table_init(ctrl, table_id);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	/* special initalization for constants table */

	/*@ #FAITHFUL-PORT(init order) W440 §7 — THE CONSTANTS WRITES IN THE ORACLE'S ORDER.
	 * gpe_sce_pe_init @0x3c76c-0x3ca60 issues them as straight-line intcmd SETs on ONE entry
	 * (id 0x40 @0x3c770, instance 0x3f @0x3c778, stored once), index then data[0] per write:
	 *   2, 3, 4 = 0                         @0x3c788 / 0x3c7ac / 0x3c7d0
	 *   5 = cop_tbl_cfg[10].size << 16      @0x3c7e8 (`lw $2,0xf8' = row 10 +8) / 0x3c800
	 *   6 = 0x81009100, 7 = 0x88a88100      @0x3c81c / 0x3c848
	 *   9, 10, 12, 33, 23, 24, 17 = 0       @0x3c87c .. 0x3c954
	 *   [shadow ctrl+0x12fac = 0x8100000a   @0x3c978, BEFORE the idx-18 SET]
	 *   18 = 0x8100000a                     @0x3c98c
	 *   1, 19, 20, 22 = 0                   @0x3c9b0 .. 0x3ca1c
	 *   39..46 = 7..0                       loop @0x3ca40-0x3ca60 (idx = 0x2e - n, data = n)
	 * Same 26 (index, value) pairs as before; the 4.5.0 order wrote the named constants first
	 * (1 first, 17 tenth) and the rest from a second list. The set is what the PE firmware sees
	 * once init is over, but the PEs are already running here (sce_fw_pe_run precedes this
	 * function in gpe_modules_init), so the order is observable to them and it is the oracle's.
	 * The indices keep their names where drv_onu_resource_gpe.h has one; every
	 * ONU_GPE_CONSTANT_VAL_* used before is 0, as the oracle's `sw $zero,0x20($sp)' is. */
	entry.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	{
		static const uint8_t const_order[] = {
			ONU_GPE_CONST_VID, ONU_GPE_CONST_DEFAULT_DSCP, ONU_GPE_CONST_UNUSED0,
			ONU_GPE_CONST_FWD_TABLESIZE, ONU_GPE_CONST_TPID_CD, ONU_GPE_CONST_TPID_AB,
			ONU_GPE_CONST_ADDED_LATENCY, ONU_GPE_CONST_UNUSED1, 12, 33, 23, 24,
			ONU_GPE_CONST_METER_L2_MODE, 18, ONU_GPE_CONST_DEFAULT_FID, 19, 20, 22,
		};

		for (i = 0; i < ARRAY_SIZE(const_order); i++) {
			uint32_t val = 0;

			switch (const_order[i]) {
			case ONU_GPE_CONST_FWD_TABLESIZE:
				val = cop_tbl_cfg[ONU_GPE_SHORT_FWD_TABLE_MAC_ID].size << 16;
				break;
			case ONU_GPE_CONST_TPID_CD:
				val = (ONU_ETHERTYPE_CVLAN << 16) | ONU_ETHERTYPE_QINQ;
				break;
			case ONU_GPE_CONST_TPID_AB:
				val = (ONU_ETHERTYPE_SVLAN << 16) | ONU_ETHERTYPE_CVLAN;
				break;
			case 18:
				/*@ 🔴 #FAITHFUL-999zzzzo1 (#365): the shadow is NOT write-only —
				 * net_pdu_write reads it at 0x67d8c (lw $9,0x2fac($3)) and uses it AS
				 * THE 802.1Q TAG for lct0-3 whenever the LCT VLAN is disabled and
				 * ctrl+0x12FA8+uni is set. Oracle store 0x3c968-0x3c978, just before
				 * the idx-18 SET. */
				gpe_vinax_tag_word = 0x8100000aU;
				val = 0x8100000aU;
				break;
			default:
				break;
			}
			entry.index = const_order[i];
			entry.data.constants.entry_data = val;
			ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
			if (ret != 0)
				return ret;
		}
		for (i = 7; i != (uint32_t)-1; i--) {	/* 0x3ca40: idx 0x2e - i, data i */
			entry.index = 0x2e - i;
			entry.data.constants.entry_data = i;
			ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
			if (ret != 0)
				return ret;
		}
	}

	/*@ #FAITHFUL-PORT (task #71, D10/D12 — oracle @0x3ca68-0x3cae0): create 4 default VLAN
	 * segments (8 rows each) + map them, then a 32-pair meter block, and cache the meter
	 * block base id in CONSTANTS[22]. Fixes the dropped vlan-segment / meter-block init that
	 * had orphaned gpe_vlan_segment_map_set + gpe_meter_block_create. */
	for (i = 0; i < 4; i++) {
		uint32_t seg_req = 8, seg = 0, map[3];

		ret = gpe_vlan_segment_create(p_dev, &seg_req, &seg);
		if (ret != 0)
			return ret;
		map[0] = i; map[1] = 0; map[2] = seg;	/* {index, valid=0, pointer=seg} */
		ret = gpe_vlan_segment_map_set(p_dev, map);
		if (ret != 0)
			return ret;
	}
	{
		uint32_t mb_req = 32, mb_out[2] = { 0, 0 };

		ret = gpe_meter_block_create(p_dev, &mb_req, mb_out);
		if (ret != 0)
			return ret;
		ret = gpe_sce_constant_set(ctrl, 22, mb_out[1]);	/* base meter id */
		if (ret != 0)
			return ret;
	}

	ret = gpe_sce_pcp_decoding_init(ctrl);
	if (ret != 0)
		return ret;

	ret = gpe_sce_pcp_encoding_init(ctrl);
	if (ret != 0)
		return ret;

	/*@ #FAITHFUL-PORT (task #71, oracle @0x3cb08): default-FID add. The oracle wraps
	 * gpe_fid_add on a zeroed 0x54-byte entry, then (on ret==0) checks entry+0x8 and caches
	 * -1 at ctrl_sub+0x13404. Our gpe_fid_add copies only data.message and returns the
	 * errorcode (it does not expose the +0x8 result); at init the FID tables are fresh so the
	 * add succeeds and the +0x8 check is moot. The +0x13404 "default-FID valid" cache is a
	 * divergent onu_control offset with no field/reader in our layout — intentionally omitted. */
	{
		struct gpe_table_entry fid_entry;

		memset(&fid_entry, 0, sizeof(fid_entry));
		ret = gpe_fid_add(p_dev, &fid_entry);
		/*@ #FAITHFUL-PORT(init order) W440 §7 — the oracle's default-FID helper anon@0x356d0
		   (memset 0x54, gpe_fid_add, then `movz $2,$zero,$3' @0x35708 with $2 = -0xc1b and
		   $3 = entry.index @0x35700) returns -3099 when the add succeeded at an index other than
		   0, and gpe_sce_pe_init prints $LC278 "Default FID add failed, ret=%d" at level 2
		   (@0x3cb18-0x3cb24) before returning it. gpe_fid_add publishes the index on every path
		   (W42 §8.1b), so the check is no longer moot. gpe_fwd_tables_cleanup's STEP 4 is the
		   same helper and already does both. */
		if (ret == ONU_STATUS_OK && fid_entry.index != 0)
			ret = (enum onu_errorcode)(-3099);
		if (ret != 0) {
			ONU_DEBUG_ERR("Default FID add failed, ret=%d", ret);
			return ret;
		}
	}

	return 0;
}

enum onu_errorcode gpe_sce_constants_get(struct onu_device *p_dev,
					 struct gpe_sce_constants *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret;
	uint32_t pe[51];
	uint32_t i;

	/*@ oracle @0x3bf5c-0x3bf88: flat read of PE idx 0..50 (loop limit
	   0x33 = 51; pe_tbl_cfg entry0 w2_size=51 confirms table size). */
	for (i = 0; i < ARRAY_SIZE(pe); i++) {
		ret = gpe_sce_constant_get(ctrl, i, &pe[i]);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	/*@ oracle @0x3bf94-0x3bf98: memset(out, 0, 0xb0) before unpacking. */
	memset(param, 0, sizeof(*param));

	/*@ PE idx 0: packet_processing_enable, full word. oracle @0x3c0bc/0x3c0d0/0x3c0d8 */
	param->packet_processing_enable = pe[0];

	/*@ PE idx 1: eapol_transparent_enable = PE1 & 1. oracle @0x3bf9c-0x3bfb0 */
	param->eapol_transparent_enable = pe[1] & 0x1u;

	/*@ PE idx 2: default_outer_vid = PE2[15:0], default_inner_vid = PE2[31:16].
	   oracle @0x3c094-0x3c0b8 (BE byte-scatter in the .ko; the logical
	   shift/mask form here is host-endian-safe and produces identical
	   values on a little-endian 6.12 target). */
	param->default_outer_vid = (uint16_t)(pe[2] & 0xFFFFu);
	param->default_inner_vid = (uint16_t)((pe[2] >> 16) & 0xFFFFu);

	/*@ PE idx 3: default_dscp, full word. oracle @0x3c08c/0x3c0c4 */
	param->default_dscp = pe[3];

	/*@ PE idx 4: vlan_unaware_l3_mc, full word. oracle @0x3c0a4/0x3c0cc */
	param->vlan_unaware_l3_mc = pe[4];

	/*@ PE idx 5: fwd_table_size, full word. oracle @0x3c06c/0x3c09c */
	param->fwd_table_size = pe[5];

	/*@ PE idx 6: tpid_c = PE6[15:0], tpid_d = PE6[31:16]. oracle @0x3c01c-0x3c080 */
	param->tpid_c = (uint16_t)(pe[6] & 0xFFFFu);
	param->tpid_d = (uint16_t)((pe[6] >> 16) & 0xFFFFu);

	/*@ PE idx 7: tpid_a = PE7[15:0], tpid_b = PE7[31:16]. oracle @0x3c018-0x3c05c */
	param->tpid_a = (uint16_t)(pe[7] & 0xFFFFu);
	param->tpid_b = (uint16_t)((pe[7] >> 16) & 0xFFFFu);

	/*@ PE idx 8: global_timer, full word. oracle @0x3c064/0x3c088 */
	param->global_timer = pe[8];

	/*@ PE idx 9: added_latency, full word. oracle @0x3c024/0x3c04c */
	param->added_latency = pe[9];

	/*@ PE idx 10: pcp_max_prio=[2:0], pcp_max_prio_enable=[3],
	   trunking_enable=[4], triple_trunking=[5], tcp_pingpong=[6].
	   oracle @0x3bfa4-0x3c008. GET always does a single-bit `ext`
	   regardless of how SET wrote the bit (see CLASS A/B note below on
	   the SET side) — GET-side extraction is uniform for all five. */
	param->pcp_max_prio        = pe[10] & 0x7u;
	param->pcp_max_prio_enable = (pe[10] >> 3) & 0x1u;
	param->trunking_enable     = (pe[10] >> 4) & 0x1u;
	param->triple_trunking     = (pe[10] >> 5) & 0x1u;
	param->tcp_pingpong        = (pe[10] >> 6) & 0x1u;

	/*@ PE idx 11: unused2, full word. oracle @0x3c00c/0x3c02c. Literal
	   oracle CLI-string name — see struct comment. */
	param->unused2 = pe[11];

	/*@ PE idx 12: tci_disable=[0], dual_if_enable=[1]. oracle @0x3bfa0-0x3bfc8 */
	param->tci_disable    = pe[12] & 0x1u;
	param->dual_if_enable = (pe[12] >> 1) & 0x1u;

	/*@ PE idx 13: ani_exception_meter_id=[8:0], ani_exception_enable=[9].
	   oracle @0x3c0d4-0x3c0f4. NOTE: this fixes a pre-existing bug in the
	   OLD (4.5.0-vintage) implementation being replaced, whose GET shifted
	   meter_id right by 1 (`>> 1 & 0xFF`) while its own SET did not shift
	   at all — an internal GET/SET inconsistency in the code being
	   removed. The oracle has no such shift; both sides here agree. */
	param->ani_exception_meter_id = pe[13] & 0x1FFu;
	param->ani_exception_enable   = (pe[13] >> 9) & 0x1u;

	/*@ PE idx 15: vlan_trunking = PE15 & 1. oracle @0x3bff8-0x3c020 */
	param->vlan_trunking = pe[15] & 0x1u;

	/*@ PE idx 17: meter_l2_only_enable = PE17 & 1. oracle @0x3c104-0x3c12c */
	param->meter_l2_only_enable = pe[17] & 0x1u;

	/*@ PE idx 18: vinax_tag, full word, unmasked. oracle @0x3c124/0x3c134.
	   GET reads only the table copy, never the ctrl+0x12fac shadow (there
	   is no load from that address anywhere in gpe_sce_constants_get) —
	   confirms the shadow is write-only and safe to omit on our side. */
	param->vinax_tag = pe[18];

	/*@ PE idx 19: l4_disable=[0], l3_disable=[1], common_ip_handling_en=[2],
	   lrn_full_fwd=[3]. oracle @0x3c128-0x3c168 */
	param->l4_disable            = pe[19] & 0x1u;
	param->l3_disable            = (pe[19] >> 1) & 0x1u;
	param->common_ip_handling_en = (pe[19] >> 2) & 0x1u;
	param->lrn_full_fwd          = (pe[19] >> 3) & 0x1u;

	/*@ PE idx 20: default_outer_pbit=[2:0], default_outer_pbit_enable=[3],
	   ani_pcp_en=[4]. oracle @0x3c158-0x3c190 */
	param->default_outer_pbit        = pe[20] & 0x7u;
	param->default_outer_pbit_enable = (pe[20] >> 3) & 0x1u;
	param->ani_pcp_en                = (pe[20] >> 4) & 0x1u;

	/*@ PE idx 21: uxc_meter_id=[8:0], uxc_meter_enable=[15]. oracle @0x3c180-0x3c1a8 */
	param->uxc_meter_id     = pe[21] & 0x1FFu;
	param->uxc_meter_enable = (pe[21] >> 15) & 0x1u;

	/*@ PE idx 22: vlan_meter_offset = PE22 & 0x1ff. oracle @0x3c1ac/0x3c1bc */
	param->vlan_meter_offset = pe[22] & 0x1FFu;

	/*@ PE idx 23: transparent_mask, full word. oracle @0x3c0f8/0x3c110 */
	param->transparent_mask = pe[23];

	/*@ PE idx 24: extraction_mask, full word. oracle @0x3c108/0x3c11c */
	param->extraction_mask = pe[24];

	/*@ PE idx 33: drop_mask, full word. oracle @0x3c0dc/0x3c100 */
	param->drop_mask = pe[33];

	/*@ PE idx 39..46: traffic_class_map[0..7] = PEn & 7. oracle @0x3c1b0-0x3c238 */
	param->traffic_class_map[0] = pe[39] & 0x7u;
	param->traffic_class_map[1] = pe[40] & 0x7u;
	param->traffic_class_map[2] = pe[41] & 0x7u;
	param->traffic_class_map[3] = pe[42] & 0x7u;
	param->traffic_class_map[4] = pe[43] & 0x7u;
	param->traffic_class_map[5] = pe[44] & 0x7u;
	param->traffic_class_map[6] = pe[45] & 0x7u;
	param->traffic_class_map[7] = pe[46] & 0x7u;

	/* PE idx 14,16,25-32,34-38,47-50: not exposed by this struct — left
	   unread/unused here, matching the oracle (GET never unpacks them). */

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_sce_constants_set(struct onu_device *p_dev,
					 const struct gpe_sce_constants *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret;
	uint32_t pe[51];
	uint32_t i;

	/*@ oracle @0x3c280-0x3c2d0: range check happens BEFORE any PE access
	   (no reads, no writes, no ctrl deref on the fail path but for the
	   ctrl load itself which precedes the branch harmlessly). The
	   oracle's own onu_debug_print string is the literal
	   "param->ani_exception_meter_id >= ONU_GPE_MAX_SHAPER"
	   (agent_constants_pack.md §3, $LC350) — i.e. ONU_GPE_MAX_SHAPER
	   (256 = 0x100 in drv_onu_resource.h) is the ORACLE's OWN symbol
	   for this immediate, not a coincidental match invented on our side.
	   Return code is the literal -5 (`addiu $2,$zero,-5` @0x3c2d0, the
	   delay slot of the `j` to the shared epilogue). */
	if (param->ani_exception_meter_id >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_sce_constants_set", 5845, "param->ani_exception_meter_id >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;		/*@ oracle @0x3c2d0: literal -5 */
	}

	/*@ oracle @0x3c2d4-0x3c2f0: RMW pre-read of PE idx 0..50 — identical
	   51-entry loop to GET, just a different stack base in the oracle
	   (irrelevant here since we use one pe[] array for both). */
	for (i = 0; i < ARRAY_SIZE(pe); i++) {
		ret = gpe_sce_constant_get(ctrl, i, &pe[i]);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	/*@ PE idx 0: packet_processing_enable — the oracle's SET path NEVER
	   programs PE0 (write loop @0x3c678/0x3c69c starts at idx 1, confirmed
	   by scanning for any gpe_sce_constant_set call with a1==0 — none
	   exist). pe[0] was read above (as part of the uniform RMW read) and
	   is intentionally left untouched here; no assignment is not a bug. */

	/*@ PE idx 1: eapol_transparent_enable → bit0, REPLACE (whole word, no
	   OR with the pre-read old value). oracle @0x3c3cc/0x3c3e4 -> sw@0x3c3e4 */
	pe[1] = param->eapol_transparent_enable & 0x1u;

	/*@ PE idx 2: default_outer_vid | (default_inner_vid<<16), REPLACE.
	   oracle @0x3c450-0x3c4c4 -> sw@0x3c4c4 */
	pe[2] = ((uint32_t)param->default_inner_vid << 16) | param->default_outer_vid;

	/*@ PE idx 3: default_dscp, REPLACE, full word. oracle @0x3c468/0x3c4c8 */
	pe[3] = param->default_dscp;

	/*@ PE idx 4: vlan_unaware_l3_mc, REPLACE, full word. oracle @0x3c494/0x3c4e0 */
	pe[4] = param->vlan_unaware_l3_mc;

	/*@ PE idx 5: fwd_table_size, REPLACE, full word. oracle @0x3c3ec/0x3c46c */
	pe[5] = param->fwd_table_size;

	/*@ PE idx 6: tpid_c | (tpid_d<<16), REPLACE. oracle @0x3c3bc-0x3c454 */
	pe[6] = ((uint32_t)param->tpid_d << 16) | param->tpid_c;

	/*@ PE idx 7: tpid_a | (tpid_b<<16), REPLACE. oracle @0x3c3ac-0x3c434 */
	pe[7] = ((uint32_t)param->tpid_b << 16) | param->tpid_a;

	/*@ PE idx 8: global_timer, REPLACE, full word. oracle @0x3c3d8/0x3c44c */
	pe[8] = param->global_timer;

	/*@ PE idx 9: added_latency, REPLACE, full word. oracle @0x3c400/0x3c48c */
	pe[9] = param->added_latency;

	/*@ PE idx 10: RMW — preserve bits[31:7], replace bits[6:0].
	 *
	 * *** CLASS A vs CLASS B note (my own finding, beyond what the map's
	 * prose states — verified by hand-tracing every operand): the oracle
	 * does NOT use one uniform "boolean -> bit" idiom for these five
	 * fields. Two different idioms are used, and they behave differently
	 * for an input value >1 (e.g. 2):
	 *   CLASS A ("true nonzero test", via MIPS movz): bit is set whenever
	 *     the whole 32-bit field is nonzero, regardless of which bit is
	 *     set. Used for pcp_max_prio_enable (movz @0x3c348) and
	 *     trunking_enable (movz @0x3c364).
	 *   CLASS B ("bit0-only test", via shift-then-mask, e.g.
	 *     `(field << 5) & 0x20`): only bit0 of the field is examined —
	 *     field==2 (bit1 set, bit0 clear) yields 0, NOT 1. Used for
	 *     triple_trunking (@0x3c374-0x3c380) and tcp_pingpong
	 *     (@0x3c394-0x3c3a8).
	 * This is a genuine oracle-native asymmetry between otherwise
	 * similar-looking adjacent bits of the SAME PE word, not a porting
	 * artifact — preserved exactly below. Practically inconsequential if
	 * callers only ever pass 0/1, but load-bearing for any caller that
	 * passes a larger nonzero value into triple_trunking/tcp_pingpong.
	 * oracle @0x3c2f4-0x3c3d0 -> sw@0x3c3d0 */
	pe[10] = (pe[10] & ~0x7Fu)
	       | (param->pcp_max_prio & 0x7u)
	       | ((param->pcp_max_prio_enable != 0) << 3)   /* CLASS A */
	       | ((param->trunking_enable     != 0) << 4)   /* CLASS A */
	       | ((param->triple_trunking  & 0x1u) << 5)    /* CLASS B */
	       | ((param->tcp_pingpong     & 0x1u) << 6);   /* CLASS B */

	/*@ PE idx 11: unused2, REPLACE, full word. oracle @0x3c3c4/0x3c448 */
	pe[11] = param->unused2;

	/*@ PE idx 12: REPLACE (not RMW, whole word) = tci_disable[0] |
	   dual_if_enable[1]. Both CLASS B (bit0-only: `andi 1` / shift+mask).
	   oracle @0x3c328-0x3c3a4 -> sw@0x3c3a4 */
	pe[12] = (param->tci_disable & 0x1u) | ((param->dual_if_enable & 0x1u) << 1);

	/*@ PE idx 13: REPLACE (not RMW) = ani_exception_meter_id[8:0] |
	   (ani_exception_enable CLASS A)<<9. oracle @0x3c458-0x3c520 -> sw@0x3c520.
	   Range check on ani_exception_meter_id already done above (fail-fast,
	   before any PE access), matching the oracle's control flow exactly. */
	pe[13] = (param->ani_exception_meter_id & 0x1FFu)
	       | ((param->ani_exception_enable != 0) << 9);   /* CLASS A */

	/*@ PE idx 15: RMW — preserve bits[31:1], replace bit0 = vlan_trunking
	   & 1 (CLASS B). oracle @0x3c3f0-0x3c444 -> sw@0x3c444 */
	pe[15] = (pe[15] & ~0x1u) | (param->vlan_trunking & 0x1u);

	/*@ PE idx 17: REPLACE = meter_l2_only_enable & 1 (CLASS B).
	   oracle @0x3c484/0x3c4e8 */
	pe[17] = param->meter_l2_only_enable & 0x1u;

	/*@ PE idx 18: REPLACE = vinax_tag, full word, unmasked.
	 *
	 * SHADOW DECISION (ctrl_sub+0x12fac): the oracle additionally writes
	 * *(ctrl_sub + 0x12fac) = vinax_tag @0x3c4fc (ctrl_sub = the same
	 * ctrl loaded @0x3c288 from p_dev+0x2d94 — confirmed NOT p_dev-
	 * relative). This mirrors the identical shadow found and already
	 * resolved in gpe_sce_pe_init's PE-idx-18 write (AUDIT_DIVERGENCES.md
	 * D11, fixed 2026-07-21): "the ctrl+0x12fac shadow is a write-only
	 * cache with no HW effect beyond the idx-18 table write — our
	 * onu_control layout differs so that shadow is intentionally
	 * omitted." I re-verified independently for THIS function that
	 * gpe_sce_constants_get never reads back ctrl_sub+0x12fac (no load
	 * from that address anywhere in the GET disassembly) — there is no
	 * consuming reader in either of the two functions this task covers.
	 * 🔴 #FAITHFUL-999zzzzo1 (#365): THAT CONDITION HAS NOW OCCURRED, so the
	 * paragraph above is HISTORY and the shadow is written. The reader is
	 * `net_pdu_write` @0x67d8c (lw $9,0x2fac($3), $3 = onu_control + 0x10000),
	 * which uses ctrl+0x12FAC AS THE 802.1Q TAG on lct0-3 when the LCT VLAN is
	 * off and ctrl+0x12FA8+uni is set. The independent confirmation quoted above
	 * was correct as far as it went — gpe_sce_constants_get really does not read
	 * it back — but "no reader in the two functions this task covers" is not
	 * "no reader in the module", and the ledger entry generalised it. The store
	 * is a module-level object (gpe_vinax_tag_word), NOT a fake onu_control
	 * offset, exactly as that paragraph prescribed.
	 * oracle @0x3c4d0-0x3c4fc (soft store) + 0x3c5b0 (PE18 store, same $2) */
	gpe_vinax_tag_word = param->vinax_tag;
	pe[18] = param->vinax_tag;

	/*@ PE idx 19: REPLACE = l4_disable[0] | l3_disable[1]<<1 |
	   common_ip_handling_en[2]<<2 | lrn_full_fwd[3]<<3. ALL FOUR are
	   CLASS A (true nonzero tests: `sltu $x,$zero,$field` for l4_disable
	   @0x3c568, `movz` for the other three @0x3c564/0x3c57c/0x3c590).
	   oracle @0x3c518-0x3c5bc -> sw@0x3c5bc */
	pe[19] = (param->l4_disable             != 0)
	       | ((param->l3_disable            != 0) << 1)
	       | ((param->common_ip_handling_en != 0) << 2)
	       | ((param->lrn_full_fwd           != 0) << 3);

	/*@ PE idx 20: RMW — preserve bits[31:5], replace bits[4:0].
	   bit3 (default_outer_pbit_enable) is CLASS A (movz @0x3c548).
	   bit4 (ani_pcp_en) is CLASS B (bit0-only: `(field<<4)&0x10`
	   @0x3c574-0x3c580) — differs from the adjacent bit3, verified.
	   oracle @0x3c500-0x3c618 -> sw@0x3c618 */
	pe[20] = (pe[20] & ~0x1Fu)
	       | (param->default_outer_pbit & 0x7u)
	       | ((param->default_outer_pbit_enable != 0) << 3)  /* CLASS A */
	       | ((param->ani_pcp_en & 0x1u) << 4);                /* CLASS B */

	/*@ PE idx 21: RMW — preserve bits[14:9] and [31:16], replace bits[8:0]
	   and bit15. uxc_meter_enable is CLASS B (bit0-only:
	   `(field<<15)&0xffff` @0x3c5f4-0x3c5fc, NOT a nonzero test).
	   Combined clear-mask = ~(0x1ff | 0x8000) = ~0x81ff.
	   oracle @0x3c598-0x3c61c -> sw@0x3c61c */
	pe[21] = (pe[21] & ~0x81FFu)
	       | (param->uxc_meter_id & 0x1FFu)
	       | ((param->uxc_meter_enable & 0x1u) << 15);   /* CLASS B */

	/*@ PE idx 22: REPLACE (NOT RMW, whole word) = vlan_meter_offset &
	   0x1ff — this ALSO clears any bits above 8 (no OR with the pre-read
	   old value anywhere in the oracle for this index) — different from
	   PE21's true preserve-OR despite superficial similarity.
	   oracle @0x3c5e8-0x3c664 -> sw@0x3c664 */
	pe[22] = param->vlan_meter_offset & 0x1FFu;

	/*@ PE idx 23: transparent_mask, REPLACE, full word. oracle @0x3c4d4/0x3c588 */
	pe[23] = param->transparent_mask;

	/*@ PE idx 24: extraction_mask, REPLACE, full word. oracle @0x3c4e4/0x3c5ac */
	pe[24] = param->extraction_mask;

	/*@ PE idx 33: drop_mask, REPLACE, full word. oracle @0x3c470/0x3c4cc */
	pe[33] = param->drop_mask;

	/*@ PE idx 39..46: traffic_class_map[0..7] & 7, REPLACE (whole word,
	   clears bits[31:3] too — no OR with old value observed for any of
	   the eight). oracle @0x3c5c4-0x3c674 */
	pe[39] = param->traffic_class_map[0] & 0x7u;
	pe[40] = param->traffic_class_map[1] & 0x7u;
	pe[41] = param->traffic_class_map[2] & 0x7u;
	pe[42] = param->traffic_class_map[3] & 0x7u;
	pe[43] = param->traffic_class_map[4] & 0x7u;
	pe[44] = param->traffic_class_map[5] & 0x7u;
	pe[45] = param->traffic_class_map[6] & 0x7u;
	pe[46] = param->traffic_class_map[7] & 0x7u;

	/* PE idx 14,16,25-32,34-38,47-50: not present in the ioctl struct.
	   Left exactly as pre-read above — pure write-back, matching the
	   oracle's write loop, which never special-cases or skips these
	   (only PE0 is skipped). Do NOT add `continue`/skip logic for these
	   indices in the write loop below — the oracle performs a real
	   write for every one of them. */

	/*@ oracle @0x3c678-0x3c6ac: pre-increment write loop, PE idx 1..50
	   (never PE0 — ptr starts at &PE[1], confirmed no a1==0 call site
	   anywhere in the function). */
	for (i = 1; i < ARRAY_SIZE(pe); i++) {
		ret = gpe_sce_constant_set(ctrl, i, pe[i]);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vlan_fid_add(struct onu_device *p_dev,
				    const struct gpe_vlan_fid_in *in,
				    struct gpe_vlan_fid_out *out)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct gpe_table_entry entry_add;

	/*@ Outer VLAN should be always present.
	   #FAITHFUL 999zzzo: the oracle PRINTS this ERR before returning -5 (see the
	   patch header); mod_onu runs at ONU_DBG_ERR so ERR is the one level that
	   actually reaches the log, which makes an absent ERR line observable. */
	if (in->vlan_1 == 0) {
		ONU_DEBUG_ASSERT751("gpe_vlan_fid_add", 5983, "in->vlan_1 == 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry_add, 0, sizeof(entry_add));

	/*@ #FAITHFUL-510 (task #90): the 7.5.1 WIRE payload of FIO_GPE_VLAN_FID_ADD
	   (0xc0040529) / _GET (0xc004052a) / _DELETE (0x8004052b) is FOUR bytes:
	   one raw VID word. Oracle mod_onu.ko gpe_vlan_fid_add @0x35950 /
	   _get @0x3bb74 / _delete @0x35e64 load the input ONLY at +0x0 (no access
	   at in+4 anywhere in the three symbol spans) and build the key with a
	   single 12-bit insert -- `ins $3,$2,0x0,0xc` @0x359b0 / 0x3bbe8 / 0x35e90
	   = data[0] bits[11:0] = vid; every other key bit stays 0 (add/get memset
	   the 0x54-byte entry first).
	   The 4.5.0 struct gpe_vlan_fid_in carries a SECOND word (vlan_2, inner
	   tag) that the 7.5.1 wire does not: onu_io_copy() copies only size_in
	   bytes into the PERSISTENT per-fd p_dev->io_buf, so reading in->vlan_2
	   returned whatever the previous ioctl left there -- nondeterministic
	   vid_inner/prio_inner in the FID hash key, i.e. omcid's bridge/FID build
	   (step 2 of its datapath sequence, right after the PPTP UNI) keyed on
	   garbage. Do not read in->vlan_2; do not derive DEI/PCP from vlan_1
	   either -- the oracle inserts 12 bits and nothing else. */
	entry_add.data.fwd_id.vid_outer = in->vlan_1 & 0xFFF;

	/*@ #FAITHFUL (W42, oracle gpe_vlan_fid_add @0x35950): stock DELEGATES and lets the
	   COP free list allocate. It never calls gpe_fid_get from here -- gpe_fid_get has
	   exactly ONE caller in the oracle, gpe_vlan_fid_get -- because general_add's own
	   step already returns 0 for "already exists", and write-back 1 has by then put the
	   right row index in entry_add.index.
	   ⭐ THE HEADLINE: in 7.5.1 THE FID *IS* THE FID-ASSIGNMENT TABLE ROW INDEX. Proven
	   twice -- this function publishes `entry.index' (0x359c0->0x359c4) and
	   gpe_vlan_fid_get publishes it too (0x3bbf8) -- while the oracle NEVER writes a
	   `fwd_id.fid' field at all: the 84-byte entry is memset and only
	   data[0][11:0] = vid is written (`ins $3,$2,0x0,0xc' @0x359b0).
	   This deletes, all at once: the 256-row TABLE_READ loop (one COP command per row),
	   the 64-slot bitmap search, the 64-FID ceiling, the -1/GPE_STATUS_EXISTS
	   divergence, the & 0xC0 policy, the DEFAULT_FID skip, and the data.fwd_id.fid
	   write. Exhaustion is now stock's -4003 from general_add's new VALID guard,
	   where ours returned -1. */
	ret = gpe_fid_add(p_dev, &entry_add);
	if (ret == ONU_STATUS_OK)
		out->fid = entry_add.index;

	return ret;
}

enum onu_errorcode gpe_vlan_fid_get(struct onu_device *p_dev,
				    const struct gpe_vlan_fid_in *in,
				    struct gpe_vlan_fid_out *out)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct gpe_table_entry entry_in, entry_out;

	/*@ Outer VLAN should be always present.
	   #FAITHFUL 999zzzo: the oracle PRINTS this ERR before returning -5 (see the
	   patch header); mod_onu runs at ONU_DBG_ERR so ERR is the one level that
	   actually reaches the log, which makes an absent ERR line observable. */
	if (in->vlan_1 == 0) {
		ONU_DEBUG_ASSERT751("gpe_vlan_fid_get", 6007, "in->vlan_1 == 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&entry_in, 0, sizeof(entry_in));
	memset(&entry_out, 0, sizeof(entry_out));

	/*@ #FAITHFUL-510: 4-byte wire, 12-bit key -- see gpe_vlan_fid_add(). */
	entry_in.data.fwd_id.vid_outer = in->vlan_1 & 0xFFF;

	ret = gpe_fid_get(p_dev, &entry_in, &entry_out);
	if (ret != ONU_STATUS_OK)
		return ret;

	/*@ #FAITHFUL (W42 §8.2, oracle gpe_vlan_fid_get @0x3bbf8): the FID is the row
	   index, not a data field. Same defect as the add path had. */
	out->fid = entry_out.index;

	return ret;
}

enum onu_errorcode gpe_vlan_fid_delete(struct onu_device *p_dev,
				       const struct gpe_vlan_fid_in *in)
{
	struct gpe_table_entry entry;

	/*@ Outer VLAN should be always present.
	   #FAITHFUL 999zzzo: the oracle PRINTS this ERR before returning -5 (see the
	   patch header); mod_onu runs at ONU_DBG_ERR so ERR is the one level that
	   actually reaches the log, which makes an absent ERR line observable. */
	if (in->vlan_1 == 0) {
		ONU_DEBUG_ASSERT751("gpe_vlan_fid_delete", 6029, "in->vlan_1 == 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ #FAITHFUL-510: 4-byte wire, 12-bit key -- see gpe_vlan_fid_add().
	   #FAITHFUL-FIX(vlan fid delete key) — DEVIATIONS §C (999zzzzzzzzz878, W579 §1): the oracle's delete
	   does NOT memset its entry (@0x35e64: data[0] = `lw 0x20($sp)', only bits 11:0 inserted @0x35e90), and
	   the FID tables' key_len is 32 — so bits 31:12 of its delete KEY are stack garbage and the delete misses
	   the row gpe_vlan_fid_add created (those bits 0) whenever the stack word has any of them set. We memset:
	   the delete always finds that row. (This comment used to call the two "key-identical"; they are not.) */
	memset(&entry, 0, sizeof(entry));
	entry.data.fwd_id.vid_outer = in->vlan_1 & 0xFFF;

	return gpe_fid_delete(p_dev, &entry);
}

#if defined(INCLUDE_DUMP)

#ifdef LINUX
#include <linux/unaligned.h>
#endif

static const char *type[] = {
	"ARRAY",
	"VARRAY",
	"LIST",
	"LLIST",
	"HASH",
	"ILLEGAL",
	"ILLEGAL",
	"ILLEGAL"
};

static const char *coptype[] = {
	"FID",
	"FWD",
	"TAG",
	"TBL",
	"MSF",
	"EXT",
	"NONE",
	"NONE",
	"NONE"
};

void gpe_table_dump(struct seq_file *s)
{
	struct gpe_table_entry table0;
	uint16_t cnt;
	uint32_t data[8]; /* max entry width is 256 bit */
	enum onu_errorcode ret;
	uint16_t cop_id;
	uint32_t tableid;

	char *tabletype;
	uint32_t size;
	uint32_t entry_width;
	uint32_t key_size;
	uint32_t counter;
	uint32_t base;
	uint32_t data_mask;
	uint32_t aux_v;
	uint32_t aux;
	uint32_t func;

	seq_printf(s, "TSE: Table: Type: Size: Entry: Key: Counter: Base: "
		      "Data Mask: AUXv: AUX: Func: Name:\n");

	for (cop_id = 0; cop_id < 6; cop_id++) {
		seq_printf(s, "----------------------------------------------"
			      "----------------------------------------------"
			      "-------------\n");

		for (cnt = 1; cnt < 8; cnt++) {
			table0.id = 0;
			table0.instance = cop_id;

			for (tableid = 0; tableid <= 2; tableid++) {
				table0.index = 0x000 + (cnt*4) + tableid;
				ret		= (enum onu_errorcode)cop_table0_read(&table0);
				if (ret) /* stop upon error while data read */
					break;
				data[tableid] 	= table0.data.message.data[0];
			}

			data_mask = (data[0] >> 16) & 0xFFFF;
			key_size = onu_gpe_cop_keysize[(data[0] >> 8) & 0x7];
			entry_width =
				onu_gpe_cop_entrysize[(data[0] >> 6) & 0x3];
			func = (data[0] >>  3) & 0x7;
			tabletype = (char *) type[(data[0] >>  0) & 0x7];

			size	= (data[1] >> 16) & 0xFFFF;
			base	= (data[1] >>  0) & 0xFFFF;

			aux_v	= (data[2] >> 31) & 0x1;
			counter	= (data[2] >> 16) & 0x3FF;
			aux 	= (data[2] >>  0) & 0xFFFF;

			if (size > 0) {
				seq_printf(s, "%4i %2i %6s "
					      "%6i "
					      "%6i "
					      "%6i "
					      "%6i  "
					      "0x%04x "
					      "0x%04x %6i 0x%04x %6i "
					      "%s\n",
					/*@ #FAITHFUL-999zzzzw2 (W384 §5): the four columns 7.5.1 @0x3cfa8
					   prints from the table0 words just read, not from cop_tbl_cfg. */
					cop_id, cnt, tabletype,
					size,
					entry_width,
					key_size,
					counter,
					base,
					data_mask, aux_v, aux, func,
					cop_tbl_cfg[cop_id*8 + cnt].name);
			}
		}
	}

	if (ret)
		seq_printf(s,
			   /* TEXTPARITY-751-ONU: no space before the newline. The
			      oracle's NUL-bounded literal ends "...register read\n". */
			   "there was an error during table0 register read\n");
}

struct table_meta_info {
	uint32_t cop_id;
	uint32_t tableid;
	uint32_t tabletype;
	uint32_t entry_id;
	uint32_t entry_width;
	uint32_t func;
	uint32_t data_mask;
	uint32_t wordsize;
	uint32_t key_size;
	uint32_t counter;
	uint32_t base;
	uint32_t size;
	uint32_t aux;
	uint32_t aux_v;
};

STATIC void gpe_default_cop_table_entry(struct seq_file *s,
					const uint16_t cnt,
					struct table_meta_info *m,
					uint32_t *data)
{
	int16_t msg;
	uint32_t next;

#ifndef ONU_COP_FLIP_DUMPS
	switch (m->key_size) {
			case 16:
				seq_printf(s, "%04x", (data[0] >> 16) & 0xFFFF);
				seq_printf(s, "(%04x) ", data[0] & 0xFFFF);
			for (msg = 1; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 32:
				seq_printf(s, "(%08x) ", data[0]);
			for (msg = 1; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 64:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x) ", data[1]);
			for (msg = 2; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 96:
				for (msg = 0; msg < 2; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 128:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x) ", data[3]);
			for (msg = 4; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 144:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x) ", data[3]);
				seq_printf(s, "%04x", (data[4] >> 16) & 0xFFFF);
				seq_printf(s, "(%04x) ", data[4] & 0xFFFF);
			for (msg = 5; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 160:
				seq_printf(s, "(%08x ", data[0]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[3]);
				seq_printf(s, "%08x) ", data[4]);
			for (msg = 5; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;

			default:
			for (msg = 0; msg < m->wordsize; msg++)
					seq_printf(s, "%08x ", data[msg]);
				break;
		}
#else
	switch (m->key_size) {
			case 16:
			for (msg = m->wordsize-1; msg > 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "%04x", (data[0] >> 16) & 0xFFFF);
				seq_printf(s, "(%04x) ", data[0] & 0xFFFF);
				break;
			case 32:
			for (msg = m->wordsize-1; msg > 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x) ", data[0]);
				break;
			case 64:
			for (msg = m->wordsize-1; msg > 1; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;
			case 96:
				for (msg = 1; msg >= 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				break;
			case 128:
			for (msg = m->wordsize-1; msg > 3; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x ", data[3]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;
			case 144:
			for (msg = m->wordsize-1; msg > 4; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%04x) ", data[4] & 0xFFFF);
				seq_printf(s, "%04x", (data[4] >> 16) & 0xFFFF);
				seq_printf(s, "(%08x ", data[3]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;
			case 160:
			for (msg = m->wordsize-1; msg > 4; msg--)
					seq_printf(s, "%08x ", data[msg]);
				seq_printf(s, "(%08x ", data[4]);
				seq_printf(s, "%08x ", data[3]);
				seq_printf(s, "%08x ", data[2]);
				seq_printf(s, "%08x ", data[1]);
				seq_printf(s, "%08x) ", data[0]);
				break;

			default:
			for (msg = m->wordsize-1; msg >= 0; msg--)
					seq_printf(s, "%08x ", data[msg]);
				break;
		}
	msg = m->wordsize;
#endif
	if (m->tabletype == ONU_GPE_COP_LLIST) {

		next = (data[msg-1] >> 16) & 0x3FFF;
		next = (next - m->base) / m->entry_width;

		if ((data[msg-1] & (1<<30)) == 0) {
			if (next >= m->size)
				seq_printf(s, "->[%i (ILLEGAL)] ", next);
			else
				seq_printf(s, "->[%i] ", next);
		}

		if ((m->base + cnt * m->entry_width) == m->aux)
			seq_printf(s, "<-AUX ");
	}

	if (m->entry_id == ONU_GPE_VLAN_RULE_TABLE_ID) {
		if (data[msg-1] & (1<<29))
			seq_printf(s, "DEF ");
	}

	if (m->tabletype == ONU_GPE_COP_VARRAY ||
	    m->tabletype == ONU_GPE_COP_LIST   ||
	    m->tabletype == ONU_GPE_COP_LLIST  ||
	    m->tabletype == ONU_GPE_COP_HASH ) {

		if (data[msg-1] & (1<<31))
			seq_printf(s, "V ");
	}

	if (m->tabletype == ONU_GPE_COP_LIST ||
	    m->tabletype == ONU_GPE_COP_LLIST) {

		if (data[msg-1] & (1<<30))
			seq_printf(s, "E ");
	}

	seq_printf(s, "\n");
}

STATIC void cprintf(struct seq_file *s, const char *fmt, const uint32_t val)
{
	if(val)
		seq_printf(s, fmt, val);
	else
		seq_printf(s, "; ");
}

STATIC void cprintfe(struct seq_file *s, const char *fmt,
		     const uint8_t p, const uint32_t val)
{
	if (val) {
		seq_printf(s, fmt, val);
	} else {
		switch(p) {
		case 4: seq_printf(s, ";    "); break;
		case 3: seq_printf(s, ";   "); break;
		case 2: seq_printf(s, ";  "); break;
		default: seq_printf(s, "; "); break;
		}
	}
}

STATIC void gpe_custom_ext_vlan_table_entry(struct seq_file *s,
					    const uint32_t no,
					    struct table_meta_info *meta,
					    uint32_t *data)
{
	struct gpe_extended_vlan_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "out tpid;");
		seq_printf(s, "in tpid;");
		seq_printf(s, "vlan rule pointer;");
		seq_printf(s, "dscp pointer\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	seq_printf(s, "%d", no);
	cprintf(s, ";0x%04x", entry.output_tpid);
	cprintf(s, ";0x%04x", entry.input_tpid);
	cprintfe(s, ";%4d", 4, entry.vlan_rule_table_pointer);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_ext_vlan_rule_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_vlan_rule_table entry;

	if (data == NULL) {
		seq_printf(s, ";;;enable;;;ethertype filter;;;;;outer;;;;;;;"
					 "inner;;;;;;\n");
		seq_printf(s, "no;");
		seq_printf(s, "end;");
		seq_printf(s, "def;");
		seq_printf(s, "two;");
		seq_printf(s, "one;");
		seq_printf(s, "zero;");
		seq_printf(s, "5;");
		seq_printf(s, "4;");
		seq_printf(s, "3;");
		seq_printf(s, "2;");
		seq_printf(s, "1;");
		seq_printf(s, "de enable;");
		seq_printf(s, "de filter;");
		seq_printf(s, "input tpid enable;");
		seq_printf(s, "vid enable;");
		seq_printf(s, "vid filter;");
		seq_printf(s, "priority enable;");
		seq_printf(s, "priority filter;");
		seq_printf(s, "de enable;");
		seq_printf(s, "de filter;");
		seq_printf(s, "input tpid enable;");
		seq_printf(s, "vid enable;");
		seq_printf(s, "vid filter;");
		seq_printf(s, "priority enable;");
		seq_printf(s, "priority filter\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.end);
	cprintf(s, ";%d", entry.def);
	cprintf(s, ";%d", entry.two_enable);
	cprintf(s, ";%d", entry.one_enable);
	cprintf(s, ";%d", entry.zero_enable);
	cprintf(s, ";%d", entry.ethertype_filter5_enable);
	cprintf(s, ";%d", entry.ethertype_filter4_enable);
	cprintf(s, ";%d", entry.ethertype_filter3_enable);
	cprintf(s, ";%d", entry.ethertype_filter2_enable);
	cprintf(s, ";%d", entry.ethertype_filter1_enable);
	cprintf(s, ";%d", entry.outer_de_enable);
	cprintf(s, ";%d", entry.outer_de_filter);
	cprintf(s, ";%d", entry.outer_input_tpid_enable);
	cprintf(s, ";%d", entry.outer_vid_enable);
	cprintfe(s, ";%4d", 4, entry.outer_vid_filter);
	cprintf(s, ";%d", entry.outer_priority_enable);
	cprintf(s, ";%d", entry.outer_priority_filter);
	cprintf(s, ";%d", entry.inner_de_enable);
	cprintf(s, ";%d", entry.inner_de_filter);
	cprintf(s, ";%d", entry.inner_input_tpid_enable);
	cprintf(s, ";%d", entry.inner_vid_enable);
	cprintfe(s, ";%4d", 4, entry.inner_vid_filter);
	cprintf(s, ";%d", entry.inner_priority_enable);
	cprintf(s, ";%d", entry.inner_priority_filter);
	seq_printf(s, "\n");
}

STATIC void
gpe_custom_ext_vlan_treatment_table_entry(struct seq_file *s,
					  const uint32_t no,
					  struct table_meta_info *meta,
					  uint32_t *data)
{
	struct gpe_vlan_treatment_table entry;

	if (data == NULL) {
		seq_printf(s, ";;;;tagb;tagb;tagb;taga;taga;taga\n");
		seq_printf(s, "no;");
		seq_printf(s, "inner not generate;");
		seq_printf(s, "outer not generate;");
		seq_printf(s, "discard enable;");
		seq_printf(s, "tpid;");
		seq_printf(s, "vid;");
		seq_printf(s, "treatment;");
		seq_printf(s, "tpid;");
		seq_printf(s, "vid;");
		seq_printf(s, "treatment\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.inner_not_generate);
	cprintf(s, ";%d", entry.outer_not_generate);
	cprintf(s, ";%d", entry.discard_enable);
	cprintf(s, ";%d", entry.tagb_tpid_treatment);
	cprintfe(s, ";%4d", 4, entry.tagb_vid_treatment);
	cprintfe(s, ";%2d", 2, entry.tagb_treatment);
	cprintf(s, ";%d", entry.taga_tpid_treatment);
	cprintfe(s, ";%4d", 4, entry.taga_vid_treatment);
	cprintfe(s, ";%2d", 2, entry.taga_treatment);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_ext_dsgem_table_entry(struct seq_file *s,
					     const uint32_t no,
					     struct table_meta_info *meta,
					     uint32_t *data)
{
	struct gpe_ds_gem_port_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "bridge port index0;1;2;3;4;5;6;7;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "ingress color marking;");
		seq_printf(s, "ext vlan enable;");
		seq_printf(s, "ext vlan index;");
		seq_printf(s, "ext vlan ingress mode;");
		seq_printf(s, "gem mac swap enable;");
		seq_printf(s, "gem loopback enable;");
		/*@ #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W559 §12: 7.5.1 anon@0x2d028 has 24 value columns
		   (24 `jal 0x2d00c` @0x2d1b0..0x2d37c) and no fid-mask / pppoe / napt column; ours had six more here. */
		seq_printf(s, "gem port type;");
		seq_printf(s, "lan port index;");
		seq_printf(s, "max bridge index;");
		seq_printf(s, "interworking option;");
		seq_printf(s, "queue selection mode;");
		seq_printf(s, "egress queue offset;");
		seq_printf(s, "exception_profile;");
		seq_printf(s, "ds_gem_meter_enable;");
		seq_printf(s, "ds_gem_meter_id\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.bridge_port_index0);
	cprintf(s, ";%d", entry.bridge_port_index1);
	cprintf(s, ";%d", entry.bridge_port_index2);
	cprintf(s, ";%d", entry.bridge_port_index3);
	cprintf(s, ";%d", entry.bridge_port_index4);
	cprintf(s, ";%d", entry.bridge_port_index5);
	cprintf(s, ";%d", entry.bridge_port_index6);
	cprintf(s, ";%d", entry.bridge_port_index7);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.ingress_color_marking);
	cprintf(s, ";%d", entry.ext_vlan_enable);
	cprintf(s, ";%d", entry.ext_vlan_index);
	cprintf(s, ";%d", entry.ext_vlan_ingress_mode);
	cprintf(s, ";%d", entry.gem_mac_swap_enable);
	cprintf(s, ";%d", entry.gem_loopback_enable);
	cprintf(s, ";%d", entry.gem_port_type);
	cprintf(s, ";%d", entry.lan_port_index);
	cprintf(s, ";%d", entry.max_bridge_index);
	cprintf(s, ";%d", entry.interworking_option);
	cprintf(s, ";%d", entry.queue_selection_mode);
	cprintf(s, ";%d", entry.egress_queue_offset);
	cprintf(s, ";%d", entry.exception_profile);
	cprintf(s, ";%d", entry.ds_gem_meter_enable);
	cprintf(s, ";%d", entry.ds_gem_meter_id);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_ext_usgem_table_entry(struct seq_file *s,
					     const uint32_t no,
					     struct table_meta_info *meta,
					     uint32_t *data)
{
	struct gpe_us_gem_port_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "queue marking mode;");
		seq_printf(s, "ext vlan egress mode;");
		seq_printf(s, "ext vlan incremental enable;");
		seq_printf(s, "egress color marking;");
		seq_printf(s, "ext vlan enable;");
		seq_printf(s, "ext vlan index;");
		seq_printf(s, "egress queue index;");
		/*@ #FAITHFUL-999zzzzhb the oracle has TWELVE columns here and ours had ten; the
		   two missing ones sit exactly between `egress queue index' and
		   `exception_profile' (relocations @0x2d45c/@0x2d46c). Every other column and
		   its position already matched. */
		seq_printf(s, "us_gem_meter_id;");
		seq_printf(s, "us_gem_meter_enable;");
		seq_printf(s, "exception_profile\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.queue_marking_mode);
	cprintf(s, ";%d", entry.ext_vlan_egress_mode);
	cprintf(s, ";%d", entry.ext_vlan_incremental_enable);
	cprintf(s, ";%d", entry.egress_color_marking);
	cprintf(s, ";%d", entry.ext_vlan_enable);
	cprintf(s, ";%d", entry.ext_vlan_index);
	cprintf(s, ";%d", entry.egress_queue_index);
	cprintf(s, ";%d", entry.us_gem_meter_id);
	cprintf(s, ";%d", entry.us_gem_meter_enable);
	cprintf(s, ";%d", entry.exception_profile);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_tagging_filter_table_entry(struct seq_file *s,
						  const uint32_t no,
						  struct table_meta_info *meta,
						  uint32_t *data)
{
	struct gpe_tagging_filter_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "pass_on_match_enable;");
		seq_printf(s, "tagged_drop_enable;");
		seq_printf(s, "tagged_pass_enable;");
		/*@ #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W559 §4: 7.5.1 anon@0x2d698 prints five columns;
		   w0[16] (untagged_drop_enable) is never read by it. */
		seq_printf(s, "tci_mask;");
		seq_printf(s, "vlan_table_index\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.pass_on_match_enable);
	cprintf(s, ";%d", entry.tagged_drop_enable);
	cprintf(s, ";%d", entry.tagged_pass_enable);
	cprintf(s, ";0x%04x", entry.tci_mask);
	cprintf(s, ";0x%04x", entry.vlan_table_index);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdmac_table_entry(struct seq_file *s,
					       const uint32_t no,
					       struct table_meta_info *meta,
					       uint32_t *data)
{
	struct gpe_short_fwd_table_mac entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "bridge_port_index;");
		seq_printf(s, "key_code;");
		seq_printf(s, "fid;");
		seq_printf(s, "learning_time_stamp;");
		seq_printf(s, "activity;");
		seq_printf(s, "dynamic_enable;");
		seq_printf(s, "limitation\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.zero_port_map_indicator == 1)
		return;

	seq_printf(s, "%d", no);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";%d", entry.bridge_port_index);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";%d", entry.fid);
	cprintf(s, ";%d", entry.learning_time_stamp);
	cprintf(s, ";%d", entry.activity);
	cprintf(s, ";%d", entry.dynamic_enable);
	cprintf(s, ";%d", entry.limitation);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdmacmc_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_short_fwd_table_mac_mc entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "port_map;");
		seq_printf(s, "include_enable;");
		seq_printf(s, "key_code;");
		seq_printf(s, "fid;");
		seq_printf(s, "dynamic_enable;");
		seq_printf(s, "msf_enable\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.one_port_map_indicator == 0)
		return;

	seq_printf(s, "%d", no);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";0x%x", entry.port_map);
	/*@ #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W559 §7: `andi $6,$6,0xf' @0x2e33c — 4 bits */
	cprintf(s, ";0x%x", entry.include_enable & 0xf);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";%d", entry.fid);
	cprintf(s, ";%d", entry.dynamic_enable);
	cprintf(s, ";%d", entry.msf_enable);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdipv4_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_short_fwd_table_ipv4 entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "bridge_port_index;");
		seq_printf(s, "ip_address;");
		seq_printf(s, "fid;");
		/*@ #FAITHFUL-999zzzzhe: encapsulation_index is an OURS-ONLY EIGHTH COLUMN. The
		   oracle's short-fwd-ipv4 formatter emits exactly SEVEN --
		   'no; bridge_index; bridge_port_index; ip_address; fid; key_code; activity' --
		   resolved from its own .rodata references (the probe reproduces
		   ictrlg_table_dump's ten strings before being trusted on an unnamed body).
		   Header AND data both carried it, so our view was self-consistent and still one
		   field wider than stock's: anything reading this /proc file by POSITION takes our
		   encapsulation_index for stock's activity, and the last column falls off the end.
		   The FIELD stays in the struct and is untouched — only this view's column list
		   changes. */
		seq_printf(s, "key_code;");
		seq_printf(s, "activity\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.zero_dynamic_enable == 1)
		return;

	if (entry.zero_port_map_indicator == 1)
		return;

	if (entry.zero_limitation == 1)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";%d", entry.bridge_port_index);
	cprintf(s, ";0x%08x", entry.ip_address);
	cprintf(s, ";%d", entry.fid);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";%d", entry.activity);
	seq_printf(s, "\n");
}

STATIC void gpe_custom_shortfwdipv4mc_table_entry(struct seq_file *s,
						 const uint32_t no,
						 struct table_meta_info *meta,
						 uint32_t *data)
{
	struct gpe_short_fwd_table_ipv4_mc entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "ip_address;");
		seq_printf(s, "fid;");
		seq_printf(s, "key_code;");
		seq_printf(s, "port_map;");
		seq_printf(s, "include_enable;");
		seq_printf(s, "msf_enable;");
		seq_printf(s, "igmp;");
		/*@ #FAITHFUL-999zzzzgv the oracle's ipv4-mc formatter has ELEVEN columns
		   and ours had ten. Its ordered header list, read out of the binary by
		   walking the formatter's own `<field>;' relocations in address order
		   (region @0x2e584), is:
		     no;bridge_index;ip_address;fid;key_code;port_map;include_enable;
		     msf_enable;igmp;source_filter_pointer;activity
		   so the missing column sits BETWEEN igmp and activity, and we already
		   carry the field (gpe_short_fwd_table_ipv4_mc.source_filter_pointer,
		   a 9-bit member). */
		seq_printf(s, "source_filter_pointer;");
		seq_printf(s, "activity\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	if (entry.zero_dynamic_enable == 1)
		return;

	if (entry.one_port_map_indicator == 0)
		return;

	if (entry.zero_limitation == 1)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";0x%08x", entry.ip_address);
	/*@ #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W559 §11: 7.5.1 anon@0x2e568 prints fid = `ext $6,$6,0x10,0x6'
	   @0x2e6e0 (6 bits) and include_enable = `andi $6,$6,0xf' @0x2e71c (4 bits). */
	cprintf(s, ";%d", entry.fid & 0x3f);
	cprintf(s, ";%d", entry.key_code);
	cprintf(s, ";0x%02x", entry.port_map);
	cprintf(s, ";0x%02x", entry.include_enable & 0xf);
	cprintf(s, ";%d", entry.msf_enable);
	cprintf(s, ";%d", entry.igmp);
	cprintf(s, ";%d", entry.source_filter_pointer);
	cprintf(s, ";%d", entry.activity);
	seq_printf(s, "\n");
}

/*@* #FAITHFUL-PORT (W116 P2.3, oracle formatter anon@0x2d5c8, 208 B):
    no;vid_outer;cross_connect  — table id 1, ONU_GPE_FID_ASSIGNMENT_TABLE.

    ⭐ The oracle uses THIS SAME body for gpe_table_fidass: the two 16-byte stubs
      @0x3d1a4 and @0x3d1b4 are byte-identical (W116 P2.12(b)), same id 1, same
      formatter — the two /proc files differ only in their filename.  Until 999zzzzzzzzz83
      gpe_table_fidass used a seven-column formatter of ours (W132 §7.3, W559 §3); it now
      passes this body, as 7.5.1 does, and that formatter is gone.
    ⚠ The guard is bit 31 of the SECOND word (bgez @0x2d620 on w1), i.e. `valid`. */
STATIC void gpe_custom_fidassmasked_table_entry(struct seq_file *s,
						const uint32_t no,
						struct table_meta_info *meta,
						uint32_t *data)
{
	struct gpe_fwd_id_table entry;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "vid_outer;");
		seq_printf(s, "cross_connect\n");
		return;
	}

	memcpy(&entry, data, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", entry.vid_outer);
	cprintf(s, ";%d", entry.cross_connect);
	seq_printf(s, "\n");
}

STATIC void gpe_cop_table_display(struct seq_file *s,
				  uint32_t entry_id,
				  void (*custom_dump)(struct seq_file *s,
						      const uint32_t no,
						      struct table_meta_info *m,
						      uint32_t *data))
{
	struct gpe_table_entry entry;
	struct table_meta_info m;
	uint16_t cnt;
	uint32_t data[8];
	enum onu_errorcode ret;
	uint32_t code_ram;
	uint32_t data_ram;
	uint32_t i;
	uint32_t instr;
	uint32_t debug = 0;
#ifdef INCLUDE_COP_DEBUG
	int8_t opcode[256];
#endif
	uint16_t tmp;
	struct onu_control *ctrl = &onu_control[0];

#ifdef INCLUDE_COP_DEBUG
	opcode[0] = 0;
#endif

	/* Global */
	entry.id = entry_id;
	m.cop_id    = GPE_TABLE_COP(entry.id);
	m.tableid  = GPE_TABLE_ID(entry.id);

#ifdef INCLUDE_COP_DEBUG
	/*    one trace might get lost, debugging PE and hardware coprocessor in
	    parallel is not possible */
	debug = cop_debug_get(m.cop_id);
	cop_debug_set(m.cop_id, 0);
#endif

	entry.instance 	= m.cop_id;

	/*
	 TABLEx0 - TABLEx2
	*/

	for (i = 0; i <= 2; i++) {
		entry.index = 0x000 + (m.tableid * 4) + i;
		ret 	    = (enum onu_errorcode)cop_table0_read(&entry);
		data[i]	    = entry.data.message.data[0];
	}

	m.entry_id = entry_id;
	m.data_mask = (data[0] >> 16) & 0xFFFF;
	m.key_size = onu_gpe_cop_keysize[(data[0] >> 8) & 0x7];
	m.entry_width = onu_gpe_cop_entrysize[(data[0] >> 6) & 0x3];
	m.func = (data[0] >>  3) & 0x7;
	m.tabletype = (data[0] >>  0) & 0x7;

	m.size = (data[1] >> 16) & 0xFFFF;
	m.base = (data[1] >>  0) & 0xFFFF;

	m.aux_v = (data[2] >> 31) & 0x1;
	m.counter = (data[2] >> 16) & 0x3FF;
	m.aux = (data[2] >>  0) & 0xFFFF;

	/* Global*/
	seq_printf(s, "\nName:        %s\n", cop_tbl_cfg[entry.id].name);
	seq_printf(s, "ID:          %d\n", entry_id);

	/*
	 Table Data
	*/
	m.wordsize = cop_table_size_get(m.cop_id, m.tableid);
	if (m.tabletype == ONU_GPE_COP_HASH) {
		m.wordsize = 1;
		m.key_size = 0;
	}

	m.entry_width = m.entry_width / 32;

	/* print header */
	if (custom_dump && raw_mode == 0)
		custom_dump(s, -1, &m, NULL);

	entry.instance 	= 1; /* don't care */
	for (cnt = 0; cnt < m.size; cnt++) {
		if (custom_dump == NULL || raw_mode != 0)
			seq_printf(s, "[%04d]: ", cnt);

		entry.id = entry_id;
		entry.index = cnt;
		ret = TABLE_READ(ctrl, &entry);
		if (ret) /* stop upon error while data read */
			break;

		memcpy(&data, &entry.data, m.wordsize * 4);

		if (custom_dump && raw_mode == 0)
			custom_dump(s, cnt, &m, data);
		else
			gpe_default_cop_table_entry(s, cnt, &m, data);
	}

	if (custom_dump && raw_mode == 0)
		return;

	/* Table */
	seq_printf(s, "\nTable:       %i\n", m.tableid);

	seq_printf(s, " Type:       %s (%i)\n"
				  " Size:       %i\n"
				  " Entry size: %i\n"
				  " Key size:   %i\n"
				  " Counter:    %i\n"
				  " Base:       0x%04x\n\n",
				  type[m.tabletype],
				  m.tabletype,
				  m.size,
				  m.entry_width*32,
				  m.key_size,
				  m.counter,
				  m.base);

	seq_printf(s, " Data Mask:  0x%04x\n"
				  " AUX valid:  %i\n"
				  " AUX:        0x%04x\n\n"
				  " Func:       %i\n",
				  m.data_mask,
				  m.aux_v,
				  m.aux,
				  m.func
				  );

	/* Table.CUSTOM */
	if (m.func == 1) {
		entry.instance 	= m.cop_id;

		/* CUSTOM0-CUSTOM7 */
		for (i = 0; i <= 7; i++) {
			entry.index	= 0x300 + i;
			ret		= (enum onu_errorcode)cop_table0_read(&entry);
			data[i]		= entry.data.message.data[0];
		}

		seq_printf(s,
					"  XTRUE:     %d\n"
					"  DEF RULE:  %d\n"
					"  TPID:      0x%04x\n",
					(data[0] >>  1) & 1,
					(data[0] >>  0) & 1,
					(data[0] >> 16) & 0xffff
					);

		seq_printf(s,
					"  ETY 1:     0x%04x\n"
					"  ETY 2:     0x%04x\n"
					"  ETY 3:     0x%04x\n"
					"  ETY 4:     0x%04x\n"
					"  ETY 5:     0x%04x (MASK=%04x)\n"
					"  SPARE 1:   0x%04x (MASK=%04x)\n"
					"  SPARE 2:   0x%04x (MASK=%04x)\n",
					data[1] & 0xffff,
					data[2] & 0xffff,
					data[3] & 0xffff,
					data[4] & 0xffff,
					data[5] & 0xffff, (data[5]>>16) & 0xffff,
					data[6] & 0xffff, (data[6]>>16) & 0xffff,
					data[7] & 0xffff, (data[7]>>16) & 0xffff
				);
	}

	/*
	 GLOBAL0-GLOBAL3
	*/
	entry.id = entry_id;
	entry.instance 	= m.cop_id;
	if (is_falcon_chip_a2x())
		tmp = 5;
	else
		tmp = 2;

	for (i = 0; i <= tmp; i++) {
		entry.index = 0x100+i;
		ret 	    = (enum onu_errorcode)cop_table0_read(&entry);
		data[i]     = entry.data.message.data[0];
	}

	code_ram    = (data[1]>>16) & 0xff;
	data_ram    = (data[1]>> 0) & 0xffff;

	/* COP */
	seq_printf(s, "\nCOP:         %s (%i)\n", coptype[m.cop_id], m.cop_id);
	if (is_falcon_chip_a2x())
		seq_printf(s, " Comp:       0x%08x\n",data[5]);

	seq_printf(s, " Version:    %d\n"
				  " Tables:     %d\n"
				  " Code RAM:   %d\n"
				  " Data RAM:   %d\n",
				(data[1]>>28) & 0xf,
				(data[1]>>24) & 0xf,
				(data[1]>>16) & 0xff,
				((data[1]>> 0) & 0xffff)*4
			   );

	seq_printf(s, " Functions:  ");
	if (data[0] & (1<<16)) seq_printf(s, "Generic ");
	if (data[0] & (1<<17)) seq_printf(s, "Custom ");
	seq_printf(s, "\n");

	seq_printf(s, " Types:      ");
	if (data[0] & (1<<0) )  seq_printf(s, "ARRAY ");
	if (data[0] & (1<<0) )  seq_printf(s, "VARRAY ");
	if (data[0] & (1<<0) )  seq_printf(s, "LIST ");
	if (data[0] & (1<<0) )  seq_printf(s, "LLIST ");
	if (data[0] & (1<<0) )  seq_printf(s, "HASH ");
	seq_printf(s, "\n");

	seq_printf(s, " Trace:      %d\n"
				  " Trace ID:   0x%02x\n"
				  " Prescale:   0x%04x\n",
				/*(data[2]>> 0) & 0x1, */ debug,
				(data[2]>>16) & 0x7f,
				(data[3]>> 0) & 0xffff
			   );

	seq_printf(s, "\n");


	/*
	 Micro Code
	*/

	/*@ Microcode version information
	   #FAITHFUL-PORT(473 mc version walk) — 999zzzzzzzzz88993, W615 §6: 7.5.1 exits when the post-incremented index
	   reaches 0x100 (`bne $17,$21' @0x3a8dc, $17 = i+1), so it prints characters 0..254 only. */
	for (i = 0; i < 255; i++) {
		seq_printf(s, "%c", mc_version_string[m.cop_id][i]);

		if (mc_version_string[m.cop_id][i] == '\0') {
			seq_printf(s, "\n");
			if (mc_version_string[m.cop_id][i+1] == '\0') {
				seq_printf(s, "\n");
				break;
			}
		}
	}

	/* Microcode label information */
	seq_printf(s, "Interface / Available function pointers:\n");
	for (i = 0; i < IF_LABEL_MAX; i++) {
		  if (labelmapping[i].cop_id == m.cop_id)
			seq_printf(s, " %s: 0x%02x\n",
						labelmapping[i].label_name,
						labelmapping[i].func_addr);
	}
	seq_printf(s, "\n");

	/* Microcode code */
	if (code_ram > 0) {
		seq_printf(s, " Code:\n");

		for (i = 0; i < code_ram; i++) {
			entry.index = 0x200 + i;
			ret 	= (enum onu_errorcode)cop_table0_read(&entry);
			instr	= entry.data.message.data[0] & 0xffff;

#ifdef INCLUDE_COP_DEBUG
			cop_debug_disassembly(instr, opcode, sizeof(opcode));
			/*@ #FAITHFUL-999zzzzhd: 7.5.1 splits this into TWO calls and the .rodata
			   shows it — '  %02X:      %04X ' (trailing SPACE, no newline) sits
			   immediately before a bare '%s' at .rodata+0x9bafc. We fused them into
			   one format, which is why our row read as a separate literal. */
			seq_printf(s, "  %02X:      %04X ", i, instr);
			seq_printf(s, "%s", opcode);
			seq_printf(s, "\n");
#else
			seq_printf(s, "  %02X:      %04X\n", i, instr);
#endif

		}
		seq_printf(s, "\n");
	}

#ifdef INCLUDE_COP_DEBUG
	/* consider PE and COP might operate parallel, one trace might get lost,
	   debugging of PE and COP in parallel not possible */
	cop_debug_set((uint8_t)m.cop_id, debug);
#endif

	if (ret)
		seq_printf(s, "there was an error code: %d during "
			      "gpe_table_entry_read\n", ret);
}


void gpe_table_dsgem(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_DS_GEM_PORT_TABLE_ID,
			      gpe_custom_ext_dsgem_table_entry);
}

void gpe_table_usgem(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_US_GEM_PORT_TABLE_ID,
			      gpe_custom_ext_usgem_table_entry);
}

void gpe_table_fidhash(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_FID_HASH_TABLE_ID, NULL);
}

/*@ ===== #FAITHFUL-PORT: the two GEM-port procfs views =====
   Oracle `gpe_gem_port_dump` @0x2ba70 (164 B) and `gpe_gem_port_counters_dump` @0x2bb14 (212 B),
   both decoded personally 2026-08-27. They are entries in the oracle's own procfs dump registry
   (`.data + 0x1f4`, stride 0x14 = {name, dump_fn, dump_start_fn, 0, 0}), under the names
   "gpe_gem_port" and "gpe_gem_port_cnt" — which is why neither has a single R_MIPS_26 caller and
   both are nonetheless LIVE. ⚠ Finding that took the pyelftools route: `readelf -rW | grep <addr>`
   is a guaranteed false absence for a table entry in a REL object, because the addend lives in the
   target section's BYTES, not in the relocation record.

   ⭐ THEIR "UNRESOLVED ANON CALLEES" WERE NEVER A BLOCKER — they are functions we already have.
   `re_callees` reports `anon@0x260ac` and `anon@0x27d20`, and gap-bounding from `readelf -sW` puts
   each immediately BEFORE a 12-byte named symbol whose whole body is
   `lw $4,0x0($5)` / `j <the anon>` / `move $5,$6` — the documented stub/body split, where the
   ioctl-shaped `(p_dev, in, out)` becomes `body(*in, out)`. So `anon@0x260ac` is
   `gpe_gem_port_get`'s body and `anon@0x27d20` is `gpe_gem_total_counter_get`'s, and we have both.
   Ours ignore `p_dev` (`UNUSED_PARAM_DEV` / `(void)p_dev`), so a dump may pass NULL. */

/*@* #FAITHFUL-PORT: oracle `gpe_gem_port_dump` @0x2ba70.
    Loop `for (i = 0; i != 0x1000; i++)` — the `bne $16,$17` at 0x2baf0 against `$17 = 0x1000`,
    with the increment in its DELAY SLOT, so it is an inequality test over 4096 gem port ids.
    Prints a row only when the getter returns 0 (`bnez $2,0x2baf0` @0x2bab4).

    ⚠⚠ THE COLUMN ORDER IS NOT THE STRUCT ORDER, AND THAT IS THE ORACLE'S. The six varargs are, in
    order, out+0x00, +0x04, +0x08, +0x0c, **+0x18**, **+0x10** — i.e. `encryption_enable` is printed
    BEFORE `data_direction`, matching the header's "ENCRYPT  DIR" while the struct has
    data_direction, then gem_port_enable, then encryption_enable. ⚠ `gem_port_enable` (+0x14) is
    deliberately NOT printed. Both strings were resolved by RELOCATION SYMBOL INDEX, never by name
    (13 symbols in this module share the name `$LC62`, so a name lookup is a 1-in-13 guess). */
void gpe_gem_port_dump(struct seq_file *s)
{
	uint32_t i;

	seq_printf(s, "GEM PORT ID  GEM PORT IDX  OMCI  MC  ENCRYPT  DIR\n");

	for (i = 0; i != ONU_GPE_MAX_GEM_PORT_ID; i++) {
		struct gem_port_id in;
		struct gpe_gem_port out;

		in.val = i;
		if (gpe_gem_port_get(NULL, &in, &out) != ONU_STATUS_OK)
			continue;

		seq_printf(s, "%11d  %12d  %4d  %2d  %7d  %3d\n",
			   out.gem_port_id, out.gem_port_index,
			   out.gem_port_is_omci, out.gem_port_is_mc,
			   out.encryption_enable,		/*@ out+0x18, printed 5th */
			   out.data_direction);			/*@ out+0x10, printed 6th */
	}
}

/*@* #FAITHFUL-PORT: oracle `gpe_gem_port_counters_dump` @0x2bb14.
    Same 4096-iteration loop, but TWO getters in sequence, and either failing skips the row
    (`bnez $2` at 0x2bb58 and 0x2bb68 both branch to the increment):
      1. the gem-port body, keyed on the loop index i;
      2. the total-counter body, keyed on **`port.gem_port_index`** — `lw $4,0x58($sp)` in the
         first call's DELAY SLOT, where sp+0x54 is the port struct, so sp+0x58 is its +0x04.
         ⚠ NOT the gem_port_id. Our getter bounds that argument at 256, which is the gem-port
         INDEX space and is therefore consistent.

    ⚠ THE FORMAT TAKES SIX CONVERSIONS BUT TEN ARGUMENT WORDS, because four are `%llu`: the string
    is "%11u  %12u  %9llu  %9llu  %9llu  %9llu". That is what makes the ten `lw`/`sw` pairs at
    0x2bb6c..0x2bbbc add up, and it is why reading them as ten separate columns would be wrong.
    ⚠ ORDER: TX before RX. The counter buffer is {gem, ictrlg(16 B), octrlg(16 B)} — our own
    `gpe_gem_total_counter_get` writes it that way — and the print emits the OCTRLG pair first
    (words 5..8) then the ICTRLG pair (words 1..4), with word 0 (the echoed gem id) skipped because
    the id is already the first column. ictrlg = RX, octrlg = TX, which the struct field names
    (`rx_frames`/`rx_bytes` vs `tx_frames`/`tx_bytes`) confirm independently of the header. */
void gpe_gem_port_counters_dump(struct seq_file *s)
{
	uint32_t i;

	seq_printf(s, "GEM PORT ID  GEM PORT IDX  TX FRAMES   TX BYTES  "
		      "RX FRAMES   RX BYTES   \n");

	for (i = 0; i != ONU_GPE_MAX_GEM_PORT_ID; i++) {
		struct gem_port_id in;
		struct gpe_gem_port port;
		uint32_t cnt[9];
		const struct gpe_cnt_ictrlg_gem_val *ic;
		const struct gpe_cnt_octrlg_gem_val *oc;

		in.val = i;
		if (gpe_gem_port_get(NULL, &in, &port) != ONU_STATUS_OK)
			continue;
		if (gpe_gem_total_counter_get(NULL, &port.gem_port_index,
					      cnt) != ONU_STATUS_OK)
			continue;

		ic = (const struct gpe_cnt_ictrlg_gem_val *)&cnt[1];
		oc = (const struct gpe_cnt_octrlg_gem_val *)&cnt[5];

		seq_printf(s, "%11u  %12u  %9llu  %9llu  %9llu  %9llu\n",
			   i, port.gem_port_index,
			   oc->tx_frames, oc->tx_bytes,		/* words 5..8, printed FIRST */
			   ic->rx_frames, ic->rx_bytes);	/* words 1..4 */
	}
}

/*@ #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W559 §3: the oracle stub @0x3d1a4 passes anon@0x2d5c8 — the SAME
   formatter as gpe_table_fidassmasked below. */
void gpe_table_fidass(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_FID_ASSIGNMENT_TABLE_ID,
			      gpe_custom_fidassmasked_table_entry);
}

/*@* #FAITHFUL-PORT (W116 §3.1, oracle stub gpe_table_fidassmasked@0x3d1b4):
    `addiu $5,$zero,0x1` — table id 1 — and formatter anon@0x2d5c8.
    ⛔ NOT cop_tbl_cfg[6] "ONU_GPE_FID_ASSIGNMENT_TABLE_MASKED": the name matches the view
      but the ORACLE loads 1, and its stub is byte-identical to gpe_table_fidass's. */
void gpe_table_fidassmasked(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_FID_ASSIGNMENT_TABLE_ID,
			      gpe_custom_fidassmasked_table_entry);
}

/*@* #FAITHFUL-PORT (W116 §3.1 + P2.12(b), oracle stub gpe_table_shortfwdmacalt@0x3d23c):
    `addiu $5,$zero,0xc` — table id 12 — and formatter anon@0x2dfb4, which is THE SAME
    body the oracle passes for gpe_table_shortfwdmac (id 10).  One decode, two tables:
    reuse gpe_custom_shortfwdmac_table_entry rather than cloning it, exactly as 7.5.1 does.
    Verified against W116 P2.4 row-for-row, including the two guards (w3 bit 31 SET,
    w2 bit 7 CLEAR) and the non-bit column order dynamic_enable(10) before limitation(9). */
void gpe_table_shortfwdmacalt(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_ID,
			      gpe_custom_shortfwdmac_table_entry);
}

/*@* 7.5.1 GPE procfs table VIEWS — the 8 of 16 oracle-only views that pass a NULL formatter
    (#214, patch 999zzb).  Faithful to the oracle: each is one call to the shared display
    helper with the oracle's own table id.

    THE COP-vs-PE SPLIT IS MEASURED, NOT ASSUMED: every oracle stub whose id is below
    GPE_TABLE_PE_MIN_ID tail-`j`s to the anon COP body @0x39dcc, and every id at or above it
    to the anon PE body @0x3aa54 — 16 of 16, no exceptions.  Those two anon bodies are our
    gpe_cop_table_display / gpe_pe_table_display.

    ⚠ SEVEN of the eight are here; the PE-class one (gpe_table_ethertype_exp) sits further down
    beside gpe_table_exp, because gpe_pe_table_display is STATIC with no forward declaration and
    is defined ~300 lines BELOW this point.  Keeping the group together compiles as an implicit
    declaration here and then fails again at the real definition as "static declaration follows
    non-static declaration" — two errors, neither pointing at this line.

    ✅ THE OTHER 8 VIEWS ARE NOW HERE (999zzzw8, 2026-08-28).  This paragraph used to say
    they were DELIBERATELY NOT, because the eight per-view formatters are ANONYMOUS bodies in the
    oracle with no FUNC symbol (@0x2d5c8, @0x2dfb4, @0x30eec, @0x2f820, @0x2fa64, @0x2fde4,
    @0x301f0, @0x304bc) and registering them with NULL would print raw words under stock's entry
    NAME — a view that looks implemented and silently omits the field decode.  That reasoning was
    right and its PRECONDITION HAS EXPIRED: all eight are decoded in a4_specs/W116, and the code
    is in a4_specs/W132.  The deferral is retired rather than deleted, because the reason it gave
    is still the reason not to register a view with a NULL formatter.
    ⭐ THREE THINGS THE DECODE CHANGED about the naive shape, each of which would have shipped
      wrong output that still looked like a table:
      * A ZERO FIELD PRINTS "; ", NOT ";0" — that is what `cprintf` (our port of the oracle's
        28-byte shared helper anon@0x2d00c) exists for, across 106 oracle call sites.
      * COLUMN ORDER IS NOT BIT ORDER.  shortfwdmacalt walks w1->w2->w1->w1->w2 and prints
        dynamic_enable (bit 10) BEFORE limitation (bit 9).  Sorting by bit yields a correct-looking
        CSV with every value under the wrong header.
      * gpe_table_lanport_oam's oracle formatter is a TWELVE-BYTE "not supported" stub, not the
        804-byte body W116's own §P2.0 span table still claims — that 804 belongs to
        gpe_table_bridge's formatter, and trusting it ships a 21-column bridge-port decoder under
        the OAM filename.
    ⚠ shortfwdmacalt needs NO new formatter: the oracle passes anon@0x2dfb4 for BOTH id 10 and
      id 12, so we reuse gpe_custom_shortfwdmac_table_entry exactly as 7.5.1 does.
    ⚠ ONE FIELD IS STILL RAW: lan_port_traffic_disable (data[5] bit 27) has no member in
      struct gpe_lan_port_table — it falls inside reserved_4:22 — so tfc_mgmt reads that word
      directly.  Splitting the wire struct is deliberately NOT done here (two ABI asserts key
      on it); W132 §7.1 carries the change if it is ever wanted. */

/** COMPILE-TIME PINS ON THE FOUR ACL LANE IDS — the one thing in this patch that can regress
    SILENTLY.  The four lanes live in FOUR DIFFERENT coprocessors (EXT|5, TAG|4, TBL|4, FID|4);
    the intuitive "lane0..3 = four consecutive indices in one COP" reading is wrong and would
    put three of the four on the wrong table while still compiling, still registering, and still
    printing plausible rows.  No runtime check on our bench would ever notice — these are procfs
    views nobody reads fiber-less.
    ⇒ Assert the PROPERTY (each macro equals the literal the ORACLE's stub loads into $5), not
      the spelling.  A future tidy-up that "regularises" the COP selection fails the build here
      instead of silently mis-decoding. */
typedef char gpe_acl_lane0_id_is_0x2d[(ONU_GPE_ACL_FILTER_LANE0_TABLE_ID == 0x2d) ? 1 : -1];
typedef char gpe_acl_lane1_id_is_0x14[(ONU_GPE_ACL_FILTER_LANE1_TABLE_ID == 0x14) ? 1 : -1];
typedef char gpe_acl_lane2_id_is_0x1c[(ONU_GPE_ACL_FILTER_LANE2_TABLE_ID == 0x1c) ? 1 : -1];
typedef char gpe_acl_lane3_id_is_0x04[(ONU_GPE_ACL_FILTER_LANE3_TABLE_ID == 0x04) ? 1 : -1];
typedef char gpe_l4filter_id_is_0x2c[(ONU_GPE_L4_FILTER_TABLE_ID == 0x2c) ? 1 : -1];
typedef char gpe_ipv6rh_id_is_0x1a[(ONU_GPE_IPV6_REDUCT_HASH_TABLE_ID == 0x1a) ? 1 : -1];

/*@ The four ids W116 §3.1 read as raw `addiu $5,$zero,<imm>` immediates out of the eight
   16-byte stubs.  A wrong id here is invisible at runtime: the view still opens and still
   prints rows, just from another table (or, for id 6, from an UNDEF one). */
typedef char gpe_fidassmasked_id_is_0x01[(ONU_GPE_FID_ASSIGNMENT_TABLE_ID == 0x01) ? 1 : -1];
typedef char gpe_sfwdmacalt_id_is_0x0c[(ONU_GPE_SHORT_FWD_TABLE_MAC_ALT_ID == 0x0c) ? 1 : -1];
typedef char gpe_lanport_id_is_0x43[(ONU_GPE_LAN_PORT_TABLE_ID == 0x43) ? 1 : -1];
typedef char gpe_vlanstartid_id_is_0x4a[(ONU_GPE_VLAN_START_ID_TABLE_ID == 0x4a) ? 1 : -1];
typedef char gpe_ipv6r_id_is_0x1b[(ONU_GPE_IPV6_REDUCT_TABLE_ID == 0x1b) ? 1 : -1];
typedef char gpe_ethexp_id_is_0x4f[(ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ID == 0x4f) ? 1 : -1];

void gpe_table_l4filter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_L4_FILTER_TABLE_ID, NULL);
}

void gpe_table_ipv6reducthash(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_IPV6_REDUCT_HASH_TABLE_ID, NULL);
}

void gpe_table_ipv6reduct(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_IPV6_REDUCT_TABLE_ID, NULL);
}

void gpe_table_aclfltlane0(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE0_TABLE_ID, NULL);
}

void gpe_table_aclfltlane1(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE1_TABLE_ID, NULL);
}

void gpe_table_aclfltlane2(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE2_TABLE_ID, NULL);
}

void gpe_table_aclfltlane3(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ACL_FILTER_LANE3_TABLE_ID, NULL);
}

void gpe_table_tagg(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_TAGGING_FILTER_TABLE_ID,
			      gpe_custom_tagging_filter_table_entry);
}

/*@* #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W559 §5: oracle formatter anon@0x2d7d4 (344 B), which the stub
    gpe_table_vlan passes (ours passed NULL, i.e. the raw-hex default for every row).
    Header no;pcp;dei;vid;vlan_meter_enable;vlan_meter_id;end. Row only if w0[31] (`bgez` @0x2d864): index, then via
    the "; " helper: pcp = lhu(w0)>>13 (@0x2d890), dei w0[12] (`ext 0xc,1` @0x2d8a0), vid w0[11:0] (`andi 0xfff`
    @0x2d8b0), vlan_meter_enable w0[29] (`ext 0x1d,1` @0x2d8c4), vlan_meter_id w0[28:22] (`ext 0x16,7` @0x2d8d8),
    end w0[30] (`ext 0x1e,1` @0x2d8ec). The meter fields sit in our struct's `unused' span, so the word is read raw. */
STATIC void gpe_custom_vlan_table_entry(struct seq_file *s,
					const uint32_t no,
					struct table_meta_info *meta,
					uint32_t *data)
{
	uint32_t w;

	(void)meta;

	if (data == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "pcp;");
		seq_printf(s, "dei;");
		seq_printf(s, "vid;");
		seq_printf(s, "vlan_meter_enable;");
		seq_printf(s, "vlan_meter_id;");
		seq_printf(s, "end\n");
		return;
	}

	memcpy(&w, data, sizeof(w));

	if ((w & 0x80000000u) == 0)
		return;

	seq_printf(s, "%d", no);
	cprintf(s, ";%d", (w & 0xffffu) >> 13);
	cprintf(s, ";%d", (w >> 12) & 0x1);
	cprintf(s, ";%d", w & 0xfff);
	cprintf(s, ";%d", (w >> 29) & 0x1);
	cprintf(s, ";%d", (w >> 22) & 0x7f);
	cprintf(s, ";%d", (w >> 30) & 0x1);
	seq_printf(s, "\n");
}

void gpe_table_vlan(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_VLAN_TABLE_ID,
			      gpe_custom_vlan_table_entry);
}

void gpe_table_extvlan(struct seq_file *s)
{
	gpe_cop_table_display(s,ONU_GPE_EXTENDED_VLAN_TABLE_ID,
			      gpe_custom_ext_vlan_table_entry);
}

void gpe_table_vlanrule(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_VLAN_RULE_TABLE_ID,
			      gpe_custom_ext_vlan_rule_table_entry);
}

void gpe_table_vlantreatment(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_VLAN_TREATMENT_TABLE_ID,
			      gpe_custom_ext_vlan_treatment_table_entry);
}

void gpe_table_shortfwdhash(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_HASH_TABLE_ID, NULL);
}

void gpe_table_shortfwdmac(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_MAC_ID,
			      gpe_custom_shortfwdmac_table_entry);
}

void gpe_table_shortfwdmacmc(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_MAC_MC_ID,
			      gpe_custom_shortfwdmacmc_table_entry);
}

void gpe_table_shortfwdipv4(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_IPV4_ID,
			      gpe_custom_shortfwdipv4_table_entry);
}

void gpe_table_shortfwdipv4mc(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_SHORT_FWD_TABLE_IPV4_MC_ID,
			      gpe_custom_shortfwdipv4mc_table_entry);
}

/*@ #FAITHFUL-999zzzzu1 (W327 §3.1): 7.5.1 has no gpe_table_longfwd* views and no "gpe_longfw*" proc names -- ours
   dumped tables 33 and 34 under long-fwd names; gpe_usgem and gpe_dsmcipv4 already show those two. */

/*@ #FAITHFUL-999zzzzt6 (W325 W4-§12): ORACLE gpe_table_dsmcipv4 @0x3d2c4 (12 B) passes 0x22 = COP 4 (MSF)
   table 2 = global id 34, the merged 7.5.1 DS multicast IP source-filter table (W324) --
   ours passed the parked id 7 (COP 0 table 7 = cop_tbl_cfg "ONU_UNDEF"), reading a
   different COP unit and register block. The oracle has no gpe_table_dsmcipv6 (no symbol,
   no "gpe_dsmcipv6" string); the /proc row and the thunk are removed. */
void gpe_table_dsmcipv4(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_DS_MC_IP_SOURCE_FILTER_TABLE_ID, NULL);
}

void gpe_table_learnlim(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_LEARNING_LIMITATION_TABLE_ID, NULL);
}

void gpe_table_macfilter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_MAC_FILTER_TABLE_ID, NULL);
}

void gpe_table_counter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_COUNTER_TABLE_ID, NULL);
}

void gpe_table_ethertype_filter(struct seq_file *s)
{
	gpe_cop_table_display(s, ONU_GPE_ETHERTYPE_FILTER_TABLE_ID, NULL);
}

STATIC void gpe_custom_table_bridgeport(struct seq_file *s, 
					struct table_meta_info *m,
					struct gpe_table_entry *e)
{
	struct gpe_bridge_port_table entry;

	if (e == NULL) {
		/*@ #FAITHFUL-999zzzzha THIRTY columns in the ORACLE'S OWN ORDER, read out of
		   its display region by walking every `<field>;' relocation in ADDRESS order
		   (formatter @0x2e7e0). Ours had 27 in a different order and was missing
		   umc_flood_disable_ipv6, egress_untagged_drop and ingress_untagged_drop —
		   the three fields 999zzzzha added to the struct. Corroborated by a LIVE
		   capture from the stock unit (lanport_bridgeport_raw+decoded.txt). */
		seq_printf(s, "no;");
		seq_printf(s, "bridge_index;");
		seq_printf(s, "umc_flood_disable;");
		seq_printf(s, "umc_flood_disable_ipv6;");
		seq_printf(s, "uuc_flood_disable;");
		seq_printf(s, "local_switching_enable;");
		seq_printf(s, "port_lock_enable;");
		seq_printf(s, "learning_enable;");
		seq_printf(s, "tp_type;");
		seq_printf(s, "tp_pointer;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "egress_filter_mask;");
		seq_printf(s, "da_filter_pointer;");
		seq_printf(s, "sa_filter_pointer;");
		seq_printf(s, "egress_color_marking;");
		seq_printf(s, "ingress_color_marking;");
		seq_printf(s, "da_filter_mode;");
		seq_printf(s, "sa_filter_mode;");
		seq_printf(s, "port_state;");
		seq_printf(s, "forwarding_method;");
		seq_printf(s, "meter_id_egress;");
		seq_printf(s, "meter_egress_enable;");
		seq_printf(s, "meter_id_ingress;");
		seq_printf(s, "meter_ingress_enable;");
		seq_printf(s, "egress_untagged_drop;");
		seq_printf(s, "tagging_filter_egress;");
		seq_printf(s, "tagging_filter_egress_enable;");
		seq_printf(s, "ingress_untagged_drop;");
		seq_printf(s, "tagging_filter_ingress;");
		seq_printf(s, "tagging_filter_ingress_enable\n");
		return;
	}

	memcpy(&entry, &e->data.bridge_port, sizeof(entry));

	/*@ #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W559 §14: 7.5.1 anon@0x2e7ac prints a row only when data
	   w0[31] is set, with `no' = entry->index. The `return' was missing here, so the index print became the if's
	   body: every row printed and the valid ones lost their index. */
	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.bridge_index);
	cprintf(s, ";%d", entry.umc_flood_disable);
	cprintf(s, ";%d", entry.umc_flood_disable_ipv6);
	cprintf(s, ";%d", entry.uuc_flood_disable);
	cprintf(s, ";%d", entry.local_switching_enable);
	cprintf(s, ";%d", entry.port_lock_enable);
	cprintf(s, ";%d", entry.learning_enable);
	cprintf(s, ";%d", entry.tp_type);
	cprintf(s, ";%d", entry.tp_pointer);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.egress_filter_mask);
	cprintf(s, ";%d", entry.da_filter_pointer);
	cprintf(s, ";%d", entry.sa_filter_pointer);
	cprintf(s, ";%d", entry.egress_color_marking);
	cprintf(s, ";%d", entry.ingress_color_marking);
	cprintf(s, ";%d", entry.da_filter_mode);
	cprintf(s, ";%d", entry.sa_filter_mode);
	cprintf(s, ";%d", entry.port_state);
	cprintf(s, ";%d", entry.forwarding_method);
	cprintf(s, ";%d", entry.meter_id_egress);
	cprintf(s, ";%d", entry.meter_egress_enable);
	cprintf(s, ";%d", entry.meter_id_ingress);
	cprintf(s, ";%d", entry.meter_ingress_enable);
	cprintf(s, ";%d", entry.egress_untagged_drop);
	cprintf(s, ";%d", entry.tagging_filter_egress);
	cprintf(s, ";%d", entry.tagging_filter_egress_enable);
	cprintf(s, ";%d", entry.ingress_untagged_drop);
	cprintf(s, ";%d", entry.tagging_filter_ingress);
	cprintf(s, ";%d", entry.tagging_filter_ingress_enable);	/* 29th and last value column, as the header */
	seq_printf(s, "\n");
}

STATIC void gpe_custom_table_bridge(struct seq_file *s, 
				    struct table_meta_info *m,
				    struct gpe_table_entry *e)
{
	struct gpe_bridge_table entry;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "flooding_bridge_port_enable;");
		seq_printf(s, "bp15;");
		seq_printf(s, "bp14;");
		seq_printf(s, "bp13;");
		seq_printf(s, "bp12;");
		seq_printf(s, "bp11;");
		seq_printf(s, "bp10;");
		seq_printf(s, "bp9;");
		seq_printf(s, "bp8;");
		seq_printf(s, "bp7;");
		seq_printf(s, "bp6;");
		seq_printf(s, "bp5;");
		seq_printf(s, "bp4;");
		seq_printf(s, "bp3;");
		seq_printf(s, "bp2;");
		seq_printf(s, "bp1;");
		seq_printf(s, "bp0;");
		seq_printf(s, "bc_meter_enable;");
		seq_printf(s, "bc_meter_id;");
		seq_printf(s, "mc_meter_enable;");
		seq_printf(s, "mc_meter_id;");
		seq_printf(s, "uuc_meter_enable;");
		seq_printf(s, "uuc_meter_id\n");
		return;
	}

	memcpy(&entry, &e->data.bridge, sizeof(entry));

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.flooding_bridge_port_enable);
	cprintf(s, ";%d", entry.egress_bridge_port_index15);
	cprintf(s, ";%d", entry.egress_bridge_port_index14);
	cprintf(s, ";%d", entry.egress_bridge_port_index13);
	cprintf(s, ";%d", entry.egress_bridge_port_index12);
	cprintf(s, ";%d", entry.egress_bridge_port_index11);
	cprintf(s, ";%d", entry.egress_bridge_port_index10);
	cprintf(s, ";%d", entry.egress_bridge_port_index9);
	cprintf(s, ";%d", entry.egress_bridge_port_index8);
	cprintf(s, ";%d", entry.egress_bridge_port_index7);
	cprintf(s, ";%d", entry.egress_bridge_port_index6);
	cprintf(s, ";%d", entry.egress_bridge_port_index5);
	cprintf(s, ";%d", entry.egress_bridge_port_index4);
	cprintf(s, ";%d", entry.egress_bridge_port_index3);
	cprintf(s, ";%d", entry.egress_bridge_port_index2);
	cprintf(s, ";%d", entry.egress_bridge_port_index1);
	cprintf(s, ";%d", entry.egress_bridge_port_index0);
	cprintf(s, ";%d", entry.bc_meter_enable);
	cprintf(s, ";%d", entry.bc_meter_id);
	cprintf(s, ";%d", entry.mc_meter_enable);
	cprintf(s, ";%d", entry.mc_meter_id);
	cprintf(s, ";%d", entry.uuc_meter_enable);
	cprintf(s, ";%d", entry.uuc_meter_id);
	seq_printf(s, "\n");
}

STATIC void gpe_pe_default_table_display(struct seq_file *s, 
					 struct table_meta_info *m,
					 struct gpe_table_entry *entry)
{
	uint32_t i;
	uint8_t *data;

	seq_printf(s, "[%04d]: ", entry->index);

	if (m->tabletype == ONU_GPE_COP_BITVECT) {
		data = (uint8_t *)&entry->data + entry->index / 8;

		seq_printf(s, "%u\n",
			   *data & (1 << (entry->index % 8))
			   ? 1 : 0);
		return;
	}

	for (i = 0; i < m->entry_width / 8; i++) {
		data = (uint8_t *)&entry->data + i;

		seq_printf(s, "%02x ", *data);

		if (i == 0) {
			if (m->tabletype == ONU_GPE_COP_VARRAY ||
				m->tabletype == ONU_GPE_COP_LIST   ||
				m->tabletype == ONU_GPE_COP_LLIST  ||
				m->tabletype == ONU_GPE_COP_HASH) {

				if (*data & (i << 7))
					seq_printf(s, "V ");
			}

			if (m->tabletype == ONU_GPE_COP_LIST ||
				m->tabletype == ONU_GPE_COP_LLIST) {

				if (*data & (i << 6))
					seq_printf(s, "E ");
			}
		}
	}

	seq_printf(s, "\n");
}

/*@* #FAITHFUL-PORT (W116 P2.11, oracle formatter anon@0x304bc, 12 B):
    the ENTIRE oracle body is `j seq_printf` with a1 = $LC198 = "not supported\n".
    It reads NEITHER the ctx nor the entry, so it prints the same line for the header
    call and for every row call — 1 + ONU_GPE_LAN_PORT_TABLE_SIZE lines per read.
    ⛔ Do NOT "improve" this into a decoder: re_callees.py attributes 804 B and a
       21-column body to 0x304bc, but that body is gpe_table_bridge's formatter at
       0x304c8 (W116 P2.11/P2.12(d)) — i.e. our own gpe_custom_table_bridge. */
STATIC void gpe_custom_lanport_oam_table_entry(struct seq_file *s,
					       struct table_meta_info *m,
					       struct gpe_table_entry *e)
{
	(void)m;
	(void)e;

	seq_printf(s, "not supported\n");
}

/*@* #FAITHFUL-PORT (W116 P2.5, oracle formatter anon@0x30eec, 204 B):
    no;vlan_start_pointer_enable;vlan_start_pointer

    ⚠ NO valid-guard — the oracle's row block contains zero branches (W116 P2.5,
      method + positive control stated there), so EVERY one of the 12 rows prints.
    ⚠ 7.5.1 has no gpe_vlan_start_id_table struct in our headers, so the two fields
      are taken from the raw first data word.  The oracle reads them as two BYTES:
      bit 7 of entry+0x10 (@0x30f64 ext ...,0x7,0x1) and
      ((entry[0x10] & 0x3) << 8) | entry[0x11] (@0x30f50 andi 0x3 / @0x30f60 sll 0x8 /
      @0x30f6c or, that last one in a DELAY SLOT).  On BE those are exactly
      data[0] bit 31 and data[0][25:16].  Cross-check: pe_tbl_cfg[10] declares a
      16-bit entry, and only entry+0x10..0x11 are touched. */
STATIC void gpe_custom_vlan_start_id_table_entry(struct seq_file *s,
						 struct table_meta_info *m,
						 struct gpe_table_entry *e)
{
	uint32_t w;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "vlan_start_pointer_enable;");
		seq_printf(s, "vlan_start_pointer\n");
		return;
	}

	w = e->data.message.data[0];

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", (w >> 31) & 0x1);
	cprintf(s, ";%d", (w >> 16) & 0x3FF);
	seq_printf(s, "\n");
}

/*@* #FAITHFUL-PORT (W116 P2.7, oracle formatter anon@0x2f820, 580 B):
    no;mac_address;exception_profile;base_queue_index;interworking_option;
    interworking_index;dot1_xstate;lan_mac_swap_enable;lan_loopback_enable

    ⚠ COLUMN ORDER IS THE ORACLE'S PRINT ORDER, NOT BIT ORDER (W116 P2.7's `order`).
    ⚠ mac_address uses the oracle's HAND-INLINED zero test (bnez @0x2f94c / @0x2f954),
      not the shared "; " helper — the two seq_printf sites @0x2f960 and @0x2f97c are
      mutually exclusive arms, which is why W116 P2.13 counts 10 sites for 9 columns.
    ⚠ Guard is bit 31 of data[0] (bgez @0x2f92c on the unaligned word at entry+0x10). */
STATIC void gpe_custom_lanport_general_table_entry(struct seq_file *s,
						   struct table_meta_info *m,
						   struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "exception_profile;");
		seq_printf(s, "base_queue_index;");
		seq_printf(s, "interworking_option;");
		seq_printf(s, "interworking_index;");
		seq_printf(s, "dot1_xstate;");
		seq_printf(s, "lan_mac_swap_enable;");
		seq_printf(s, "lan_loopback_enable\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.exception_profile);
	cprintf(s, ";%d", entry.base_queue_index);
	cprintf(s, ";%d", entry.interworking_option);
	cprintf(s, ";%d", entry.interworking_index);
	cprintf(s, ";%d", entry.dot1_xstate);
	cprintf(s, ";%d", entry.lan_mac_swap_enable);
	cprintf(s, ";%d", entry.lan_loopback_enable);
	seq_printf(s, "\n");
}

/*@* #FAITHFUL-PORT (W116 P2.10, oracle formatter anon@0x301f0, 716 B):
    no;lan_port_traffic_disable;uni_mc_meter_enable;uni_mc_meter_id;uni_bc_meter_enable;
    uni_bc_meter_id;uni_except_meter_enable;uni_except_meter_id;cfm_meter_enable;
    cfm_meter_id;dscp_table_pointer;queue_marking_mode

    ⛔ The oracle's two `ins` @0x30330/@0x30344 and the store in the bgez DELAY SLOT
      @0x30380 are DEAD for output (sp+0x10 is never read in the 716-byte span, W116
      P2.10, method + positive control stated there).  Do not port them.  Neither
      touches bit 31, so the guard is the same data[0] `valid` as the other four views.
    🔴 lan_port_traffic_disable = data[5] bit 27 (b[0x24] `ext ...,0x3,0x1` @0x30378) has
      NO named member in our 4.5.0 struct — it falls inside `reserved_4:22`.  It is read
      from the raw word here; W132 §7.1 gives the (layout-neutral) struct alternative. */
STATIC void gpe_custom_lanport_tfc_mgmt_table_entry(struct seq_file *s,
						    struct table_meta_info *m,
						    struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "lan_port_traffic_disable;");
		seq_printf(s, "uni_mc_meter_enable;");
		seq_printf(s, "uni_mc_meter_id;");
		seq_printf(s, "uni_bc_meter_enable;");
		seq_printf(s, "uni_bc_meter_id;");
		seq_printf(s, "uni_except_meter_enable;");
		seq_printf(s, "uni_except_meter_id;");
		seq_printf(s, "cfm_meter_enable;");
		seq_printf(s, "cfm_meter_id;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "queue_marking_mode\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", (e->data.message.data[5] >> 27) & 0x1);
	cprintf(s, ";%d", entry.uni_mc_meter_enable);
	cprintf(s, ";%d", entry.uni_mc_meter_id);
	cprintf(s, ";%d", entry.uni_bc_meter_enable);
	cprintf(s, ";%d", entry.uni_bc_meter_id);
	cprintf(s, ";%d", entry.uni_except_meter_enable);
	cprintf(s, ";%d", entry.uni_except_meter_id);
	cprintf(s, ";%d", entry.cfm_meter_enable);
	cprintf(s, ";%d", entry.cfm_meter_id);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.queue_marking_mode);
	seq_printf(s, "\n");
}

/*@* #FAITHFUL-PORT (W116 P2.8, oracle formatter anon@0x2fa64, 896 B) — 17 columns.
    ⚠ W116 §3.2 RE-KEYED this pairing: the stub gpe_table_lanport_vlan@0x3d33c carries
      LO16 -0x59c => 0x2fa64.  A stale mapping had this view on 0x304bc (the OAM stub),
      and because all five id-67 views share ONE table the error prints plausible rows
      under the wrong /proc name.
    ⚠ Emission order is the oracle's print order: {enable, MODE, index} per direction,
      i.e. mode precedes index even though its bits are higher.
    ⚠ Both mc_index fields are 7-bit and byte-UNALIGNED in data[2] ([12:6] and [25:19]);
      our struct's bitfields already express that — do not hand-assemble them. */
STATIC void gpe_custom_lanport_vlan_table_entry(struct seq_file *s,
						struct table_meta_info *m,
						struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "ext_vlan_enable_ingress;");
		seq_printf(s, "ext_vlan_ingress_mode;");
		seq_printf(s, "ext_vlan_index_ingress;");
		seq_printf(s, "ext_vlan_enable_egress;");
		seq_printf(s, "ext_vlan_egress_mode;");
		seq_printf(s, "ext_vlan_index_egress;");
		seq_printf(s, "ext_vlan_enable_egress2;");
		seq_printf(s, "ext_vlan_mode_egress2;");
		seq_printf(s, "ext_vlan_index_egress2;");
		seq_printf(s, "ext_vlan_mc_enable_ingress;");
		seq_printf(s, "ext_vlan_mc_index_ingress;");
		seq_printf(s, "ext_vlan_mc_enable_egress;");
		seq_printf(s, "ext_vlan_mc_index_egress;");
		seq_printf(s, "ext_vlan_incremental_enable;");
		seq_printf(s, "nto1_vlan_learning_enable;");
		seq_printf(s, "vinax_tag_enable\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.ext_vlan_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_ingress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_egress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_egress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mode_egress2);
	cprintf(s, ";%d", entry.ext_vlan_index_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_egress);
	cprintf(s, ";%d", entry.ext_vlan_incremental_enable);
	cprintf(s, ";%d", entry.nto1_vlan_learning_enable);
	cprintf(s, ";%d", entry.vinax_tag_enable);
	seq_printf(s, "\n");
}

/*@* #FAITHFUL-PORT (W116 P2.9, oracle formatter anon@0x2fde4, 1036 B) — 21 columns.
    ⚠ W116 §3.2 RE-KEYED this pairing (stub @0x3d34c LO16 -0x21c => 0x2fde4).
    ⚠ data[1] holds FOUR identical {enable,mode,pointer:6} bytes and the HIGH bytes are
      EGRESS.  An ingress-first reading inverts twelve columns with every value still
      in range — nothing downstream would flag it.
    ⚠ acl_filter_index_START is printed BEFORE _END, the reverse of their bit order. */
STATIC void gpe_custom_lanport_acc_ctrl_table_entry(struct seq_file *s,
						    struct table_meta_info *m,
						    struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "ethertype_filter_enable;");
		seq_printf(s, "ethertype_filter_mode;");
		seq_printf(s, "ethertype_filter_pointer;");
		seq_printf(s, "acl_filter_enable;");
		seq_printf(s, "acl_no_match_drop;");
		seq_printf(s, "acl_filter_index_start;");
		seq_printf(s, "acl_filter_index_end;");
		seq_printf(s, "l4_dpfilter_table_enable_egress;");
		seq_printf(s, "l4_dpfilter_table_mode_egress;");
		seq_printf(s, "l4_dpfilter_table_pointer_egress;");
		seq_printf(s, "l4_spfilter_table_enable_egress;");
		seq_printf(s, "l4_spfilter_table_mode_egress;");
		seq_printf(s, "l4_spfilter_table_pointer_egress;");
		seq_printf(s, "l4_dpfilter_table_enable_ingress;");
		seq_printf(s, "l4_dpfilter_table_mode_ingress;");
		seq_printf(s, "l4_dpfilter_table_pointer_ingress;");
		seq_printf(s, "l4_spfilter_table_enable_ingress;");
		seq_printf(s, "l4_spfilter_table_mode_ingress;");
		seq_printf(s, "l4_spfilter_table_pointer_ingress;");
		seq_printf(s, "pppoe_filter_enable\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	cprintf(s, ";%d", entry.ethertype_filter_enable);
	cprintf(s, ";%d", entry.ethertype_filter_mode);
	cprintf(s, ";%d", entry.ethertype_filter_pointer);
	cprintf(s, ";%d", entry.acl_filter_enable);
	cprintf(s, ";%d", entry.acl_no_match_drop);
	cprintf(s, ";%d", entry.acl_filter_index_start);
	cprintf(s, ";%d", entry.acl_filter_index_end);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.pppoe_filter_enable);
	seq_printf(s, "\n");
}

STATIC void
gpe_pe_table_display(struct seq_file *s, uint32_t entry_id,
		     void (*custom_dump)(struct seq_file *s,
					 struct table_meta_info *m,
					 struct gpe_table_entry *entry))
{
	struct table_meta_info m;
	uint32_t pe_idx;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	struct onu_control *ctrl = &onu_control[0];

	m.tableid  = GPE_TABLE_ID(entry_id);
	m.tabletype = pe_tbl_cfg[m.tableid].type;
	m.size = pe_tbl_cfg[m.tableid].size;
	m.entry_width = pe_tbl_cfg[m.tableid].entry_width;
	m.base = pe_tbl_cfg[m.tableid].base;

	entry.id = entry_id;

	if(custom_dump && raw_mode == 0) {
		custom_dump(s, &m, NULL);
		entry.instance = 1 << 0;
		for (entry.index = 0; entry.index < m.size; entry.index++) {
			ret = TABLE_GET(ctrl, &entry);
			if (ret) {
				seq_printf(s, "[%04d]: error %d", entry.index,
					   ret);
				continue;
			}
			if (custom_dump && raw_mode == 0)
				custom_dump(s, &m, &entry);
			else
				gpe_pe_default_table_display(s, &m, &entry);

		}
	} else {
		seq_printf(s, "Name:        %s\n", pe_tbl_cfg[m.tableid].name);
		seq_printf(s, "ID:          %d\n\n", entry_id);
		seq_printf(s, "Table:       %i\n", m.tableid);
		seq_printf(s, " Type:       %s (%i)\n"
			   " Size:       %i\n"
			   " Entry size: %i\n"
			   " Base:       0x%04x\n",
			   type[m.tabletype], m.tabletype,
			   m.size,
			   m.entry_width,
			   m.base);
		for (pe_idx = 0; pe_idx < ctrl->num_pe; pe_idx++) {
			entry.instance = 1 << pe_idx;

			seq_printf(s, "\nPacket Engine #%u:\n", pe_idx);

			for (entry.index = 0; entry.index < m.size;
								entry.index++) {
				ret = TABLE_GET(ctrl, &entry);
				if (ret) {
					seq_printf(s, "[%04d]: error %d",
							entry.index, ret);
					continue;
				}

				if(custom_dump && raw_mode == 0)
					custom_dump(s, &m, &entry);
				else
					gpe_pe_default_table_display(s, &m,
								     &entry);
			}
		}
	}

}

/*@* #FAITHFUL-PORT (W116 §3.1 + P2.5, oracle stub gpe_table_vlan_start_id@0x3d404):
    `addiu $5,$zero,0x4a` — table id 74 — tail-j to the PE body, formatter anon@0x30eec. */
void gpe_table_vlan_start_id(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_VLAN_START_ID_TABLE_ID,
			     gpe_custom_vlan_start_id_table_entry);
}

/*@* #FAITHFUL-PORT (W116 §3.1/§3.2 + P2.7-P2.11): FIVE VIEWS OF ONE TABLE.  All five oracle
    stubs @0x3d32c/33c/34c/35c/36c load the SAME id 0x43 = 67 = ONU_GPE_LAN_PORT_TABLE and
    differ ONLY in the formatter pointer built by their lui/addiu pair:
      general 0x2f820 · vlan 0x2fa64 · acc_ctrl 0x2fde4 · tfc_mgmt 0x301f0 · oam 0x304bc.
    ⚠ W116 §3.2 found a stale mapping that rotated vlan -> acc_ctrl -> oam -> vlan.  Because
      the id is identical for all five, that error produces no wrong table, no size error and
      no failure — only the right rows under the wrong /proc filename.  Pin each pairing to
      the stub's own LO16, never to ordinal position (the two orders coincide, W116 §3.3). */
void gpe_table_lanport_general(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_general_table_entry);
}

void gpe_table_lanport_vlan(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_vlan_table_entry);
}

void gpe_table_lanport_acc_ctrl(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_acc_ctrl_table_entry);
}

void gpe_table_lanport_tfc_mgmt(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_tfc_mgmt_table_entry);
}

void gpe_table_lanport_oam(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_lanport_oam_table_entry);
}

void gpe_table_bridgeport(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_BRIDGE_PORT_TABLE_ID,
			     gpe_custom_table_bridgeport);
}

void gpe_table_pmapper(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_PMAPPER_TABLE_ID, NULL);
}

/*@* #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83, W560 §9: the FULL lan-port view, oracle formatter anon@0x2ed44
    (2780 B), which the thunk gpe_table_lanport @0x3d31c passes (`addiu $6,$6,-0x12bc' in the `j 0x3aa54' delay slot,
    a1 = 0x43). Header `no;' + 55 names, the last one ("dot1_xstate", @0x2f0f0) without a ';', then the shared "\n".
    A row prints only when d0[31] is set (`bgez $7' @0x2f3f8): the index, the mac cell (blank only when BOTH halves are
    zero, as in the _general view), then 54 cells through the "; " helper, in the oracle's print order (W560 §9
    table; bit positions = our struct's, checked member by member). lan_port_traffic_disable (d5[27]) is not a column
    of this view. */
STATIC void gpe_custom_table_lanport(struct seq_file *s,
				     struct table_meta_info *m,
				     struct gpe_table_entry *e)
{
	struct gpe_lan_port_table entry;

	(void)m;

	if (e == NULL) {
		seq_printf(s, "no;");
		seq_printf(s, "mac_address;");
		seq_printf(s, "ext_vlan_incremental_enable;");
		seq_printf(s, "ext_vlan_enable_ingress;");
		seq_printf(s, "ext_vlan_ingress_mode;");
		seq_printf(s, "ext_vlan_index_ingress;");
		seq_printf(s, "ext_vlan_enable_egress;");
		seq_printf(s, "ext_vlan_egress_mode;");
		seq_printf(s, "ext_vlan_index_egress;");
		seq_printf(s, "ext_vlan_enable_egress2;");
		seq_printf(s, "ext_vlan_mode_egress2;");
		seq_printf(s, "ext_vlan_index_egress2;");
		seq_printf(s, "ext_vlan_mc_enable_ingress;");
		seq_printf(s, "ext_vlan_mc_index_ingress;");
		seq_printf(s, "ext_vlan_mc_enable_egress;");
		seq_printf(s, "ext_vlan_mc_index_egress;");
		seq_printf(s, "ethertype_filter_enable;");
		seq_printf(s, "ethertype_filter_mode;");
		seq_printf(s, "ethertype_filter_pointer;");
		seq_printf(s, "dscp_table_pointer;");
		seq_printf(s, "queue_marking_mode;");
		seq_printf(s, "uni_mc_meter_enable;");
		seq_printf(s, "uni_mc_meter_id;");
		seq_printf(s, "uni_bc_meter_enable;");
		seq_printf(s, "uni_bc_meter_id;");
		seq_printf(s, "uni_except_meter_enable;");
		seq_printf(s, "uni_except_meter_id;");
		seq_printf(s, "exception_profile;");
		seq_printf(s, "acl_filter_enable;");
		seq_printf(s, "acl_no_match_drop;");
		seq_printf(s, "acl_filter_index_start;");
		seq_printf(s, "acl_filter_index_end;");
		seq_printf(s, "lan_mac_swap_enable;");
		seq_printf(s, "lan_loopback_enable;");
		seq_printf(s, "pppoe_filter_enable;");
		seq_printf(s, "cfm_meter_enable;");
		seq_printf(s, "cfm_meter_id;");
		seq_printf(s, "base_queue_index;");
		seq_printf(s, "interworking_option;");
		seq_printf(s, "interworking_index;");
		seq_printf(s, "l4_dpfilter_table_enable_egress;");
		seq_printf(s, "l4_dpfilter_table_mode_egress;");
		seq_printf(s, "l4_dpfilter_table_pointer_egress;");
		seq_printf(s, "l4_spfilter_table_enable_egress;");
		seq_printf(s, "l4_spfilter_table_mode_egress;");
		seq_printf(s, "l4_spfilter_table_pointer_egress;");
		seq_printf(s, "l4_dpfilter_table_enable_ingress;");
		seq_printf(s, "l4_dpfilter_table_mode_ingress;");
		seq_printf(s, "l4_dpfilter_table_pointer_ingress;");
		seq_printf(s, "l4_spfilter_table_enable_ingress;");
		seq_printf(s, "l4_spfilter_table_mode_ingress;");
		seq_printf(s, "l4_spfilter_table_pointer_ingress;");
		seq_printf(s, "nto1_vlan_learning_enable;");
		seq_printf(s, "vinax_tag_enable;");
		seq_printf(s, "per_vlan_meter_enable;");
		seq_printf(s, "dot1_xstate");
		seq_printf(s, "\n");
		return;
	}

	memcpy(&entry, &e->data.lan_port, sizeof(entry));

	if (entry.valid == 0)
		return;

	seq_printf(s, "%d", e->index);
	if (!entry.mac_address_high && !entry.mac_address_low) {
		seq_printf(s, "; ");
	} else {
		seq_printf(s, ";0x%04x%08x",
			   entry.mac_address_high,
			   entry.mac_address_low);
	}
	cprintf(s, ";%d", entry.ext_vlan_incremental_enable);
	cprintf(s, ";%d", entry.ext_vlan_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_ingress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_egress_mode);
	cprintf(s, ";%d", entry.ext_vlan_index_egress);
	cprintf(s, ";%d", entry.ext_vlan_enable_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mode_egress2);
	cprintf(s, ";%d", entry.ext_vlan_index_egress2);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_ingress);
	cprintf(s, ";%d", entry.ext_vlan_mc_enable_egress);
	cprintf(s, ";%d", entry.ext_vlan_mc_index_egress);
	cprintf(s, ";%d", entry.ethertype_filter_enable);
	cprintf(s, ";%d", entry.ethertype_filter_mode);
	cprintf(s, ";%d", entry.ethertype_filter_pointer);
	cprintf(s, ";%d", entry.dscp_table_pointer);
	cprintf(s, ";%d", entry.queue_marking_mode);
	cprintf(s, ";%d", entry.uni_mc_meter_enable);
	cprintf(s, ";%d", entry.uni_mc_meter_id);
	cprintf(s, ";%d", entry.uni_bc_meter_enable);
	cprintf(s, ";%d", entry.uni_bc_meter_id);
	cprintf(s, ";%d", entry.uni_except_meter_enable);
	cprintf(s, ";%d", entry.uni_except_meter_id);
	cprintf(s, ";%d", entry.exception_profile);
	cprintf(s, ";%d", entry.acl_filter_enable);
	cprintf(s, ";%d", entry.acl_no_match_drop);
	cprintf(s, ";%d", entry.acl_filter_index_start);
	cprintf(s, ";%d", entry.acl_filter_index_end);
	cprintf(s, ";%d", entry.lan_mac_swap_enable);
	cprintf(s, ";%d", entry.lan_loopback_enable);
	cprintf(s, ";%d", entry.pppoe_filter_enable);
	cprintf(s, ";%d", entry.cfm_meter_enable);
	cprintf(s, ";%d", entry.cfm_meter_id);
	cprintf(s, ";%d", entry.base_queue_index);
	cprintf(s, ";%d", entry.interworking_option);
	cprintf(s, ";%d", entry.interworking_index);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_egress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_egress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_dpfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_enable_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_mode_ingress);
	cprintf(s, ";%d", entry.l4_spfilter_table_pointer_ingress);
	cprintf(s, ";%d", entry.nto1_vlan_learning_enable);
	cprintf(s, ";%d", entry.vinax_tag_enable);
	cprintf(s, ";%d", entry.per_vlan_meter_enable);
	cprintf(s, ";%d", entry.dot1_xstate);
	seq_printf(s, "\n");
}

/*@ #FAITHFUL-PORT(473 table views) — 999zzzzzzzzz83 REFUTES the old #FAITHFUL-KEEP(999zzzze7) note that stood here
   ("7.5.1 raw-dumps this table via a NULL custom_dump"): the oracle thunk's own bytes pass formatter 0x2ed44 (W560 §9).
   The empty stub 999zzzze7 deleted was a placeholder for this body, not evidence of a NULL. */
void gpe_table_lanport(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_LAN_PORT_TABLE_ID,
			     gpe_custom_table_lanport);
}

void gpe_table_enqueue(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_ENQUEUE_TABLE_ID, NULL);
}

void gpe_table_pcpdec(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_PCP_DECODING_TABLE_ID, NULL);
}

void gpe_table_dscpdec(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_DSCP_DECODING_TABLE_ID, NULL);
}

void gpe_table_pcpenc(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_PCP_ENCODING_TABLE_ID, NULL);
}

void gpe_table_dscpenc(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_DSCP_ENCODING_TABLE_ID, NULL);
}

void gpe_table_redir(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_REDIRECTION_TABLE_ID, NULL);
}

void gpe_table_bridge(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_BRIDGE_TABLE_ID,
			     gpe_custom_table_bridge);
}

void gpe_table_const(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_CONSTANTS_TABLE_ID, NULL);
}

void gpe_table_status(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_STATUS_TABLE_ID, NULL);
}

void gpe_table_exp(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_EXCEPTION_TABLE_ID, NULL);
}

/*@* 7.5.1 GPE procfs table VIEW, PE class (#214, patch 999zzb) — see the block above
    gpe_table_l4filter for how the COP-vs-PE helper split was measured.  Placed here rather
    than with the COP views because gpe_pe_table_display is STATIC and defined below them. */
void gpe_table_ethertype_exp(struct seq_file *s)
{
	gpe_pe_table_display(s, ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ID, NULL);
}
#endif

/*! @} */

/*! @} */
