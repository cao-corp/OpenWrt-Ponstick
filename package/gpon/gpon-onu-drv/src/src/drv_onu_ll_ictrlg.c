/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_pon_load.h"	/*@ #FAITHFUL-DEVIATION(pon shared load compensation): reasserr's bias, the reset hook */
//#include "drv_onu_ll_octrlg.h"
#include "drv_onu_resource_gpe.h"
#include "drv_onu_types.h"

static void ictrlg_basic_init(void);
static void ictrlg_gpt_init(void);

/*@* The oracle's gpix allocation table — .bss+0x2c8b0, a PACKED uint16 per gpix (#222).

    LAYOUT, proven at three independent sites in the oracle and they agree:
        bits[1:0]   data direction   `andi $2,$2,0x3`  in ictrlg_gem_port_get   @0x58868
        bits[13:2]  gem_port_id      `ext $2,$2,0x2,0xc` in ictrlg_gem_port_id_get @0x5877c
        composition `or ((gem_port_id & 0xFFF) << 2), (direction & 3)` in
                    ictrlg_gem_port_set @0x588fc/0x58914/0x58918/0x5892c, stored by
                    `sh $3,0x0($2)` @0x58950 — which sits in the DELAY SLOT of a jal and is
                    therefore unconditional.
    ⚠ A WHOLE-WORD ZERO IS THE "FREE" SENTINEL. The oracle tests it with a bare `beqz` in
    ictrlg_gem_port_id_get @0x58774, and ictrlg_gpix_free_get scans for it. That still holds
    under the packing, because an allocated entry always carries a non-zero direction.

    🔴 BEFORE #222 WE STORED THE BARE DIRECTION IN THE WHOLE WORD and read it back unmasked.
    That was self-consistent — and it silently discarded the gem_port_id half, so
    ictrlg_gem_port_id_get had nothing to read and could not be ported. */
#define ICTRLG_GPIX_DIR_MASK		0x3	/* bits[1:0] */
#define ICTRLG_GPIX_GEM_ID_SHIFT	2
#define ICTRLG_GPIX_GEM_ID_MASK		0xFFF	/* 12 bits -> bits[13:2] */

static uint16_t free_gpix[ONU_GPE_MAX_GPIX];

/*@ #FAITHFUL-DEVIATION(pon shared load) — DEVIATIONS §B: moves whenever free_gpix or a GPIX's ingress configuration may have
   changed (init, ictrlg_gem_port_set, ictrlg_gem_port_delete — the only writers of either), so a reader of the per-GPIX sums
   knows the set it summed is not the one it summed last time. Memory only; writers and reader on the CPU0 island. */
static uint32_t gpix_set_gen;

void ictrlg_init(void)
{
	uint32_t i;

	/*@ #FAITHFUL-DEVIATION(pon shared load compensation): the shared-fibre sweep's open rows closed before the block is
	   reset (REASSERR is zeroed below), and REASSERR's bias zeroed with it; the GPIX set changes (the generation) */
	onu_pon_load_before_counter_zero(PON_LOAD_CNT_REASSERR);
	gpix_set_gen++;
	/*
	  Enable module clock, release reset. This is mandatory before
	  accessing module's registers.
	*/
	sys_gpe_hw_activate_or_reboot(SYS_GPE_ACT_GPONI_SET);
	/* initializes all registers and tables */
	ictrlg_basic_init();

	for (i = 0; i < ONU_GPE_MAX_GPIX; i++) {
		free_gpix[i] = 0;
		ictrlg_w32(0, gpix_cfg[i]);
		/* Received and accepted frames counter = 0 */
		ictrlg_w32(0, gpix_rxfcnt[i]);
		/* Received good bytes counter (upper half) = 0 */
		ictrlg_w32(0, gpix_rxbcnth[i]);
		/* Received good bytes counter (lower half) = 0 */
		ictrlg_w32(0, gpix_rxbcntl[i]);
	}
	/*@ reserved for OMCI.
	   #FAITHFUL-PORT (#222): the oracle reserves TWO gpix entries, not one —
	       @0x58374 `addiu $2,$zero,0x3`
	       @0x58378 `sh $2,0x1fe($20)`   -> free_gpix[255]
	       @0x5837c `sh $2,0x1fc($20)`   -> free_gpix[254]
	   Both get the literal 3, which under the packing above is gem_port_id 0 with direction 3
	   (US|DS) — i.e. "occupied, no GEM port", exactly what a reservation needs.
	   🔴 WE SEEDED ONLY 255, so 254 read as FREE and ictrlg_gpix_free_get (an ascending scan
	   for the first zero) would hand it out to a real GEM port that stock keeps reserved. */
	free_gpix[OMCI_GPIX] = 3;
	free_gpix[OMCI_GPIX - 1] = 3;

	ictrlg_gpt_init();

	/* activate the module after all static settings */
	/*ictrlg_enable(true);*/
}

