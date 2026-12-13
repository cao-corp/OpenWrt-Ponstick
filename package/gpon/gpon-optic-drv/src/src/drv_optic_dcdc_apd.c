/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, DC/DC APD Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_DCDC_APD_INTERNAL DC/DC APD Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_dcdc_apd_interface.h"

#include "drv_optic_calc.h"
#include "drv_optic_dcdc_apd.h"
#include "drv_optic_ll_dcdc_apd.h"

/**
   Read apd configuration data into the context.
*/
enum optic_errorcode dcdc_apd_cfg_set ( struct optic_device *p_dev,
                                        const struct optic_dcdc_apd_config
                                        *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t i;
	uint32_t temp;
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-750: the oracle NORMALISES rather than copying --
	   `beqz $3, 0x125a4` stores literal 1 for any non-zero input and 0 otherwise
	   (dcdc_apd_cfg_set @0x12594-0x125a4). The measure-loop gate then tests
	   `== 1`, so a caller passing e.g. 2 must still enable. Reproduce both halves:
	   normalise here, compare against 1 there. */
	p_ctrl->config.dcdc_apd.enable = (param->enable != 0) ? 1 : 0;

	p_ctrl->config.dcdc_apd.v_ext = param->v_ext;

	for (i=0; i<2; i++)
		p_ctrl->config.dcdc_apd.r_diff[i] = param->r_diff[i];

       /* r_diff[1] = Rdiv_high
          r_diff[0] = Rdiv_low
          ext_att = (r_diff[1] + r_diff[0]) / r_diff[0] */

 	/*@ #FAITHFUL: the oracle calls optic_shift_u32 then optic_div_round_u32, checking each --
	   we wrote the shift as `<< K` and swallowed the divide's error in a wrapper.
	   Amount confirmed from the binary, not from the field name: `addiu $5,$zero,0x9` at
	   oracle 0x125ac == OPTIC_FLOAT2INTSHIFT_EXTATT (9), with `jal optic_shift_u32` at
	   0x125d4 and the SUM computed in that jal's DELAY SLOT (0x125d8 `addu $4,$4,$3`), so the
	   sum is the shift's first argument exactly as below. Error handling is the oracle's own:
	   `lw $17,0x10($sp)` / `bnez $17` at 0x125dc-0x125e0 = an early return.
	   ⭐ THE DIVIDE'S -4701 ARM IS GENUINELY REACHABLE: the divisor is `r_diff[0]`, a config
	   value, so an unprogrammed 0 used to yield a silent 0 ext_att with OPTIC_STATUS_OK. */
	temp = optic_shift_u32 ( p_ctrl->config.dcdc_apd.r_diff[0] +
				 p_ctrl->config.dcdc_apd.r_diff[1],
				 OPTIC_FLOAT2INTSHIFT_EXTATT, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_div_round_u32 ( temp,
				     p_ctrl->config.dcdc_apd.r_diff[0], &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	p_ctrl->config.dcdc_apd.ext_att = (uint16_t) temp;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_DCDC_APD] = true;
	optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return OPTIC_STATUS_OK;
}

/**
   Returns apd configuration.
*/
enum optic_errorcode dcdc_apd_cfg_get ( struct optic_device *p_dev,
				        struct optic_dcdc_apd_config *param )
{
	uint8_t i;
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dcdc_apd_config) );

	param->enable = p_ctrl->config.dcdc_apd.enable;

	for (i=0; i<2; i++)
		param->r_diff[i] = p_ctrl->config.dcdc_apd.r_diff[i];

	param->v_ext = p_ctrl->config.dcdc_apd.v_ext;

	return OPTIC_STATUS_OK;
}

/*@*
   Drive the DCDC-APD converter, but ONLY on an actual state change.
   #FAITHFUL-PORT 7.5.1 optic_dcdc_apd_set @0x12c98 (168 B).

   🔴🔴 THE SHADOW IS INVERTED. `p_ctrl->dcdc_apd_shadow` holds the value that must be
     REQUESTED to cause a change, i.e. the inverse of the hardware state. Decoded instruction
     by instruction from the oracle (and re-verified by hand before this was written):
       @0x12cb4 `beqz $4` / @0x12cbc `bne $4,$2` with $2 = 1
                                     ⇒ shadow that is neither 0 nor 1 returns **-4001**,
                                       the literal loaded @0x12cc0 IN THE bne's DELAY SLOT
       @0x12ce0 `bne $4,$5`          ⇒ the LL setter runs **iff shadow == mode**
       @0x12d1c `sw $18,0x5d8($17)`  ⇒ on success shadow := **!mode**  (delay slot of the
                                       `j` @0x12d18, so unconditional on the success path)
       @0x12d14 `addiu $16,$zero,-0x1` ⇒ **-1** if the LL setter failed
     Requesting the state the hardware is already in is therefore a NO-OP returning 0 — that
     idempotence guard is the point of the function, and it matters because the oracle calls
     it from optic_mm_calculate, i.e. from the measure loop, not just from userland.

   ⚠ THE RANGE CHECK IS ON THE SHADOW, NOT ON THE ARGUMENT. There is no `sltiu`/`sltu`
     anywhere in the oracle's 168-byte span, so `mode` is never bounds-checked; an
     out-of-range mode simply fails the `bne $4,$5` and returns 0 having done nothing.
     Do not "improve" this by validating the argument — a caller that today gets 0 would
     start getting an error.

   ⚠ NO UNIT TRANSFORM. Zero shift/multiply/divide instructions in the span. The 8.8-style
     `sll 8`/`srl 8` two functions away in dcdc_apd_status_get is big-endian u16 -> 2x sb
     splitting; it does not belong here.
*/
enum optic_errorcode optic_dcdc_apd_set ( struct optic_control *p_ctrl,
                                          const enum optic_activation mode )
{
	enum optic_errorcode ret;

	if ((p_ctrl->dcdc_apd_shadow != 0) && (p_ctrl->dcdc_apd_shadow != 1))
		return OPTIC_STATUS_POOR;		/*@ oracle literal -0xfa1 = -4001 */

	if (p_ctrl->dcdc_apd_shadow != (uint32_t) mode)
		return OPTIC_STATUS_OK;			/* no change requested -> no-op */

	ret = optic_ll_dcdc_apd_set ( mode );
	if (ret != OPTIC_STATUS_OK) {
		/*@ #FAITHFUL-PORT(473 dcdc apd set print) 999zzzzzzzzzzl9993: 7.5.1 @0x12cf4-0x12d0c prints
		   $LC6 "%s/optic_ll_dcdc_apd_set()=%d" with .rodata+0x1670 "optic_dcdc_apd_set" (its __func__), level 2. */
		OPTIC_DEBUG_ERR("%s/optic_ll_dcdc_apd_set()=%d", __func__, ret);
		return OPTIC_STATUS_ERR;		/* oracle literal -1, NOT the LL rc */
	}

	p_ctrl->dcdc_apd_shadow = (mode != OPTIC_ENABLE) ? 1 : 0;   /* := !mode */

	return OPTIC_STATUS_OK;
}

