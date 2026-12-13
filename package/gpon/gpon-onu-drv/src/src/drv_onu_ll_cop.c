/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_tables_interface.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_ssb.h"	/*@ #FAITHFUL-999zzzzs8: link_fifo_read, the oracle's ONE FIFO reader */
#include "drv_onu_gpe_tables.h"
#include "drv_onu_tse_config.h"
#include "drv_onu_tse.h"
#include "drv_onu_ethertypes.h"
#include "drv_onu_gpe_tables_api.h"
/* the default-off COP trace ring */ /*@ #599 (W773 §4.6, DEVIATIONS §B `cop pe trace ring`) */
#include <linux/vmalloc.h>
#include <linux/seq_file.h>
#include <linux/jiffies.h>
#include <linux/moduleparam.h>
#include <gpon_island.h>

/* =============================================================================
 * Global
 * ========================================================================== */
extern onu_lock_t cop_lock;

/* macro function used for message length alignment */
#define cop_round_up(x) (((x)+1) & ~1)

static const uint32_t port[3] = { 0, ONU_LINK0_SIZE/4, (2*ONU_LINK0_SIZE)/4};

#ifdef INCLUDE_COP_DEBUG
/* helper variable for COP code RAM during trace mode */
uint16_t code_ram[ONU_GPE_NUMBER_OF_COP][256];
#endif
/* COP timestamp value */
uint8_t timestamp_now = 0;
/* microcode version string container for dump functions */
char mc_version_string[ONU_GPE_NUMBER_OF_COP][256];
/* COP interface container for tool chain loader */
tse_interface_t tse_interface[ONU_GPE_COP_LABEL_MAX];
/* mapping structure for all COP microcode labels */
labelmapping_t labelmapping[ONU_GPE_ALL_COP_LABEL_MAX];

#ifdef INCLUDE_COP_DEBUG
/* synchronization flag during COP trace mode */
static uint32_t block_debug_read = 0;
/* control for COP debug mode */
uint32_t cop_debugmode[ONU_GPE_NUMBER_OF_COP];
/* strings for dump functions */
static const char *cop_str[32] = {
	"[TSE0] ",
	"[TSE1] ",
	"[TSE2] ",
	"[TSE3] ",
	"[TSE4] ",
	"[TSE5] ",
	"[?] ",
	"[?] ",

	"[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ",
	"[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[?] ",
	"[?] ","[?] ","[?] ","[?] ","[?] ","[?] ","[TBM ] ","[LOOP] "
};
#endif

uint32_t onu_gpe_cop_entrysize[] = {
	32,
	64,
	128,
	256
};

uint32_t onu_gpe_cop_keysize[] = {
	0,
	16,
	32,
	64,
	96,
	128,
	144,
	160
};

uint32_t cop_table_size_get(uint32_t cop_id, uint32_t table_id)
{
	uint32_t global_id;

	global_id = cop_id*8 + table_id;

	/* This function is used to get the maximum message length, but
	 * HASH table sizes can not be derived directly from configuration
	 * structure, because table size is larger than configuration.
	 *
	 * A message for HASH tables need size of entry and key length!
	 * */
	if (cop_tbl_cfg[global_id].type == ONU_GPE_COP_HASH)
		return ((cop_tbl_cfg[global_id].entry_width +
				 cop_tbl_cfg[global_id].key_len) / 8) / 4;
	else
		return (cop_tbl_cfg[global_id].entry_width / 8) / 4;
}

/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): reset_message_data is gone. It cleared data[] and command[] but
   neither length byte nor the format word, and only three of the eight verbs called it. Every verb
   now memsets the whole 56-byte message first, as every oracle verb clears all 14 words. */
/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_GPE_INTERNAL
   @{
*/

/* =============================================================================
 * Initialization and Configuration
 * ========================================================================== */
enum cop_errorcode cop_code_set(struct onu_device *p_dev)
{
	struct onu_control *ctrl = p_dev->ctrl;
	tse_loader_t loader;
	uint16_t cop_id;
	uint32_t label_idx;
	char names_buffer[ONU_GPE_COP_NAMES_BUF_SIZE];	/*@ #FAITHFUL-PORT(999zzzze8): oracle 0x140 */

	/* handle structure of images for COP loader */
	const char* tse_images[ONU_GPE_NUMBER_OF_COPWMC] = {
			"tse0.bin",
			"tse1.bin",
			"tse2.bin",
			"tse3.bin",
			"tse4.bin",
			"tse5.bin"
	};

	/* initialize COP loader interface structure */
	for (label_idx = 0; label_idx < ONU_GPE_COP_LABEL_MAX; label_idx++) {
		tse_interface[label_idx].id = 0;
		tse_interface[label_idx].addr = 0;
		tse_interface[label_idx].name = names_buffer;
	}

	/* initialize mapping interface structure */
	for (label_idx = 0; label_idx < ONU_GPE_ALL_COP_LABEL_MAX; label_idx++) {
		labelmapping[label_idx].cop_id = 0;
		labelmapping[label_idx].func_addr = 0;
		labelmapping[label_idx].label_name[0] = '\0';
		/*@ #FAITHFUL-PORT(999zzzze8): the oracle's 4th store, `sw $zero,0x28($2)` @0x4e2d4
		   -- the TAG (#FAITHFUL-999zzzzu7, W348 §1.4 T2). */
		labelmapping[label_idx].tag = 0;
	}

	/* activate clock */
	sys_gpe_hw_activate_or_reboot(	SYS_GPE_ACT_COP7_SET |
					SYS_GPE_ACT_COP6_SET |
					SYS_GPE_ACT_COP5_SET |
					SYS_GPE_ACT_COP4_SET |
					SYS_GPE_ACT_COP3_SET |
					SYS_GPE_ACT_COP2_SET |
					SYS_GPE_ACT_COP1_SET |
					SYS_GPE_ACT_COP0_SET);

	for (cop_id = 0; cop_id < ONU_GPE_NUMBER_OF_COPWMC; cop_id++) {

		if (onu_microcode_load(ctrl, tse_images[cop_id]) != 0)
			return (enum cop_errorcode)ONU_STATUS_FW_LOAD_ERR;

		/* initialize the COP loader structure */
		loader.tse = cop_id;
		loader.pbuffer = mc_version_string[cop_id];
		loader.NamesBufLen = sizeof(names_buffer);
		loader.names_buffer = &names_buffer[0];
		loader.BufLen = sizeof(names_buffer);
		loader.image = (char *)&ctrl->cop_microcode_bin[0];
		loader.image_len = ctrl->cop_microcode_len;
		loader.tse_if = &(tse_interface[0]);
		loader.data_init = 0;
		label_idx = 0;
		if (tse_load(&loader) > 0)
			return COP_INIT_ERR;

#ifdef ONU_COP_USE_COP_LOADER_RAM_INIT
		if (!loader.data_init)
			return COP_INIT_ERR;
#endif

		/* map the physical address of microcode function pointers to
		   logical IDs */
    /*@ #FAITHFUL-DEVIATION(cop label bound) #FAITHFUL-999zzzzhs, SEVENTH SANCTIONED BOUND
       DEVIATION, and it exists only because the array above shrank to the oracle's 26.
       BOTH indices here are unbounded in stock: `label_idx' advances with no limit (the
       oracle does the same, `addiu $6,$6,0x8' @0x289c4) and it relies on a terminating
       zero entry; and `tse_interface[].id' is a uint16_t straight out of the MICROCODE via
       tse_load(), used directly as a labelmapping subscript. At our old 256 entries an id
       in [26,255] landed in slack and was absorbed. At the oracle's 26 it would corrupt
       adjacent .bss -- so shrinking to stock's size WITHOUT this bound would convert a
       harmless waste into memory corruption.
       ⇒ Same family as the six existing sanctioned bounds: in-range behaviour is
       byte-identical, and the residual is stated -- stock would accept a label id >= 26
       and scribble, we skip it. ⛔ Do NOT "restore faithfulness" by removing the check. */
    while (label_idx < ONU_GPE_COP_LABEL_MAX &&
           tse_interface[label_idx].id != 0) {
      const uint16_t _lid = tse_interface[label_idx].id;

      /* SILENT BY DESIGN. CLAUDE.md's 999zzzzg0 lesson: a bound that must never fire in
         correct operation does not need a voice -- the oracle's own reject arms are bare
         epilogues with no onu_debug_print, so a diagnostic here would be BOTH an ours-only
         divergence AND, via cold-path outlining, a way to blind every name-keyed probe on
         this function. */
      if (_lid >= ONU_GPE_ALL_COP_LABEL_MAX) {
        label_idx++;
        continue;
      }

      labelmapping[_lid].cop_id = cop_id;
      labelmapping[_lid].func_addr = tse_interface[label_idx].addr >> 1;
      strcpy(labelmapping[_lid].label_name, tse_interface[label_idx].name);

      label_idx++;
    }
	}

	/*@ #FAITHFUL-999zzzzu7 (W348 §1.4 T1, W337 §6.2): ORACLE cop_code_set @0x4e3dc..0x4e44c, the
	   22 tail stores of labelmapping[k].tag (+0x28) -- success path only: the -100 / 0x80
	   returns above jump PAST them in the oracle too (0x4e3e4 / 0x4e3ec -> 0x4e454). tag = the
	   COP reply length in words that cop_exec expects for label k (`lw $6,0x28($22)' @0x50f98).
	   2 = header only, 4 = + 64 bits, 6 = + 128 bits (the k=9 store is `sw $17' with the loop
	   counter at its exit value 6). Labels 0, 11, 17, 18 stay at the clear's 0. Immediate
	   stores, not a table: the oracle has no .rodata object for this. */
	labelmapping[1].tag  = 2;  labelmapping[3].tag  = 2;  labelmapping[4].tag  = 2;
	labelmapping[5].tag  = 2;  labelmapping[6].tag  = 2;  labelmapping[7].tag  = 2;
	labelmapping[12].tag = 2;  labelmapping[15].tag = 2;  labelmapping[16].tag = 2;
	labelmapping[19].tag = 2;  labelmapping[20].tag = 2;  labelmapping[21].tag = 2;
	labelmapping[22].tag = 2;  labelmapping[23].tag = 2;  labelmapping[24].tag = 2;
	labelmapping[2].tag  = 4;  labelmapping[8].tag  = 4;  labelmapping[10].tag = 4;
	labelmapping[13].tag = 4;  labelmapping[14].tag = 4;  labelmapping[25].tag = 4;
	labelmapping[9].tag  = 6;

	return COP_STATUS_OK;
}

/** cop_cfg_set Hardware Programming Details
   Each of the hardware accelerators (coprocessors) is configured individually.
*/
enum cop_errorcode cop_cfg_set(void)
{
	enum cop_errorcode errorcode;
	enum onu_errorcode onuerrorcode;
	struct gpe_table_entry 	entry;
	struct gpe_ext_vlan_custom extvlancustom;
	uint16_t cop_id;
	uint32_t index;	/*@ #FAITHFUL-PORT(init order) W440: the learning-limitation loop */

	entry.id = 0; /* Table 0 accesses the register table */
	for (cop_id = 0; cop_id < ONU_GPE_NUMBER_OF_COPWMC; cop_id++) {
#ifdef INCLUDE_COP_DEBUG
		cop_debugmode[cop_id] = 0;
#endif

		entry.index = (uintptr_t)COPLINK_COP_GLOBAL2;
		entry.instance = (uint8_t)cop_id;
		entry.data.message.data[0] = TID_CPU32 << 16;

		/* set the TRACE_ID for debugging mode */
		errorcode = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);

		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;

		if (is_falcon_chip_a2x()) {
			entry.index = (uintptr_t)COPLINK_COP_GLOBAL5;
			entry.instance = (uint8_t)cop_id;
			entry.data.message.data[0] = 0xf1000003;

			/* disable compatibility mode */
			errorcode = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);

			if (errorcode != COP_STATUS_SUCCESS)
				return errorcode;
		}
	}

	/*
	 * 2nd part
	 * DRAM initialization:
	 *
	 * ARRAY,VARRAY, HASHES: initialize everything to zero
	 * LIST: only valid bit to zero, and only end bit to 1 in every entry
	 * LLIST: everything to zero, but create linked list, last entry has
	 * end=1,
	 * 		  start of list into AUX field
	 */

	errorcode = cop_table_init(0, COP_TABLE_CFG_SIZE);
	if (errorcode != COP_STATUS_SUCCESS)
		return errorcode;

	/*@ #FAITHFUL-PORT(init order) W440 §2 — ORACLE cop_cfg_set @0x4fd68-0x4fda8 runs THIS loop
	   UNCONDITIONALLY after cop_table_init(0, 0x40): rows = cop_tbl_cfg[11].size (`lw $17,0x110($2)'
	   @0x4fd68), desc = {table 3, cop 1, index i}, data[0] = 0xFFFF0000 (`lui $19,0xffff'), engine
	   mask -1, rc != 8 -> return it. It was compiled out here behind ONU_COP_USE_COP_LOADER_RAM_INIT
	   because the 4.5.0 cop_table_init wrote 0xFFFF0000 into table 11 itself; the oracle's row writer
	   (anon@0x4f4d8) zeroes it, so the value now comes from here, as in stock. */
	for (index = 0;
		index < cop_tbl_cfg[ONU_GPE_LEARNING_LIMITATION_TABLE_ID].size;
		index++) {

		entry.id	= (ONU_GPE_LEARNING_LIMITATION_TABLE_ID % 8);
		entry.index	= index;
		entry.instance	= ONU_GPE_LEARNING_LIMITATION_TABLE_COP_ID;

		entry.data.message.data[0] = 0xFFFF0000;

		errorcode = cop_table_entry_write(&entry, LINKC1_WRITE);

		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;
	}

	/* Set ExtVLAN custom match parameters according to G988.4 */
	memset(&extvlancustom, 0, sizeof(extvlancustom));
	extvlancustom.defrule = 1;
	extvlancustom.tpid = ONU_ETHERTYPE_CVLAN;
	extvlancustom.ety1 = ONU_ETHERTYPE_IPV4;
	extvlancustom.ety2 = ONU_ETHERTYPE_PPPOE_DISC;
	extvlancustom.ety3 = ONU_ETHERTYPE_ARP;
	extvlancustom.ety4 = ONU_ETHERTYPE_IPV6;
	/* extvlancustom.ety5 = 0; */
	onuerrorcode = gpe_ext_vlan_custom_set(NULL, &extvlancustom);
	if (onuerrorcode != ONU_STATUS_OK)
		return COP_STATUS_ERR;

	return COP_STATUS_OK;
}

