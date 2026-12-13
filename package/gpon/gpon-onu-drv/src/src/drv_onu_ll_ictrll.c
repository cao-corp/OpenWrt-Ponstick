/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_ictrll.h"

STATIC void ictrll_basic_init(const uint32_t uni_port_id);
static const uint32_t port_offset[4] = { 0, 128, 256, 384 };

void ictrll_init(const uint16_t port_id)
{
	static const uint32_t lan_act_en[4] = {SYS_GPE_ACT_LAN0_SET,
					       SYS_GPE_ACT_LAN1_SET,
					       SYS_GPE_ACT_LAN2_SET,
					       SYS_GPE_ACT_LAN3_SET};
	/*
	  Enable module clock, release reset. This is mandatory before
	  accessing module's registers.
	*/
	sys_gpe_hw_activate_or_reboot(lan_act_en[port_id]);

	/* initialize all registers */
	ictrll_basic_init(port_id);
}

uint32_t ictrll_pcnt_get(const uint8_t uni_port_id)
{
	return ictrll_r32_table(rxpcnt, port_offset[uni_port_id]);
}

uint32_t ictrll_pdc_get(const uint8_t uni_port_id)
{
	return ictrll_r32_table(pdc, port_offset[uni_port_id]);
}

/**
   Read hardware counter.
*/
/** Hardware Programming Details
    These are the counters that are provided by the ICTRL blocks of the SDMA
    modules. The counters wrap around an need to be checked regularly.
*/
int ictrll_counter_get(const uint8_t uni_port_id,
		       struct ictrll_counter *counter)
{
	if (uni_port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	counter->rx_bytes =
			 (uint64_t)ictrll_r32_table(rxbcntl,
						    port_offset[uni_port_id]);
	counter->rx_bytes |=
			(((uint64_t)ictrll_r32_table(rxbcnth,
					port_offset[uni_port_id])) << 32);

	counter->rx_oversized_frames =
			  (uint64_t)ictrll_r32_table(ovrsize,
						     port_offset[uni_port_id]);
	counter->rx_frames =
			  (uint64_t)ictrll_r32_table(rxpcnt,
						     port_offset[uni_port_id]);
	counter->rx64   = (uint64_t)ictrll_r32_table(rxp64cnt,
						     port_offset[uni_port_id]);
	counter->rx65   = (uint64_t)ictrll_r32_table(rxp65cnt,
						     port_offset[uni_port_id]);
	counter->rx128  = (uint64_t)ictrll_r32_table(rxp128cnt,
						     port_offset[uni_port_id]);
	counter->rx256  = (uint64_t)ictrll_r32_table(rxp256cnt,
						     port_offset[uni_port_id]);
	counter->rx512  = (uint64_t)ictrll_r32_table(rxp512cnt,
						     port_offset[uni_port_id]);
	counter->rx1024 = (uint64_t)ictrll_r32_table(rxp1024cnt,
						     port_offset[uni_port_id]);
	counter->rx1519 = (uint64_t)ictrll_r32_table(rxp1519cnt,
						     port_offset[uni_port_id]);
	counter->rx_undersized_frames =
			  (uint64_t)ictrll_r32_table(undsize,
						     port_offset[uni_port_id]);

	counter->dma_write_error =
			  (uint64_t)ictrll_r32_table(dmawerr,
						     port_offset[uni_port_id]);
	counter->mac_error =
			  (uint64_t)ictrll_r32_table(macerr,
						     port_offset[uni_port_id]);

	return 0;
}

int ictrll_macerr_get(const uint8_t uni_port_id,
		       uint32_t *mac_error)
{
	if (uni_port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	*mac_error = ictrll_r32_table(macerr, port_offset[uni_port_id]);

	return 0;
}

/*
   ICTRL0.MAXSIZE0 = ONU_GPE_MAX_ETHERNET_FRAME_LENGTH
   ICTRL1.MAXSIZE0 = ONU_GPE_MAX_ETHERNET_FRAME_LENGTH
   ICTRL2.MAXSIZE0 = ONU_GPE_MAX_ETHERNET_FRAME_LENGTH
   ICTRL3.MAXSIZE0 = ONU_GPE_MAX_ETHERNET_FRAME_LENGTH
*/
/*@ #FAITHFUL-999zzzx8: the ORACLE's ICTRLL MAXSIZE0 value, 0x2706 = 9990 -- the on-chip PHY
   hardware limit. Deliberately NOT ONU_GPE_MAX_ETHERNET_FRAME_LENGTH: that macro is also an
   ioctl acceptance bound (see the call site). */
#define ICTRLL_MAXSIZE_HW 9990

STATIC void ictrll_basic_init(const uint32_t i)
{
	uint32_t cfg;

	/*
	   Register CTRL
	   - RAW mode disabled
	   - Broadcast Filter for Raw Mode disabled
	   - Debug Mode  disabled
	   - ICTRL disabled
	 */
	ictrll_w32_table(0, ctrl, port_offset[i]);

	/*
	   Register DMAW_CFG
	   - Queue for Alloc commands = 1
	   - Queue for Free commands = 1
	   - 32 wait cycles
	 */
	cfg = ICTRLL_DMAW_CFG_ALLOCQ | ICTRLL_DMAW_CFG_FREEQ;
	set_val(cfg, 0x20, ICTRLL_DMAW_CFG_LSARLMT_MASK,
		ICTRLL_DMAW_CFG_LSARLMT_OFFSET);
	ictrll_w32_table(cfg, dmaw_cfg, port_offset[i]);

	/* Ethernet DA (high adr) = 0 */
	ictrll_w32_table(0, rawda1, port_offset[i]);
	/* Ethernet DA (low adr) = 0 */
	ictrll_w32_table(0, rawda0, port_offset[i]);

	/*@ #FAITHFUL-999zzzx8: the ORACLE writes 9990 (0x2706) to this register, not 2047.
	   DATA: ictrll_init @0x590c0 does `addiu $5,$zero,0x2706` @0x59164 into an
	   onu_register_write @0x59168 (a4_specs/W140/W145 flagged the divergence; re-derived
	   here). Ours wrote ONU_GPE_MAX_ETHERNET_FRAME_LENGTH = 2047 (0x7ff), capping the
	   ICTRLL receive size at ~2 KB where stock accepts the full 9990-byte hardware limit.

	   ⛔⛔ A LOCAL CONSTANT, NOT A CHANGE TO THE SHARED MACRO -- this is r123's
	   'a constant with TWO meanings' hazard, and widening the #define would have been the
	   wrong fix. `ONU_GPE_MAX_ETHERNET_FRAME_LENGTH` has FOUR functional uses, and one of
	   them is an IOCTL INPUT-VALIDATION BOUND: drv_onu_lan.c rejects
	   `param->max_frame_size > ONU_GPE_MAX_ETHERNET_FRAME_LENGTH`. Setting the macro to 9990
	   would silently WIDEN what userland may request, and at the time the oracle's bound on
	   that path had NOT been measured.
	   ⇒ #FAITHFUL-999zzzzt4 (W325 wave 4) MEASURED IT: lan_port_cfg_set @0x44850 accepts <= 9990
	   (`sltiu $2,$20,0x2707' @0x44a78/@0x44ab0), and ictrlg_init @0x581f4 writes 0x2706 too. All
	   functional uses of the macro are 9990 in the oracle, so the macro is now 9990; this local
	   define stays as the register's documented value and equals it.

	   ⚠ THE 2047 WAS NEVER OURS, AND ITS STATED REASON HAD EXPIRED: drv_onu_resource.h carried the
	   upstream 4.5.0 comment 'FIXME: with the value 9990 the structures gpe_eth_rcv and
	   gpe_eth_send get too big for using in ioctl interface definition', and NEITHER struct
	   exists anywhere in our tree. 999zzzzt4 replaced that comment and the 2047 with the
	   oracle's 9990, so the cap is gone at every use, the acceptance bound included.
	   ⚠ ictrlg's own MAXSIZE0 and its pdu_size_max[8] use the same macro; they were NOT changed
	   by 999zzzzx8 (the ICTRLG write was unmeasured then) and follow the macro since 999zzzzt4,
	   which measured ictrlg_init @0x581f4 = 0x2706. */
	ictrll_w32_table(ICTRLL_MAXSIZE_HW, maxsize, port_offset[i]);

	/* Initialize all counters = 0 */
	ictrll_w32_table(0, rxbcnth, port_offset[i]);
	ictrll_w32_table(0, rxbcntl, port_offset[i]);
	ictrll_w32_table(0, ovrsize, port_offset[i]);
	ictrll_w32_table(0, dmawerr, port_offset[i]);
	ictrll_w32_table(0, macerr, port_offset[i]);
	/*@ #FAITHFUL-999s (#92): THE 23rd REGISTER WRITE, absent until now.
	   ORACLE ictrll_init @0x59054 makes 23 onu_register_write calls; ours made 22. The offset
	   diff named the missing one: 0x84 = pdc, and it sits exactly here, between macerr (0x80)
	   and rxpcnt (0x90), in the counter-clearing block.
	   ⚠ NOT COSMETIC: pdc is LIVE in our tree. ictrll_pdc_get() reads offset 0x84 and
	   lan_total_counter_get (drv_onu_gpe.c) sums ictrll_pdc_get(i) over all four UNIs into
	   out->errors_sent, an OMCI-reported field. Every other counter in this block was zeroed
	   at init and this one was not, so errors_sent carried pre-init residue and survived a LAN
	   port re-init. Invisible on a cold boot (hardware reset leaves it 0); visible after any
	   re-init.
	   ⭐ HOW IT HID: ictrll_init is 64 B in ours vs 556 B in the oracle, which ko_audit's
	   SIZE dimension flagged as "88% of the body unaccounted for". That was a DECOMPOSITION
	   artefact — the oracle inlines the register block, we call ictrll_basic_init, and the
	   transitive total is 64 + 496 = 560 vs 556. Size RANKS, it never PROVES. The real defect
	   was a call-COUNT difference (22 vs 23), which ko_audit cannot see because it compares
	   callee SETS, not multisets (#163) — and ictrll_basic_init has no same-name oracle symbol
	   at all (#156's blind spot), so nothing was ever going to compare it automatically. */
	ictrll_w32_table(0, pdc, port_offset[i]);
	ictrll_w32_table(0, rxpcnt, port_offset[i]);
	ictrll_w32_table(0, rxp64cnt, port_offset[i]);
	ictrll_w32_table(0, rxp65cnt, port_offset[i]);
	ictrll_w32_table(0, rxp128cnt, port_offset[i]);
	ictrll_w32_table(0, rxp256cnt, port_offset[i]);
	ictrll_w32_table(0, rxp512cnt, port_offset[i]);
	ictrll_w32_table(0, rxp1024cnt, port_offset[i]);
	ictrll_w32_table(0, rxp1519cnt, port_offset[i]);
	ictrll_w32_table(0, undsize, port_offset[i]);

	/* Disable all interrupts */
	ictrll_w32_table(0, irncr, port_offset[i]);
	ictrll_w32_table(0, irnicr, port_offset[i]);
	ictrll_w32_table(0, irnen, port_offset[i]);
}

void ictrll_enable(const uint16_t port_id, const bool value)
{
	ictrll_w32_table_mask(	ICTRLL_CTRL_ACT_EN,
				value ? ICTRLL_CTRL_ACT_EN : 0,
				ctrl, port_offset[port_id]);
}

bool ictrll_is_enabled(const uint16_t port_id)
{
	return (ictrll_r32_table(ctrl,
				 port_offset[port_id]) & ICTRLL_CTRL_ACT_EN) ?
		true : false;
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_debug_mode_set(const uint16_t port_id, const bool value)
{
	ictrll_w32_table_mask(ICTRLL_CTRL_DBG_EN,
			      value ? ICTRLL_CTRL_DBG_EN : 0, ctrl,
			      port_offset[port_id]);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_debug_mode_get(const uint16_t port_id, bool *value)
{
	*value = (ictrll_r32_table(ctrl, port_offset[port_id]) &
				ICTRLL_CTRL_DBG_EN) ? true : false;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_bc_mode_set(const uint16_t port_id, const bool value)
{
	ictrll_w32_table_mask(ICTRLL_CTRL_BC_EN, 
			      value ? ICTRLL_CTRL_BC_EN : 0, ctrl,
			      port_offset[port_id]);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_bc_mode_get(const uint16_t port_id, bool *value)
{
	*value = (ictrll_r32_table(ctrl, port_offset[port_id]) &
				ICTRLL_CTRL_BC_EN) ? true : false;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

void ictrll_max_size_pdu_type0_set(const uint16_t port_id, const uint16_t value)
{
	ictrll_w32_table(value, maxsize, port_offset[port_id]);
}

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_max_size_pdu_type0_get(const uint16_t port_id, uint16_t *value)
{
	*value =
	    (ictrll_r32_table(maxsize, port_offset[port_id]) &
	     ICTRLL_MAXSIZE0_SIZE_MASK) >> ICTRLL_MAXSIZE0_SIZE_OFFSET;
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_interrupt_mask_set(const uint16_t port_id, const uint32_t value)
{
	ictrll_w32_table(value, irnen, port_offset[port_id]);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_interrupt_set(const uint16_t port_id, const uint32_t value)
{
	ictrll_w32_table(value, irnicr, port_offset[port_id]);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void ictrll_interrupt_get(const uint16_t port_id, uint32_t *value)
{
	*value = ictrll_r32_table(irncr, port_offset[port_id]);
}
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#if defined(INCLUDE_DUMP)

void ictrll_dump(struct seq_file *s)
{
	int32_t i;

	/*@ #FAITHFUL-999zzzzgb: 7.5.1's ictrll_dump @0x59654 prints a leading
	   "lan" column and does NOT repeat rxpcnt -- ours printed rxpcnt twice
	   (a 4.5.0 copy-paste) and omitted the lan column, so both sides landed
	   on twelve columns for different reasons.  Header verified byte-for-byte
	   against the oracle's own $LC0 at .rodata.str1.4+0x163c0.  Same 3->0
	   loop and same 3-i "lan" label as octrll_dump; see the note there. */
	seq_printf(s, "lan,  ictrll,    ctrl,dmaw_cfg,  rxpcnt, maxsize, "
			  "ovrsize, undsize, dmawerr,  macerr,     pdc,  "
			  "irnicr\n");
	for (i = ONU_GPE_MAX_ETH_UNI - 1; i >= 0; i--) {
		if (sys_gpe_hw_is_activated(SYS_GPE_ACT_LAN0_SET << i) == 0) {
			seq_printf(s, "ictrll%d not activated\n", i);
			continue;
		}
		seq_printf(s, " %02u,",
			   (uint32_t)(ONU_GPE_MAX_ETH_UNI - 1 - i));
		seq_printf(s, "%08x,", ictrll_adr_table(ctrl, port_offset[i]));
		seq_printf(s, "%08x,", ictrll_r32_table(ctrl, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(dmaw_cfg, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(rxpcnt, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(maxsize, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(ovrsize, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(undsize, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(dmawerr, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(macerr, port_offset[i]));
		seq_printf(s, "%08x,",
			   ictrll_r32_table(pdc, port_offset[i]));
		seq_printf(s, "%08x\n",
			   ictrll_r32_table(irnicr, port_offset[i]));
	}
}

#endif
