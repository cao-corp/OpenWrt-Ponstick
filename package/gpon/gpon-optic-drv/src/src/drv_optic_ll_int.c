/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, PMA INT Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_INT_INTERNAL Interrupt Module - Internal
   @{
*/
#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_gpio.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_pll.h"

#include "drv_optic_reg_pma_int200.h"
#include "drv_optic_reg_pma_inttx.h"
#include "drv_optic_reg_pma_intrx.h"
#include "drv_optic_reg_pma.h"

#if defined(LINUX) && !defined(OPTIC_SIMULATION)
DEFINE_SPINLOCK(irq_lock);
#endif

/*@ #FAITHFUL-PORT(646 write-only removed) — TASKS #646, W864 §4.2: the ours-only rogue-interrupt counters `int_cnt[4]` are gone.
   They were 4.5.0 bookkeeping incremented in the BP0BA / BP0IBA arms below and read only by
   optic_ll_int_counter_get, which had no caller (.rel.pdr only, not exported); 7.5.1 has neither
   (its optic_ll_int_bosa_handle @0x1a13c stores only to the caller's alarm word and the PMA
   registers). Removed with them: the `callback_isr` parameter of the two handlers below — its only
   setter, optic_isr_register, had no caller either, so every call passed NULL and printed. */

static enum optic_errorcode optic_ll_int_reset ( struct optic_interrupts *irq )
{
	irq->signal_overload = false;
	irq->signal_valid = false;
	irq->signal_lost = false;

	irq->rx_lock_lost = false;

	irq->tx_overcurrent = false;
	irq->tx_p0_interburst_alarm = false;
	irq->tx_p0_intraburst_alarm = false;
	/*
	irq->tx_p1_interburst_alarm = false;
	irq->tx_p1_intraburst_alarm = false;
	*/
	irq->tx_bias_limit = false;
	irq->tx_mod_limit = false;

	irq->temp_alarm_yellow = false;
	irq->temp_alarm_red = false;

	/*@ 7.5.1: the four THRESHOLD alarms are part of the same reset.
	   The oracle's optic_alarm_state_reset (mod_optic.ko @0x13368) does NOT clear
	   per-tested-bit: after announcing each set bit it wipes the WHOLE 32-bit alarm
	   word at ctrl+0x8f4 unconditionally, with four byte stores
	   (sb $zero, 0x8f4/0x8f5/0x8f6/0x8f7 @0x134ac-0x134b8). Bits 26/25/24/23 of that
	   word ARE rx_threshold_high / rx_threshold_low / tx_threshold_high /
	   tx_threshold_low (established independently by patches 690 and 770 with
	   dual-witness bit<->alarm-code evidence), so they fall inside the oracle's wipe.
	   ⇒ These are ORACLE state we were failing to clear, not fields of our own
	   invention. Without this, a latched threshold alarm survives every reset path:
	   the only other assignments to these four are inside optic_check_rx_alarm /
	   optic_check_tx_alarm's own hysteresis, which is measurement-driven and never
	   a reset. Fixing it here reaches BOTH wired call sites at once — the
	   FIO_BOSA_ALARM_STATUS_CLEAR ioctl (via bosa_alarm_status_clear, which
	   tail-calls this function) and the optic_bosa_tx_enable path (via the copy GCC
	   inlines into our optic_alarm_state_reset).
	   ⛔ tx_p1_interburst_alarm / tx_p1_intraburst_alarm above stay commented out on
	   purpose: that is a separate, pre-existing P1-lane omission, NOT part of this
	   fix, and #240 explicitly scopes it out. */
	irq->rx_threshold_high = false;
	irq->rx_threshold_low = false;
	irq->tx_threshold_high = false;
	irq->tx_threshold_low = false;

	return OPTIC_STATUS_OK;
}

/*@* One row of the oracle's compile-time-unrolled announce table.
    7.5.1 builds a 12-entry `{u8 flag; u32 code}` array on the STACK (`sp+0x10..sp+0x70`, stride 8)
    from the single 32-bit shadow word at `ctrl+0x8f4`; there is no `.rodata` table, so the map can
    only be read off the twelve `ext`/`li` pairs.  W73 re-derived all twelve individually and
    CONFIRMED the earlier OPTIC_ALARM_SUBSYSTEM spec's map, 18 of 18 claims, 0 refuted. */
struct optic_alarm_announce {
	/** offsetof() into struct optic_interrupts — the bool this bit lives in on our side */
	unsigned int member_off;
	/** the alarm code 7.5.1 announces for it */
	uint32_t code;
	/*@* the oracle's bit position in ctrl+0x8f4, for the record */
	unsigned int bit;
};

#define OPTIC_ALARM_ROW(m, c, b) \
	{ (unsigned int) offsetof(struct optic_interrupts, m), (c), (b) }

/* The order is the ORACLE's table order (stack slot ascending), not bit order — the slots run
   14, 13, 29, 26, 25, 24, 23, 16, 22, 20 and it announces them in exactly that sequence. */
static const struct optic_alarm_announce optic_alarm_table[] = {
	OPTIC_ALARM_ROW(temp_alarm_yellow,      5, 14),
	OPTIC_ALARM_ROW(temp_alarm_red,         6, 13),
	OPTIC_ALARM_ROW(signal_lost,           12, 29),
	OPTIC_ALARM_ROW(rx_threshold_high,     10, 26),
	OPTIC_ALARM_ROW(rx_threshold_low,      11, 25),
	OPTIC_ALARM_ROW(tx_threshold_high,      8, 24),
	OPTIC_ALARM_ROW(tx_threshold_low,       9, 23),
	OPTIC_ALARM_ROW(tx_bias_limit,          7, 16),
	OPTIC_ALARM_ROW(tx_p0_interburst_alarm, 3, 22),
	OPTIC_ALARM_ROW(tx_p0_intraburst_alarm, 1, 20),
};

/*@*
	Announce every latched alarm, then clear the whole latch set.

	#FAITHFUL-PORT 7.5.1 `optic_alarm_state_reset` @0x13368 (376 B).  Ours was a 68-byte
	one-liner that called `optic_ll_int_reset` and announced NOTHING — so every consumer of the
	alarm event FIFO (id 4) missed the whole "these alarms were latched and are now being
	cleared" sequence that stock emits on a state change, an alarm-status clear, and a TX enable.
	Callers in the oracle: `optic_state_set` @0x18b0, `bosa_alarm_status_clear` @0xf308,
	`optic_bosa_tx_enable` @0xf5c8 — all pass a0 only and all CHECK the return.

	🔴🔴 THE CLEAR IS CONDITIONAL, AND THIS IS THE ONE THING A PORT GETS WRONG.  The error path
	`j 0x134c0` @0x13490 **jumps PAST** the clear, so a non-zero `optic_alarm` return (ring full,
	-1) leaves the bitmap **INTACT** — only loop completion (`beq $16,$17,0x134ac`) reaches it.
	⇒ `return ret;` from inside the loop, and clear ONLY after it finishes.

	🔴 AND THE CLEAR IS ALL 32 BITS, not the announced ten.  The oracle does FOUR byte stores
	`sb $zero` at 0x8f4/0x8f5/0x8f6/0x8f7 (@0x134ac-0x134b8), which wipes the 20 bits the table
	never announces as well.  Ours clears through optic_ll_int_reset, which assigns 15 of
	struct optic_interrupts' 17 bools — all but tx_p1_interburst_alarm / tx_p1_intraburst_alarm.
	That is equivalent only because nothing sets those two: their only writers in this file are
	inside `#if 0`.  Enabling those writers would need the two clears as well.

	⬜ TEN ROWS, NOT TWELVE, and the omission is deliberate and behaviour-preserving.  The oracle's
	table also carries bit 18 -> code 13 (`rogue_onu_p0`) and bit 17 -> code 14 (`rogue_onu_p1`),
	but W73's per-bit write census (method and span stated, all 8 writers examined) finds
	**bits 17, 18, 19 and 21 are NEVER WRITTEN by 7.5.1** — so codes 13 and 14 are UNREACHABLE
	there and those two slots can never fire.  We have no producer for them either, so including
	them would add two rows whose flag is always false: identical behaviour, two more lines.
	Stated rather than silently dropped.
	⚠ Bit 20's row IS kept: it is written (`optic_ll_int_bosa_handle`, `pma_inttx` status bit 2)
	and its string is "P0 Intraburst Alarm -> TX Disabled".  It has NO ABI status field, which is
	why it appears here and not in `struct optic_bosa_alarm`.
*/
enum optic_errorcode optic_alarm_state_reset ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(optic_alarm_table); i++) {
		const bool *flag = (const bool *) ((const char *)
				&(p_ctrl->state.interrupts)
				+ optic_alarm_table[i].member_off);