#ifdef INCLUDE_COP_DEBUG
enum cop_errorcode cop_debug_set(const uint8_t cop_id,
				 uint32_t const trace_enable)
{
	struct gpe_table_entry 	entry;
	enum cop_errorcode errorcode;
	enum onu_errorcode ret;
	uint32_t cnt, data, code_ram_size;
	uint16_t instr;

	/* do not set debug trace twice, HW gets messed up */
	if (trace_enable == true && cop_debugmode[cop_id] == true) {
		block_debug_read = 0;
		return COP_STATUS_OK;
	}

	/* if debugging trace mode is switched on, read out CRAM,
	 * during debug trace mode CRAM access is not possible any more
	 */
	if (trace_enable == true && cop_debugmode[cop_id] == false) {

		entry.instance 	= cop_id;
		entry.index 	= (uintptr_t)COPLINK_COP_GLOBAL1;
		/* do not analyze return value */
		ret		= (enum onu_errorcode)cop_table0_read(&entry);
		data		= entry.data.message.data[0];

		code_ram_size	= (data>>16) & 0xff;

		/* Read COP code memory */
		for (cnt = 0; cnt < code_ram_size; cnt++) {
			entry.index  = (uintptr_t)COPLINK_COP_CRAM + cnt;
			/* do not analyze return value */
			ret	     = (enum onu_errorcode)cop_table0_read(&entry);
			instr        = entry.data.message.data[0] & 0xffff;
			code_ram[cop_id][cnt] = instr;
		}
	}

	/* Declare global registers */
	entry.id	= 0;
	entry.instance 	= cop_id;
	entry.index	= (uintptr_t)COPLINK_COP_GLOBAL2;
	entry.data.message.data[0] = (TID_CPU32 << 16) | trace_enable;

	/* Activate the debug trace mode */
	block_debug_read = true;
	errorcode = cop_table_entry_write(&entry, ONU_GPE_COP_TABLE0W);
	cop_debugmode[cop_id] = trace_enable;

	if (errorcode != COP_STATUS_SUCCESS)
		return errorcode;

	/*@ #FAITHFUL-PORT(473 cop debug step mask) — 999zzzzzzzzz879, V2 §4 / W586: pctrl+0xf0 gets 1 << cop
	   (`sllv $5,$16,$22' @0x4f934, $16 = 1 from @0x4f84c on every path in). Shifted HERE, at the call:
	   cop_debug_step's two other callers already pass 1 << cop_id. */
	cop_debug_step(1 << cop_id);

	return COP_STATUS_OK;
}
#endif

#ifdef INCLUDE_COP_DEBUG
uint32_t cop_debug_get(const uint8_t cop_id)
{
	return cop_debugmode[cop_id];
}
#endif

#ifdef INCLUDE_COP_DEBUG
void cop_debug_step(const uint32_t cop_id)
{
	/*@ #FAITHFUL-999zzzzhf: ours-only; the oracle's cop_debug_set resolves no .rodata
	   string reference at all. */
	pctrl_w32(cop_id, tsestep);
}
#endif

/* The cop_init function is used to initialize the COP hardware.
 * This function should never be called during runtime.
 *
 * It initializes the COP microcode, COP configuration and DRAM.
 */
/*@ #FAITHFUL-PORT(473 cop hw version) — 999zzzzzzzzz88993, W586 §8: 7.5.1's .bss+0x2786c (6 words), written by cop_init
   @0x4fec0 and read nowhere (closed ledger #339 found it write-only); kept so the store has its object. */
static uint32_t cop_hw_version[6];

enum cop_errorcode cop_init(struct onu_device *p_dev)
{
	enum cop_errorcode errorcode;
	struct onu_control *ctrl = p_dev->ctrl;

	errorcode = cop_code_set(p_dev);

	if (errorcode == COP_STATUS_OK) {
		/*@ #FAITHFUL-PORT(473 cop hw version): 7.5.1 @0x4fe78-0x4fed0, between a successful cop_code_set and
		   cop_cfg_set: for each of the six COPs one TABLE0 read of {id 0, instance i, index 0x101} (rc ignored),
		   data[0] >> 28 stored and printed at level 0. */
		struct gpe_table_entry entry;
		uint32_t i;

		/*@ #FAITHFUL-FIX(cop hw version entry init) — DEVIATIONS §C: the oracle's descriptor is an uninitialised
		   stack frame, so a failed first read prints stack contents; ours prints 0. */
		memset(&entry, 0, sizeof(entry));
		for (i = 0; i < 6; i++) {
			entry.id = 0;
			entry.instance = i;
			entry.index = (uintptr_t)COPLINK_COP_GLOBAL1;
			(void)cop_table0_read(&entry);
			cop_hw_version[i] = entry.data.message.data[0] >> 28;
			ONU_DEBUG_MSG("[TSE:%1d] HW-Version: %2d", (int)i,
				      (int)cop_hw_version[i]);
		}

		errorcode = cop_cfg_set();
	}

	if (is_falcon_chip_a2x()) {
		/* GPONC-178 Mgmt for LIST type */
		/*@ The LIST Mgmt is required for:
		 * ONU_GPE_DS_MC_IPV4_SOURCE_FILTER_TABLE
		 * ONU_GPE_DS_MC_IPV6_SOURCE_FILTER_TABLE
		 * ONU_GPE_MAC_FILTER_TABLE
		 * ONU_GPE_ETHERTYPE_FILTER_TABLE
		 *
		 * \todo:
		 * The table is initialized with the maximum size (IPV4_SOURCE_FILTER),
		 * thus an memory overhead can be optimized, maybe also by using malloc...
		 * #FAITHFUL-999zzzzs9: ALL EIGHT rows, 0x200 bytes -- oracle cop_init @0x4fee4-0x4fef8:
		 * `addiu $4,$4,0x478; addu $4,$20,$4; addiu $5,$zero,0xff; jal memset;
		 * addiu $6,$zero,0x200' (W324 section 2.5). Every NIL bit starts SET.
		 */
		memset(&ctrl->cop_list_info, 0xFF, 8 * 16 * sizeof(uint32_t));
	}

	return errorcode;
}

/*@ #FAITHFUL-PORT(init order) W440 §2 — THE ROW WRITER, ORACLE anon@0x4f4d8 (316 B, no FUNC symbol,
 * ONE caller: cop_table_init @0x4fc6c). Per table:
 *   4f4f8/4f500/4f534/4f538  words = cfg.entry_width >> 5, type, base, rows
 *   4f53c  memset(&desc.data, 0, words*4)      4f540 (delay) desc+0x30 = hashdata[0] = 0
 *   4f548  type == 15 (UNDEF) -> return 8       (delay slot 4f54c `addiu $2,$zero,0x8')
 *   4f564  $2 = 0 BEFORE the loop, so rows == 0 returns 0 (unreachable with the shipped table)
 *   loop row = 0 .. rows-1: desc = {id = idx & 7, instance = idx >> 3, index = row}
 *     type 3 (LLIST): data[words-1] = row == rows-1 ? 0x40000000 : next << 16   (4f5a0-4f5b8)
 *     type 6 (BITVECT): return 0x10 — tested INSIDE the loop, after the LLIST test (4f590)
 *     4f5c0  engine(desc, 0xFFFFFFFF) = cop_table_entry_write;  rc != 8 -> return rc (4f5cc)
 *     4f5d0  next += words
 * ⚠ NO PER-TYPE FILL. The 4.5.0 body this replaces wrote the LEARNING_LIMITATION rows (id 11) as
 *   0xFFFF0000 here and a1x LIST end bits; the oracle zeroes every non-LLIST row and writes id 11's
 *   0xFFFF0000 in cop_cfg_set's own loop (@0x4fd6c-0x4fda8) — see cop_cfg_set. A runtime
 *   gpe_table_reinit(11) therefore zeroes the table in stock, and now here.
 * ⚠ NO AUX WRITE. The 4.5.0 body ended every table with a TABLE0W of descriptor word 2
 *   (COP_TABLE12_AUX_V | base) for EVERY type; the oracle writes word 2 only for LLIST tables,
 *   once, in pass 1 (@0x4fa94). */
static enum cop_errorcode cop_table_rows_init(const uint32_t table_id)
{
	struct gpe_table_entry entry;
	const uint32_t type = cop_tbl_cfg[table_id].type;
	const uint32_t words = cop_tbl_cfg[table_id].entry_width >> 5;
	const uint32_t rows = cop_tbl_cfg[table_id].size;
	uint32_t next = cop_tbl_cfg[table_id].base + words;
	enum cop_errorcode errorcode = COP_STATUS_OK;	/* 4f564: rows == 0 returns 0 */
	uint32_t row;

	memset(&entry.data, 0, words * 4);			/* 4f53c */
	entry.hashdata.message.data[0] = 0;			/*@ 4f540, desc+0x30 */

	if (type == ONU_GPE_COP_UNDEF)				/* 4f548 */
		return COP_STATUS_SUCCESS;

	for (row = 0; row != rows; row++) {
		entry.index	= row;
		entry.id	= table_id & 7;
		entry.instance	= (table_id >> 3) & 0xFF;
		if (type == ONU_GPE_COP_LLIST) {
			entry.data.message.data[words - 1] =
				(row == rows - 1) ? 0x40000000U : (next << 16);
		} else if (type == ONU_GPE_COP_BITVECT) {
			return COP_STATUS_ERR;			/* 4f590, 0x10 */
		}
		errorcode = cop_table_entry_write(&entry, LINKC1_WRITE);
		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;
		next += words;
	}

	return errorcode;
}

/*@ ⚠ `__noipa__' IS LOAD-BEARING (W440): with the oracle's guard-first order GCC 15's partial
   inlining outlines the body into `cop_table_init.part.0' behind a 48-byte stub, and every
   name-keyed instrument (A3 / gate 6ad, re_callees, ko_audit) then reads the whole body as
   ORACLE-ONLY — the ploam_fsm_state_set.part.0 shape (drv_onu_ploam.c). The oracle has ONE
   840-byte body. Same spelling rule as lan_ingress_port_enable in drv_onu_gpe.c. */
__attribute__((__noipa__))
enum cop_errorcode cop_table_init(uint32_t from_table_id, uint32_t to_table_id)
{
	enum cop_errorcode errorcode;
	struct gpe_table_entry 	entry;
	uint16_t table_id;
	uint32_t index;
	uint32_t cfg_mismatch = 0;	/*@ #FAITHFUL-999zzzzhu the oracle's `err |= 0x10' word */

	/*@ #FAITHFUL-PORT(init order) W440 §2 — THE ORACLE'S ORDER, @0x4f974-0x4fc88:
	     1. the three argument rejects FIRST (0x80, @0x4f978-0x4f9bc), then bound = last, or
	        first+1 when first == last (`movz' @0x4f9d0);
	     2. pass 1 VERIFIES tables [first, bound) ONLY (`sltu $2,$17,$16' @0x4fc3c);
	     3. any mismatch refuses with 0x10 BEFORE a single row is written (@0x4fc4c);
	     4. pass 2 writes the rows of the same range, one table at a time (@0x4fc6c).
	   🔴 WHAT THE 4.5.0 SHAPE DID INSTEAD, AND WHY IT WAS NOT HARMLESS: pass 1 ran over ALL 56
	   tables on every call, whatever the range, and it re-armed the free-list head of EVERY
	   LLIST table (ids 1, 10, 19, 27). The runtime callers pass ONE table —
	   gpe_fwd_tables_cleanup (cop_table_init(id, id) for 9,10,26,27,2,1,34) and
	   gpe_table_reinit(id) — so each such call reset the MAC_FILTER (19) head to its base while
	   that table's rows stayed allocated, and a reinit of any table did the same to the FID,
	   short-forward and IPv6 lists. Stock re-arms only the table it was asked to rebuild. The
	   guard also ran AFTER that pass, and the mismatch refusal after the rows were rewritten. */
	if (from_table_id > to_table_id ||
	    from_table_id >= COP_TABLE_CFG_SIZE ||
	    to_table_id > COP_TABLE_CFG_SIZE)
		return COP_INIT_ERR;

	if (from_table_id == to_table_id)
		to_table_id = from_table_id+1;

	for (table_id = from_table_id; table_id < to_table_id; table_id++) {

		/* do not overwrite COP internal tables, software would try to
		   access them */
		if (cop_tbl_cfg[table_id].type != ONU_GPE_COP_UNDEF) {
			index = (table_id % 8) * 0x4;
			entry.index	= index + 1;
			entry.instance = table_id / 8;
			cop_table0_read(&entry);

			/*@ #FAITHFUL-999zzzzhr 7.5.1 VERIFIES THE MICROCODE TABLE
			   DESCRIPTORS AGAINST SOFTWARE AND WE DID NOT. Oracle cop_table_init
			   @0x4f974 (840 B) reads the descriptors back and COMPARES field by field,
			   as a straight-line chain of `beq skip / print / err |= 0x10' triples:
			     4faa4  beq  $4,$5           the `size' arm
			     4facc  jal  onu_debug_print $LC41, field name $LC42 'size'
			     4fad4  addiu $2,$zero,0x10  err |= 0x10 on the fallthrough
			   and four more at @0x4fb10 'base' ($LC43), @0x4fb7c 'type' ($LC44),
			   @0x4fbd0 'entry' ($LC45), @0x4fc20 'key' ($LC46). The message is
			   $LC41 @.rodata.str1.4+0x14c18 at LEVEL 2, printing
			   (tse, table, fieldname, sw value, mc value), and on any mismatch
			   $LC47 'Failed to initialize COP tables!' follows and init FAILS.
			   ⚠ WHY THIS MATTERS MORE THAN ITS SIZE: the fields it verifies are the
			   same cop_tbl_cfg quantities that #304 and #307 found WRONG on our side
			   BY HAND (the bridge-port word-3 bit order, the us-gem second word).
			   Stock has a self-check that would have named the offending table and
			   field at boot.
			   ⛔ WHAT WE DID INSTEAD, and the framing matters: we did NOT lack a
			   readback -- we read back and then ASSIGNED the microcode value over the
			   software value. That is why `cop_tbl_cfg' used to be `.data' here (shndx 3,
			   WA) while the oracle has it in `.rodata' (shndx 11, A), 1536 B on both sides.
			   ✅ THE ASSIGNS ARE GONE: the microcode can no longer move
			   `entry_width'/`key_len' at runtime, and our downstream reads the SAME static
			   values the oracle reads -- that IS the faithful behaviour, not a fallback.
			   ⚠ It did NOT make id 42 safe (#FAITHFUL-999zzzzv0, W360 §A.5): the static
			   row itself (ew 64, klen 96) gives `wordsize = 2 - 3' in stock and here,
			   reachable through `gpetrd 42'. The guard is the `cop exec length bound'
			   deviation at the copy in cop_table_entry_exec.
			   The oracle's init FAILURE on a mismatch ($LC47 'Failed to initialize COP
			   tables!', then COP_STATUS_TABLE_CFG_MISMATCH) is landed too: see the
			   #FAITHFUL-999zzzzhu failure arm at the end of this function. */
			{
				const uint32_t mc_size =
				 (entry.data.message.data[0] & COP_TABLE11_SIZE_MASK) >>
								COP_TABLE11_SIZE_OFFSET;
				const uint32_t mc_base =
				 (entry.data.message.data[0] & COP_TABLE11_BASE_MASK) >>
								COP_TABLE11_BASE_OFFSET;
				const uint32_t tse = table_id / 8, tno = table_id % 8;

				/*@ #FAITHFUL-PORT(init order) W440 §2 — the LLIST free-list head re-arm, IN THE
				 * ORACLE'S PLACE: after descriptor read #1 and BEFORE the size/base compare and
				 * read #2 (@0x4fa5c-0x4fa98), with the READ-BACK base (`andi $fp,$2,0xffff'
				 * @0x4fa58; `or $2,$fp,$2' @0x4fa80), on its own zeroed 84-byte descriptor
				 * (memset 0x54 @0x4fa70, so id = 0: the TABLE0 slot general_add reads,
				 * instance = table_id >> 3, index = local*4 + 2). The rc is not tested
				 * (nothing reads $2 after the jal @0x4fa94).
				 * WITHOUT it, general_add's read of the FID/SHORT_FWD_MAC/MAC_FILTER/IPV6
				 * free-list head returns COP_ENTRY_NOT_FOUND, so the default-FID add fails
				 * -4128 -> gpe_sce_pe_init -101 -> gpei fails (boot_20260722_233829). */
				if (cop_tbl_cfg[table_id].type == ONU_GPE_COP_LLIST) {
					struct gpe_table_entry arm;

					memset(&arm, 0, sizeof(arm));
					arm.instance = table_id / 8;
					arm.index = index + 2;
					arm.data.message.data[0] = mc_base | 0x80000000U;
					cop_table_entry_write(&arm, ONU_GPE_COP_TABLE0W);
				}

				if (cop_tbl_cfg[table_id].size != mc_size) {
					ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
						      tse, tno, "size",
						      cop_tbl_cfg[table_id].size, mc_size);
					cfg_mismatch |= 0x10;
				}
				if (cop_tbl_cfg[table_id].base != mc_base) {
					ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
						      tse, tno, "base",
						      cop_tbl_cfg[table_id].base, mc_base);
					cfg_mismatch |= 0x10;
				}
			}