int ictrlg_gpix_config_set(const uint32_t gpix, const uint32_t iqn,
		    const enum gpe_pdu_type pdu_type)
{
	uint32_t cfg;
	static const uint8_t map[] = { 0, 0, 0, 0, 0, 0, 1, 2 };

	if (iqn < 5 || iqn > 7)
		return -1;

	cfg = 0x0;
	/* IQN = 5 for all GPIX, set the two bits = 01 (MSB always 1) */
	set_val(cfg, map[iqn], ICTRLG_GPIX_CFG_IQN_MASK,
		ICTRLG_GPIX_CFG_IQN_OFFSET);
	/* PDU Type = Ethernet for all GPIX */
	set_val(cfg, pdu_type, ICTRLG_GPIX_CFG_PDUT_MASK,
		ICTRLG_GPIX_CFG_PDUT_OFFSET);
	ictrlg_w32(cfg, gpix_cfg[gpix]);

	return 0;
}

/*@ #B9-STATIC(999zzzzf1): the functions marked `static` in this file were GLOBAL and
   had no prototype anywhere (GCC 15 -Wmissing-prototypes). The ORACLE binds them
   LOCAL (or has no symbol at all), so `static` moves our symbol table TOWARD 7.5.1,
   it does not diverge from it. Each was measured to be referenced from exactly ONE
   translation unit before conversion. */
static void ictrlg_gpix_config_get(const uint32_t gpix, uint8_t *iqn,
		     enum gpe_pdu_type *pdu_type)
{
	uint32_t cfg = ictrlg_r32(gpix_cfg[gpix]);
	static const uint8_t map[] = { 5, 6, 7, 7 };

	*iqn =
	    map[(cfg & ICTRLG_GPIX_CFG_IQN_MASK) >> ICTRLG_GPIX_CFG_IQN_OFFSET];
	*pdu_type =
	    (enum gpe_pdu_type) (cfg & ICTRLG_GPIX_CFG_PDUT_MASK) >>
	    ICTRLG_GPIX_CFG_PDUT_OFFSET;
}

/*
   pdu_sz_max[8]: configure in ICTRLG, ICTRLG.MAXSIZE[n], n = 0...7
*/
void ictrlg_pdu_size_set(const uint32_t pdu_sz_max[8])
{
	int i;

	for (i = 0; i < 8; i++)
		ictrlg_w32(pdu_sz_max[i] & ICTRLG_MAXSIZE0_SIZE_MASK,
				 maxsize[i]);
}

void ictrlg_pdu_size_get(uint32_t pdu_sz_max[8])
{
	int i;

	for (i = 0; i < 8; i++)
		pdu_sz_max[i] = ictrlg_r32(maxsize[i]) &
						ICTRLG_MAXSIZE0_SIZE_MASK;
}

/** Hardware Programming Details
    These are the counters that are provided by the ICTRLG block of the ICTRLG
    module. The counters wrap around an need to be checked regularly.

    gpix: defines the GEM Port Index (0..ONU_GPE_MAX_GPIX - 1)

    nCntDrop: GTC.GEM_HERR_2 + ICTRLG.UNDSIZE + ICGTRLG.OVRSIZE +
              ICTRLG.FCSERR + ICTRLG.REASSERR
              This is a value that is not related to a specific GEM Port ID and
              delivered always, regardless of the selected gem_port_id.
*/
int ictrlg_gem_counter_get(const uint32_t gpix,
			   struct gpe_cnt_ictrlg_gem_val *counter)
{
	uint32_t l, h;

	if (gpix >= ONU_GPE_MAX_GPIX)
		return -1;

	counter->rx_frames = (uint64_t)ictrlg_r32(gpix_rxfcnt[gpix]);

	/* First the Low and then the High Part has to be read. No overflow
	   checks are needed since the HW stores the high part on the low
	   part read access*/
	l  = ictrlg_r32(gpix_rxbcntl[gpix]);
	h  = ictrlg_r32(gpix_rxbcnth[gpix]);
	counter->rx_bytes = ((uint64_t)h << 32) | l;

