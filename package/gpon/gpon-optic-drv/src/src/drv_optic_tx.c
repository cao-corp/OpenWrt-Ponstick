/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/**
   \file drv_optic_tx.c
   \remarks TX module.
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_tx.h"
#include "drv_optic_ll_tx.h"


/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_TX_INTERNAL Common TX Interface - Internal
   @{
*/

enum optic_errorcode optic_tx_init ( const enum optic_manage_mode mode,
				     const uint32_t pi_control,
				     const int16_t delay_tx_enable,
				     const bool bias_polarity,
				     const bool mod_polarity)
{
	enum optic_errorcode ret;

	/* set data to 0, set flip bit, init polarity */
	ret = optic_ll_tx_path_init (mode, !bias_polarity, !mod_polarity);

	/* PI CTRL set */
	optic_ll_tx_pi_set (pi_control);

	/*@ #FAITHFUL-PORT(473 tx fifo) — 999zzzzzzzzzzl3, W553: 7.5.1's optic_tx_init @0xe474 takes no disable
	   delay and no FIFO size; it programs CONSTANTS — optic_ll_tx_fifo_set(delay_enable, 0x10, 0x800) in
	   OMU mode (@0xe4c0-0xe4c8), (delay_enable, 0, 0x800) otherwise (@0xe4d4-0xe4dc). The 4.5.0
	   GPONSW-924 workaround (16 only on an A2x OMU with enable < 16, else the configured delay) and the
	   configured FIFO size are gone, and so are the two parameters that carried them: the oracle's signature
	   is (mode, pi_control, delay_enable, bias_polarity, mod_polarity) — ko_audit's arity axis reads 4 argument
	   registers + the stack there — and it makes TWO calls with constant arguments, as here. */
	if (mode == OPTIC_OMU)
		optic_ll_tx_fifo_set (delay_tx_enable, 0x10, 0x800);	/*@ @0xe4c0-0xe4c8 */
	else
		optic_ll_tx_fifo_set (delay_tx_enable, 0, 0x800);	/*@ @0xe4d4-0xe4dc */
	optic_ll_tx_delay_set (OPTIC_TX_DATA_DELAY, OPTIC_TX_INTRINSIC_DELAY);
	optic_ll_tx_powersave_set (OPTIC_DISABLE);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_TX == ACTIVE))
	optic_ll_tx_dump ();
#endif

	return ret;
}


/*@*
   Read one byte of BOSA transmitter status.
   #FAITHFUL-PORT 7.5.1 optic_tx_status_get @0xe428 (76 B).  Structural TWIN of
   optic_rx_status_get @0xe53c (drv_optic_rx.c) — the oracle emits the two adjacently and
   they differ only in which bosa getter and which struct they use.

   ⚠ THE OUTPUT IS **ONE BYTE**, not a word: the only store through the argument is
     `sb $3,0x0($16)` @0xe45c.  A uint32_t out-parameter would, on BIG-ENDIAN, place the 1
     in the FOURTH byte — the caller reads byte 0 with `lbu` and would see a permanent
     "TX is off" — and would clobber three bytes the caller owns.
   ⚠ NULL returns the LITERAL **-2** (@0xe460), not -1 — see OPTIC_STATUS_ERR_NULL.  That
     literal occurs exactly twice in the oracle and both are this guard shape (here and
     optic_rx_status_get @0xe574).
   ⚠ The reported byte is `(tx_enable != 0)` (`sltu $3,$zero,$3` @0xe454), i.e. a
     BOOLEANISED flag, not the raw word.  Word 0 of the callee's 24-byte struct is
     `tx_enable`, proven by bosa_tx_status_get's opening `memset(a1,0,0x18)`.
   ⚠ On a non-zero callee return the oracle propagates it VERBATIM and leaves *out
     untouched (`bnez $2,0xe464` @0xe44c skips the store).  There is no `move $2,$zero` on
     the success path — $2 is still the callee's 0 — so returning the callee's status
     rather than a hard OPTIC_STATUS_OK is what the oracle does.

   ⭐ THE STATUS IS NOT CACHED IN optic_control.  The oracle borrows ctrl+0x10 (our
     p_dev_head) purely as the ctx argument; the value is read LIVE FROM HARDWARE inside
     bosa_tx_status_get via optic_ll_fcsi_predriver_switch_get().  Do NOT satisfy this
     from a cached ctrl field.

   EXPORTED, and called by NOBODY inside mod_optic — the oracle's only relocation on it is
   its own __ksymtab entry.  #108: the oracle's mod_onu carries a matching UND symbol, so
   the IMPORT edge still needs mod_onu to call it; this half only makes the symbol exist.
*/
enum optic_errorcode optic_tx_status_get ( uint8_t *p_status )
{
	struct optic_control *p_ctrl = (struct optic_control *) &optic_ctrl[0];
	struct optic_device *p_dev = p_ctrl->p_dev_head;
	struct optic_bosa_tx_status status;
	enum optic_errorcode ret;

	if (p_status == NULL)
		return OPTIC_STATUS_ERR_NULL;

	/*@ #FAITHFUL-DEVIATION(optic export no device), W405 OR-02 / W418: the oracle passes
	   ctrl->p_dev_head (`lw $4,0x10(optic_ctrl)' @0xe440) unchecked to bosa_tx_status_get,
	   whose first load is p_dev->p_ctrl (`lw $17,0x1460($4)' @0x10488): with no /dev/optic0
	   open, mod_onu's PSM thread (state-10 poll) dereferences NULL. We return the oracle's
	   own NULL-argument code (-2, @0xe460); with a device open nothing changes. DEVIATIONS §A. */
	if (p_dev == NULL)
		return OPTIC_STATUS_ERR_NULL;

	ret = bosa_tx_status_get ( p_dev, &status );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*p_status = (status.tx_enable != false) ? 1 : 0;

	return OPTIC_STATUS_OK;
}

/*! @} */

/*! @} */