			entry.index	= index;
			entry.instance = table_id / 8;
			cop_table0_read(&entry);

			{
				const uint32_t mc_type =
				 (entry.data.message.data[0] & COP_TABLE10_TYPE_MASK) >>
								COP_TABLE10_TYPE_OFFSET;
				const uint32_t mc_entry = onu_gpe_cop_entrysize[
				   (entry.data.message.data[0] &
				      COP_TABLE10_ENTRY_SIZE_MASK) >>
					 COP_TABLE10_ENTRY_SIZE_OFFSET];
				const uint32_t mc_key = onu_gpe_cop_keysize[
				   (entry.data.message.data[0] &
				      COP_TABLE10_KEY_SIZE_MASK) >>
					 COP_TABLE10_KEY_SIZE_OFFSET];
				const uint32_t tse = table_id / 8, tno = table_id % 8;

				if (cop_tbl_cfg[table_id].type != mc_type) {
					/*@ #FAITHFUL-PORT(cop type print) W445: the oracle's "type" arm alone passes `andi $7,$17,0xf`
					   (@0x4fb80, delay slot of the print @0x4fb7c) as Table:%d -- table & 0xf, where its other four
					   arms pass table & 7. Printed value only; the check and cfg_mismatch are unchanged. */
					ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
						      tse, table_id & 0xf, "type",
						      cop_tbl_cfg[table_id].type, mc_type);
					cfg_mismatch |= 0x10;
				}
				/* The oracle checks these two under the same GPONC-122 predicate the
				   assignment below uses, so an A1X HASH table is not compared. */
				if (cop_tbl_cfg[table_id].type != ONU_GPE_COP_HASH ||
				    is_falcon_chip_a2x()) {
					if (cop_tbl_cfg[table_id].entry_width != mc_entry) {
						ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
							      tse, tno, "entry",
							      cop_tbl_cfg[table_id].entry_width, mc_entry);
						cfg_mismatch |= 0x10;
					}
					if (cop_tbl_cfg[table_id].key_len != mc_key) {
						ONU_DEBUG_ERR("[TSE%1d] Table:%d %6s sw-mc-mismatch:0x%x vs 0x%x !",
							      tse, tno, "key",
							      cop_tbl_cfg[table_id].key_len, mc_key);
						cfg_mismatch |= 0x10;
					}
				}
			}
		}
	}

	/*@ #FAITHFUL-999zzzzhu THE FAILURE ARM -- 7.5.1 REFUSES TO COME UP WITH A MISMATCHED
	   TABLE CONFIG, and 999zzzzhr deliberately landed only the reporting half first.
	     4fc48  lw    $2,0xdc($sp)      the accumulated error word
	     4fc4c  beqz  $2,0x4fc7c        clean -> carry on
	     4fc5c  jal   onu_debug_print   $LC47 'Failed to initialize COP tables!', LEVEL 2
	     4fc64  j     0x4fc8c           -> the epilogue
	     4fc68    addiu $2,$zero,0x10   DELAY SLOT: THE RETURN VALUE IS 0x10
	   (its success return is `addiu $2,$zero,0x8' @0x4fc88 = COP_STATUS_SUCCESS, which our
	   enum already matches -- corroborating that 0x10 is read off the same epilogue.)
	   ⛔ WHY IT WAS SAFE TO LAND THIS SEPARATELY, and the measurement is the whole point:
	   r481 booted with 999zzzzhr's per-field prints in the image and reported **0**
	   `sw-mc-mismatch' lines, with the trigger confirmed (PE firmware loaded, omcid up --
	   which cannot happen if GPE init fails). So on this hardware the static table and the
	   microcode AGREE, and turning the report into a refusal changes nothing today while
	   restoring stock's behaviour if a future microcode disagrees. Landing a new
	   init-failure path WITHOUT that boot is the combination this tree's history warns
	   against. */
	if (cfg_mismatch != 0) {
		ONU_DEBUG_ERR("Failed to initialize COP tables!");
		return COP_STATUS_TABLE_CFG_MISMATCH;
	}

	/*@ pass 2 — ORACLE @0x4fc6c-0x4fc88: `for (k = first; k < bound; k++) { rc = rows(k);
	   if (rc != 8) return rc; } return 8;' */
	for (table_id = from_table_id; table_id < to_table_id; table_id++) {
		errorcode = cop_table_rows_init(table_id);
		if (errorcode != COP_STATUS_SUCCESS)
			return errorcode;
	}

	return COP_STATUS_SUCCESS;
}

/* =============================================================================
 * Level 1 - Physical
 * ========================================================================== */
enum cop_errorcode cop_table0_read(struct gpe_table_entry *entry)
{
	enum cop_errorcode errorcode;
	uint32_t in = entry->id;

	entry->id = 0;

	errorcode = cop_table_entry_read(entry, ONU_GPE_COP_TABLE0R);

	entry->id = in;

	/* FIXME: why not returning errorcode?? */
	return COP_STATUS_OK;
}

/** The cop_message_send function is used to send data from
 *  software via the LINK2 interface to the COP hardware.
 */
/*@ #FAITHFUL-DEVIATION(cop pe trace ring) — #599 (W773 §4.6, DEVIATIONS §B `cop pe trace ring`).
   An ordered ring of the COP messages the driver sends/receives — the GPE table rows omcid programs
   (VLAN, bridge, multicast) and their replies — for tester reports (W773's `omng vlan_hw` reads only
   the END state; the OMCI trace only what the OLT asked; this is the ordered HISTORY in between).
   ⭐ DEFAULT OFF, and off means ZERO cost: the ring is NULL (not allocated), cop_trace_record returns
   on the first test, and nothing is copied.  On (module param cop_trace=1 / uci) it vmallocs ~59 KB
   (1000 x 60 B) once and copies one entry per COP message.  7.5.1 has no such ring (its interactive
   cop_debug_* debugger, which runs only on an explicit CLI request, is kept untouched).
   Everything here runs on the CPU0 island: cop_message_send/_receive and the /proc reader are island
   contexts, and the param setter reaches the island through gpon_island_call (gate 2jo).  The ring
   touches NO hardware register (a RAM memcpy), so it adds no reg_effect row. */
#define COP_TRACE_RING_N	1000U
struct cop_trace_entry {
	uint32_t tick;					/* jiffies at capture */
	uint32_t seq;					/* monotonic message number */
	uint8_t  dir;					/* 0 = send, 1 = receive */
	uint8_t  req_len;
	uint8_t  resp_len;
	uint8_t  format;
	uint32_t command[ONU_GPE_COP_CMDSIZE_MAX];	/* 2 words */
	uint32_t data[ONU_GPE_COP_DATASIZE_MAX];	/* 10 words */
};
static struct cop_trace_entry *cop_trace_ring;		/* NULL until first enabled */
static uint32_t cop_trace_head;				/* next slot to write */
static uint32_t cop_trace_count;			/* total messages seen (monotonic) */
bool cop_trace_on;					/* the cop_trace module parameter */

/* Append one COP message. Straight-line, no sleep, no lock: on the CPU0 island it cannot interleave
   with the /proc reader (which only runs when a COP op has yielded), so a diagnostic snapshot is at
   worst slightly stale, never torn. The `on && ring` test makes the OFF path a single branch and is
   also the enable/alloc race guard (cop_trace_apply publishes the ring BEFORE the flag). */
static void cop_trace_record(const struct cop_message *message, uint8_t dir)
{
	struct cop_trace_entry *e;

	if (!cop_trace_on || cop_trace_ring == NULL)
		return;

	e = &cop_trace_ring[cop_trace_head];
	e->tick     = (uint32_t) jiffies;
	e->seq      = cop_trace_count;
	e->dir      = dir;
	e->req_len  = message->request_length;
	e->resp_len = message->response_length;
	e->format   = (uint8_t) message->format;
	memcpy(e->command, message->command, sizeof(e->command));
	memcpy(e->data, message->data, sizeof(e->data));

	cop_trace_head = (cop_trace_head + 1U) % COP_TRACE_RING_N;
	cop_trace_count++;
}

enum cop_errorcode cop_message_send(const struct cop_message *message)
{
	uint32_t i, tmp;
#ifdef ONU_COP_DEBUG_LL
	uint32_t cop_id, cmd;
#endif

	/*@ #FAITHFUL D-wave6: oracle @0x4e498 rejects an oversized request_length
	   before the LINK wait loop even starts, protecting message->data[]/
	   command[] from a caller-supplied overrun. */
	if (message->request_length >
	    (message->format == COP_FRM_FORMAT1 ? 10 : 12))
		return COP_STATUS_ERR;

	/* wait for number of 64 bit words */
	i=0;
	do {
		tmp = link_r32_table(len, port[2]) & LINK_LEN_LENX_MASK;
		if (i >= LINK_TIMEOUT) {
			ONU_DEBUG_ERR(LINK2
				"tx FIFO access timeout, FIFO is full (%u), "
				"(cop_id=%u table_id=%u, index=%u)",
				tmp,
				(message->command[0] >> ONU_GPE_COP_COPID_POS) &
							 ONU_GPE_COP_COPID_MSK,
				(message->command[0] >> ONU_GPE_COP_TABLE_POS) &
							 ONU_GPE_COP_TABLE_MSK,
				(message->command[0] >> ONU_GPE_COP_INDEX_POS) &
							 ONU_GPE_COP_INDEX_MSK);
			return COP_STATUS_TIMEOUT;
		}
		i++;
	} while (tmp < message->request_length/2U);

#ifdef ONU_COP_DEBUG_LL
	cop_id = (message->command[0] >> ONU_GPE_COP_COPID_POS) &
							ONU_GPE_COP_COPID_MSK;
	cmd    = (message->command[0] >> ONU_GPE_COP_CMD_POS) &
							ONU_GPE_COP_CMD_MSK;
#endif

	/*@ #FAITHFUL-PORT(473 cop pair loop) — 999zzzzzzzzz88993, W586 §10: 7.5.1's ONE loop over word pairs
	   (@0x4e56c-0x4e610, `sltu $2,$17,$3' i < request_length). The first pair carries FORMAT1 ? data[0] :
	   command[1] and command[0], after a ctrl write of BMX|SOP — BMX|SOP|EOP when the request is exactly one pair
	   (@0x4e574-0x4e5a4); every later pair carries data[off+i-2], data[off+i-1] (off = 1 for FORMAT1), and only
	   the pair at i == len-2 is preceded by a ctrl write, BMX|EOP (`bne $3,$17' @0x4e5c8). So an odd length never
	   gets an EOP, a length of 1 sends one SOP pair and a length of 0 sends nothing — where ours used to peel the
	   first and last pair and loop to (uint32_t)(len-2). Every producer today passes an even length 2..12, and
	   for those the MMIO sequence is the one we had. The standalone BMX write stays gone (#FAITHFUL-999zzzzs0). */
	{
		const uint32_t off = (message->format == COP_FRM_FORMAT1) ? 1 : 0;
		const uint32_t rlen = message->request_length;

		for (i = 0; i < rlen; i += 2) {
			uint32_t d0, d1;

			if (i == 0) {
				d0 = off ? message->data[0] : message->command[1];
				d1 = message->command[0];
				link_w32_table(rlen == 2 ?
					       (LINK_CTRL_BMX | LINK_CTRL_SOP | LINK_CTRL_EOP) :
					       (LINK_CTRL_BMX | LINK_CTRL_SOP),
					       ctrl, port[2]);
			} else {
				d0 = message->data[off + i - 2];
				d1 = message->data[off + i - 1];
				if (i == rlen - 2)
					link_w32_table(LINK_CTRL_BMX | LINK_CTRL_EOP,
						       ctrl, port[2]);
			}
			link_w32_table(d0, data0, port[2]);
			link_w32_table(d1, data1, port[2]);
		}
	}

#ifdef ONU_COP_DEBUG_LL
	if (cop_debug_get(cop_id) &&
				((cmd & ONU_GPE_COP_EXEC) == ONU_GPE_COP_EXEC))
		cop_debug_step(1 << cop_id);
	/*else if (cop_debug_get(cop_id)) {
		block_debug_read = 0;
	}*/
#endif

	cop_trace_record(message, 0);	/*@ #599 W773 §4.6: trace the sent COP message */
	return COP_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzs8 -- THE ORACLE'S RX HELPER, anon@0x4e13c (220 B, no symbol; the two call sites are
   cop_message_receive @0x4f0f4 and @0x4f210). COP_MESSAGE_LINK_FIFO_SPEC section 2.1, re-read from
   the .ko 2026-09-15. It waits for a whole PACKET, not for a word count:
       4e16c  onu_register_read(link+0x220)   ; the LINK2 LEN register
       4e174  ext $2,$2,0x18,0x5              ; PACR = LEN[28:24], packets waiting
       4e1b4  beqz $2 -> poll, 1000 times     ; then $LC0 "[LNK2] bail out in receive..." (level 0), 0x20
       4e1c8  jal link_fifo_read(2, &pos = 0, 10, buf)   ; ONE frame, SOP..EOP, at most LENR words
       4e1d0  beqz $2 -> success              ; else $LC1 "[LNK2] FIFO read failed" (level 2), 0x10
       4e1f4  sb $3,0($19)                    ; *out_len = pos, the frame's REAL length in words
   WHY THIS MATTERS (wake_logs/bootlog_nand_09.15.txt, the r518 fibre run): our receive polled LENR
   until it reached the EXPECTED length, popped exactly that many words, and on a length mismatch
   returned with the surplus still in the RX FIFO. Every later receive then found its own reply
   behind the leftovers -- 2/4, 6/8, 6/12, 6/16, 6/20 ... -- and 527 "tx FIFO access timeout"
   lines later the COP had stopped consuming commands; the link stayed dead until reboot. The
   oracle consumes a frame at a time, so a mismatch costs ONE operation and the FIFO is clean for
   the next. Nothing in this function knows or needs the caller's expected length. */
STATIC enum cop_errorcode cop_rx_message(uint32_t *buf, uint8_t *out_len)
{
	uint32_t i = 0, pos = 0, v;

	/*@ #FAITHFUL-PORT(473 cop rx poll) — 999zzzzzzzzz6, W552: 7.5.1 performs up to LINK_TIMEOUT+1 reads but TESTS
	   only the first LINK_TIMEOUT — the last read bails (`bnez $16` @0x4e194) before its test (@0x4e1b4). The same
	   shape cop_message_send and cop_debug_server already have. Ours tested the extra read too. */
	do {
		v = link_r32_table(len, port[2]);
		if (i >= LINK_TIMEOUT) {
			ONU_DEBUG_MSG(LINK2 "bail out in receive...");	/*@ $LC0, level 0 @0x4e1a0 */
			return COP_STATUS_TIMEOUT;			/*@ 0x20 @0x4e1b0 */
		}
		i++;
	} while (((v & LINK_LEN_PACR_MASK) >> LINK_LEN_PACR_OFFSET) == 0);

	if (link_fifo_read(2, &pos, ONU_GPE_COP_DATASIZE_MAX, buf) != 0) {
		ONU_DEBUG_ERR(LINK2 "FIFO read failed");		/*@ $LC1, level 2 @0x4e1dc */
		return COP_STATUS_ERR;					/*@ 0x10 @0x4e1ec */
	}

	*out_len = (uint8_t)pos;					/*@ @0x4e1f4 */
	return COP_STATUS_OK;
}