	return 0;
}

/*@ #FAITHFUL-DEVIATION(pon shared load compensation) — DEVIATIONS §B: `drop` adds REASSERR minus the reassembly errors the
   shared-fibre sweep caused (another home's frame let through the Port-ID filter meets an invalid GPT entry: INVGPIX); while
   rows are open, REASSERR as the slice started (PL2: in any context, the slice is not closed). */
int ictrlg_counter_get(struct gpe_cnt_ictrlg_val *counter)
{
	if (ictrlg_is_enabled()) {
		counter->fcserror = ictrlg_r32(fcserr);
		counter->undersize_error = ictrlg_r32(undsize);
		counter->rx_gem_frames_total = ictrlg_r32(rxtpcnt);
		counter->rx_oversized_frames = ictrlg_r32(ovrsize);
		counter->omci_drop = ictrlg_r32(badomci);
		counter->drop = gtc_r32(downstr_gem_herr_2) +
				counter->rx_oversized_frames +
				ictrlg_r32(fcserr) +
				onu_pon_load_comp_reasserr(ictrlg_r32(reasserr));
	} else {
		memset(counter, 0x00, sizeof(struct gpe_cnt_ictrlg_val));
	}

	return 0;
}

/*@*
   Is this GEM port id marked VALID in the ICTRLG GEM-port table?

   #FAITHFUL-PORT of the 7.5.1 oracle `ictrlg_gem_port_is_valid` @0x58794 (68 B), decoded
   personally 2026-08-27 — the whole body, no tail call:

       58794  andi  $4, $4, 0xffff                  <- TRUNCATE TO 16 BITS *FIRST*
       58798  sltiu $3, $4, 0x1000
       5879c  beqz  $3, 0x587d0  [delay: move $2,$zero]
       587a8  lw    $2, 0x0($2)                     (R_MIPS_HI16/LO16 ictrlg)
       587ac  addiu $4, $4, 0x1000
       587b0  sll   $4, $4, 0x2                     -> byte offset (id + 0x1000) * 4
       587bc  jal   onu_register_read  [delay: addu $4, $2, $4]
       587cc  ext   $2, $2, 0x8, 0x1                -> return BIT 8

   ⭐ `(id + 0x1000) * 4` == `0x4000 + id * 4`, and our own map says
   `unsigned int gpt[4096]` lives at 0x00004000 (drv_onu_reg_ictrlg.h:89) — so the address is
   exactly `ICTRLG.GPT[gem_port_id]`. Bit 8 is ICTRLG_GPT_VALID (0x100,
   drv_onu_reg_ictrlg.h:496). ⇒ `return !!(GPT[id] & VALID)`.

   ⚠ THE `ext` RETURNS 0 OR 1, NOT THE MASK. Returning `GPT[id] & VALID` would hand callers
   0x100 where stock hands them 1. Hence the `!!`.

   ⚠⚠ THE TRUNCATION HAPPENS BEFORE THE BOUND CHECK, AND THE ORDER IS OBSERVABLE. The oracle
   masks to 16 bits at 0x58794 and only then compares against 0x1000, so id == 0x10000
   truncates to 0 and reads GPT[0] rather than being rejected. Bound-checking the full 32-bit
   argument first would return 0 there instead — a real divergence on a reachable input, so
   the `& 0xffff` below is load-bearing and must stay ahead of the range test.

   ⚠ `move $2,$zero` at 0x587a0 is the `beqz` DELAY SLOT, so it executes unconditionally and
   the out-of-range answer is 0 (METHOD 10 — a delay slot belongs to its branch).

   ⛔ DO NOT MERGE THIS INTO `ictrlg_gpix_get`. The oracle has its own `ictrlg_gpix_get`
   (96 B) and ours is the port of THAT one; the full ictrlg symbol diff is oracle 19 vs
   ours 17, the two missing being exactly this and `ictrlg_gem_port_id_get`. Note also that
   this reads real MMIO while `ictrlg_gem_port_id_get` reads a .bss software shadow — they are
   not two halves of one accessor.
*/
/*@* The REVERSE map: gpix -> the 12-bit gem_port_id, out of the software shadow.

    #FAITHFUL-PORT of the oracle's `ictrlg_gem_port_id_get` @0x58754 (64 B), whole body decoded
    personally 2026-08-27:

        58754  andi  $4, $4, 0xffff        <- TRUNCATE TO 16 BITS *FIRST*
        58758  sltiu $2, $4, 0x100         <- then bound against 256
        5875c  beqz  $2, 0x5878c           -> return -1
        58760  sll   $4, $4, 0x1             DELAY SLOT: byte offset = gpix * 2
        58764  lui/addiu .bss -0x3750      -> .bss + 0x2C8B0  (== our free_gpix)
        58770  lhu   $2, 0x0($4)           <- the u16 shadow entry
        58774  beqz  $2, 0x5878c           -> entry 0 means UNUSED: return -1
        5877c  ext   $2, $2, 0x2, 0xc      <- bits [13:2], twelve of them
        58780  sh    $2, 0x0($5)           <- 16-bit store to the out-pointer
        58788  move  $2, $zero               return 0

    ⭐⭐ THE LEDGER ROW'S BLOCKER WAS STALE, AND THIS IS WHY THE ROW SAT OPEN. It read: "our
    `free_gpix` stores only the direction in the whole word, so the reverse map has nothing to
    read." That was true when it was written and **patch 999… / #222 already fixed it** —
    `ictrlg_gem_port_set` now packs BOTH fields exactly as the oracle does
    (`andi $3,$4,0xfff` / `sll $3,$3,0x2` / `andi $7,$17,0x3` / `or` / `sh`), and the three macros
    this function needs were defined by that same patch. Nothing rewrote the row when the blocker
    went away — the documented "task records systematically overstate the defect" shape.

    ⚠⚠ THE TRUNCATION PRECEDES THE BOUND CHECK AND THE ORDER IS OBSERVABLE — the same property as
    our `ictrlg_gem_port_is_valid` (r281). `gpix == 0x10000` truncates to 0 and reads slot 0
    rather than being rejected, so the `& 0xffff` must stay AHEAD of the range test.

    ⚠ `ext $2,$2,0x2,0xc` is a 12-BIT extract, so the shift and the mask are not interchangeable
    with a bare `>> 2`: a stale bit 14 or 15 in the shadow would leak into the answer. Use both
    macros, which is also what makes this the exact inverse of the setter's packing.

    ⚠ THE ZERO-ENTRY TEST IS ON THE WHOLE WORD, not on the gem-id field. An entry whose direction
    bits are set but whose gem-id is 0 is IN USE and returns 0 with `*gem_port_id == 0`; only a
    fully zero word means "free". That matches `ictrlg_gpix_free_get`'s own `== 0` search.

    ⛔ NOT the same function as `ictrlg_gpix_get`, which maps the OTHER way (gem_port_id -> gpix)
    and reads real MMIO from ICTRLG.GPT. This one reads a .bss software shadow. The oracle holds
    both; do not merge them. */