/*@*
   Report whether the DCDC-APD shadow is CONSISTENT with the hardware.
   #FAITHFUL-PORT 7.5.1 optic_dcdc_apd_get @0x12d58 (72 B).

   ⚠ THIS IS NOT A PLAIN GETTER AND THE RETURN CODE IS THE INTERESTING HALF. It fills
     *p_mode from optic_ll_dcdc_apd_get (the LL call's own rc is DISCARDED — @0x12d74 passes
     the caller's pointer straight through in the `jal` delay slot) and then returns
       @0x12d88 `xor $2,$3,$2` / @0x12d8c `sltiu $2,$2,0x1` / @0x12d94 `negu $2,$2`
     = **-1 when shadow == readback, 0 otherwise**. Because the shadow is the INVERSE of the
     hardware state, "equal" means inconsistent — so -1 is the error and 0 is healthy.
     Inverting this reports every healthy converter as broken.
*/
enum optic_errorcode optic_dcdc_apd_get ( struct optic_control *p_ctrl,
                                          enum optic_activation *p_mode )
{
	(void) optic_ll_dcdc_apd_get ( p_mode );

	if (p_ctrl->dcdc_apd_shadow == (uint32_t) *p_mode)
		return OPTIC_STATUS_ERR;		/* oracle: negu of a set flag = -1 */

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT 7.5.1 dcdc_apd_enable @0x12dac / dcdc_apd_disable — 8-byte TAIL CALLS into
   optic_dcdc_apd_set. They stay the FIO_DCDC_APD_ENABLE / _DISABLE table entries; routing
   them through the shadow is what stops a repeat enable re-writing the converter. */
enum optic_errorcode dcdc_apd_enable ( struct optic_device *p_dev )
{
	return optic_dcdc_apd_set ( p_dev->p_ctrl, OPTIC_ENABLE );
}

enum optic_errorcode dcdc_apd_disable ( struct optic_device *p_dev )
{
	return optic_dcdc_apd_set ( p_dev->p_ctrl, OPTIC_DISABLE );
}

enum optic_errorcode dcdc_apd_status_get ( struct optic_device *p_dev,
                                           struct optic_dcdc_apd_status
                                           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	enum optic_activation mode;
	uint16_t voltage;
	int32_t temp;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dcdc_apd_status) );

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz9): 7.5.1 DISCARDS THIS RETURN CODE, then applies a SHADOW
	   CONSISTENCY TEST we never ported. Oracle `dcdc_apd_status_get`: @0x12aa8 `jal`, rc discarded @0x12ab0, then
	   @0x12ab4 `lw $3,0x5d8($17)` / @0x12ab8 `bne` / @0x12ac4 `addiu -0x1`.
	   ⭐ THIS SITE DE-RISKS THE OTHER: stock ALREADY returns -1 to userland from a status verb
	   on a shadow desync, so the behaviour is not new to the ABI — it was simply missing here.
	   ⭐ `p_ctrl->dcdc_apd_shadow` holds the INVERSE of the hardware state — "the value that
	   must next be REQUESTED to cause a change" — so **shadow == readback means the two have
	   fallen OUT OF STEP**, and -1 is the error. The identical test is already ported in
	   `optic_dcdc_apd_get` (oracle @0x12d88 `xor`/`sltiu`/`negu`); these were the sites we had
	   missed.
	   ⛔ DO NOT INVERT IT. Reading the shadow as "the current state" turns every healthy
	   converter into a permanent failure — the hazard our own `dcdc_apd_shadow` comment in
	   drv_optic_common.h spells out. */
	(void) optic_ll_dcdc_apd_get ( &mode );			/* rc discarded, as the oracle does */

	if (p_ctrl->dcdc_apd_shadow == (uint32_t) mode)
		return OPTIC_STATUS_ERR;			/* -1 */

	param->enable = (mode == OPTIC_ENABLE)? true : false;

	param->target_voltage = p_ctrl->calibrate.vapd_target;

	ret = optic_dcdc_apd_voltage_get ( p_ctrl, &voltage,
					   &(param->regulation_error) );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (mode == OPTIC_ENABLE) {
		temp = voltage;
		temp = temp - param->regulation_error;
		param->voltage = (int16_t) temp;
	} else { /* OPTIC_DISABLE */
		param->voltage = (int16_t) p_ctrl->config.dcdc_apd.v_ext;
	}

	ret = optic_ll_dcdc_apd_saturation_get ( &(param->saturation) );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/* ----------------------------- NON IOCTL ---------------------------------- */