/*@* The cop_message_receive function is used to receive data from
 *  the COP hardware via the LINK2 interface for the software.
 *
 *  #FAITHFUL-999zzzzs8 -- ORACLE cop_message_receive @0x4f0c0 (460 B), decoded instruction by
 *  instruction in COP_MESSAGE_LINK_FIFO_SPEC sections 2.2-2.5 and re-read from the .ko 2026-09-15:
 *    4f0f4  cop_rx_message(rx, &len); ret != 0 -> return ret
 *    4f10c  tag = rx[1][26:20]; 4f114 cop_id = rx[1] >> 27
 *    4f110  tag == 0x7e -> cop_debug_trace_print(rx); pctrl+0xf0 = 1 << cop_id (@0x4f128); retry (@0x4f130)
 *    4f250  len < 2   -> $LC37 "[LNK2] wrong packet length %u" (level 2), return 0x10
 *    4f154  len >= 11 -> len = 10, 8 payload words (a CLAMP, not an error)
 *    4f16c  msg->response_length = len (`sb $6,0x1($21)')
 *    4f174  msg+0x2c = rx[1] (our command[0]); 4f17c len == 2: msg+0x04 = rx[0] (our data[0])
 *    4f194  len > 2:  msg+0x30 = rx[0] (our command[1]); 4f19c..4f1bc copy rx[2..] -> msg+0x04.. (our data[])
 *    4f1d8  cop_debugmode[cop_id] == 1 -> the debug-mode second receive (section 2.5), else return 0
 *  Ours used to poll LENR for the EXPECTED count and pop that many words (see cop_rx_message).
 *  The expected-vs-received comparison the oracle's eight callers make after cop_message returns
 *  (999zzzzhw, task #308 Part B) is made in those eight verbs here too since 999zzzzu7 -- still
 *  AFTER this function has consumed the frame.
 */
enum cop_errorcode cop_message_receive(struct cop_message *message)
{
	uint32_t rx[ONU_GPE_COP_DATASIZE_MAX];
	uint32_t i, n, cop_id, retries = 0;
	uint8_t len;
	enum cop_errorcode ret;

	for (;;) {
		ret = cop_rx_message(rx, &len);			/*@ @0x4f0f4 */
		if (ret != COP_STATUS_OK)
			return ret;					/*@ @0x4f100 */

		cop_id = (rx[1] >> ONU_GPE_COP_COPID_POS) &
						ONU_GPE_COP_COPID_MSK;	/*@ @0x4f114 */
		if (((rx[1] >> ONU_GPE_COP_TID_POS) & ONU_GPE_COP_TID_MSK) !=
								TID_CPU32)
			break;						/*@ @0x4f110: a normal reply */

		/* a 0x7e TRACE record: print it, let the stepped COP run on, fetch the next frame.
		   The pctrl write is the load-bearing half -- without it the COP waits forever. */
#ifdef INCLUDE_COP_DEBUG
		cop_debug_trace_print(rx);				/*@ @0x4f118 */
#endif
		pctrl_w32(1 << cop_id, tsestep);			/*@ @0x4f128: pctrl+0xf0 = 1 << cop_id */

		/*@ #FAITHFUL-DEVIATION(cop trace retry bound) -- the oracle's retry (`j 0x4f0f4' @0x4f130)
		   has NO counter (COP_MESSAGE_LINK_FIFO_SPEC section 2.3, full-span scan): it ends only
		   when a non-trace frame arrives or the helper's 1000-poll timeout fires. A COP that
		   streamed trace records forever would hang stock here in kernel context. We cap the
		   retries at LINK_TIMEOUT and return the helper's own timeout code -- the same class as
		   gtc_ploam_rd_flush's drain bound (DEVIATIONS A12); invisible while the COP behaves. */
		if (++retries >= LINK_TIMEOUT)
			return COP_STATUS_TIMEOUT;
	}

	if (len < 2) {
		ONU_DEBUG_ERR(LINK2 "wrong packet length %u", len);	/*@ $LC37 @0x4f13c */
		return COP_STATUS_ERR;					/*@ 0x10 @0x4f148 */
	}
	if (len >= 11) {						/*@ @0x4f14c: the over-capacity CLAMP */
		len = 10;						/*@ @0x4f154 */
		n = 8;							/*@ @0x4f164 */
	} else {
		n = len - 2;						/*@ @0x4f180 */
	}

	message->response_length = len;				/*@ @0x4f15c / @0x4f16c */
	message->command[0] = rx[1];					/*@ @0x4f174 / @0x4f184: msg+0x2c */
	if (len == 2) {
		message->data[0] = rx[0];				/*@ @0x4f17c: msg+0x04 */
	} else {
		message->command[1] = rx[0];				/*@ @0x4f194: msg+0x30 */
		for (i = 0; i < n; i += 2) {				/*@ @0x4f19c..@0x4f1bc, two words a step */
			message->data[i + 0] = rx[2 + i];
			message->data[i + 1] = rx[3 + i];
		}
	}

#ifdef INCLUDE_COP_DEBUG
	/*@ section 2.5: in trace mode (cop_debugmode[cop_id] == 1 EXACTLY, @0x4f1d4/@0x4f1d8) the reply
	   is followed by a trace record for the step that produced it, unless cop_debug_set has armed
	   the one-shot `block_debug_read' (.bss+0x2788c), which is consumed here (@0x4f1f4). */
	if (cop_debug_get(cop_id) == 1) {
		if (block_debug_read) {
			block_debug_read = 0;				/*@ @0x4f1f4 */
		} else {
			pctrl_w32(1 << cop_id, tsestep);		/*@ @0x4f204 */
			ret = cop_rx_message(rx, &len);		/*@ @0x4f210 */
			if (ret != COP_STATUS_OK)
				return ret;				/*@ @0x4f218 */
			if (((rx[1] >> ONU_GPE_COP_TID_POS) &
						ONU_GPE_COP_TID_MSK) != TID_CPU32)
				return COP_STATUS_ERR;			/*@ 0x10 @0x4f248 */
			cop_debug_trace_print(rx);			/*@ @0x4f234 */
		}
	}
#endif

	cop_trace_record(message, 1);	/*@ #599 W773 §4.6: trace the received COP reply */
	return COP_STATUS_OK;
}

/*@ #599 (W773 §4.6, DEVIATIONS §B `cop pe trace ring`): read /proc/driver/onu/cop_trace — one line per
   captured COP message, oldest first, as "SEQ S|R tick=.. req=.. resp=.. fmt=.. cmd=W:W data=W:..".
   Snapshots head/count once; a concurrent writer can only append past the snapshot, never tear an
   entry (island, single CPU, non-sleeping writer). Registered in drv_onu_linux.c's proc table through
   the island /proc wrappers (gate 2jo S2). */
void cop_trace_proc_dump(struct seq_file *s)
{
	uint32_t total, head, n, i, idx, j;

	if (cop_trace_ring == NULL) {
		seq_printf(s, "cop_trace: off (no ring allocated); set the cop_trace module parameter to 1\n");
		return;
	}
	total = cop_trace_count;
	head  = cop_trace_head;
	n = (total < COP_TRACE_RING_N) ? total : COP_TRACE_RING_N;
	seq_printf(s, "cop_trace: %s, %u message(s) total, showing %u (ring %u)\n",
		   cop_trace_on ? "on" : "off (frozen)", total, n, COP_TRACE_RING_N);
	for (i = 0; i < n; i++) {
		const struct cop_trace_entry *e;

		idx = (total < COP_TRACE_RING_N) ? i : (head + i) % COP_TRACE_RING_N;
		e = &cop_trace_ring[idx];
		seq_printf(s, "%u %c tick=%u req=%u resp=%u fmt=%u cmd=",
			   e->seq, e->dir ? 'R' : 'S', e->tick, e->req_len, e->resp_len, e->format);
		for (j = 0; j < ONU_GPE_COP_CMDSIZE_MAX; j++)
			seq_printf(s, "%08x%s", e->command[j],
				   (j + 1 < ONU_GPE_COP_CMDSIZE_MAX) ? ":" : " data=");
		for (j = 0; j < ONU_GPE_COP_DATASIZE_MAX; j++)
			seq_printf(s, "%08x%s", e->data[j],
				   (j + 1 < ONU_GPE_COP_DATASIZE_MAX) ? ":" : "\n");
	}
}

/* Allocate the ring on the first enable and never free it while loaded (freed in onu_exit for reload
   safety); disable just stops recording (keeps the RAM, so a later re-enable has no writer-vs-vfree
   race). Runs on the CPU0 island via gpon_island_call. */
static long cop_trace_apply(void *arg)
{
	bool on = *(bool *)arg;

	if (on && cop_trace_ring == NULL) {
		cop_trace_ring = vmalloc(sizeof(*cop_trace_ring) * COP_TRACE_RING_N);
		if (cop_trace_ring == NULL)
			return -ENOMEM;
		cop_trace_head = 0;
		cop_trace_count = 0;
	}
	cop_trace_on = on && (cop_trace_ring != NULL);
	return 0;
}

/*@ Called by onu_exit (drv_onu_linux.c) so an rmmod/insmod does not leak the ring (DEVIATIONS §C
   `onu reload safety`). */
void cop_trace_cleanup(void)
{
	cop_trace_on = false;
	if (cop_trace_ring != NULL) {
		vfree(cop_trace_ring);
		cop_trace_ring = NULL;
	}
}

static int cop_trace_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int r = kstrtobool(val, &on);

	if (r)
		return r;
	return (int) gpon_island_call(cop_trace_apply, &on, "onu cop_trace");
}

static int cop_trace_get(char *buf, const struct kernel_param *kp)
{
	return sysfs_emit(buf, "%u\n", cop_trace_on ? 1U : 0U);
}

static const struct kernel_param_ops cop_trace_ops = {
	.set = cop_trace_set,
	.get = cop_trace_get,
};
module_param_cb(cop_trace, &cop_trace_ops, NULL, 0644);
MODULE_PARM_DESC(cop_trace,
	"COP/PE message trace ring for tester reports: 0 (default, no RAM) or 1 (~59 KB, a copy per COP message); read /proc/driver/onu/cop_trace");

#ifdef INCLUDE_COP_DEBUG
/** The cop_poll_debug_receive function is used to poll debug data from
 *  the COP hardware via the LINK2 interface for the software.
 */
void cop_debug_server(const uint32_t stepcnt, const uint32_t cop_mask)
{
	uint32_t i, len, msglen, thread_id, pc, cop_id, eop, loopcnt, table_id,
		 index, cnt, data[10];
	char opcode[256];


	for (cnt = 1; cnt <= stepcnt; cnt++) {
		/* wait for any packet */
		msglen=0;
		do {
			/* wait for data */
			loopcnt = 0;
			do {
				len = link_r32_table(len, port[2]);
				if (loopcnt >= LINK_TIMEOUT) {
					ONU_DEBUG_MSG(LINK2
						      "bail out in receive...");
					return;
				}
				loopcnt++;

			} while (((len & LINK_LEN_LENR_MASK)
						>> LINK_LEN_LENR_OFFSET) < 1);

			/* check for last data */
			eop = (link_r32_table(ctrl, port[2]) & LINK_CTRL_EOP) != 0;

			/*@ copy data
			   #FAITHFUL-DEVIATION(cop debug frame bound) — DEVIATIONS §A (W403 LL-14): the oracle
			   stores pairs until the hardware EOP with no count, past a 10-word stack array. Both
			   link registers are still READ on every iteration (the same reads, in the same order,
			   so the FIFO drains as on stock); a pair is STORED only while it fits. */
			if (msglen + 2 <= ARRAY_SIZE(data)) {
				data[msglen+0] = link_r32_table(data0, port[2]);
				data[msglen+1] = link_r32_table(data1, port[2]);
				msglen+=2;
			} else {
				(void)link_r32_table(data0, port[2]);
				(void)link_r32_table(data1, port[2]);
			}
		} while (eop==0); /* more data */

		cop_id    = ((data[1] >> ONU_GPE_COP_COPID_POS) &
							ONU_GPE_COP_COPID_MSK);
		thread_id = ((data[1] >> ONU_GPE_COP_TID_POS) &
							ONU_GPE_COP_TID_MSK);

		if (thread_id == TID_CPU32) {

			pc = ((data[0] >> ONU_GPE_COP_DBGPC_POS) &
							ONU_GPE_COP_DBGPC_MSK);

			/*@ 🔴 #FAITHFUL-999zzzzgu #FAITHFUL-DEVIATION(cop trace copid bound) — OOB
			   READ OF UP TO 12 KiB, DRIVEN BY A HARDWARE TRACE RECORD, AND
			   7.5.1 HAS THE SAME HOLE.
			   `cop_id' above is `(data[1] >> COPID_POS) & ONU_GPE_COP_COPID_MSK'
			   and that mask is 0x1F, so it spans [0,31]. `code_ram' is
			   [ONU_GPE_NUMBER_OF_COP][256] = [8][256], and only
			   ONU_GPE_NUMBER_OF_COPWMC = 6 rows are ever loaded
			   (drv_onu_ll_cop.c cop_debug_set writes code_ram[cop_id][cnt] under
			   a 0..COPWMC loop). ⇒ cop_id 8..31 reads up to 24 * 256 * 2 =
			   12,288 bytes past the array and prints the value into the kernel
			   log at :932 below.
			   THE ORACLE IS IDENTICAL, which is why this is a DEVIATION and not
			   a correction: W236 censused its cop_debug_trace_print and found
			   ONE conditional branch in 448 bytes and ZERO slt-family, movn,
			   movz or jalr instructions — its `code_ram[unit*256 + pc]' against
			   a flat 4096-byte block is unbounded too, and for unit==8, pc==0 it
			   lands exactly on cop_init's .bss+0x2786c snapshot.
			   ⚠ `pc' needs no guard: DBGPC_MSK is 0x7F, inside the 256 columns.
			   ⚠ `cop_str[]' needs none either — it is declared [32] and the mask
			   is 5 bits, so that one is correctly sized. Only code_ram is short.
			   ⛔ Do NOT remove this to "match stock": it reintroduces an OOB read
			   whose index comes from a microcode-written trace word. Records with
			   a valid cop_id behave identically; the guard only drops a trace line
			   that could not have been meaningful anyway. */
			if (cop_id >= ONU_GPE_NUMBER_OF_COP)
				continue;

			cop_debug_disassembly(code_ram[cop_id][pc], opcode,
					      sizeof(opcode));

			ONU_DEBUG_MSG(
					"%s COP:   %1d  TID:  0x%2x",
					cop_str[cop_id],
					cop_id,
					thread_id
					);

			ONU_DEBUG_MSG("%s PC:    %03x      %04x  %s", cop_str[cop_id], pc, code_ram[cop_id][pc & 0xFF], opcode);
			ONU_DEBUG_MSG(
					"%s TABLE: %3d  PREV: %3d   RES1: %1d   OFF:  %1d",
					cop_str[cop_id],
					((data[1] >> ONU_GPE_COP_TABLE_POS) & ONU_GPE_COP_TABLE_MSK),
					((data[0] >> ONU_GPE_COP_DBGPREV_POS) & ONU_GPE_COP_DBGPREV_MSK),
					((data[1] >> ONU_GPE_COP_RESULT_POS) & ONU_GPE_COP_RESULT_MSK),
					((data[1] >> ONU_GPE_COP_DBGOFF_POS) & ONU_GPE_COP_DBGOFF_MSK)
					);

			ONU_DEBUG_MSG(
					"%s INDEX: %3d  NEXT: %3d   RES2: %1d   ERR:  %1d",
					cop_str[cop_id],
					((data[1] >> ONU_GPE_COP_INDEX_POS) & ONU_GPE_COP_INDEX_MSK),
					((data[0] >> ONU_GPE_COP_DBGNEXT_POS) & ONU_GPE_COP_DBGNEXT_MSK),
					((data[0] >> ONU_GPE_COP_DBGRES2_POS) & ONU_GPE_COP_DBGRES2_MSK),
					((data[0] >> ONU_GPE_COP_DBGERR_POS) & ONU_GPE_COP_DBGERR_MSK)
			);

			ONU_DEBUG_MSG("%s DATA:  %08x.%08x.%08x.%08x.%08x.%08x.%08x.%08x",
					cop_str[cop_id],
					data[9], data[8], data[7], data[6], data[5], data[4], data[3], data[2]);

			ONU_DEBUG_MSG("");

			cop_debug_step(1 << cop_id);
		} else if (thread_id == TID_CPU31) {
			/** ASCII print for PE should be placed here if required */
		} else {

			if ((cop_id > 0 && cop_id <= 5) && (cop_id & cop_mask)) {
				table_id = ((data[1] >> ONU_GPE_COP_TABLE_POS) &
						ONU_GPE_COP_TABLE_MSK);
				index = ((data[1] >> ONU_GPE_COP_INDEX_POS) &
						ONU_GPE_COP_INDEX_MSK);

				ONU_DEBUG_MSG(LINK2
					"rec     %08x (cop_id=%d table_id=%d, "
					"index=%d, error=%d, result=%d)",
					   data[1], cop_id, table_id, index,
					   (data[1] >> ONU_GPE_COP_ERR_POS) &
							    ONU_GPE_COP_ERR_MSK,
					   (data[1] >> ONU_GPE_COP_RESULT_POS) &
							ONU_GPE_COP_RESULT_MSK);
				ONU_DEBUG_MSG(LINK2 "rec     %08x ", data[0]);

				/* other words */
				for (i=2; i < msglen; i+=2) {
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+0]);
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+1]);
				}
			} else { /* TBM or other COP */
				for (i=0; i < msglen; i+=2) {
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+0]);
					ONU_DEBUG_MSG(LINK2 "rec     %08x ",
								     data[i+1]);
				}
			}
		}
	}
}
#endif