int ictrlg_gem_port_id_get(const uint32_t gpix, uint16_t *gem_port_id)
{
	const uint32_t idx = gpix & 0xffff;	/*@ @0x58754, BEFORE the bound */
	uint16_t entry;

	if (idx >= ONU_GPE_MAX_GPIX)		/*@ @0x58758 sltiu 0x100 */
		return -1;

	entry = free_gpix[idx];			/*@ @0x58770 lhu */
	if (entry == 0)				/*@ @0x58774 — 0 means the slot is free */
		return -1;

	*gem_port_id = (uint16_t)((entry >> ICTRLG_GPIX_GEM_ID_SHIFT)
				  & ICTRLG_GPIX_GEM_ID_MASK);	/*@ @0x5877c ext 2,12 */
	return 0;
}

int ictrlg_gem_port_is_valid(const uint32_t gem_port_id)
{
	const uint32_t id = gem_port_id & 0xffff;

	/* ⭐ The bound is derived from THE VERY ARRAY BEING INDEXED, not written as a
	   literal 0x1000 and not borrowed from a register-field #define. There is no
	   ONU_GPE_MAX_GEM_PORT_ID in this tree (checked), and every constant that happens to
	   equal 0x1000 here is an unrelated bit mask — GTC_RST_ROGUE_EN, EIM_MDIO_CTRL_MBUSY,
	   TMU_QMTC_QCW — so reusing one would be the documented "constant with two meanings"
	   hazard that already broke the bench once (r123). ARRAY_SIZE ties the check to
	   `gpt[4096]` itself, so the bound cannot drift from the array. */
	if (id >= ARRAY_SIZE(ictrlg->gpt))
		return 0;

	return (ictrlg_r32(gpt[id]) & ICTRLG_GPT_VALID) ? 1 : 0;
}

