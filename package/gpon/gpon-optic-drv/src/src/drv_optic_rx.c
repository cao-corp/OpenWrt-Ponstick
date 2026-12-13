/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/**
   \file drv_optic_rx.c
   \remarks RX module.
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_rx.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_tx.h"		/* optic_ll_tx_path_bert_get (OD2) */
#include "drv_optic_ll_sys_gpon.h"	/* optic_ll_sys_gpon_gtc_rx_reset (OD2) */


/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_RX_INTERNAL Common RX Interface - Internal
   @{
*/

enum optic_errorcode optic_rx_init ( const enum optic_manage_mode mode,
				     const bool dead_zone_elimination,
				     const uint8_t threshold_lol_clear,
				     const uint8_t threshold_lol_set,
				     const bool rx_polarity_regular,
				     int32_t *p_rx_offset )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_rx_type rx_mode;
	uint32_t temp;
	bool invert;

	if (p_rx_offset == NULL)
		return OPTIC_STATUS_ERR;

	switch (mode) {
	case OPTIC_OMU:
		ret = optic_ll_rx_cdr_init ( false, dead_zone_elimination );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_cdr_init: %d",
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}

		if (rx_polarity_regular == true)
			invert = false;
		else
			invert = true;

		rx_mode = OPTIC_RX_DATA_HIGH;
		break;
	case OPTIC_BOSA:
		ret = optic_ll_rx_cdr_init ( true, dead_zone_elimination );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_cdr_init: %d",
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}

		if (rx_polarity_regular == true)
			invert = true;
		else
			invert = false;

		rx_mode = OPTIC_RX_DATA_LOW;
		break;

	default:
		return OPTIC_STATUS_POOR;
	}

	/* thresholds */
	ret = optic_ll_rx_lolalarm_thresh_set ( threshold_lol_clear,
						threshold_lol_set );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_ll_rx_lolalarm_thresh_set: %d",
				ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/*@ flipping — #FAITHFUL-999zzzzzzzzzzd2 SILENT, because 7.5.1 HAS NOTHING TO SAY HERE.
	   The oracle's optic_ll_rx_flipinvert_set @0x1546c (180 B) is VOID: it never writes $2
	   (censused over the whole body, 0 hits for a $2 constant or move) and its single caller
	   discards nothing because there is nothing to discard.  So it cannot fail, and
	   optic_rx_init announces SEVEN failures with flipinvert not among them — its literals
	   are optic_ll_rx_cdr_init (x2), _lolalarm_thresh_set, _dac_set, _dac_sel,
	   _afectrl_config, _offset_cancel, _afectrl_set.
	   ⇒ Our six OPTIC_DEBUG_ERR calls were an ours-only family at LEVEL 2, i.e. six lines in
	   every boot log where stock is silent — the shape 999zzzzc6 removed from ssb_data_write.
	   ⚠ THE RETURN CHECK STAYS. Ours is not void: the `default:' arm returns OPTIC_STATUS_POOR
	   for an unknown channel. All six call sites pass a literal enum constant, so it is
	   unreachable by construction — and CLAUDE.md's own rule is that a bound which cannot fire
	   in correct operation does not need a voice. Keep the guard, drop the announcement.
	   ⭐ AND THE CALL-COUNT DIFFERENCE IS AN API SHAPE, NOT A DEFECT — this was filed as
	   TASKS #302 ("six times where 7.5.1 does it once") and the decode REFUTES it. The oracle's
	   ONE call programs all six registers inline: `|3' when inverting, `&~3 |1' otherwise, on
	   +0xac/+0xa8/+0xb8/+0xbc/+0xb0 (@0x15480-0x15504), plus `+0xc0 &= ~0x19' (@0x15508-0x15514).
	   Ours is a PER-CHANNEL API and the six call sites below are exactly those six registers:
	   DATA_LOW, DATA_HIGH, EDGE_FALL, EDGE_RISE, MONITOR, XTALK. Same registers, same values.
	   ⚠ `reg_effect --diff --root optic_rx_init' reports x4/x5 EXTRA reads and writes on those
	   addresses, and that is a PATH-INSENSITIVITY ARTEFACT, not a finding: --root expands each
	   of our six call sites through the WHOLE six-arm switch, so every register is counted six
	   times, while the oracle's single call contributes each once. The tool's own coverage line
	   flags it (ASYMMETRIC RESOLUTION, ours dyn-addr=8 against oracle 0). */
	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_DATA_LOW, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_DATA_HIGH, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_EDGE_FALL, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_EDGE_RISE, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_MONITOR, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_XTALK, false, false );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	/*@ #FAITHFUL-999zzzzzzzzzzh4 (W332 §4.2, TASKS #411): ORACLE optic_rx_init @0xe6a8-0xe6c8 re-applies the STORED
	   level to DAC index 0 (pma+0xAC = DATA_LOW) as (sign = v >= 0, coarse = abs(v) & 0xff, fine = 0).
	   Ours split the (now un-shifted) word as coarse = (v >> 8) & 0xff, fine = v & 0xff -- the
	   counterpart of the level << 8 store this patch removes in optic_ll_rx_offset_cancel. */
	temp = abs (*p_rx_offset);

	ret = optic_ll_rx_dac_set ( OPTIC_RX_DATA_LOW,
				    (*p_rx_offset >= 0) ? true : false,
				    temp & 0xFF, 0 );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_dac_set: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_ll_rx_dac_set ( OPTIC_RX_DATA_HIGH, true, 0, 0 );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_dac_set: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_ll_rx_dac_sel ( OPTIC_RX_DATA_LOW );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_dac_sel: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/* enable to GTC */
	ret = optic_ll_rx_afectrl_config ( OPTIC_RX_AFECTRL_RTERM,
					   OPTIC_RX_AFECTRL_EMP );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_afectrl_config: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	if ((mode == OPTIC_BOSA) && (*p_rx_offset == 0)) {
		/* AFE enable is part of rx offset correction */
		ret = optic_ll_rx_offset_cancel ( rx_mode, p_rx_offset );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_offset_cancel: %d",
					 ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
	} else {
		ret = optic_ll_rx_afectrl_set ( OPTIC_ENABLE, false );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_afectrl_set: %d",
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
	}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_RX == ACTIVE))
	optic_ll_rx_dump ();