#ifdef INCLUDE_COP_DEBUG
/*@ #FAITHFUL-999zzzzs8 -- ORACLE cop_debug_trace_print @0x4ef00 (448 B; ONU_COP_LAYER_ORACLE_SPEC section 25).
   Takes the WHOLE 10-word trace record cop_rx_message already pulled from the FIFO. Our old
   cop_debug_receive(temp0, temp1) read the record's last four word pairs itself, straight from
   the FIFO -- a second, count-driven reader on the same link. Field map straight off the
   oracle's `ext' instructions (section 25):
       w0 [6:0] PC . [17:8] NEXT . [27:18] PREV . [30:28] ERR . [31] RES2
       w1 [9:0] INDEX . [11:10] OFF . [15:12] TABLE . [19] RES1 . [26:20] type 0x7e . [31:27] cop_id
       +0x08..+0x24 DATA[0..7]
   Consecutive records with the same PC on the same COP are de-duplicated through a 32-entry
   int16 table initialised to -1 (unnamed .data+0x870; `lh' @0x4ef38, `sh $3(=-1)' @0x4ef5c,
   `sh $17(=pc)' @0x4ef94) and print $LC36 "message skipped" instead. All five prints are level 0. */
void cop_debug_trace_print(const uint32_t *rec)
{
	static int16_t last_pc[32] = { [0 ... 31] = -1 };
	uint32_t pc, cop_id;
	char opcode[256];

	cop_id = (rec[1] >> ONU_GPE_COP_COPID_POS) & ONU_GPE_COP_COPID_MSK;	/*@ @0x4ef28 */
	pc = (rec[0] >> ONU_GPE_COP_DBGPC_POS) & ONU_GPE_COP_DBGPC_MSK;		/*@ @0x4ef3c */

	if (last_pc[cop_id] == (int16_t)pc) {				/*@ @0x4ef40 */
		last_pc[cop_id] = -1;					/*@ @0x4ef5c */
		ONU_DEBUG_MSG("message skipped");			/*@ $LC36 @0x4ef58 */
		return;
	}
	last_pc[cop_id] = (int16_t)pc;					/*@ @0x4ef94 */

	/*@ #FAITHFUL-DEVIATION(cop trace copid bound) -- same guard, same reason as cop_debug_server:
	   code_ram has ONU_GPE_NUMBER_OF_COP rows and cop_id is a 5-bit field from a microcode-written
	   word; the oracle indexes it unbounded. Records with a valid cop_id behave identically. */
	if (cop_id >= ONU_GPE_NUMBER_OF_COP)
		return;

	cop_debug_disassembly(code_ram[cop_id][pc], opcode, sizeof(opcode));

	ONU_DEBUG_MSG("%s PC:    %03x      %04x  %s", cop_str[cop_id], pc,
		      code_ram[cop_id][pc & 0xFF], opcode);
	ONU_DEBUG_MSG("%s TABLE: %3d  PREV: %3d   RES1: %1d   OFF:  %1d",
		      cop_str[cop_id],
		      (rec[1] >> ONU_GPE_COP_TABLE_POS) & ONU_GPE_COP_TABLE_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGPREV_POS) & ONU_GPE_COP_DBGPREV_MSK,
		      (rec[1] >> ONU_GPE_COP_RESULT_POS) & ONU_GPE_COP_RESULT_MSK,
		      (rec[1] >> ONU_GPE_COP_DBGOFF_POS) & ONU_GPE_COP_DBGOFF_MSK);
	ONU_DEBUG_MSG("%s INDEX: %3d  NEXT: %3d   RES2: %1d   ERR:  %1d",
		      cop_str[cop_id],
		      (rec[1] >> ONU_GPE_COP_INDEX_POS) & ONU_GPE_COP_INDEX_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGNEXT_POS) & ONU_GPE_COP_DBGNEXT_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGRES2_POS) & ONU_GPE_COP_DBGRES2_MSK,
		      (rec[0] >> ONU_GPE_COP_DBGERR_POS) & ONU_GPE_COP_DBGERR_MSK);
	ONU_DEBUG_MSG("%s DATA:  %08x.%08x.%08x.%08x.%08x.%08x.%08x.%08x",
		      cop_str[cop_id],
		      rec[9], rec[8], rec[7], rec[6], rec[5], rec[4], rec[3], rec[2]);
	/*@ #FAITHFUL-PORT(473 cop trace blank) — 999zzzzzzzzz879, W586 §13: the fifth level-0 print @0x4f098,
	   $LC33 = "" (the separator line; cop_debug_server prints the same). */
	ONU_DEBUG_MSG("");
}
#endif

#ifdef INCLUDE_COP_DEBUG
void cop_debug_disassembly(uint16_t instr, char *opcode, uint32_t len)
{
	static const char *command_s[] = {
		"read", "clear", "write", "count",
		"searchr", "searchr", "searchr", "searchr",
		"search", "remove", "add", "searchw",
		"settab", "settab", "settab", "settab"
	};

	static const char *cc_s[] = {
		"[0]        ",
		"           ",
		"[!res1]    ",
		"[res1]     ",
		"[!err]     ",
		"[err]      ",
		"[!res1|err]",
		"[res1&err] ",
		"[eq8]      ",
		"[ne8]      ",
		"[lt16]     ",
		"[first]    ",
		"[last]     ",
		"[aged]     ",
		"[!res2]    ",
		"[res2]     "
	};

	static const char *not_s[] = {
		"!",
		""
	};

	static const char *reg_s[] = {
		"%index",
		"%data1"
	};

	static const char *bitop_s[] = {
		"mov", /* clr */
		"mov", /* set */
		"not",
		"mov",
		"and",
		"or",
		"xor",
		"xorn"
	};

	static const unsigned char off_s[] = {
		0,
		64,
		128,
		192
	};

	static const short len_s[] = {
		32,
		64,
		128,
		256
	};

	static const signed char cv_s[] = {
		 0,
		 0,
		 1,
		-1
	};

	/*@ #FAITHFUL-PORT(999zzzzx4), W403 LL-13: 64 entries, as the oracle's table at .rodata 0x1d798..0x1d898
	   (index `ext $3,$16,0x5,0x6` @0x4e8d8). A missing comma after "%res2, %res1" made it 63 until r551. */
	static const char *mov_s[] = {
		"%index, %data1.16",
		"%index, %data1.48",
		"%index, %data1.112",
		"%index, %data1.239",
		"%index, %data1",
		"%index, %next",
		"%index, %prev_src",
		"%index, %aux",

		"%prev, %data1.16",
		"",
		"",
		"",
		"",
		"",
		"",
		"",

		"%data1.16, %index",
		"%data1.16, %index_ptr",
		"or", /* special case is covered */
		"%data1, %data2",
		"",
		"",
		"",
		"",

		"%data2.16, %index",
		"",
		"%data2, %data1",
		"shift", /* special case is covered */
		"",
		"",
		"",
		"",

		"%key_mask, %data1",
		"",
		"",
		"",
		"",
		"",
		"",
		"",

		"",
		"",
		"%key, %data1",
		"",
		"",
		"",
		"",
		"",

		"%res2, %res1",
		"",
		"",
		"",
		"",
		"",
		"",
		"",

		"",
		"",
		"",
		"",
		"",
		"",
		"",
		""
	};

	bool op = true;
	opcode[0] = '\0';

	if (instr == 0x0000) {
		sprintf(opcode, "\t\tnop");
	} else if ((instr & 0xFFF8)== 30720+(4<<3)) {
		sprintf(opcode, "\t\tnow");
	} else if ((instr & 0xFFF8)== 30720+(1<<3)) {
		sprintf(opcode, "\t\ttag");
	} else if ((instr & 0xFFF8)== 30720+(2<<3)) {
		sprintf(opcode, "\t\ttreat");
	} else if ((instr & 0xFFF8) == 0x7240) {
		sprintf(opcode, "\t\tor\t%%data1, %%data2");
	} else if ((instr & 0xFFE0) == 0x7360) {
		sprintf(opcode, "\t\tshift\t%%data2, %d",
			((instr>>3) & 0x3)*32+32);
	} else if ((instr>>13) == 0 && ((instr>>7) & 0xF) != 0) {
		sprintf(opcode, "%s\tgoto\t0x%x", cc_s[(instr >> 7) & 0xF],
			instr & 0x7F);
	} else if ((instr>>13) == 1) {
		sprintf(opcode, "[%sdata1.%d]\tgoto\t0x%x",
				not_s[(instr>>12) & 1],
				(instr>>7) & 0x1f, instr & 0x7F);
	} else if ((instr>>13) == 2) {
		sprintf(opcode, "\t\tmov\t%s, 0x%x", reg_s[(instr>>12) & 1],
			(instr>>3) & 0x1FF);
	} else if (((instr>>11) & 0x1F) == 0xC) {
		sprintf(opcode, "\t\tmov\t%%err, 0x%x", (instr>>3) & 0x7);
	} else if (((instr>>11) & 0x1F) == 0xD) {
		if (((instr>>8) & 0x7) <= 1)
			sprintf(opcode, "\t\t%s\t%%res1, %d",
			bitop_s[(instr>>8) & 0x7], (instr>>8) & 0x1);
		else if (((instr>>8) & 0x7) == 2)
			sprintf(opcode, "\t\t%s\t%%res1",
						bitop_s[(instr>>8) & 0x7]);
		else
			sprintf(opcode, "\t\t%s\t%%res1, %%data1.%d",
			bitop_s[(instr>>8) & 0x7], (instr>>3) & 0x1F);
	} else if (((instr>>11) & 0x1F) == 0xE) {
		sprintf(opcode, "\t\tmov\t%s", mov_s[(instr>>5) & 0x3F]);
	} else if (instr & 0x8000) {
		sprintf(opcode, "\t\t%s\t%d", command_s[(instr>>11) & 0xF],
			(instr>>3) & 0xf);
		switch(((instr>>11) & 0xf)) {
		case 0x1: /* BIT */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d", 1<<((instr>>7) & 0xF));
			break;

		case 0x3: /* CV */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d", cv_s[(instr>>7) & 0x3]);
			break;

		case 0x0:
		case 0x2:
		case 0x4:
		case 0xB: /* OFF, LEN */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d, %d", off_s[(instr>>9) & 0x3],
				len_s[(instr>>7) & 0x3]);
			break;

		case 0xA: /* OV */
			opcode += strlen(opcode);
			sprintf(opcode, ", %d", ((instr>>9) & 0x1));
			break;
		
		case 0xC: /* set table */
		case 0x9: /* remove */
		case 0x8: /* search */
			break;

		default:
			opcode[0] = '\0';
			op = false;
			break;
		}
	}
	else {
		opcode[0] = '\0';
		op = false;
	}

	opcode += strlen(opcode);

	if ((((instr>>14) & 0x3) !=0) || (((instr>>14) & 0x3)==0 &&
		(instr>>7) & 0xF) == 0) {

		if ((instr & 0x7) != 0 && op==true) {
			sprintf(opcode, " || ");
			opcode += strlen(opcode);
		} else if (strlen(opcode) == 0) {
			sprintf(opcode, "\t\t");
			opcode += strlen(opcode);
		}

		switch (instr & 0x7) {
		case 1:
			sprintf(opcode, "return");
			break;
		case 4:
			sprintf(opcode, "return  32");
			break;
		case 5:
			sprintf(opcode, "return  64");
			break;
		case 6:
			sprintf(opcode, "return  128");
			break;
		case 7:
			sprintf(opcode, "return  256");
			break;
		default:
			/*sprintf(opcode, "");*/
			opcode[0] = '\0';
			break;
		}
	}
}
#endif

/** The cop_message function is used to handle the communication
 *  between software and COP hardware.
 *  A communication consists of command and response.
 *  A command is send to COP and its success is checked.
 *  The response is checked also, error codes are delivered
 *  to upper driver layers.
 */
enum cop_errorcode cop_message(struct cop_message *message)
{
	enum cop_errorcode errorcode;
	uint32_t header;
	unsigned long flags = 0;

	/* 1) send LINK C1 command request */

	/* check for unaligned send commands, only 64bits allowed */

	if (message->request_length & 0x1)
		return COP_STATUS_ERR;

	/*@ #FAITHFUL-999zzzzi1 (task #310): the ORACLE's ONE softirq-masked region.
	   cop_message @0x4f28c passes $5 = 4 to BOTH primitives -- `addiu $5,$zero,0x4'
	   @0x4f2bc before the get @0x4f2c4, and @0x4f338 before the release @0x4f33c --
	   and mode 4 is the only value that reaches `jal local_bh_disable' @0x4cca0 /
	   `jal local_bh_enable' @0x4cd90. Every other one of the oracle's 201 spin sites
	   passes mode 1, which acquires nothing at all. */
	onu_spin_lock_get(&cop_lock, ONU_LOCK_MODE_BH, &flags);
	errorcode = cop_message_send(message);
	if (errorcode != COP_STATUS_OK) {
		ONU_DEBUG_ERR(LINK2 "send failed, return is %i", errorcode);
		goto COP_MESSAGE_ERROR;
	}