int ictrlg_gpix_get(const uint32_t gem_port_id, uint16_t *gem_port_index)
{
	*gem_port_index = ictrlg_r32(gpt[gem_port_id]);
	if (*gem_port_index & ICTRLG_GPT_VALID) {
		*gem_port_index &= ICTRLG_GPT_GPIX_MASK;
		if(*gem_port_index >= ONU_GPE_MAX_GPIX)
			return -2;
		return 0;
	}
	return -1;
}

/** Hardware Programming Details
    For a given gem_port_id, the following information is returned:
    The followig data is returned:
    - gem_port_index        : read from SDMA/ICTRLG.GPT
    - nGEM_PortIngressQueue : read from SDMA/ICTRLG.GPIX_CFG.IQN
    - eGEM_PortEnable       : read from SDMA/ICTRLG.GPT
    - tcont_idx          :
    - data_direction - downstream GTC, upstream GPE

    If eGEM_PortEnable == false, gem_port_index and nGEM_PortIngressQueue are
    invalid and shall be ignored (set to 0).
*/
int ictrlg_gem_port_get(const uint32_t gem_port_id,
			uint32_t *gem_port_enable, uint32_t *gem_port_is_omci,
			uint32_t *gem_port_is_mc, uint32_t *gem_port_index,
			enum gpe_direction *data_direction)
{
	enum gpe_pdu_type pdu_type;
	uint8_t iqn;
	uint16_t gpix;

	*gem_port_index = 0;
	*gem_port_is_mc = false;
	*gem_port_is_omci = false;
	*data_direction = 0;
	*gem_port_enable = false;

	if (ictrlg_gpix_get(gem_port_id, &gpix) != 0)
		return -1;

	*gem_port_enable = true;
	*gem_port_index = gpix;
	/*@ #FAITHFUL-PORT (#222): MUST be masked — the oracle does `andi $2,$2,0x3` at
	   ictrlg_gem_port_get @0x58868. Unmasked this returns (gem_port_id << 2 | direction)
	   the moment the packing above lands, and every direction comparison starts matching
	   garbage. THE MASK AND THE PACKING ARE ONE CHANGE; neither is correct alone. */
	*data_direction = free_gpix[gpix] & ICTRLG_GPIX_DIR_MASK;

	ictrlg_gpix_config_get(gpix, &iqn, &pdu_type);
	if (pdu_type == GPE_PDU_TYPE_IP || pdu_type == GPE_PDU_TYPE_OMCI) {
		*gem_port_is_omci = true;
	} else {
		if (iqn == ONU_GPE_INGRESS_QUEUE_GEM_MC)
			*gem_port_is_mc = true;
	}

	return 0;
}

int ictrlg_gem_port_set(const uint32_t gem_port_id,
			const uint32_t gem_port_is_omci,
			const uint32_t gem_port_is_mc,
			const uint32_t gem_port_index,
			const enum gpe_direction data_direction)
{
	/*@ #FAITHFUL-PORT (#222): the oracle packs BOTH fields into the one u16 —
	   ictrlg_gem_port_set @0x588fc `andi $3,$4,0xfff` / @0x58914 `sll $3,$3,0x2` /
	   @0x58918 `andi $7,$17,0x3` / @0x5892c `or $3,$3,$7` / @0x58950 `sh $3,0x0($2)`.
	   gem_port_id was ALREADY a parameter here and we were discarding it. */
	gpix_set_gen++;		/*@ #FAITHFUL-DEVIATION(pon shared load) */
	free_gpix[gem_port_index] =
		(uint16_t)(((gem_port_id & ICTRLG_GPIX_GEM_ID_MASK)
			    << ICTRLG_GPIX_GEM_ID_SHIFT)
			   | ((uint32_t)data_direction & ICTRLG_GPIX_DIR_MASK));

	/*@ #FAITHFUL-PORT(473 gpt write) — 999zzzzzzzzz6, W557. 7.5.1 @0x5894c writes the GEM-port-table entry
	   (gpix | VALID) for EVERY direction — the store above sits in that jal's delay slot — and only then tests the
	   downstream bit (`beqz` @0x58954) to configure the ingress GPIX. Ours wrote the entry only for downstream ports,
	   so an upstream-only port (direction 1, from userland) failed FIO_GPE_GEM_PORT_ADD (-3011 at gem_port_add's
	   ictrlg_gem_port_is_valid check) and could never be removed. (#227's no-error-path note stands: the oracle
	   always returns 0.) */
	ictrlg_w32(gem_port_index | ICTRLG_GPT_VALID, gpt[gem_port_id]);

	if ((uint8_t)data_direction & (uint8_t)GPE_DIRECTION_DOWNSTREAM) {
		if (gem_port_is_omci == true) {
			/*@ @0x58964-0x58970: (gpix, 7, 3) — PDU type OMCI, no chip-version test */
			ictrlg_gpix_config_set(gem_port_index,
					       ONU_GPE_INGRESS_QUEUE_OMCI,
					       GPE_PDU_TYPE_OMCI);
		} else {
			ictrlg_gpix_config_set(gem_port_index,
				gem_port_is_mc == true ?
					ONU_GPE_INGRESS_QUEUE_GEM_MC :
					ONU_GPE_INGRESS_QUEUE_GEM_UC,
				GPE_PDU_TYPE_ETH);
		}
	}

	return 0;
}