/**
	set DCDC APD voltage - at maximum in range of 1V, in this case timer
	will be started to set target voltage (or next step) in next cycle
*/
enum optic_errorcode optic_dcdc_apd_voltage_set ( struct optic_control *p_ctrl,
						  const uint16_t vapd_desired,
						  const uint8_t sat )
{
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config *config = &(p_ctrl->config);
	uint16_t vapd_actual = 0;	/* F3: ramp_step now fills it on the WAIT path too */
	/*@ #FAITHFUL-PORT(999zzzzzzzz7 / F6): the strike counter moved into optic_control so
	   optic_ctrl_reset can clear it, as the oracle's does. See the member's own comment. */
	uint8_t sat_target = sat;
	enum optic_errorcode ret;

	/*@ 999zzzzu (W86 STEP 4) — WE ADAPTED A RAIL THAT WAS NOT ENABLED. The oracle gates this
	   whole function on `ctrl+0x644 == 1' and returns +4505 otherwise; we had no gate at all, so
	   with VAPD disabled we still ran the ramp and PROGRAMMED THE CODEWORD into the APD
	   high-voltage path.
	   ⚠ `!= 1' IS THE ORACLE'S PREDICATE, NOT `== 0', and it is safe because the value is already
	   normalised: dcdc_apd_cfg_set stores `(param->enable != 0) ? 1 : 0' (see its #FAITHFUL-750
	   comment, which exists precisely so this `== 1' test works). A caller passing 2 therefore
	   still enables.
	   ⭐ WHY THIS CANNOT FLOOD, which is the thing to check before adding any print to this
	   function: the gate returns BEFORE the `optic_timer_start' at the end, so a disabled rail
	   stops re-arming the 10 ms adaptation timer instead of printing 100 times a second. The loop
	   self-terminates and is restarted from the config/init path when VAPD is enabled. Had the
	   gate been placed after the re-arm it would have been the 1012-line-flood shape.
	   ⚠ BEHAVIOUR CHANGE, stated: on a fiber-less bench `dcdc_apd.enable' may normally be 0, so
	   this path may now be the common one. That is strictly closer to stock and strictly safer for
	   the rail — we stop driving a supply nobody asked for.
	   🔴 THIS PATCH ORIGINALLY ADDED A SECOND ENUMERATOR, `OPTIC_STATUS_DCDC_APD_NOT_ENABLED =
	     4505', AND THAT WAS A DUPLICATE. `OPTIC_STATUS_DCDC_APD_DISABLED = 4505' ALREADY EXISTED
	     in drv_optic_error.h carrying the SAME decode — the same four `addiu $2,$zero,0x1199'
	     sites and the same "VAPD not enabled" oracle string. Two names for one wire value is the
	     "constant with two meanings" hazard pointed the other way: nothing would have failed to
	     compile, and a later reader grepping either name would have found half the call sites.
	     ⭐ Caught by a MODULE-SCOPE vocabulary diff (every const our return sets can produce vs
	     every const the oracle materialises anywhere), not by review — the duplicate is invisible
	     at the call site and only shows up when the NUMBER is the key instead of the name.
	   ⭐ DONE by 999zzzzzzzzzzh1 (W330 O2-§7): `optic_dcdc_apd_voltage_get' below now carries this SAME
	   ctrl+0x644 == 1 gate, string and +0x1199 BEFORE its hardware read, as the oracle's getter
	   @0x129ac-0x129d0 does. */
	if (p_ctrl->config.dcdc_apd.enable != 1) {
		OPTIC_DEBUG_WRN("VAPD not enabled");
		return OPTIC_STATUS_DCDC_APD_DISABLED;	/*@ +4505, oracle @0x106ec/@0x10e4c */
	}

	if (p_ctrl->calibrate.vapd_target != vapd_desired) {
		/* first "loop" of timer -> apd voltage set */
		ret = optic_rangecheck_dcdc ( &(p_ctrl->config.range),
					      OPTIC_DCDC_APD, vapd_desired );
		if (ret != OPTIC_STATUS_OK)
			/* 999zzzzt (W86 STEP 3) — RETURN THE ORACLE'S CODE, NOT THE RAW -4001.
			   `optic_rangecheck_dcdc' hands back OPTIC_STATUS_POOR (-4001) and we
			   propagated it verbatim, which made -4001 userland-visible on an ioctl path
			   (slot 44, cal_dcdc_apd_voltage_set) where 7.5.1 never emits it — the last
			   ours-only -4xxx in this function's return set.
			   -4504 is what `optic_search_apd_saturation' already returns for the SAME
			   check on the SAME bounds (drv_optic_calc.c), so this makes our two APD
			   range-failure sites agree with each other and with stock.
			   ⚠ The rangecheck CALL stays — it is LEDGERED INTENDED, and W81 proved
			   `optic_rangecheck_dcdc' has no oracle counterpart under any name while the
			   oracle reaches `optic_rangecheck_apd_dcdc' indirectly through
			   optic_search_apd_saturation. Only the code changes here.
			   ⛔ DO NOT GATE THIS BY COUNTING `OPTIC_STATUS_POOR' — that clause is VACUOUS.
			   The identifier appears exactly once in this file (in optic_dcdc_apd_set, which
			   IS the oracle's -4001 and must stay); the escape being fixed here was
			   INDIRECT, through `ret'. Gate on the EMISSION: the built module should go from
			   one `addiu $N,$zero,-0x1198' site to two. */
			return OPTIC_STATUS_DCDC_APD_RANGE;
#if (OPTIC_APD_DEBUG == ACTIVE)
		OPTIC_DEBUG_ERR("optic_dcdc_apd_voltage_set(): vapd_desired=%d, sat=%d",
				vapd_desired, sat);
#endif
		p_ctrl->calibrate.vapd_target = vapd_desired;
		p_ctrl->calibrate.sat_target = sat;
	}

	/* ret = 0 -> no adaptation necessary */

	ret = optic_ll_dcdc_apd_ramp_step ( fuses->offset_dcdc_apd,
					      	  	  	  	  fuses->gain_dcdc_apd,
					      	  	  	  	  config->dcdc_apd.ext_att,
	                                      vapd_desired,
	                                      config->range.vapd_min,
	                                      &vapd_actual );

	switch(ret) {
	case OPTIC_STATUS_DCDC_APD_RAMP_WAIT:
		/*@ ⭐ #FAITHFUL-PORT(999zzzzzzzzz2 / F3): THIS IS THE ORACLE'S ARM A
		   (@0x12734-0x127e0) AND WE HAD NONE OF IT. On every unsettled 10 ms tick 7.5.1
		   re-derives the duty-cycle saturation from the voltage the rail is ACTUALLY at,
		   clamps it into the calibrated window, and reprograms the APD current limit. We
		   only counted the tick — so while the regulator is hunting, which is the entire
		   reason this arm exists, stock tracks the saturation and we left whatever was last
		   programmed.
		   ⛔ BOTH BOUNDS HERE. ARM A clamps the MEASURED voltage against vapd_min AND
		   vapd_max (@0x1273c `sltu $3,$2,$5` / @0x12758 `sltu $2,$3,$2`), where ARM B clamps
		   the COMPUTED target against vapd_min ONLY. That asymmetry is the oracle's; do not
		   unify them.
		   ⛔ AND THE CLAMP IS IN PLACE, overwriting `vapd_actual` — the oracle writes the
		   clamped value back over its own stack slot (@0x1274c/@0x12764) and the 10-strike
		   escape below re-reads THAT slot @0x1291c. F4 depends on this. */
		if (vapd_actual < p_ctrl->config.range.vapd_min)
			vapd_actual = p_ctrl->config.range.vapd_min;	/*@ oracle @0x1273c */
		if (vapd_actual > p_ctrl->config.range.vapd_max)
			vapd_actual = p_ctrl->config.range.vapd_max;	/*@ oracle @0x12758 */

		ret = optic_search_apd_saturation ( p_ctrl, vapd_actual,
						    &sat_target );	/*@ oracle @0x12770 */
		if (ret != OPTIC_STATUS_OK) {
			/*@ oracle @0x12798 print, then `j 0x12974` @0x127a0 — which lands PAST the
			   `optic_timer_start` at 0x12968. A persistent search failure therefore
			   STOPS the adaptation loop instead of spinning it at 100 Hz, and it does so
			   BEFORE the strike counter moves (@0x127e8). Both properties are
			   load-bearing; a `break` here would have neither. */
			OPTIC_DEBUG_ERR("search_apd_saturation(%d): v=%d s=%d",
					ret, vapd_actual, sat_target);
			return ret;
		}

		if (sat_target < p_ctrl->config.range.sat_min)
			sat_target = p_ctrl->config.range.sat_min;	/*@ oracle @0x127b0 */
		if (sat_target > p_ctrl->config.range.sat_max)
			sat_target = p_ctrl->config.range.sat_max;	/*@ oracle @0x127cc */

		/*@ rc DISCARDED — the oracle's delay slot @0x127e4 is a `nop`. */
		(void) optic_ll_dcdc_apd_saturation_set ( sat_target );	/*@ oracle @0x127e0 */

		p_ctrl->vapd_regulation_strikes++;
		/* If the HW loop does not converge, we
		   cannot wait too much, therefore we wait up to 10*10ms
		   Note: the HW loop always runs in background.
		   We monitor the regulation every 10ms. */
		if(p_ctrl->vapd_regulation_strikes >= OPTIC_TIMER_DCDCAPD_REG_CYCLE_MAX) {
			/*@ #FAITHFUL-999zzzzzzzzzzc7 the oracle emits TWO messages here,
			   both at LEVEL 1, not one at level 2:
			     12800  j 0x12900          strikes >= 10
			     12804    lui $5,%hi($LC2) DELAY SLOT
			     12900  addiu $4,$zero,1   LEVEL 1
			     12904  jal optic_debug_print  a2 = $6 = strikes
			     12910  addiu $4,$zero,1   LEVEL 1
			     12914  jal optic_debug_print  $LC3, no arguments
			   Ours merged them into one ours-only KERN_ERR. */
			OPTIC_DEBUG_WRN("optic_dcdc_apd_voltage_set(): cnt=%d",
					p_ctrl->vapd_regulation_strikes);
			OPTIC_DEBUG_WRN("please check VAPD_current_limit");
			p_ctrl->vapd_regulation_strikes = 0;
			/*@ ⭐ #FAITHFUL-PORT(999zzzzzzzzz2 / F4): 7.5.1 DOES NOT JUST GIVE UP HERE —
			   @0x1291c-0x12954 it RE-AIMS AND REPROGRAMS. `vapd_actual` is the measured
			   voltage, already clamped into [vapd_min, vapd_max] by ARM A above. The new
			   target is placed one ramp step on the OLD target's side of it:
			     T <  v  ->  target := v - 512   (@0x12924 `sltu $3,$3,$2`, @0x12930)
			     T >= v  ->  target := v + 512   (@0x1293c)
			   i.e. abandon a target the regulator could not reach, settle for one it can,
			   and PROGRAM IT. We left both the target and the rail alone, so a rail that
			   failed to converge stayed aimed at the same unreachable voltage until
			   something else moved it.
			   ⛔ THE CODEWORD WRITE MUST GO THROUGH THE 4-ARGUMENT LEAF, NOT through
			   `optic_ll_dcdc_apd_ramp_step`. We are here precisely BECAUSE
			   `abs(regulation_error) >= 129`, which is the condition ramp_step returns
			   +4503 on WITHOUT touching a register — calling it would re-measure, re-fail
			   and program nothing: a silent no-op that looks like a faithful port. This is
			   why F0 had to land first.
			   ⛔ AND THE VOLTAGE ARGUMENT IS READ AFTER THE STORE: the oracle's a3 is
			   `lhu $7,0x5ac($16)` in the jal's DELAY SLOT @0x12954 — the NEW target, not
			   the one we were called with. Passing `vapd_desired` would program the
			   unreachable value we just abandoned.
			   ⚠ STILL NO TIMER RE-ARM: @0x12958 jumps to 0x12974, PAST the
			   `optic_timer_start` at 0x12968. The adaptation loop stops here on both
			   sides — that is the escape hatch, not an omission. */
			if (p_ctrl->calibrate.vapd_target < vapd_actual)
				p_ctrl->calibrate.vapd_target =
					vapd_actual - (1 << OPTIC_FLOAT2INTSHIFT_VOLTAGE);
			else
				p_ctrl->calibrate.vapd_target =
					vapd_actual + (1 << OPTIC_FLOAT2INTSHIFT_VOLTAGE);

			/*@ rc DISCARDED, as the oracle discards it (@0x12958 loads -0x11fc into $2). */
			(void) optic_ll_dcdc_apd_voltage_set (
					fuses->offset_dcdc_apd,		/*@ @0x12944 lb  0x60e */
					fuses->gain_dcdc_apd,		/*@ @0x12948 lbu 0x60f */
					config->dcdc_apd.ext_att,	/*@ @0x1294c lhu 0x648 */
					p_ctrl->calibrate.vapd_target );/*@ @0x12954 lhu 0x5ac, AFTER */

			return OPTIC_STATUS_REGULATION;
		}

		/* reload timer: 10 ms */
#if (OPTIC_APD_DEBUG == ACTIVE)
		OPTIC_DEBUG_ERR("reload APD timer ...");
#endif
		optic_timer_start (OPTIC_TIMER_ID_APD_ADAPT,
				   	   	   OPTIC_TIMER_DCDCAPD_RAMP);
		ret = OPTIC_STATUS_OK;
		break;

	case OPTIC_STATUS_DCDC_APD_RAMP:
		/* 999zzzzzzzzzzl92: the strike reset moved below — see the note at the timer re-arm. */

		/* saturation for vapd step */
		if (vapd_actual != vapd_desired) {
			/* search for saturation value */
			ret = optic_search_apd_saturation ( p_ctrl,
								vapd_actual,
							    &sat_target );

#if (OPTIC_APD_DEBUG == ACTIVE)
			OPTIC_DEBUG_ERR("vapd_actual: %d vapd_desired: %d, sat_target: %d",
					vapd_actual, vapd_desired, sat_target);
#endif

			if (ret != OPTIC_STATUS_OK) {
				/*@ 999zzzzq apd_search_fail_return — THE MISSING `return'.
				   We printed the failure and FELL THROUGH: the
				   saturation_set below then programmed the APD
				   current-limit register from `sat_target', which the
				   search had just FAILED to compute, and the
				   `ret = OPTIC_STATUS_OK' at the end of this case
				   overwrote the error so the caller never saw it.
				   ⇒ -4504, -4602 and -4603 were ALL UNREACHABLE from
				   this path, including the only route that can report the
				   arm-B clamp's -4504.
				   ⚠ `sat_target' is initialised (`= sat' at the top of the
				   function), so this programmed a STALE value, not garbage
				   — bad, but not uninitialised. Stated precisely because
				   the distinction changes how alarming the row is.
				   ⭐ THE ORACLE RETURNS HERE, verified in the binary:
				   optic_dcdc_apd_voltage_set @0x126c0 does
				     12798  jal  optic_debug_print
				     127a0  j    0x12974        <- the EPILOGUE
				     127a4  move $2, $17        <- DELAY SLOT: return the error
				   and 0x12974 is `lw $ra,0x2c($sp)'. Found by the W86
				   reconcile, which could not check this itself (stage C is
				   barred from the oracle); the binary confirms it.
				   🔴 AND THE RETURN IS *BEFORE* THE TIMER RE-ARM, WHICH IS
				   THE PART A TIDIER FIX GETS WRONG. That `j 0x12974' jumps
				   PAST `12964 $4=1 / 12968 jal optic_timer_start / 1296c
				   $5=0xa'. So stock does NOT re-arm the 10 ms adaptation
				   timer on this failure — the loop stops until something
				   else restarts it. Returning from here reproduces that;
				   moving the return below the timer_start would not. */
				OPTIC_DEBUG_ERR("search_apd_saturation(%d): v=%d s=%d",
						ret, vapd_actual, sat_target);
				return ret;
			}

			/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz7 / F1): 7.5.1 CLAMPS THE SEARCHED SATURATION
			   BEFORE PROGRAMMING IT and we did not. Oracle
			   `optic_dcdc_apd_voltage_set` ARM B:
			     128a0  sltu $3,$2,$4   $4 = lbu 0x62e = config.range.sat_min
			     128bc  sltu $2,$3,$2   $3 = lbu 0x62f = config.range.sat_max
			   and the CLAMPED byte is what reaches `optic_ll_dcdc_apd_saturation_set`
			   @0x128d0 (`$4` is reloaded on both clamp arms, @0x128b0/@0x128cc).
			   ⚠ NOT REDUNDANT WITH THE SEARCH'S OWN RANGE WORK: the oracle's
			   `optic_search_apd_saturation` @0x644c reads the same four bounds but only to
			   REJECT (-4602/-4603/-1) — it never clamps. Ours ends
			   `*sat = *p_sat_last + diff`, a uint8_t add on an interpolated delta, so the
			   extrapolating arms can hand back a saturation OUTSIDE the calibrated window
			   — and that byte is the APD CURRENT LIMIT.
			   ⛔ MIN FIRST, THEN MAX, which is the oracle's order: with the pair reversed
			   and sat_min > sat_max the two orders give different answers. */
			if (sat_target < p_ctrl->config.range.sat_min)
				sat_target = p_ctrl->config.range.sat_min;	/*@ oracle @0x128a0 */
			if (sat_target > p_ctrl->config.range.sat_max)
				sat_target = p_ctrl->config.range.sat_max;	/*@ oracle @0x128bc */

			ret = optic_ll_dcdc_apd_saturation_set ( sat_target );
		}

		/*@ 🔴 D8: SATURATION IS PROGRAMMED BEFORE THE VOLTAGE — oracle ARM B
		   @0x128d0 (`saturation_set`) then @0x128e4 (`voltage_set`), straight-line.
		   ⚠ OUTSIDE the `vapd_actual != vapd_desired` guard on purpose: the oracle
		     programs the voltage UNCONDITIONALLY in this arm.  On the RAMP path the two
		     are always unequal (equal returns CHANGE), so the guard is defensive and the
		     placement only matters if that ever stops holding.
		   rc DISCARDED as the oracle discards it — @0x128ec clobbers $2 with
		   `lhu 0x5ac($16)` before anything can read it. */
		(void) optic_ll_dcdc_apd_voltage_set (
				fuses->offset_dcdc_apd,		/*@ @0x128d8 lb  0x60e, SIGNED */
				fuses->gain_dcdc_apd,		/*@ @0x128dc lbu 0x60f */
				config->dcdc_apd.ext_att,	/*@ @0x128e0 lhu 0x648 */
				vapd_actual );			/*@ @0x128e8 move $7,$17 (delay slot) */

		/*@ #FAITHFUL-PORT(473 apd strike reset) — 999zzzzzzzzzzl92, W607 §0x126c0 (1): 7.5.1 clears
		   the strike counter HERE (@0x12960, the still-ramping exit), after the search, the
		   saturation and the voltage write — ours cleared it at the top of this arm, so a failed
		   search zeroed a count stock keeps. */
		p_ctrl->vapd_regulation_strikes = 0;

		/* reload timer: 10 ms */
#if (OPTIC_APD_DEBUG == ACTIVE)
		OPTIC_DEBUG_ERR("reload APD timer ...");
#endif
		optic_timer_start (OPTIC_TIMER_ID_APD_ADAPT,
				   	   	   OPTIC_TIMER_DCDCAPD_RAMP);
		ret = OPTIC_STATUS_OK;
		break;

	case OPTIC_STATUS_DCDC_APD_CHANGE:
		/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz8 / F2): 7.5.1's ARM B SEARCHES ON EVERY TICK,
		   INCLUDING THE ONE THAT COMPLETES THE RAMP. `jal optic_search_apd_saturation` is
		   @0x12860 and the `bne $2,$17` that decides ramp-complete-vs-still-ramping is
		   @0x128f0 — 144 bytes LATER. So the oracle has NO path that programs a saturation
		   it did not just compute. We programmed the caller's `sat` argument verbatim
		   (@0x14b94/@0x14b98 `move $4,$19`), which on the TIMER path is
		   `calibrate.sat_target` — a value stored by whatever call last changed the target.
		   ⚠ THE ARGUMENT IS USUALLY THE SAME NUMBER, and saying so is the point rather than
		     overselling the fix: on the `optic_dcdc_apd_update` path `tab->vapd.sat` is the
		     row whose `vapd.vref` IS the target and the search's exact-match arm returns
		     exactly that byte; on the ioctl path `cal_dcdc_apd_voltage_set` has already run
		     this same search on this same voltage. What actually changes is the CLAMP below
		     and the fact that a search FAILURE is now reported instead of a stale byte being
		     programmed into the APD current limit.
		   ⛔ `vapd_target == vapd_desired` IS the definition of this arm (leaf @0x1e444
		     `beq $17,$16`), so searching on `vapd_desired` is searching on the oracle's
		     `nt`. Do NOT "improve" it to search on vapd_actual — the leaf does not write
		     *vapd_actual on this path. */
		ret = optic_search_apd_saturation ( p_ctrl, vapd_desired,
						    &sat_target );	/*@ oracle @0x12860 */
		if (ret != OPTIC_STATUS_OK) {
			/*@ oracle @0x12888 print, @0x12890 `j` to the epilogue with `move $2,$18` in
			   the delay slot: return the search rc and DO NOT arm the timer. */
			OPTIC_DEBUG_ERR("search_apd_saturation(%d): v=%d s=%d",
					ret, vapd_desired, sat_target);
			return ret;
		}

		if (sat_target < p_ctrl->config.range.sat_min)
			sat_target = p_ctrl->config.range.sat_min;	/*@ oracle @0x128a0 */
		if (sat_target > p_ctrl->config.range.sat_max)
			sat_target = p_ctrl->config.range.sat_max;	/*@ oracle @0x128bc */