#endif

	return ret;
}


/*@*
   Enable or disable the BOSA receiver.
   #FAITHFUL-PORT 7.5.1 optic_rx_enable @0xe520 (28 B) — a two-way TAIL-CALL dispatcher.

   ⚠ The test is FULL-WIDTH: oracle 0xe524 `beqz $4` with no `andi …,0xff` and no `seb`
     anywhere in the 28-byte span, so ANY non-zero value (0x100 included) enables.  A
     `bool`/`uint8_t` parameter would narrow it and diverge for callers passing a wide flag.
   ⚠ The handle load `lw $2,0x10($2)` @0xe528 sits in the `beqz` DELAY SLOT, so it happens
     on BOTH legs — hence it is hoisted above the branch here too.

   EXPORTED WITH NO CONSUMER ANYWHERE IN THE STOCK MODULE SET — measured 2026-09-02, and
   this block previously named a consumer that does not exist.  It used to read "The
   consumer is mod_sfp_i2c (#6), which we do not have".  BOTH halves were wrong:
     · REFUTED: `readelf -sW <ko> | awk '$7=="UND"{print $8}'` over ALL SIX oracle modules
       (mod_onu, mod_optic, mod_onu_netdev, mod_sfp_i2c, mod_onu_led_trigger, drv_ifxos)
       finds ZERO importers of `optic_rx_enable`.  mod_sfp_i2c imports no `optic_*`/`onu_*`
       symbol at all.  Positive control on the same command: mod_onu_led_trigger's three
       real imports (`onu_get_stats`, `onu_get_by_name`, `onu_get_flags`) DO appear, so the
       probe sees imports when they exist.
     · STALE: mod_sfp_i2c IS ported (26 of 27 functions, gate 6v) — "we do not have" has
       been false since r193.
   ⇒ The export is ABI completeness for an out-of-set consumer (userland via a symbol
   lookup, or an out-of-tree module).  Keep it EXPORTED and keep the body faithful.
   ⚠ The operative caveat SURVIVES the refutation and is the reason this block is long:
   nothing in the stock set calls this, so **no bench probe of it is possible**.  Do not
   invent one; that was r148's P1 mistake.
*/
enum optic_errorcode optic_rx_enable ( const uint32_t enable )
{
	struct optic_control *p_ctrl = (struct optic_control *) &optic_ctrl[0];
	struct optic_device *p_dev = p_ctrl->p_dev_head;