		if (*flag == false)
			continue;

		/*@ oracle @0x13464-0x1346c: val = 0 (`move $6,$zero'), a1 = the row's code in the
		   jal's DELAY SLOT.  The stack element is NOT written back. */
		ret = optic_alarm ( p_ctrl, optic_alarm_table[i].code, 0 );
		if (ret != OPTIC_STATUS_OK) {
			/*@ #FAITHFUL-999zzzzzzzzzzc3 oracle @0x13478-0x1348c: level 2,
			   a2 = this row's alarm code, a3 = optic_alarm's return.  The
			   format carries no percent-s, so unlike most of its neighbours
			   in this module it takes NO __func__ argument. */
			OPTIC_DEBUG_ERR("alarm %d reset failed, ret=%d",
					optic_alarm_table[i].code, ret);
			return ret;		/* the clear is SKIPPED — see the header */
		}
	}

	return optic_ll_int_reset ( &(p_ctrl->state.interrupts) );
}

enum optic_errorcode optic_ll_int_all_set ( const enum optic_activation mode )
{
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	unsigned long flags;
#endif
	/*@ 7.5.1 REWRITES THE MASKS ON EVERY CALL -- the oracle has NO such guard.
	 * 4.5.0 memoised on a `static mode_old` and returned OPTIC_STATUS_OK without
	 * touching hardware when the mode repeated. The oracle's optic_ll_int_all_set
	 * (mod_optic.ko 0x1a050, 0x60 bytes, a leaf) is two arms and nothing else: on
	 * arg0 == 1 it writes pma_intrx+0x8 = 1 (0x1a074) and pma_inttx+0x8 = 0x43
	 * (0x1a080, in the delay slot of the j at 0x1a07c); otherwise it writes both
	 * to 0. There is no early return and no static.
	 * ⭐ WHY IT MATTERS HERE, not merely as fidelity: the 0x43 write is ABSOLUTE and
	 * that is deliberate -- it DESTROYS the rogue/mpd enables (bits 2 and 4) that
	 * optic_ll_mpd_rogue_int_set installs. optic_bosa_tx_enable performs exactly
	 * that pair (oracle 0xf610 then 0xf618), and our optic_bosa_tx_enable already
	 * carries the ported call with the oracle offset in its comment -- so the
	 * memoisation was SILENTLY DEFEATING that patch whenever the mode was already
	 * OPTIC_ENABLE, which at runtime it usually is. Removing the guard is what makes
	 * the existing faithful call actually execute.
	 * ⚠ enum optic_activation is exactly {OPTIC_DISABLE, OPTIC_ENABLE} = {0,1}, and
	 * the oracle's five call sites pass only 0 or 1, so the `default:` arm below is
	 * unreachable by type -- it is NOT a divergence from the oracle's two arms. */
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_lock_irqsave(&irq_lock, flags);
#endif