/*
   Mark the GEM Port ID invalid in the GEM Port table (ICTRLG.GPT.VALID)
   Set the GEM Port ID to 0 in the GPIX table (OCTRLG.GPIXTABLE[n].GPID[n])
*/
int ictrlg_gem_port_delete(const uint32_t gem_port_id)
{
	uint16_t gpix = 0;

	if (ictrlg_gpix_get(gem_port_id, &gpix) != 0)
		return -1;

	if (gpix >= ONU_GPE_MAX_GPIX)
		return -1;

	gpix_set_gen++;		/*@ #FAITHFUL-DEVIATION(pon shared load) */
	ictrlg_w32_mask(ICTRLG_GPT_VALID, 0, gpt[gem_port_id]);
	/** \todo the OCTRLG should be deleted at correct place not here */
	free_gpix[gpix] = 0;

	return 0;
}

/*@
   #FAITHFUL-999zzzzt4: the oracle's ictrlg_init @0x581c0 writes MAXSIZE0 = 0x2706 (9990) -- `addiu
   $3,$zero,0x2706' @0x581f4 into pdu_size_max[0], written by ictrlg_pdu_size_set @0x58158 to
   base+0x30 -- so the macro below is 9990 (drv_onu_resource.h). The other seven words match.
   ICTRLG.MAXSIZE0             = ONU_GPE_MAX_ETHERNET_FRAME_LENGTH
   ICTRLG.MAXSIZE1             = ONU_GPE_MAX_IP_FRAME_LENGTH
   ICTRLG.MAXSIZE2             = ONU_GPE_MAX_MPLS_FRAME_LENGTH
   ICTRLG.MAXSIZE3             = 1984
   ICTRLG.MAXSIZE4             = 0 (reserved)
   ICTRLG.MAXSIZE5             = 0 (reserved)
   ICTRLG.MAXSIZE6             = 0 (reserved)
   ICTRLG.MAXSIZE7             = 0 (reserved)
   ICTRLG.GPT.VALID[0..4096]   = 0b0
   ICTRLG.GPT.GPIX[0..4096]    = 0x00
   ICTRLG.TIMEOUT.LIMIT        = ONU_GPE_DEFAULT_REASSEMBLY_TIMEOUT_VALUE
*/
STATIC void ictrlg_basic_init(void)
{
	uint32_t cfg;

	const uint32_t pdu_size_max[8] = { ONU_GPE_MAX_ETHERNET_FRAME_LENGTH,
		ONU_GPE_MAX_IP_FRAME_LENGTH,
		ONU_GPE_MAX_MPLS_FRAME_LENGTH,
		1984,
		0, 0, 0, 0
	};

	/*
	   - RAW mode disabled
	   - CRC enabled
	   - Soft reset disabled
	   - ICTRLG block disabled
	 */
	ictrlg_w32(ICTRLG_CTRL_CRC_EN, ctrl);

	/*
	   - Queue for Alloc commands = 1
	   - Queue for Free commands = 1
	 */
	cfg = ICTRLG_DMAW_CFG_ALLOCQ | ICTRLG_DMAW_CFG_FREEQ;
	/* 32 wait cycles */
	set_val(cfg, 0x20, ICTRLG_DMAW_CFG_LSARLMT_MASK,
		ICTRLG_DMAW_CFG_LSARLMT_OFFSET);
	ictrlg_w32(cfg, dmaw_cfg);

	/* Reassembly Timeout = 10ms */
	cfg = 0;
	set_val(cfg, 0x2F9B80, ICTRLG_TIMEOUT_LIMIT_MASK,
		ICTRLG_TIMEOUT_LIMIT_OFFSET);
	ictrlg_w32(cfg, timeout);

	ictrlg_pdu_size_set(&pdu_size_max[0]);

	/* Upper Half of Received Bytes Counter = 0 */
	ictrlg_w32(0, rxbcnth);

	/* Lower Half of Received Bytes Counter = 0 */
	ictrlg_w32(0, rxbcntl);

	/* Number of oversized PDUs = 0 */
	ictrlg_w32(0, ovrsize);

	/* Number of errors from DMAW = 0 */
	ictrlg_w32(0, dmawerr);

	/* Number of discarded OMCI messages = 0 */
	ictrlg_w32(0, badomci);

	/* Number of FCS errors = 0 */
	ictrlg_w32(0, fcserr);

	/* Number of reassembly errors = 0 */
	ictrlg_w32(0, reasserr);

	/* Disable all interrupts */
	ictrlg_w32(0, irncr);
	ictrlg_w32(0, irnicr);
	ictrlg_w32(0, irnen);
}