	/* 2) receive LINK C1 command response */

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.1, W344 §6.1): the ours-only odd-response_length test that
	   stood here is gone -- the oracle's only length test is the `tx_len & 1' above, before the
	   lock (W337 §1). And response_length is no longer an input to this function at all: each
	   verb keeps its expected length in a local and zeroes the message, so this byte arrives 0
	   and only a successful cop_message_receive writes it. */
	errorcode = cop_message_receive(message);
	if (errorcode != COP_STATUS_OK) {
		ONU_DEBUG_ERR(LINK2 "receive failed, return is %i", errorcode);
		goto COP_MESSAGE_ERROR;
	}

	/*@ #FAITHFUL-999zzzzhw -> 999zzzzs8 -> #FAITHFUL-999zzzzu7 (W348 §5.3/§5.4 R, W337 §1/§2.2):
	   NO LENGTH CHECK HERE. The oracle's cop_message compares no length. cop_message_receive
	   writes the frame's ACTUAL length into response_length (`sb' @0x4f15c/@0x4f16c) and each
	   of the eight callers -- the write engine anon@0x4f360 and
	   cop_read/add/delete/search/searchr/searchw/exec -- does `lbu $7,0x11($sp)' + `beq' as the
	   FIRST instruction after the jal, whatever this function returned, then prints $LC40 and
	   returns the POSITIVE 0x200 with nothing written back. Ours does it there now too. What
	   the centralised check (999zzzzhw/s8) got wrong: a send or receive failure left the verb
	   returning 0x10/0x20 and still copying the reply back, where stock reads rx_len 0 and
	   returns 0x200 + an "N/0" print; a mismatch still wrote data/index back; and tse_link32
	   (the tse_* microcode-load path, which never reads rx_len in the oracle) was checked.
	   999zzzzs8's property is untouched: the receive above consumes the whole frame, so every
	   verb compares against a FIFO that is already clean -- the 2026-09-15 fibre log is what
	   happens when it is not (see cop_rx_message). */
	header = message->command[0];

	/* get result and error bit field */
	errorcode = ((header & (LINKC2_RES_MASK | LINKC2_ERR_MASK)) >>
		     LINKC2_ERR_OFFSET);

	/* if there is an error, result bit is irrelevant,
	   just the error counts */
	if ((errorcode & 0x7) != 0)
		errorcode = errorcode & 0x7;

COP_MESSAGE_ERROR:
	/*@ #FAITHFUL-999zzzzi1 (task #310): the ORACLE's ONE softirq-masked region.
	   cop_message @0x4f28c passes $5 = 4 to BOTH primitives -- `addiu $5,$zero,0x4'
	   @0x4f2bc before the get @0x4f2c4, and @0x4f338 before the release @0x4f33c --
	   and mode 4 is the only value that reaches `jal local_bh_disable' @0x4cca0 /
	   `jal local_bh_enable' @0x4cd90. Every other one of the oracle's 201 spin sites
	   passes mode 1, which acquires nothing at all. */
	onu_spin_lock_release(&cop_lock, ONU_LOCK_MODE_BH, flags);

	return errorcode;
}

/* ========================================================================
 * Level 2 - Data Link
 * ======================================================================== */

/*@ #FAITHFUL-999zzzw9: cop_write_masked — ORACLE mod_onu.ko `cop_write_masked` @0x4f61c (8 B) and
   its twin `cop_write` @0x4f614 (8 B).  Decode: a4_specs/W125 §Q3.1 / §3.1, code W133 §1.2.
   THE TWO 8-BYTE SYMBOLS ARE ONE BODY WITH TWO ENTRY POINTS: each is a bare `j 0x4f360` into the
   shared 376-byte write engine (both encode 0x08013cd8), and the ONLY difference is the DELAY SLOT
   — `cop_write`'s is `addiu $5,$zero,-0x1`, hardwiring mask 0xFFFFFFFF, while `cop_write_masked`'s
   is a `nop` so the caller's own $5 survives as the mask.  ⇒ one body plus a one-line wrapper; the
   split IS the oracle's structure, so do NOT duplicate the body.
   ⚠ THE MASK ONLY REACHES THE WIRE ON THE MULTI-WORD (FORMAT2) ARM, on BOTH sides: the engine's
   `nwords == 1` and `type == 4` paths jump OVER the mask store and set msg+0x34 = 1 instead, so a
   mask passed for a 32-bit or HASH table is a silent no-op in stock too.  Our single-word arm
   already writes command[1] = 0 and selects FORMAT1 — the same thing.  Not a bug to "fix".
   ⛔⛔ THE HARDWARE SEMANTICS OF THE MASK ARE UNRESOLVED AND MUST STAY THAT WAY.  W125 refutes five
   of six lane-granularity hypotheses and states plainly that the survivor (per-BYTE write enable)
   rests on ONE observation of ONE value and is an INFERENCE, not a decode.  `0x200` is the ONLY
   non-0xFFFFFFFF mask in all of mod_onu.ko — the engine has EIGHT entry points and $5 == -1 at
   every other one.  ⇒ COPY THE LITERAL AT THE ONE CALL SITE.  Do not author a new masked write and
   do not synthesise a mask from a field offset. */
enum cop_errorcode cop_table_entry_write(struct gpe_table_entry *entry,
					 uint32_t command)
{
	/*@ ORACLE `cop_write` @0x4f614: its delay slot supplies mask = 0xFFFFFFFF. */
	return cop_table_entry_write_masked(entry, command, 0xFFFFFFFF);
}

/*@ The cop_table_entry_write_masked function is the shared body (ORACLE anon@0x4f360).
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_write_masked(struct gpe_table_entry *entry,
						uint32_t command,
						uint32_t mask)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint16_t wordsize;
	uint32_t *srcdatapnt;
	uint32_t tabletype;
	uint32_t expected;

	/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): ORACLE anon@0x4f360 clears the whole message first (14
	   `sw $zero', COP spec §9), so no payload word an arm leaves unset reaches the wire, and
	   the received-length byte starts at 0 for the compare after cop_message. */
	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;

	/*@ configuration
	   #FAITHFUL-999zzzzw2 (W383 §1.4): 7.5.1's write engine anon@0x4f360 has no command input and
	   takes the word size from the row for EVERY write (`lw 0xc(row)' @0x4f3ec, `srl 5' @0x4f484).
	   Rows 48/56 (cops 6/7, gpe_cop_debug_set) are width 0 -> a length-2 FORMAT2 message whose
	   data word is the mask; see cop_message_send.
	   #FAITHFUL-PORT(#402): it takes no OPCODE either -- see the command word below. `command' is
	   read by nothing in this function, so a TABLE0W and a WRITE caller send the same message. */
	(void)command;
	wordsize = cop_table_size_get(entry->instance, entry->id);

	if (tabletype == ONU_GPE_COP_HASH)
		wordsize = 1;

	/* data */
	if (wordsize == 1) { /* optimization for 32 bit values */
		message.request_length = LINKC1_HEADER_SIZE + 1;
		message.command[1]     = 0;
		message.format         = COP_FRM_FORMAT1;
	} else {
		message.request_length = cop_round_up(LINKC1_HEADER_SIZE +
						  wordsize);
		message.command[1]     = mask;
		message.format	       = COP_FRM_FORMAT2;
	}


	if (tabletype == ONU_GPE_COP_HASH)
		srcdatapnt = (uint32_t *)&(entry->hashdata);
	else
		srcdatapnt = (uint32_t *)&(entry->data);

	memcpy(&message.data[0], srcdatapnt, wordsize*4);

	/* command */
	/*@ #FAITHFUL-PORT(#402) (W434 §1-§3): ORACLE anon@0x4f360 ORs the CONSTANT `lui $3,0x7f2' @0x4f420
	   -- opcode 2 -- into every command word and expects 2 (`addiu $3,$zero,0x2' @0x4f44c), so the
	   opcode sent and the reply length expected come from the same place. Ours shifted the caller's
	   `command' in, and the 4.5.0 intcmd EXEC arm (r518..r533) passed LINKC1_EXEC through here: on
	   flat id 10 the [15:12] = table id 2 started COP 1 at PC 2, inside IF_FWD_FORWARD, whose every
	   path ends `return 64' in tse1.bin -- a 4-word reply against this constant 2, i.e. the fibre
	   `[LNK2] expected vs. received resp len 2/4'. 999zzzzu6 removed that caller; this removes the
	   door: an EXEC goes out only through cop_table_entry_exec, with its label's PC and tag. */
	/*@ #FAITHFUL-DEVIATION(cop row bound) -- W639, DEVIATIONS A70. LINKC1 is COPID[31:27] TID[26:20]
	   CMD[19:16] TABLE[15:12] OFF[11:10] (NIL bit 11) INDEX[9:0]. 7.5.1 ORs the caller's 32-bit index in
	   UNMASKED here (anon@0x4f360: `lwl/lwr 0x8/0xb' @0x4f41c/0x4f428, `or' @0x4f434) and in all six of its
	   siblings; only cop_add masks (`andi 0x3ff' @0x4fff0). Nothing upstream bounds it -- the dispatchers
	   anon@0x33024 / anon@0x309d4 bound only the cop and table ids -- so an ioctl index >= 0x400 rewrites
	   OFF/NIL/TABLE, >= 0x10000 the opcode, >= 0x8000000 the target COP. Every row of every COP table is
	   < 0x400 (the largest cop_tbl_cfg size is 1024), so we refuse an index the field cannot hold, before
	   anything is sent, with this layer's range literal -5 (cop_exec's cop-id bound, oracle @0x50ce8),
	   which the dispatchers map to -3995. In-range behaviour is byte-identical. Same bound, same code, in
	   read / delete / search / searchr / searchw / exec. ⛔ Do NOT remove it to "match stock". */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_WRITE    << LINKC1_CMD_OFFSET;
	command |= entry->index    << LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0             << LINKC1_OFF_OFFSET;
	command |= entry->id       << LINKC1_TABLE_OFFSET;
	command |= TID_CPU33       << LINKC1_TID_OFFSET;
	command |= entry->instance << LINKC1_COPID_OFFSET;
	message.command[0] = command; /* high word */

	expected = LINKC2_HEADER_SIZE;		/*@ `addiu $3,$zero,0x2' @0x4f44c, all three arms */

	/* communication */
	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE anon@0x4f360 `lbu' @0x4f448 +
	   `beq $7,$3' @0x4f450, 0x200 @0x4f46c. The compare is the VERB's, on the RECEIVED length,
	   whatever cop_message returned; a mismatch -- a send or receive failure reads the 0 that
	   Z1 left -- prints $LC40 and returns 0x200 with nothing written back. See cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


/*@ The cop_table_entry_read function is used to read any COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_read(struct gpe_table_entry *entry,
					uint32_t command)
{
	/* 0:32, 1:64, 2:128, 3:256 */
	/*@ #FAITHFUL-999zzzzv0 (W360 §D): `signed' -- the oracle loads this with `lb' (@0x4f6e4 in
	   cop_read, @0x50708 in cop_searchr), so [0] is -1; kbuild's -funsigned-char had made ours
	   `lbu' (255). */
	static const signed char wordsize_to_len[] = { -1, 0, 1, 2,  2, 3, 3, 3,  3};
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint16_t wordsize;
	uint32_t expected;

	/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): ORACLE cop_read clears the whole message first (11
	   `sw $zero' + 3 values, COP spec §12), so no payload word an arm leaves unset reaches the
	   wire, and the received-length byte starts at 0 for the compare after cop_message. */
	memset(&message, 0, sizeof(message));

	/* configuration */
	if (command == ONU_GPE_COP_TABLE0R) {
		/*@ #FAITHFUL-999zzzzv0 (W360 §C): ORACLE cop_read takes the word size from the row,
		   cop_tbl_cfg[cop*8 + 0].entry_width >> 5 (`lw $18,0xc($4)' @0x4f674, `srl' @0x4f760);
		   cop_table0_read only zeroes the table id. Ours forced 1. Equal for cops 0..5 (rows
		   0/8/16/24/32/40 are 32 bits wide); rows 48/56 (cops 6/7) are 0 bits, so 0 words.
		   #FAITHFUL-DEVIATION(cop table0 row bound): FIO_GPE_COP_TABLE0_READ hands the
		   USER's instance to cop_table0_read, so the row is read only inside the 64-row
		   table; outside it the previous value 1 stands (there is no oracle reject code to
		   return: cop_table0_read returns 0 on every path). In-table behaviour is the oracle's. */
		if (entry->instance < COP_TABLE_CFG_SIZE / 8 && entry->id < 8)
			wordsize = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width >> 5;
		else
			wordsize = 1;
		/*@ #FAITHFUL-PORT(#402): no opcode is chosen here -- see the command word below. */
	} else {
		wordsize = cop_table_size_get(entry->instance, entry->id);

		if (cop_tbl_cfg[entry->instance*8 + entry->id].type ==
							ONU_GPE_COP_HASH)
			wordsize = 1;
	}

	/* data */
	message.format = COP_FRM_FORMAT1;
	if (wordsize == 1) /* optimization for 32 bit values */
		expected = LINKC2_HEADER_SIZE;
	else		/*@ `(n0 + 3) & 0xfffe' @0x4f6b4/@0x4f6b8 */
		expected = cop_round_up(LINKC2_HEADER_SIZE +
			wordsize);

	message.request_length = LINKC1_HEADER_SIZE + 1;

	/* command */
	/*@ #FAITHFUL-PORT(#402) (W434 §3): ORACLE cop_read ORs the CONSTANT `lui $6,0x7f0' @0x4f6d8 --
	   opcode 0 -- and takes one argument (the descriptor); its expected length is the read's own
	   `(n0 + 3) & 0xfffe'. `command' selects only the TABLE0R row sizing above, never the opcode,
	   so no caller can send another verb against a read-sized expectation (the #402 class). */
	/*@ #FAITHFUL-DEVIATION(cop row bound) -- W639, DEVIATIONS A70: 7.5.1 ORs the index in unmasked
	   (cop_read `or' @0x4f6e0); refuse what the 10-bit INDEX field cannot hold, -5 as in cop_table_entry_write_masked. */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_READ 		<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;
	message.data[0] = (uint32_t)wordsize_to_len[wordsize] << LINKC1_LEN_OFFSET;

	/* communication */
	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE cop_read `lbu' @0x4f710 +
	   `beq $7,$17' @0x4f714, 0x200 @0x4f734. The compare is the VERB's, on the RECEIVED length,
	   whatever cop_message returned; a mismatch -- a send or receive failure reads the 0 that
	   Z1 left -- prints $LC40 and returns 0x200 with nothing written back. See cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/* data	*/
	memcpy(&(entry->data.message.data[0]), &message.data[0], wordsize*4);

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