	if (enable)
		return bosa_rx_enable ( p_dev );

	return bosa_rx_disable ( p_dev );
}

/*@*
   Read one byte of BOSA receiver status.
   #FAITHFUL-PORT 7.5.1 optic_rx_status_get @0xe53c (76 B).

   ⚠ THE OUTPUT IS **ONE BYTE**, not a word: the only store through the argument is
     `sb $3,0x0($16)` @0xe570.  A uint32_t out-parameter would overwrite three bytes the
     caller owns.
   ⚠ NULL returns the LITERAL **-2** (@0xe574), not -1 — see OPTIC_STATUS_ERR_NULL.
   ⚠ The reported byte is `(status_word0 != 0)` (`sltu $3,$zero,$3` @0xe568), i.e. a
     BOOLEANISED flag, not the raw word.  Word 0 of the callee's 32-byte struct is
     `rx_enable`, proven by bosa_rx_status_get's opening `memset(a1,0,0x20)`.
   ⚠ On a non-zero callee return the oracle propagates it VERBATIM and leaves *out
     untouched (`bnez $2,0xe578` @0xe560 skips the store).

   EXPORTED with NO consumer in the stock module set — same measured status as
   optic_rx_enable above (2026-09-02); the "mod_sfp_i2c-only consumer" this line used to
   claim was refuted by an all-six-module UND import sweep with a positive control.
*/
enum optic_errorcode optic_rx_status_get ( uint8_t *p_status )
{
	struct optic_control *p_ctrl = (struct optic_control *) &optic_ctrl[0];
	struct optic_device *p_dev = p_ctrl->p_dev_head;
	struct optic_bosa_rx_status status;
	enum optic_errorcode ret;

	if (p_status == NULL)
		return OPTIC_STATUS_ERR_NULL;

	/*@ #FAITHFUL-DEVIATION(optic export no device), W405 OR-02: the twin of optic_tx_status_get
	   (oracle @0xe53c; bosa_rx_status_get derefs p_dev->p_ctrl first). Same -2 (@0xe574). */
	if (p_dev == NULL)
		return OPTIC_STATUS_ERR_NULL;

	ret = bosa_rx_status_get ( p_dev, &status );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*p_status = (status.rx_enable != false) ? 1 : 0;

	return OPTIC_STATUS_OK;
}

/*@*
   Pulse-reset the RX PMA/AFE datapath: RX-AFE disable -> GTC-RX domain reset ->
   RX-AFE re-enable -- unless the TX BERT test path is active (then no-op).
   #FAITHFUL-PORT oracle mod_optic.ko 0xe588 optic_rx_pma_rx_data_reset (EXPORTED —
   in __ksymtab, so EXPORT_SYMBOL'd in drv_optic_linux.c). No caller inside mod_optic, as
   in the oracle; mod_onu imports it and calls it from onu_gtc_ds_handle (drv_onu_common.c,
   three sites: oracle @0x21630 / @0x216d4 / @0x21718). .ko-verified 3-step
   (bert_get -> skip-if-active; afectrl(DISABLE,0); gtc_rx_reset; afectrl(ENABLE,0)).
*/
enum optic_errorcode optic_rx_pma_rx_data_reset ( void )
{
	bool bert_active = false;

	optic_ll_tx_path_bert_get ( &bert_active );
	if (bert_active == true)
		return OPTIC_STATUS_OK;

	optic_ll_rx_afectrl_set ( OPTIC_DISABLE, false );
	optic_ll_sys_gpon_gtc_rx_reset ();
	optic_ll_rx_afectrl_set ( OPTIC_ENABLE, false );

	return OPTIC_STATUS_OK;
}


/*! @} */

/*! @} */