#if (OPTIC_APD_DEBUG == ACTIVE)
		OPTIC_DEBUG_ERR("sat: %d -> %d", sat, sat_target);
#endif
		/*@ The oracle DISCARDS this rc (`nop` delay slot @0x128d4) and returns a literal 0
		   (@0x128f4 `move $2,$zero`). `optic_ll_dcdc_apd_saturation_set` is `const:0` on
		   both sides (oracle `move $2,$zero` @0x19e0c), so this is equivalence TODAY — say
		   it in code rather than relying on the callee staying that way. */
		(void) optic_ll_dcdc_apd_saturation_set ( sat_target );

		/*@ 🔴 D8, the same oracle pair as the RAMP arm above (@0x128d0 -> @0x128e4).  Our
		   RAMP and CHANGE arms are two sub-cases of the oracle's single ARM B — it does the
		   saturation/voltage pair ONCE and only then runs the shadow test @0x128f0 that
		   decides ramp-complete vs still-ramping — so both of our sub-cases must carry it.
		   ⚠ On this arm `vapd_actual == vapd_desired` by construction (that equality is what
		     made ramp_step return CHANGE), so this programs the reached target, which is the
		     oracle's `$17`. */
		(void) optic_ll_dcdc_apd_voltage_set (
				fuses->offset_dcdc_apd,
				fuses->gain_dcdc_apd,
				config->dcdc_apd.ext_att,
				vapd_actual );
		ret = OPTIC_STATUS_OK;
		break;
	default:
		/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz9 / F5): 7.5.1 DISCARDS the leaf's return value at
		   BOTH of its call sites — @0x128ec clobbers $2 with `lhu 0x5ac($16)`, and @0x1295c
		   loads -0x11fc into it in the `j`'s delay slot. Our `default: break` PROPAGATED it,
		   so the checked-arithmetic codes (-4701/-4703/-4704/-4705/-4707) and an ours-only
		   -1 escaped to userland. The oracle's ARM A / ARM B return 0, -4604, or a SEARCH
		   failure — never an arithmetic code from the codeword conversion.
		   ⚠ THE FAILURE IS STILL VISIBLE, which is what makes this safe rather than a
		   silent swallow: the leaf prints at level 2 (`OPTIC_DEBUG_ERR`) before returning
		   and `optic_debug_level` initialises to 2, so a conversion failure still reaches
		   dmesg. What is dropped is the userland-visible CODE — exactly what the oracle drops.
		   ⚠ REACH, measured rather than feared: the only escape was `cal` slot 44, id
		   0x8002d02c — 1 hit in `ocal`, 0 in omcid/onu/optic. The omcid crash-loop hazard
		   does not apply to this path. */
		ret = OPTIC_STATUS_OK;
		break;
	}

	return ret;
}