/* The cop_table_entry_add function is used to add any COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_add(	struct gpe_table_entry *entry,
					const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, expected;
	uint32_t key_words, start, datawords, wordsize, tabletype;
	uint32_t *srcdatapnt;

	/*@ #FAITHFUL-999zzzzu7 (W355 -- all 904 bytes of cop_add @0x4ff24, arm by arm; COP spec §19;
	   W348 §3/§4; W353 D1/D2). ⚠ W355 SUPERSEDES W348 §3.7: the HASH arms and E' are settled
	   from the binary. Z1: 11 `sw $zero' @0x4ff94..0x4ffbc + msg+0x30 @0x4ffc8 -- every word
	   the arms below leave unset is 0 on the wire (the FID hash add, id 2, used to send a stack
	   word as W[2]). */
	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			tabletype,
			cop_tbl_cfg[entry->instance*8 + entry->id].entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len + 16) / 32; /*@ bits -> words, `addiu 0x10' + `srl 5' @0x4ff90/@0x4ffcc */

	message.format = COP_FRM_FORMAT1;

	/*@ command -- #FAITHFUL-999zzzzu7 (W355 §2.1, W348 §3.6 A1, W353 D1): `bnez' on desc+0x0c
	   @0x4ffd0 selects one of two command words, and there is NO chip-version test anywhere in
	   the span (its complete reloc set is cop_tbl_cfg, $LC49, $LC40, memcpy x2, onu_debug_print
	   x2, cop_message). NIL (entry->nil != 0): 0x07fa0800 | tid<<12 | cid<<27 @0x50220..0x50238
	   -- the index is NOT read; the COP picks the row and reports it in the reply. Otherwise
	   (index & 0x3ff) @0x4fff0, the only verb in the cluster that masks. NIL used to be a bool
	   argument (the plain intcmd ADD passed a literal 0) that was ORed on top of an unmasked
	   index under is_falcon_chip_a2x(). */
	command  = LINKC1_ADD    	<< LINKC1_CMD_OFFSET;
	if (entry->nil)
		command |= 1u		<< LINKC1_NIL_OFFSET;
	else
		command |= (entry->index & LINKC1_INDEX_MSK) << LINKC1_INDEX_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/*@ key -- W355 §2.2: memcpy(&W[0], d+0x10, kw*4) @0x50014, then the key-tail fix-up */
	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	if ((key_len & ~0x80u) == 16) {		/*@ klen 16/144: `addiu $fp,$zero,-0x81' + `and' @0x50018 */
		start = key_words;
		message.data[key_words-1] &= 0xffff;	/*@ the low half, `lhu' @0x5003c */
	} else if (key_len == 96) {		/*@ nothing stored, S = kw+1 @0x50054 */
		start = key_words+1;
	} else {				/*@ the W[kw] zero pad @0x50074, S = kw+1 */
		start = key_words+1;
		message.data[key_words] = 0;
	}

	/*@ data -- W355 §2.3/§2.5, the oracle's arms. dw = cfg.entry_width >> 5 (`srl $6,$6,5' @0x5008c);
	   cop_add reads no klen from the row -- the key size is the caller's argument. */
	datawords = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width >> 5;

	if (tabletype == ONU_GPE_COP_HASH) {
		/*@ arms A/B: ONE data word, from d+0x30 = hashdata[0] (`addiu $5,$16,0x30' @0x50138/@0x50204) */
		srcdatapnt = &(entry->hashdata.message.data[0]);
		wordsize = 1;
		if (key_len == 128) {
			/*@ arm A @0x501f8: tx = (kw+5) & ~1 and the data at W[kw+1], after the W[kw] pad
			   (id 26: d0..d3, 0, d8, 0 -- tx 8; ours sent tx 6 with the data at W[kw]) */
			message.request_length = (key_words + 5) & ~1u;
		} else {
			/*@ arm B @0x5011c: tx = (kw+3) & ~1; `movz' @0x5013c moves the data to W[kw] ONLY for
			   klen 32 (id 2). ⚠ For klen 64 (id 9) the data stays at W[kw+1] = W[3] with tx 4, i.e.
			   the hash data word is NOT TRANSMITTED -- that is the oracle's own behaviour (W355 §3,
			   §5 arm B: W348's "implausible" is refuted), so it is reproduced, not fixed. */
			message.request_length = (key_words + 3) & ~1u;
			if (key_len == 32)
				start = key_words;
		}
	} else {
		wordsize = datawords - key_words;
		if (wordsize != 0) {
			/*@ arms C = D @0x5011c/@0x50214: tx = (dw+2) & ~1, dw-kw words from d+0x10+4kw.
			   ⚠ unsigned like the oracle's `n' -- the id-42 hazard (W355 §3) is unchanged and
			   unreached: the LIST helper rejects 42 before any COP traffic. */
			message.request_length = (datawords + 2) & ~1u;
		} else if (key_len == 32 &&
			   (tabletype == ONU_GPE_COP_LLIST ||
			    tabletype == ONU_GPE_COP_LIST)) {
			/*@ arm E, errata no2 @0x500c8: level-0 print, W[2] = 0, tx 4, S = 1 and kw := 0
			   (@0x50100), so the shared source below is d+0x10 -- the key word again. Dead for the
			   shipped table (no LIST/LLIST row has ewid == klen == 32). Unconditional in the oracle;
			   ONU_COP_BUGFIX, which used to wrap it, is always defined (drv_onu_ll_cop.h). */
			ONU_DEBUG_MSG(COP "using bugfix for errata no2");
			message.data[2] = 0;
			message.request_length = 4;
			wordsize = 1;
			start = 1;
			key_words = 0;
		} else if (key_len == 16) {
			/*@ arm E' @0x501e8 -> 0x50104: W[2] = 0, tx 4, S = 1 and kw := 1 (delay slot 0x50118), so
			   the source is d+0x14 = data[1] (ids 3, 18, 36, 44; W355 §5 answers W348 §3.7 and
			   agrees with W353 D2). Ours was a copy of arm E here and read data[0]. */
			message.data[2] = 0;
			message.request_length = 4;
			wordsize = 1;
			start = 1;
			key_words = 1;
		} else {
			/*@ arm F @0x50248/@0x50250: tx = (kw+2) & ~1, no data word */
			message.request_length = (key_words + 2) & ~1u;
		}
		/*@ the shared source @0x50148: d + 0x10 + 4*kw, with kw as arms E / E' left it */
		srcdatapnt = &(entry->data.message.data[key_words]);
	}

	if (wordsize != 0)			/*@ `beqz $6' @0x50154 skips the copy */
		memcpy(&message.data[start], srcdatapnt, wordsize*4);

	if ((key_len & ~0x80u) == 16)		/*@ post-copy mask @0x50178..0x50194 */
		message.data[start] &= 0xffff0000;

	/*@ #FAITHFUL-AUDIT E-no5: the GPONC-76 / errata-no5 a1x arm stays deleted -- the oracle has no
	   chip test in this function at all (W355 §2.1). */

	expected = LINKC2_HEADER_SIZE;		/*@ `addiu $3,$zero,0x2' @0x501a4 */
	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE cop_add `lbu' @0x501a0 +
	   `beq $7,$3(=2)' @0x501a8, 0x200 @0x501c4. The compare is the VERB's, on the RECEIVED
	   length, whatever cop_message returned; a mismatch -- a send or receive failure reads the
	   0 that Z1 left -- prints $LC40 and returns 0x200 with nothing written back. See
	   cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/*@ #FAITHFUL-999zzzzu7 (W355 §4.1, W348 §3.6 A2): on rx_len == 2 ONLY, the reply index ->
	   desc+0x08 (`andi 0x3ff' @0x501cc) and reply bit 11 -> desc+0x0c (`ext $3,$3,0xb,0x1'
	   @0x501d8), with no chip test. No data word of the reply is copied back. Ours parked bit
	   11 in entry->result (+0x50) under is_falcon_chip_a2x() and wrote both even after a length
	   mismatch. */
	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;
	entry->nil = (message.command[0] >> LINKC1_NIL_OFFSET ) &
			LINKC1_NIL_MSK;

	return errorcode;
}


/* The cop_table_entry_delete function is used to delete any COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_delete(struct gpe_table_entry *entry,
					  const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, key_words, entry_width, bugfilling = 0;
	uint32_t expected;

	/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): ORACLE cop_delete clears the whole message first (12
	   words + msg+0x34 from @0x5034c, COP spec §15/16), so no payload word an arm leaves unset
	   reaches the wire, and the received-length byte starts at 0 for the compare after
	   cop_message. */
	memset(&message, 0, sizeof(message));

	entry_width = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			cop_tbl_cfg[entry->instance*8 + entry->id].type,
			entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	/* command */
	/*@ #FAITHFUL-DEVIATION(cop row bound) -- W639, DEVIATIONS A70: 7.5.1 ORs the index in unmasked
	   (cop_delete `or' @0x50304); refuse what the 10-bit INDEX field cannot hold, -5 as in cop_table_entry_write_masked. */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_REMOVE 	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144)
		message.data[key_words-1] &= 0xffff;
	else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		 key_len == 128 || key_len == 160)
		message.data[key_words] = 0;

#ifdef ONU_COP_BUGFIX
	if ( entry_width == 32 &&
		 key_len == 32 &&
		(cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LLIST ||
		 cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LIST) ) { /* bugfix for errata no2 */
		message.data[1] = message.data[0];
		message.data[2] = 0;
		bugfilling = 2;

		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

#endif

	message.request_length  = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					   bugfilling);
	expected = LINKC2_HEADER_SIZE;		/*@ `addiu $3,$zero,0x2' @0x50430 */

	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE cop_delete `lbu' @0x5042c +
	   `beq $7,$3(=2)' @0x50434, 0x200 @0x50450. The compare is the VERB's, on the RECEIVED
	   length, whatever cop_message returned; a mismatch -- a send or receive failure reads the
	   0 that Z1 left -- prints $LC40 and returns 0x200 with nothing written back. See
	   cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/*@ #FAITHFUL-999zzzzu7 (W355 §4.3, W324 §4.1, W348 §3.6 A2): rx_len == 2 only -- reply &
	   0x3ff -> desc+0x08 @0x50458..0x50460 and reply bit 11 -> desc+0x0c @0x50464..0x5046c, no
	   chip test. The LIST helper reads the new NIL bit from there (word3), not from ->result. */
	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;
	entry->nil = (message.command[0] >> LINKC1_NIL_OFFSET ) &
			LINKC1_NIL_MSK;

	return errorcode;
}


/* The cop_table_entry_search function is used to search for a COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_search(struct gpe_table_entry *entry,
					  const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, key_words, entry_width, bugfilling = 0;
	uint32_t expected;

	/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): ORACLE cop_search clears the whole message first (12
	   words + msg+0x34 from @0x50538, COP spec §15/16), so no payload word an arm leaves unset
	   reaches the wire, and the received-length byte starts at 0 for the compare after
	   cop_message. */
	memset(&message, 0, sizeof(message));

	entry_width = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			cop_tbl_cfg[entry->instance*8 + entry->id].type,
			entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	/* command */
	/*@ #FAITHFUL-DEVIATION(cop row bound) -- W639, DEVIATIONS A70: 7.5.1 ORs the index in unmasked
	   (cop_search `or' @0x504f0); refuse what the 10-bit INDEX field cannot hold, -5 as in cop_table_entry_write_masked. */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_SEARCH 	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144)
		message.data[key_words-1] &= 0xffff;
	else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		 key_len == 128 || key_len == 160 )
		message.data[key_words] = 0;

#ifdef ONU_COP_BUGFIX
	if (entry_width == 32 &&
		key_len == 32 &&
		(cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LLIST ||
		 cop_tbl_cfg[entry->instance*8 + entry->id].type ==
			ONU_GPE_COP_LIST) ) { /* bugfix for errata no2 */
		message.data[1] = message.data[0];
		message.data[2] = 0;
		bugfilling = 2;

		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

#endif

	message.request_length  = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					   bugfilling);
	expected = LINKC2_HEADER_SIZE;		/*@ `addiu $3,$zero,0x2' @0x5061c */

	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE cop_search `lbu' @0x50618 +
	   `beq $7,$3(=2)' @0x50620, 0x200 @0x5063c. The compare is the VERB's, on the RECEIVED
	   length, whatever cop_message returned; a mismatch -- a send or receive failure reads the
	   0 that Z1 left -- prints $LC40 and returns 0x200 with nothing written back. See
	   cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/*@ W355 §4.4: rx_len == 2 writes ONLY the index (@0x50644..0x5064c); desc+0x0c is not stored. */
	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


/* The cop_table_entry_searchr function is used to search read
 * for a COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_searchr(struct gpe_table_entry *entry,
					   const uint32_t key_len)
{
	/* 0:32, 1:64, 2:128, 3:256 */
	/*@ #FAITHFUL-999zzzzv0 (W360 §D): `signed' -- the oracle loads this with `lb' (@0x4f6e4 in
	   cop_read, @0x50708 in cop_searchr), so [0] is -1; kbuild's -funsigned-char had made ours
	   `lbu' (255). */
	static const signed char wordsize_to_len[] = { -1, 0, 1, 2,  2, 3, 3, 3,  3};
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, wordsize, key_words, tabletype, bugfilling = 0;
	uint32_t expected;

	/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): ORACLE cop_searchr clears the whole message first (12
	   words, W348 §4), so no payload word an arm leaves unset reaches the wire, and the
	   received-length byte starts at 0 for the compare after cop_message. */
	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			tabletype,
			cop_tbl_cfg[entry->instance*8 + entry->id].entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */
	wordsize = cop_table_size_get(entry->instance, entry->id);

	if (tabletype == ONU_GPE_COP_HASH)
		wordsize = key_words;

	message.format = COP_FRM_FORMAT1;

	/* command */
	/*@ #FAITHFUL-DEVIATION(cop row bound) -- W639, DEVIATIONS A70: 7.5.1 ORs the index in unmasked
	   (cop_searchr `or' @0x50710); refuse what the 10-bit INDEX field cannot hold, -5 as in cop_table_entry_write_masked. */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = ((LINKC1_SEARCHR << 2 ) +
		    wordsize_to_len[wordsize]) << LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	/* offset field is don't care */
	command |= 0x0 			<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144)
		message.data[key_words-1] &= 0xffff;
	else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		   key_len == 128 || key_len == 160 )
		message.data[key_words] = 0;

#ifdef ONU_COP_BUGFIX
	if (wordsize == 1 &&
		 key_len == 32 &&
		(tabletype == ONU_GPE_COP_LLIST ||
		 tabletype == ONU_GPE_COP_LIST) ) { /* bugfix for errata no2 */
		message.data[1] = message.data[0];
		message.data[2] = 0;
		bugfilling = 2;

		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

#endif

	message.request_length  = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					   bugfilling);
	if (wordsize <= 1)
		expected = LINKC2_HEADER_SIZE;
	else		/*@ `(resp_words + 3) & 0xfe' @0x50828/@0x5082c */
		expected = cop_round_up(LINKC2_HEADER_SIZE +
						   wordsize);

	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE cop_searchr `lbu' @0x50838 +
	   `beq $7,$18' @0x5083c, 0x200 @0x5085c. The compare is the VERB's, on the RECEIVED length,
	   whatever cop_message returned; a mismatch -- a send or receive failure reads the 0 that
	   Z1 left -- prints $LC40 and returns 0x200 with nothing written back. See cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/* data	*/
	memcpy(&(entry->data.message.data[0]), &message.data[0], wordsize*4);

	if (message.response_length > LINKC2_HEADER_SIZE)
		timestamp_now = (message.command[1] >>
					LINKC2_TIMESTAMP_OFFSET) &
						LINKC2_TIMESTAMP_MASK;

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET) &
						LINKC1_INDEX_MSK;

	return errorcode;
}


/* The cop_table_entry_searchw function is used to search write
 * for a COP table entry.
 * Upper driver layers should handle the access to this function.
 * Direct use is only meant for debugging.
 */