STATIC void ictrlg_gpt_init(void)
{
	uint32_t i;

	for (i = 0; i < GPT_LEN; i++)
		ictrlg_w32(0, gpt[i]);
}

uint16_t ictrlg_gpix_free_get(void)
{
	uint32_t i;

	for (i = 0; i < ONU_GPE_MAX_GPIX; i++)
		if (free_gpix[i] == 0)
			return i;

	return ONU_GPE_MAX_GPIX;
}

void ictrlg_enable(const uint32_t act)
{
	/* enable/disable the module */
	ictrlg_w32_mask(ICTRLG_CTRL_ACT_EN, act ? ICTRLG_CTRL_ACT_EN : 0, ctrl);
}

uint32_t ictrlg_is_enabled(void)
{
	return (ictrlg_r32(ctrl) & ICTRLG_CTRL_ACT_EN) ? true : false;
}

/*@ #FAITHFUL-DEVIATION(pon shared load) — DEVIATIONS §B. Every downstream GPIX's 64-bit byte counter summed (own: what
   ICTRLG delivered on this module's Port-IDs; another home's frame has no valid GPIX and is never counted there), and those
   of the multicast GPIXes apart — a multicast GPIX is a downstream one whose ingress queue is the GEM multicast queue and
   whose PDU type is neither IP nor OMCI: ictrlg_gem_port_get's own rule; its counters count everything the GTC accepted on
   that Port-ID, i.e. the tree's multicast on this module's multicast port, not only this home's. Either pointer may be NULL.
   Low half then high half (the hardware latches the high half on the low read, as ictrlg_gem_counter_get says); no sleep,
   no write, nothing clear-on-read. */