	switch (mode) {
	case OPTIC_ENABLE:
		pma_intrx_w32 ( OPTIC_INTRX_SET , irnen);
		/* rogue interrupts are separately set */
		pma_inttx_w32 (PMA_INTTX_IRNCR_MODL | PMA_INTTX_IRNCR_BIASL |
			PMA_INTTX_IRNICR_OV, irnen);
		break;
	case OPTIC_DISABLE:
		pma_intrx_w32 ( OPTIC_INTRX_RESET , irnen);
		pma_inttx_w32 ( OPTIC_INTTX_RESET , irnen);
		break;
	default:
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
		spin_unlock_irqrestore(&irq_lock, flags);
#endif
		return OPTIC_STATUS_POOR;
	}

#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_unlock_irqrestore(&irq_lock, flags);
#endif
	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_int_omu_handle ( const enum optic_irq_type type,
					       const uint8_t signal_detect_port,
					       struct optic_interrupts *irq )
{
	switch (type) {
	case OPTIC_IRQ_TYPE_GPIO_SD:
		/*@ #FAITHFUL-PORT(473 sd sample) — 999zzzzzzzzzzl95, W610 §0x1a0b0: 7.5.1 samples the pin
		   with optic_gpio_get(port) (@0x1a0c0) — no port validation and no error return — and
		   always updates the flags, the CDR BPD and the print. Ours went through
		   optic_ll_gpio_signaldetect_get, whose port check returned -0xfa1 BEFORE any of that for
		   a port userland set with omu_cfg_set (stored unvalidated on both sides). */
		if (optic_gpio_get ( signal_detect_port )) {
			irq->signal_valid = true;
			irq->signal_lost = false;

			optic_ll_rx_cdr_bpd ( OPTIC_ENABLE );
			OPTIC_DEBUG_WRN("IRQ gpio: Signal Detect");
		} else {
			irq->signal_valid = false;
			irq->signal_lost = true;
			irq->rx_lock_lost = true;

			optic_ll_rx_cdr_bpd ( OPTIC_DISABLE );
			OPTIC_DEBUG_WRN("IRQ gpio: Loss Of Signal");
		}

		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_int_omu_get ( const bool signal_detect_avail,
					    struct optic_interrupts *irq,
					    uint32_t *loss_of_signal,
					    uint32_t *loss_of_lock )
{
	enum optic_errorcode ret;

	if ((loss_of_signal == NULL) || (loss_of_lock == NULL))
		return OPTIC_STATUS_ERR;

	if (signal_detect_avail == false) {
		*loss_of_signal = true;
		*loss_of_lock = true;
		return OPTIC_STATUS_OK;
	}

	*loss_of_signal = irq->signal_lost;

	/* get LOL status */
	if (irq->signal_valid == true) {
		ret = optic_ll_rx_lol_get ( &(irq->rx_lock_lost) );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		*loss_of_lock = irq->rx_lock_lost;
	} else {
		*loss_of_lock = true;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_int_bosa_handle ( const enum optic_irq_type type,
					        const uint16_t thresh_cw_los,
					        const uint16_t thresh_cw_ovl,
					        struct optic_interrupts *irq )
{
	uint32_t reg, mask;

	switch (type) {
	/*@ pma_int200 (0xBDD00700) REMOVED — stock never maps this page. Three independent
	 * witnesses on the ORACLE mod_optic: (1) it has 9 register bases and pma_int200 is
	 * not among them; (2) its __request_region windows are [0x000,0x400) [0x600,0x620)
	 * [0x720,0x730) [0x740,0x750), leaving 0x620..0x71F a HOLE; (3) its optic_probe
	 * resource-name strings are only "optic|pma_intrx" and "optic|pma_inttx" — ours
	 * added "optic|pma_int200". The symbol pma_int200 does not exist in the oracle at
	 * all, and its optic_ll_int_bosa_handle has exactly three arms (0=RX, 1=TX, else
	 * -0xfa1) touching only 0x720/0x728/0x740/0x748.
	 * Patch 210 had already dropped the pma_200 entry from optic_irq_tbl_bosa[], so no
	 * handler was registered; this removes the register traffic and the mapping too.
	 * Spec: port_scoping/OPTIC_INT_ALL_SET_ORACLE_SPEC_2026-08-18.md */
	case OPTIC_IRQ_TYPE_INTRX:
		reg = pma_intrx_r32 ( irncr );
		if (reg & PMA_INTRX_IRNCR_LOL) {
			pma_intrx_w32_mask ( PMA_INTRX_IRNCR_LOL, 0, irnen);

			irq->rx_lock_lost = true;

			OPTIC_DEBUG_WRN("IRQ INTRX: Loss Of Lock");
		}
		pma_intrx_w32 ( reg, irncr );
		/*@ #FAITHFUL-DEVIATION(rx event counters) — W954: count the loss-of-lock interrupt (7.5.1's print is level 1,
		   silent by default). After the acknowledge: the mask / ack writes are unchanged. */
		if (reg & PMA_INTRX_IRNCR_LOL)
			optic_rx_event_note ( OPTIC_RXEV_INTRX_LOL, (int32_t)reg, 0, 0, 0 );
		break;
	case OPTIC_IRQ_TYPE_INTTX:
		reg = pma_inttx_r32 ( irncr );
		mask = 0;
		if (reg & PMA_INTTX_IRNCR_OV) {
			mask |= PMA_INTTX_IRNCR_OV;

			irq->tx_overcurrent = true;

			OPTIC_DEBUG_WRN("IRQ INTTX: Overcurrent");
		}
#if 0
		/* disabled for further investigation */
		if (reg & PMA_INTTX_IRNCR_BP1IBA) {
			mask |= PMA_INTTX_IRNCR_BP1IBA;

			irq->tx_p1_interburst_alarm = true;

			OPTIC_DEBUG_WRN("IRQ INTTX: P1 Interburst Alarm");
		}
		if (reg & PMA_INTTX_IRNCR_BP1BA) {
			mask |= PMA_INTTX_IRNCR_BP1BA;

			irq->tx_p1_intraburst_alarm = true;

			OPTIC_DEBUG_WRN("IRQ INTTX: P1 Intraburst Alarm");
		}
#endif
		if (reg & PMA_INTTX_IRNCR_BP0IBA) {
			mask |= PMA_INTTX_IRNCR_BP0IBA;
			irq->tx_p0_interburst_alarm = true;

			optic_ll_pll_rogue();
			/* byte-for-byte 7.5.1: no prefix, no suffix. The oracle's
			   literal is exactly "P0 Interburst Alarm -> TX Disabled"
			   (one NUL-bounded occurrence in mod_optic.ko); our
			   " (Dualloop switched off) " tail was ours-only, and
			   "Dualloop" occurs ZERO times in the whole oracle. */
			OPTIC_DEBUG_ERR("P0 Interburst Alarm -> TX Disabled");
		}
		if (reg & PMA_INTTX_IRNCR_BP0BA) {
			mask |= PMA_INTTX_IRNCR_BP0BA;
			irq->tx_p0_intraburst_alarm = true;

			optic_ll_pll_module_set (OPTIC_PLL_TX, OPTIC_DISABLE);
			/* The oracle's literal has NO "OPTIC " prefix, and this
			   file's own comment above optic_alarm_state_reset already
			   said so ("its string is \"P0 Intraburst Alarm -> TX
			   Disabled\"") while the code disagreed with it. */
			OPTIC_DEBUG_ERR("P0 Intraburst Alarm -> TX Disabled");
		}
		if (reg & PMA_INTTX_IRNCR_BIASL) {
			mask |= PMA_INTTX_IRNCR_BIASL;

			irq->tx_bias_limit = true;

			/* SILENT, like 7.5.1. The oracle's INTTX handler carries exactly
			   THREE literals -- "IRQ INTTX: Overcurrent",
			   "P0 Interburst Alarm -> TX Disabled" and
			   "P0 Intraburst Alarm -> TX Disabled" -- and handles the BIASL
			   and MODL bits with no message at all ("Bias Limit" and
			   "Modulation Limit" both occur ZERO times in mod_optic.ko,
			   positive control "IRQ INTTX" = 1 in the same sweep).
			   ⛔ The STATE UPDATE STAYS: irq->tx_bias_limit and the mask bit
			   are the behaviour; only the ours-only print goes. */
		}
		if (reg & PMA_INTTX_IRNCR_MODL) {
			mask |= PMA_INTTX_IRNCR_MODL;

			irq->tx_mod_limit = true;

			/* SILENT, like 7.5.1 -- see the BIASL block above. */
		}

		pma_inttx_w32_mask (mask, 0, irnen);
		pma_inttx_w32 ( reg, irncr );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-FIX(lol live in bosa mode) — #599 (W772 items 4+3, DEVIATIONS §C `lol live in bosa
   mode`; OMU-mode precedent W333 §5).  7.5.1's BOSA-mode loss-of-lock is a one-way latch: the ISR
   (optic_ll_int_bosa_handle, INTRX arm above) sets rx_lock_lost, MASKS the INTRX LOL enable and
   never clears either in service, so after any dark boot or fibre pull LOL reads "lost" on a
   working O5 link (MEASURED r565: loss_of_lock=1 for ~20 min of working O5) until the next
   bring-up.  In OMU mode the oracle already samples LOL live (optic_omu_alarms_get ->
   optic_ll_rx_lol_get, W333 §5); this gives BOSA mode the same self-clearing, in OUR narrowed
   form — polled at the existing measure tick (optic_check_rx_alarm's LOS-clear arm), NO timer,
   NO new island entry (gate 2jo).

   ⛔ We re-arm the INTRX LOL ENABLE ONLY.  We NEVER write pma_inttx, and in particular never the
   oracle's absolute optic_ll_int_all_set(1) form (pma_inttx+8 = 0x43), which would wipe the
   rogue/mpd enables (bits 2/4) that optic_ll_mpd_rogue_int_set installs — Nokia's self-clearing
   LOL does exactly that and it is a defect we must not copy (W772 §4).

   Under irq_lock, as optic_ll_int_all_set is, because this RMWs pma_intrx+8 and the ISR touches
   the same register (W772 §4 risk iii).  The capture register (irncr) latches regardless of the
   enable mask, so reading it tells us whether an unlock occurred since the last ack:
     - LOL captured  -> ack it, reflect rx_lock_lost = true (lock still/again lost); the enable
                        stays masked (the ISR masked it), bounding the re-fire rate to <= 1/tick.
     - not captured  -> the receiver has re-locked: clear rx_lock_lost and re-arm the INTRX LOL
                        enable bit (invariant: flag clear => INTRX LOL armed; this also repairs an
                        unlock that fired between optic_bosa_init's arm and the state-9 reset,
                        which otherwise left the source masked with the flag clear — item 3). */
enum optic_errorcode optic_ll_int_lol_recheck ( struct optic_interrupts *irq )
{
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	unsigned long flags;
#endif
	uint32_t reg;

#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_lock_irqsave(&irq_lock, flags);
#endif
	reg = pma_intrx_r32 ( irncr );
	if (reg & PMA_INTRX_IRNCR_LOL) {
		pma_intrx_w32 ( PMA_INTRX_IRNCR_LOL, irncr );
		irq->rx_lock_lost = true;
	} else {
		irq->rx_lock_lost = false;
		pma_intrx_w32_mask ( PMA_INTRX_IRNCR_LOL, PMA_INTRX_IRNCR_LOL, irnen );
	}
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_unlock_irqrestore(&irq_lock, flags);
#endif
	/*@ #FAITHFUL-DEVIATION(rx event counters) — W954: LOL captured again while the interrupt was masked (outside
	   irq_lock: memory only; this function's one caller is the measure thread) */
	if (reg & PMA_INTRX_IRNCR_LOL)
		optic_rx_event_note ( OPTIC_RXEV_LOL_RECHECK, (int32_t)reg, 0, 0, 0 );
	return OPTIC_STATUS_OK;
}


/*@ ⬜ THERE IS DELIBERATELY NO optic_ll_int_poll HERE — #249, patch 999zzq.
   4.5.0 re-armed the pma_rx/pma_tx enable masks by POLLING from the measurement thread:
   once per mm_interval it re-enabled every source whose latched bool was false. The 7.5.1
   oracle has no such function (readelf: its only optic_ll_int_* symbols are
   optic_ll_int_bosa_handle, optic_ll_int_omu_handle and optic_ll_int_all_set) and re-arms
   at three explicit CALL SITES instead — optic_bosa_tx_enable, optic_bosa_init and
   bosa_alarm_status_clear, all three now ported. Do not re-add a poll: it would write the
   enable registers from a kthread that the oracle keeps out of them entirely, and it would
   silently paper over a missing re-arm at a call site. */



/*! @} */
/*! @} */