enum cop_errorcode cop_table_entry_searchw(struct gpe_table_entry *entry,
					   const uint32_t key_len)
{
	enum cop_errorcode errorcode;
	struct cop_message message;
	uint32_t command, key_words, start, wordsize, offset, entry_width,
		 key_align, filling = 0;
	uint32_t expected;

	/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): ORACLE cop_searchw clears the whole message first (W348
	   §4), so no payload word an arm leaves unset reaches the wire, and the received-length
	   byte starts at 0 for the compare after cop_message. */
	memset(&message, 0, sizeof(message));

	entry_width = cop_tbl_cfg[entry->instance*8 + entry->id].entry_width;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i",
			cop_tbl_cfg[entry->instance*8 + entry->id].type,
			entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	if ((entry_width == 256 && (key_len == 128 || key_len == 160)) ||
	    (entry_width == 32  && (key_len == 128 || key_len == 160)) )
		/* consider HASH cases as well */
		offset = 2;
	else
		offset = 0;

	/* command */
	/*@ #FAITHFUL-DEVIATION(cop row bound) -- W639, DEVIATIONS A70: 7.5.1 ORs the index in unmasked
	   (cop_searchw `or' @0x509f0 and @0x50c20); refuse what the 10-bit INDEX field cannot hold, -5 as in cop_table_entry_write_masked. */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	command  = LINKC1_SEARCHW  	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	command |= offset 		<< LINKC1_OFF_OFFSET;
	command |= entry->id 		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	memcpy(&message.data[0], &(entry->data.message.data[0]),
		key_words * 4);

	/* optional masking of incomplete key words */
	key_align = 0;
	if (key_len == 16 ) {
		start = key_words + 1;
		message.data[key_words-1] &= 0xffff;
		message.data[2] = 0;
		filling = 1;
	} else if (key_len == 0) {
		start = key_words + 1;
	} else if (key_len == 32) {
		start = key_words;
	} else if (key_len == 64 || key_len == 128) {
		start = key_words + 1;
		message.data[key_words] = 0;
	} else if (key_len == 160) {
		start = key_words + 1;
		message.data[key_words] = message.data[key_words-1];
		key_align = 1;
	} else {
		start = key_words + 1;
	}

	/* data */
	wordsize = cop_table_size_get(entry->instance, entry->id);

#ifdef ONU_COP_BUGFIX
	if (wordsize == 1 && key_len == 32) { /* bugfix for errata no2 */
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

	/*@ #FAITHFUL-AUDIT E-no5: GPONC-76 / errata-no5 a1x bugfix DELETED — dead on a2x; oracle
	   has zero "GPONC-76" (removed). Completes task #39. (this block also set start=1) */
#endif

	/* this case needs special treatment for 64bit alignment,
	   but it is NOT the same as the bugfix above,
	   therefore coded separately */
	if (wordsize == 1 && key_len == 16) {
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
	}

	/* this is true for all commands using an offset */
	message.request_length = cop_round_up(
					LINKC1_HEADER_SIZE +
					wordsize +
						((key_words + wordsize) > 8 ?
						      0 : key_words + filling));

	expected = LINKC2_HEADER_SIZE;		/*@ `addiu $3,$zero,0x2' @0x50ba8 */


	memcpy(	&message.data[start], &(entry->data.message.data[0+2 *
		offset + key_align]),
		(wordsize-2*offset-key_align)*4);

	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE cop_searchw `lbu' @0x50ba4 +
	   `beq $7,$3(=2)' @0x50bac, 0x200 @0x50bc8. The compare is the VERB's, on the RECEIVED
	   length, whatever cop_message returned; a mismatch -- a send or receive failure reads the
	   0 that Z1 left -- prints $LC40 and returns 0x200 with nothing written back. See
	   cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}

enum cop_errorcode cop_table_entry_exec(struct gpe_table_entry *entry,
					const uint32_t key_len,
					const uint32_t instruction_id)
{
	enum cop_errorcode errorcode = COP_STATUS_SUCCESS;
	struct cop_message message;
	uint32_t command;
	uint32_t expected;
	uint32_t key_words, start, wordsize, tabletype, filling = 0;

	/*@ #FAITHFUL-999zzzx1 — a RESTORATION, not a new bound (W118 §3.3 / W133 §4.3(3)): the
	   oracle's cop_exec bounds the COP id as its FIRST act. Without it, ids 48..63 reach the
	   mailbox with cop 6 or 7 instead of failing; with it they return -3995 through
	   cop_to_onu_errorcode, which is what stock returns.
	   ⚠ `enum cop_errorcode` has only non-negative enumerators, so GCC gives it an UNSIGNED
	   underlying type. The -5 survives anyway because cop_to_onu_errorcode casts:
	   `-4000 - (int)st` with st == 0xFFFFFFFB yields -3995, and (st & ~COP_STATUS_SUCCESS) != 0
	   so it is never mistaken for success. Adding a signed enumerator instead would force a
	   signed underlying type tree-wide — a much wider blast radius for the same behaviour.
	   ⚠ No-op for the other four callers; every one passes a cop < 6. */
	if (entry->instance >= ONU_GPE_NUMBER_OF_COPWMC) {
		/*@ #FAITHFUL-PORT(473 cop_exec text) — 999zzzzzzzzz879, W587: $LC50 has no "[COP ] " prefix. */
		ONU_DEBUG_ERR("Invalid COP ID %u on cop_exec()", entry->instance);
		return (enum cop_errorcode)-5;
	}
	/*@ #FAITHFUL-DEVIATION(cop row bound) -- W639, DEVIATIONS A70: 7.5.1 ORs the index in unmasked
	   (cop_exec `or' @0x50d44); refuse what the 10-bit INDEX field cannot hold, -5 as in cop_table_entry_write_masked. */
	if (entry->index > LINKC1_INDEX_MSK)
		return (enum cop_errorcode)-5;
	uint32_t * srcdatapnt;
	uint32_t instruction;

#ifdef ONU_COP_BUGFIX
	/* GPONSW-869*, workaround for deleted end bit from freelist bug in TSE Version 1 */
	uint32_t *pdata;
	struct gpe_table_entry cnt_entry;
	enum cop_errorcode ret;
	uint32_t Counter=0;

	pdata =&cnt_entry.data.message.data[0];
	if((is_falcon_chip_a1x())&&(instruction_id ==IF_FWD_ADD)){
		cnt_entry.id = 0x0;
		cnt_entry.instance 	= 1;
		cnt_entry.index = COPLINK_COP_TABLE22;
		ret = cop_table0_read(&cnt_entry);

		if(ret != COP_STATUS_OK){
			ONU_DEBUG_ERR("[TSE%1d] error: HW Counter get Failed !",entry->instance);
			return COP_STATUS_ERR;
		}
		Counter = (pdata[0] & COP_TABLE12_ENTRY_COUNTER_MASK)>>COP_TABLE12_ENTRY_COUNTER_OFFSET;

		if(Counter > (ONU_GPE_SHORT_FWD_TABLE_MAC_SIZE - ONU_GPE_SHORT_FWD_TABLE_SAFETY_MARGIN)){
			return COP_STATUS_OUT_OF_MEMORY;
		}
	}
#endif



	/*@ #FAITHFUL-999zzzzu7 (W348 §4 Z1): ORACLE cop_exec clears the whole message first (12
	   words after the cop-id bound, W348 §2), so no payload word an arm leaves unset reaches
	   the wire, and the received-length byte starts at 0 for the compare after cop_message. */
	memset(&message, 0, sizeof(message));

	tabletype = cop_tbl_cfg[entry->instance*8 + entry->id].type;
	instruction = labelmapping[instruction_id].func_addr;

#ifdef ONU_COP_DEBUG_LL
	ONU_DEBUG_MSG(COP "type: %i, entry: %i, key: %i, size: %i, instruction %i",
			tabletype,
			cop_tbl_cfg[entry->instance*8 + entry->id].entry_width,
			cop_tbl_cfg[entry->instance*8 + entry->id].key_len,
			cop_tbl_cfg[entry->instance*8 + entry->id].size,
			instruction);
#endif /* ONU_COP_DEBUG_LL */

	key_words = (key_len+16) / 32; /* bits -> words */

	message.format = COP_FRM_FORMAT1;

	/* command */
	command  = LINKC1_EXEC    	<< LINKC1_CMD_OFFSET;
	command |= entry->index 	<< LINKC1_INDEX_OFFSET;
	command |= 0x0 				<< LINKC1_OFF_OFFSET;
	command |= instruction		<< LINKC1_TABLE_OFFSET;
	command |= TID_CPU33 		<< LINKC1_TID_OFFSET;
	command |= entry->instance 	<< LINKC1_COPID_OFFSET;
	message.command[0] = command;

	/* key */
	if(key_words)
		memcpy(&message.data[0], &(entry->data.message.data[0]), key_words*4);

	/* optional masking of incomplete key words */
	if (key_len == 16 || key_len == 144) {
		start = key_words;
		message.data[key_words-1] &= 0xffff;
	} else if (key_len == 0 || key_len == 32 || key_len == 64 ||
		   key_len == 128 || key_len == 160 ) {
		start = key_words+1;
		message.data[key_words] = 0;
	} else {
		start = key_words+1;
	}

	/* data */
	wordsize = cop_table_size_get(entry->instance, entry->id);
	wordsize = wordsize - key_words;

	if (tabletype == ONU_GPE_COP_HASH)
		wordsize = 1;

	/* Extended VLAN table handling */
	if (entry->instance == ONU_GPE_COP_EXT &&
	    entry->id == GPE_TABLE_ID(ONU_GPE_EXTENDED_VLAN_TABLE_ID))
		wordsize = 0;


#ifdef ONU_COP_BUGFIX

	if ( wordsize == 0 &&
		 key_len == 32 &&
		 (tabletype == ONU_GPE_COP_LLIST ||
		  tabletype == ONU_GPE_COP_LIST) ) { /* bugfix for errata no2*/
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
		wordsize = 1;
		ONU_DEBUG_MSG(COP "using bugfix for errata no2");
	}

	/*@ #FAITHFUL-AUDIT E-no5: GPONC-76 / errata-no5 a1x bugfix DELETED — dead on a2x; oracle
	   has zero "GPONC-76" (removed). Completes task #39. */

#endif

	/* this case needs special treatment for 64bit alignment,
	   but it is NOT the same as the bugfix above,
	   therefore coded separately */
	if (wordsize == 0 && key_len == 16) {
		filling = 2;
		message.data[2] = 0;
		start = 1;
		key_words = 0;
		wordsize = 1;
	}

	message.request_length = cop_round_up(LINKC1_HEADER_SIZE + key_words +
					  wordsize + filling);

	/*@ #FAITHFUL-999zzzzu7 (W348 §1.6 X1, W337 §6): ORACLE cop_exec `lw $6,0x28($22)' @0x50f98
	   -- the expected reply length is labelmapping[label].tag, seeded by cop_code_set's 22 tail
	   stores (T1). No label is refused and nothing is skipped: the oracle sends the EXEC for
	   every label, and a tag-0 label (0, 11, 17, 18) then fails the compare below with 0x200.
	   The 4.5.0 switch that stood here gave the same numbers for labels 1-10 and 12-16 but
	   refused 0, 11 and 17-25 BEFORE sending, with an ours-only COP_STATUS_ERR (999zzzzhf had
	   marked that literal absent from the oracle). Bound: labelmapping has the oracle's 26 rows
	   (ONU_GPE_ALL_COP_LABEL_MAX) and every caller passes <= 25 (constants from the in-module
	   verbs, [1,25] from gpe_table_raw_do), the same subscript the func_addr read above already
	   uses; the oracle indexes with no check either (the 44*label idiom, no sltiu). */
	expected = labelmapping[instruction_id].tag;

	if (tabletype == ONU_GPE_COP_HASH)
		srcdatapnt = &(entry->hashdata.message.data[0]);
	else
		srcdatapnt = &(entry->data.message.data[key_words]);

	/*@ #FAITHFUL-DEVIATION(cop exec length bound) -- 999zzzzv0, W360 §A.5/§E, W367 §A.
	   The oracle's GENERIC arm forms the data length as (entry_width>>5) - kw (`subu $21,$21,$19'
	   @0x50e7c) and copies `$21*4' bytes (`sll $6,$21,0x2' @0x50e98, memcpy @0x50f34) with no
	   test. For id 42 (VLAN_RULE, ew 64 / klen 96: 2 - 3) that is 0xFFFFFFFC bytes into the
	   10-word message, reachable from the `gpetrd' CLI verb; no other of the 64 rows does it.
	   We refuse when the payload would not fit message.data[] -- the negative count is huge
	   as unsigned, so it fails the same compare -- and return this function's own range
	   literal -5, as the cop-id bound at its top does (oracle @0x50ce8); gpe_table_entry_do
	   maps it to -3995. Nothing is sent and nothing is written back. Every other row gives
	   start + wordsize <= 9, so in-range behaviour is byte-identical. Silent, like A8.
	   ⛔ Do NOT remove it to "match stock". */
	if (start > ONU_GPE_COP_DATASIZE_MAX ||
	    wordsize > ONU_GPE_COP_DATASIZE_MAX - start)
		return (enum cop_errorcode)-5;

	memcpy(	&message.data[start], srcdatapnt, wordsize*4);

	if (key_len == 16 || key_len == 144 )
		message.data[start] &= 0xffff0000;

#ifdef ONU_COP_BUGFIX
	if (instruction_id == IF_FID_REMOVE) {
		ONU_DEBUG_MSG(COP "using bugfix for errata no10");
		message.data[1] = entry->data.message.data[2];
	}
#endif

	errorcode = cop_message(&message);

	/*@ #FAITHFUL-999zzzzu7 (W348 §5.4 R, W337 §2.2): ORACLE cop_exec `lbu' @0x50f94 +
	   `beq $7,$6' @0x50f9c ($6 = the tag, @0x50f98), 0x200 @0x50fb8. The compare is the VERB's,
	   on the RECEIVED length, whatever cop_message returned; a mismatch -- a send or receive
	   failure reads the 0 that Z1 left -- prints $LC40 and returns 0x200 with nothing written
	   back. See cop_message. */
	if ((uint32_t)message.response_length != expected) {
		ONU_DEBUG_ERR(LINK2 "expected vs. received resp len %u/%u",
			      (unsigned int)expected,
			      (unsigned int)message.response_length);
		return COP_STATUS_RESP_LEN;
	}

	/* data	*/
	if (entry->instance == ONU_GPE_COP_EXT &&
	    entry->id == GPE_TABLE_ID(ONU_GPE_EXTENDED_VLAN_TABLE_ID))
		/* Extended VLAN table handling */
		wordsize = 4;

	/*@ #FAITHFUL-999zzzzu7 (W348 §1.7 X2, W347 §5.2): ORACLE @0x50fe0..0x51000 copies 8 bytes
	   for labels {0x0a, 0x0d, 0x19} (`movn' on label != 0x19). 25 is IF_FID_LOOKUP_UC in the
	   stock tse0 blob (W348 §1.3); latent until X1 above let label 25 be sent at all. */
	if (instruction_id == IF_FID_GET_PREVIOUS ||
	    instruction_id == IF_FID_LOOKUP ||
	    instruction_id == 25) {
		wordsize = 2;
	}

	memcpy(&(entry->data.message.data[0]), &message.data[0], wordsize * 4);

	entry->index = (message.command[0] >> LINKC1_INDEX_OFFSET ) &
			LINKC1_INDEX_MSK;

	return errorcode;
}


/*! @} */

/*! @} */