/**
	timer for next step of SW ramp
*/
void optic_timer_dcdc_apd_adapt ( struct optic_control *p_ctrl )
{
	/* set target voltage (maybe in next step of SW ramp */
#if (OPTIC_APD_DEBUG == ACTIVE)
	OPTIC_DEBUG_ERR("optic_timer_dcdc_apd_adapt vapd: %d, sat:%d ",
			p_ctrl->calibrate.vapd_target,
			 p_ctrl->calibrate.sat_target );
#endif

	optic_dcdc_apd_voltage_set ( p_ctrl, p_ctrl->calibrate.vapd_target,
	                             p_ctrl->calibrate.sat_target );
}


enum optic_errorcode optic_dcdc_apd_voltage_get ( struct optic_control *p_ctrl,
						  uint16_t *vapd,
						  int16_t *regulation_error )
{
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config *config = &(p_ctrl->config);
	enum optic_errorcode ret;
	enum optic_activation mode;

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz9): 7.5.1 DISCARDS THIS RETURN CODE, then applies a SHADOW
	   CONSISTENCY TEST we never ported. Oracle `optic_dcdc_apd_voltage_get`: @0x129dc `jal`, @0x129e4 `lw $2,0x18($sp)` — the rc in
	   $2 is overwritten by the read-back before anything tests it, and the delay slot @0x129e0
	   is a `move $19,$6`, not a save. The shadow test then runs at @0x129ec, BEFORE the mode
	   branch at @0x12a2c, returning -1 @0x129f8.
	   ⭐ `p_ctrl->dcdc_apd_shadow` holds the INVERSE of the hardware state — "the value that
	   must next be REQUESTED to cause a change" — so **shadow == readback means the two have
	   fallen OUT OF STEP**, and -1 is the error. The identical test is already ported in
	   `optic_dcdc_apd_get` (oracle @0x12d88 `xor`/`sltiu`/`negu`); these were the sites we had
	   missed.
	   ⛔ DO NOT INVERT IT. Reading the shadow as "the current state" turns every healthy
	   converter into a permanent failure — the hazard our own `dcdc_apd_shadow` comment in
	   drv_optic_common.h spells out. */
	/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§7): ORACLE optic_dcdc_apd_voltage_get @0x129ac-0x129d0 -- `lw ctrl+0x644`,
	   `bne ..., 1`, level-1 print "VAPD not enabled", return +0x1199 = +4505, BEFORE any hardware
	   read and without writing either out-parameter. Ours skipped the gate, read the converter,
	   returned 0 and handed back *vapd = v_ext: cal_dcdc_apd_voltage_get reported a fabricated
	   voltage with rc 0, and optic_calc_offset_and_thresh computed RSSI-1490 offsets from it
	   where the oracle aborts on +4505. Same enumerator as the setter (4505 already exists). */
	if (p_ctrl->config.dcdc_apd.enable != 1) {
		OPTIC_DEBUG_WRN("VAPD not enabled");
		return OPTIC_STATUS_DCDC_APD_DISABLED;	/*@ +4505, oracle @0x129d0 */
	}

	(void) optic_ll_dcdc_apd_get ( &mode );			/* rc discarded, as the oracle does */

	if (p_ctrl->dcdc_apd_shadow == (uint32_t) mode)
		return OPTIC_STATUS_ERR;			/* -1 */

	if (mode == OPTIC_ENABLE) {
		ret = optic_ll_dcdc_apd_voltage_get ( fuses->offset_dcdc_apd,
						      fuses->gain_dcdc_apd,
						      config->dcdc_apd.ext_att,
						      vapd, regulation_error );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*
			ret = optic_rangecheck_dcdc ( &(p_ctrl->config.range),
							    OPTIC_DCDC_APD, *vapd);
			if (ret != OPTIC_STATUS_OK)
				return ret;
		*/
	} else {
		*vapd = (uint16_t) p_ctrl->config.dcdc_apd.v_ext;
		*regulation_error = 0;
	}

	return ret;
}