void ictrlg_ds_rx_bytes_get(uint64_t *own_bytes, uint64_t *mc_bytes, uint32_t *set_gen)
{
	enum gpe_pdu_type pdu_type;
	uint64_t own = 0, mc = 0, b;
	uint32_t i, l, h;
	uint8_t iqn;

	*set_gen = gpix_set_gen;
	if (ictrlg != NULL && ictrlg_is_enabled()) {
		for (i = 0; i < ONU_GPE_MAX_GPIX; i++) {
			if (!(free_gpix[i] & (uint16_t)GPE_DIRECTION_DOWNSTREAM))
				continue;
			l = ictrlg_r32(gpix_rxbcntl[i]);
			h = ictrlg_r32(gpix_rxbcnth[i]);
			b = ((uint64_t)h << 32) | l;
			own += b;
			if (mc_bytes == NULL)
				continue;
			ictrlg_gpix_config_get(i, &iqn, &pdu_type);
			if (pdu_type != GPE_PDU_TYPE_IP && pdu_type != GPE_PDU_TYPE_OMCI &&
			    iqn == ONU_GPE_INGRESS_QUEUE_GEM_MC)
				mc += b;
		}
	}
	if (own_bytes != NULL)
		*own_bytes = own;
	if (mc_bytes != NULL)
		*mc_bytes = mc;
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrlg_debug_mode_set(const uint32_t act)
{
	ictrlg_w32_mask(act, ICTRLG_CTRL_DBG_EN, ctrl);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrlg_debug_mode_get(uint32_t *act)
{
	*act = (ictrlg_r32(ctrl) & ICTRLG_CTRL_DBG_EN) ? true : false;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrlg_crc_check_set(const uint32_t act)
{
	ictrlg_w32_mask(act, ICTRLG_CTRL_CRC_EN, ctrl);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrlg_crc_check_get(uint32_t *act)
{
	*act = (ictrlg_r32(ctrl) & ICTRLG_CTRL_CRC_EN) ? true : false;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrlg_interrupt_mask_set(const uint32_t mask)
{
	ictrlg_w32(mask, irnen);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrlg_interrupt_set(const uint32_t val)
{
	ictrlg_w32(val, irnicr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrlg_interrupt_get(uint32_t *val)
{
	*val = ictrlg_r32(irncr);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#if defined(INCLUDE_DUMP)

void ictrlg_dump(struct seq_file *s)
{
	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_GPONI_SET) == 0) {
		seq_printf(s, "ictrlg not activated\n");
		return;
	}

#define dump_reg(reg) \
	seq_printf(s, "%-14s = 0x%08x\n", # reg, ictrlg_r32(reg))

	dump_reg(ctrl);
	dump_reg(dmaw_cfg);
	dump_reg(timeout);
	dump_reg(ovrsize);
	dump_reg(dmawerr);
	dump_reg(badomci);
	dump_reg(fcserr);
	dump_reg(reasserr);
	dump_reg(undsize);
	dump_reg(pdc);
	dump_reg(rxtpcnt);
	dump_reg(irnicr);
#undef dump_reg
}

void ictrlg_table_dump(struct seq_file *s)
{
	uint32_t i, k;

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_GPONI_SET) == 0) {
		seq_printf(s, "ictrlg not activated\n");
		return;
	}

	seq_printf(s, "max_size table\n");
	for (i = 0; i < 8;) {
		seq_printf(s, "%08x:  ", (unsigned int)&ictrlg->maxsize[i]);
		for (k = 0; k < 16 && i < 8; k++, i++)
			seq_printf(s, "%08x ", ictrlg_r32(maxsize[i]));
		seq_printf(s, "\n");
	}

	seq_printf(s, "gpt table\n");
	for (i = 0; i < GPT_LEN;) {
		seq_printf(s, "%08x:  ", (unsigned int)&ictrlg->gpt[i]);
		for (k = 0; k < 16 && i < GPT_LEN; k++, i++)
			seq_printf(s, "%08x ", ictrlg_r32(gpt[i]));
		seq_printf(s, "\n");
	}

	seq_printf(s, "gpix_cfg table\n");
	for (i = 0; i < ONU_GPE_MAX_GPIX;) {
		seq_printf(s, "%08x:  ", (unsigned int)&ictrlg->gpix_cfg[i]);
		for (k = 0; k < 16 && i < ONU_GPE_MAX_GPIX; k++, i++)
			seq_printf(s, "%08x ", ictrlg_r32(gpix_cfg[i]));

		seq_printf(s, "\n");
	}

	seq_printf(s, "gpix_rxfcnt table\n");
	for (i = 0; i < ONU_GPE_MAX_GPIX;) {
		seq_printf(s, "%08x:  ", (unsigned int)&ictrlg->gpix_rxfcnt[i]);
		for (k = 0; k < 16 && i < ONU_GPE_MAX_GPIX; k++, i++)
			seq_printf(s, "%08x ", ictrlg_r32(gpix_rxfcnt[i]));

		seq_printf(s, "\n");
	}

	seq_printf(s, "free_gpix table\n");
	for (i = 0; i < ONU_GPE_MAX_GPIX;) {
		/*@ #FAITHFUL-999zzzzhc: the oracle's ictrlg_table_dump @0x58d14 (936 B) references
		   TEN strings and the free_gpix column is $LC22 = '%04x ', not '%01x '. Every other
		   column in this dump already matched ($LC15 '%08x:  ', $LC16 '%08x ', and the five
		   '<name> table\n' banners); this one field was a column narrower than stock. */
		for (k = 0; k < 16 && i < ONU_GPE_MAX_GPIX; k++, i++)
			seq_printf(s, "%04x ", free_gpix[i]);

		seq_printf(s, "\n");
	}
}

#endif