/**
	Updates vapd target and duty cycle saturation for current external
	temperature.
*/
enum optic_errorcode optic_dcdc_apd_update ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	uint16_t temp_index;
	uint16_t temp_corr;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_table_temperature_corr *tab;

	/*@ #190 / patch 850 -- the temperature SOURCE depends on the FSM state.
	   Oracle @0x12bc8:
	       lw    $3, 0x78c($4)      ; state.current_state
	       addiu $2, $zero, 0x9     ; OPTIC_STATE_RUN
	       bne   $3, $2, use_ref    ; not RUN -> temp_ref << 4
	       lhu   $5, 0x578($4)      ; DELAY SLOT (RUN path): calibrate.temperature_ext
	     use_ref:
	       lhu   $5, 0x5e2($4)      ; config.temp_ref
	       sll   $5, $5, 0x4
	   We used `cal->temperature_ext` unconditionally. Before the FSM reaches RUN that
	   value has not been measured, so the range check below fails and the vapd target
	   is never programmed -- which is exactly the `-4008` this unit logs from
	   `optic_bosa_init/optic_dcdc_apd_update` at 64.8 s.
	   ⭐ `optic_mpd_loopmode` @0xce6c makes the IDENTICAL choice against the same two
	   fields, so this is a 7.5.1 design rule and not a local quirk: trust the measured
	   external temperature only once the FSM is in RUN. */
	if (p_ctrl->state.current_state == OPTIC_STATE_RUN)
		temp_corr = cal->temperature_ext;
	else
		temp_corr = (uint16_t)(p_ctrl->config.temp_ref <<
				       OPTIC_FLOAT2INTSHIFT_TEMPERATURE);

	ret = optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
					    temp_corr,
				            &temp_index );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (temp_index != p_ctrl->apd_temp_index_old) {		/*@ oracle @0x12c0c */
		p_ctrl->apd_temp_index_old = temp_index;		/*@ oracle @0x12c20 */
		tab = &(p_ctrl->table_temperature_corr[temp_index]);

		/*@ #FAITHFUL-999zzzzzzzzzzd5: ours-only literal -- the oracle's
		   optic_dcdc_apd_update @0x12bb0 (232 B) references exactly ONE string,
		   `optic_dcdc_apd_voltage_set(): %d', which we already carry. */
		if (p_ctrl->config.debug_mode == true)
			return ret;

		/*@ #FAITHFUL-PORT(473 apd target store) — 999zzzzzzzzzzl92, W607 §0x12bb0: 7.5.1 range-checks
		   the row's voltage itself (optic_rangecheck_apd_dcdc @0x12c38: level-2 print, -4504,
		   BEFORE the ramp) and stores it as the target (`sh` @0x12c54) whether or not VAPD is
		   enabled. Ours reached the ramp's silent range test and stored the target only with
		   VAPD enabled. The (target, sat) pair is stored exactly as optic_dcdc_apd_voltage_set's
		   own prologue stores it, so that prologue now finds target == vref and skips. */
		if ((tab->vapd.vref < p_ctrl->config.range.vapd_min) ||
		    (tab->vapd.vref > p_ctrl->config.range.vapd_max)) {
			OPTIC_DEBUG_ERR("APD voltage range %d < %d < %d",
					p_ctrl->config.range.vapd_min,
					tab->vapd.vref,
					p_ctrl->config.range.vapd_max);
			return OPTIC_STATUS_DCDC_APD_RANGE;			/* -4504 */
		}

		/*@ #FAITHFUL-FIX(999zzzzzzzzzzj9), W405 OR-04: see cal_dcdc_apd_voltage_set. */
#ifdef __KERNEL__
		local_bh_disable ();
#endif
		if (cal->vapd_target != tab->vapd.vref) {
			cal->vapd_target = tab->vapd.vref;			/*@ oracle @0x12c54 */
			cal->sat_target = tab->vapd.sat;
		}
		ret = optic_dcdc_apd_voltage_set ( p_ctrl,
						   tab->vapd.vref,
						   tab->vapd.sat );
#ifdef __KERNEL__
		local_bh_enable ();
#endif
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_dcdc_apd_voltage_set(): %d",
					ret);
			return ret;
		}
	}

	return ret;
}

/* ------------------------------------------------------------------------- */

const struct optic_entry dcdc_apd_function_table[OPTIC_DCDC_APD_MAX] =
{
/*  0 */  TE1in  (FIO_DCDC_APD_CFG_SET,         sizeof(struct optic_dcdc_apd_config),
						dcdc_apd_cfg_set),
/*  1 */  TE1out (FIO_DCDC_APD_CFG_GET,         sizeof(struct optic_dcdc_apd_config),
						dcdc_apd_cfg_get),
/*  2 */  TE0    (FIO_DCDC_APD_ENABLE,          dcdc_apd_enable),
/*  3 */  TE0    (FIO_DCDC_APD_DISABLE,         dcdc_apd_disable),
/*  4 */  TE1out (FIO_DCDC_APD_STATUS_GET,      sizeof(struct optic_dcdc_apd_status),
						dcdc_apd_status_get),
};

/*! @} */

/*! @} */
