/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, MM Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_MM_INTERNAL Measurement Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_mm_interface.h"
#include "drv_optic_mm.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_calc.h"
#include "drv_optic_ll_mpd.h"

/*@ #FAITHFUL-999zzzzzzzzzzh6 (W345 §2, TASKS #411): the oracle feeds measurement type 19 into its ring engine anon@0x9018 with
   depth 4 (`addiu $6,$zero,0x4` @0x9358) and weight 0 (`move $7,$zero` @0x935c) -- the ONLY weight-0 call
   site, so type 19 never reaches the EWMA arm and its index WRAPS (@0x90f0/@0x9104). Ours was depth 2 and a
   10 % EWMA (OPTIC_MM_FILTER_RSSI, deleted: nothing may use it -- a weight of 0 in the old formula would
   have frozen the average). */
#define OPTIC_MM_RSSI_AVERAGE_DEPTH 4

/* must start with 2 (for internal temp measurement gain selector) and toggle
   between <3, >2 to enable/disable p/n junction measurement each second time */
uint8_t gain_select_sequence[6] = { 2, 3, 1, 4, 0, 5 };


static enum optic_errorcode optic_mm_prepare ( struct optic_control *p_ctrl,
					       const enum optic_measure_type
					       type );
static enum optic_errorcode optic_mm_measure ( struct optic_control *p_ctrl );
static enum optic_errorcode optic_mm_thresh_set ( struct optic_control *p_ctrl );
static enum optic_errorcode optic_mm_powervoltage_get ( struct optic_control
						        *p_ctrl,
						        const enum
						        optic_measure_type
						 	type );



/**
   Read mm configuration data into the context.
*/
enum optic_errorcode mm_cfg_set ( struct optic_device *p_dev,
                                  const struct optic_mm_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_measurement *cm = &(p_ctrl->config.measurement);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t temp;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/* measurement */
	cm->tscal_ref =           param->tscal_ref;
	cm->pn_r =                param->pn_r;
	cm->pn_iref =             param->pn_iref;

	cm->rssi_1490_mode =      param->rssi_1490_mode;
	cm->rssi_1490_dark_corr = param->rssi_1490_dark_corr;
	cm->rssi_1490_shunt_res = param->rssi_1490_shunt_res;
	cm->rssi_1550_vref =      param->rssi_1550_vref;
	cm->rf_1550_vref =        param->rf_1550_vref;
	cm->rssi_1490_scal_ref =  param->rssi_1490_scal_ref;
	cm->rssi_1550_scal_ref =  param->rssi_1550_scal_ref;
	cm->rf_1550_scal_ref =    param->rf_1550_scal_ref;

	cm->rssi_1490_parabolic_ref = param->rssi_1490_parabolic_ref;
	cm->meas_dark_current_1490_rssi = param->rssi_1490_dark_ref;

	cm->RSSI_autolevel = param->RSSI_autolevel;
	/*@ uW -> mW and scaling to integer power values.
	   🔴🔴 #FAITHFUL (W56 THRESHOLD VALIDATOR): `optic_shift_u32' IS A HARD INPUT VALIDATOR
	   HERE, AND THE PLAIN `<<' WAS SILENTLY ACCEPTING WHAT STOCK REJECTS. This is an ioctl
	   handler, so the divergence is userland-visible: our return set was
	   {OPTIC_STATUS_ERR, OPTIC_STATUS_OK} and the oracle's is {0, -1, **-4707**}.
	     ORACLE mm_cfg_set @0x86a0 -- four checked calls, shift/div/shift/div:
	       the shift is optic_shift_u32(threshold, 17, &err) and it REJECTS with
	       OPTIC_STATUS_SHIFT_OVERFLOW (-4707) for any value >= 32768. W56 established the
	       accept set as EXACTLY 0..32767 by executing the decoded
	       `sllv/addiu/srlv/addiu/srl/beq' round-trip over 0..200000 -- a measured domain, not
	       an inferred bound.
	   ⇒ A host sending 40000 uW got a silently truncated threshold from us and a clean -4707
	   from stock. The RSSI auto-levelling loop then regulates against a wrong bound.
	   ⚠ THE ROUNDING TERM IS INSIDE THE HELPER, NOT A SEPARATE STEP. W56: the only additive
	   term in this whole function is one `+1' at .text+0x4350 inside optic_div_round_u32,
	   applied iff `2*(a%b) >= b' (round-half-up). Its portable form is `+500 between the <<17
	   and the /1000'. ⛔ Do NOT hoist that +500 into this expression -- calling the helper IS
	   how you get it, and writing it out as well would double it.
	   ⛔ AND DO NOT INLINE optic_shift_u32's OWN `-1'/`+1' (0x3e24/0x3e2c). They sit BETWEEN
	   its `sllv' and its `beq' and are the OVERFLOW ROUND-TRIP CHECK, not the value -- folding
	   them into the result computes `x' instead of `x << 17'. That is the same shape as the
	   999zzzz9 incident, one level down, and it is why the shift must stay a CALL.
	   ⚠ NON-ATOMICITY IS FAITHFUL AND IS PRESERVED: W56 measured the oracle storing wire
	   fields 1-14 (ctrl+0x658..0x67c) at 0x86d4..0x87b4, i.e. BEFORE the first helper call, so
	   a rejected threshold still commits 14 of 19 fields. Our field copies are likewise above
	   this block. Do not "fix" that by moving validation to the top of the function.
	   ⚠ The divide's own error is unobservable in practice (b is the literal 1000, and W56
	   proves the -4703 arm algebraically dead for unsigned inputs), but it is propagated
	   anyway because gate 6u measures the return SET, not the reachable subset. */
	/* 🔴🔴 THE SHIFT IS 17, NOT OPTIC_FLOAT2INTSHIFT_POWER (14). This CORRECTS 999zzzza4,
	   which is already blessed and booted -- it used the macro and was 3 bits short.
	   Measured directly, both sides of the pair:
	     mm_cfg_set  0x86e0  `addiu $5,$zero,0x11` = 17, and $5 is NOT rewritten anywhere
	                         before `jal optic_shift_u32` at 0x87bc (verified by scanning
	                         every write to $5 in 0x86e0..0x87c0 -- there is exactly one)
	     mm_cfg_set  0x87f0  `addiu $5,$zero,0x11` = 17, adjacent to its call at 0x87f8
	     mm_cfg_get  0x8c18  `lui $5,0x2`  = 0x20000 = 131072 = 2^17, adjacent to its call
	     mm_cfg_get  0x8c54  `lui $5,0x2`  = same
	   ⭐ THE INVERSE IDENTITY IS WHAT MAKES THIS CERTAIN, and it is W54's trick: the SET
	   shifts LEFT by N and the GET divides by 2^N. Both oracle sides say N = 17. Ours said
	   14 on BOTH sides, so a set-then-get ROUND TRIP returned the right number and the error
	   was invisible from userland -- consistently wrong cancels.
	   ⛔ AND THE #define STAYS AT 14. It is shared with optic_calc_thresh_current and
	   optic_calc_thresh_voltage_1490 (3 sites in drv_optic_calc.c) whose correct value is a
	   SEPARATE unverified question -- with PSCALREF = 11 our formula there emits 11 where W53
	   reports the oracle emitting 9, so that family is wrong too but not wrong by THIS amount.
	   Changing the macro would silently move those three as well: the r123 "constant with two
	   meanings" hazard, which is why this is a local constant and not an edit to the header.
	   ⚠ WHAT THIS CHANGES FOR USERLAND: `optic_shift_u32(x, 17)` overflows u32 at x >= 32768,
	   where shift 14 only rejected at x >= 262144. So 999zzzza4's header claim that it rejects
	   >= 32768 was only true for the CORRECT shift -- as shipped it accepted an 8x wider range
	   than stock. That header is corrected alongside this patch. */
#define RSSI_1490_THRESH_SHIFT 17

	temp = optic_shift_u32 ( param->RSSI_1490threshold_low,
				 RSSI_1490_THRESH_SHIFT, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	cm->RSSI_1490threshold_low = optic_div_round_u32 ( temp, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_shift_u32 ( param->RSSI_1490threshold_high,
				 RSSI_1490_THRESH_SHIFT, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	cm->RSSI_1490threshold_high = optic_div_round_u32 ( temp, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ 7.5.1 wire fields 16-18 (patch 830, #186) -- temperature-sensor references stock
	   supplies and we used to drop. Stored verbatim; no scaling applies. */
	cm->t_src =     param->t_src;
	cm->vdd_scal =  param->vdd_scal;
	cm->v0k_tref =  param->v0k_tref;

	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_MM] = true;
	optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return OPTIC_STATUS_OK;
}

/**
   Returns mm configuration.
*/
enum optic_errorcode mm_cfg_get ( struct optic_device *p_dev,
				  struct optic_mm_config *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t temp;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_measurement *cm = &(p_ctrl->config.measurement);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_mm_config) );

	/* measurement */
	param->tscal_ref =           cm->tscal_ref;
	param->pn_r =                cm->pn_r;
	param->pn_iref =             cm->pn_iref;

	param->rssi_1490_mode =      cm->rssi_1490_mode;
	param->rssi_1490_shunt_res = cm->rssi_1490_shunt_res;
	param->rssi_1490_dark_corr = cm->rssi_1490_dark_corr;
	param->rssi_1550_vref =      cm->rssi_1550_vref;
	param->rf_1550_vref =        cm->rf_1550_vref;
	param->rssi_1490_scal_ref =  cm->rssi_1490_scal_ref;
	param->rssi_1550_scal_ref =  cm->rssi_1550_scal_ref;
	param->rf_1550_scal_ref =    cm->rf_1550_scal_ref;

	param->rssi_1490_parabolic_ref = cm->rssi_1490_parabolic_ref;
	param->rssi_1490_dark_ref = cm->meas_dark_current_1490_rssi;

	param->RSSI_autolevel = cm->RSSI_autolevel;
	/*@ #FAITHFUL: the oracle's GET is `div_round_u32(mult_u32(x, 1000), 131072)` twice --
	   0x8c00/0x8c1c and 0x8c3c/0x8c58, each followed by its own `lw 0x10($sp)` / `bnez`.
	   Ours multiplied raw and swallowed the divide's error, AND divided by 2^14 instead of
	   2^17 (see the RSSI_1490_THRESH_SHIFT note above -- same 8x error, same root cause).
	   ⚠ 131072 IS A POWER OF TWO AND IS NOT A SHIFT: optic_div_round_u32 rounds half away
	   from zero, so `>> 17` is a different function and would delete the -470x report.
	   ⚠ NO ADDITIVE TERM. Verified rather than assumed -- the oracle's whole region
	   0x8bf0..0x8c68 contains no `addiu` on the dataflow between the multiply and the
	   divide; the rounding lives entirely inside the helper. (An earlier note of mine claimed
	   a `+65536` sat between them. The dump refutes it.) */
	temp = optic_mult_u32 ( cm->RSSI_1490threshold_low, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	param->RSSI_1490threshold_low =
			optic_div_round_u32 ( temp, 1 << RSSI_1490_THRESH_SHIFT, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_mult_u32 ( cm->RSSI_1490threshold_high, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	param->RSSI_1490threshold_high =
			optic_div_round_u32 ( temp, 1 << RSSI_1490_THRESH_SHIFT, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ 7.5.1 wire fields 16-18 (patch 830, #186) */
	param->t_src =     cm->t_src;
	param->vdd_scal =  cm->vdd_scal;
	param->v0k_tref =  cm->v0k_tref;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the result of the latest on-chip temperature measurement.
	Note, temperatures are not shiftet to use integer format.
*/
enum optic_errorcode mm_die_temperature_get ( struct optic_device *p_dev,
   					      struct optic_temperature
   					      *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	/*@ #FAITHFUL-PORT(999zzzzzzzz4): the oracle divides through the CHECKED helper in 32 BITS
	   and masks AFTERWARDS; the computation MOVES below the memset, which is the oracle's
	   order. What was here was `uint16_t temp = raw + 8; temp >>= 4;`.
	   ⛔ Do NOT collapse it back. The rounding is NOT what differs — `+8 then >>4` and
	   `optic_div_round_u32(raw,16)` agree over 32 bits. The WIDTH differs: `uint16_t temp =
	   raw + 8` WRAPS, and GCC emitted the wrap as `ext $2,$2,0x4,0xc`, so a raw value in
	   [0xFFF8,0xFFFF] produced 0 instead of 4096 — reporting -4006 where stock reports -4007.
	   Eight raw values, but the substitution ALSO deletes the -4701/-4703 reporting the
	   oracle's helper carries. */
	enum optic_errorcode sret = OPTIC_STATUS_OK;
	uint32_t temp;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ 🔴 999zzzzz2 — THE RUN-STATE GATE. 7.5.1 REFUSES BOTH DDMI TEMPERATURE VERBS UNLESS THE
	   OPTIC FSM IS IN STATE 9 (RUN), AND WE HAD NO GATE AT ALL — we computed and published a
	   temperature from a driver that is not running.
	   ORACLE, mm_die_temperature_get @0x8898 (192 B). BOTH DELAY SLOTS ARE LOAD-BEARING and the
	   function reads wrong without them:
	       88ac  addiu $2, $zero, 0x9        $2 = 9 = OPTIC_STATE_RUN
	       88b0  lw    $3, 0x78c($17)        $3 = the current state
	       88b4  beq   $3, $2, 0x88cc        state == RUN -> carry on at 88cc
	       88b8    move  $16, $5             DELAY SLOT (executes either way)
	       88bc  sb    $zero, 0x0($5)        NOT RUN: zero both output bytes ...
	       88c0  sb    $zero, 0x1($5)
	       88c4  j     0x8944                ... and return
	       88c8    addiu $2, $zero, -0x12c2  DELAY SLOT: the value returned = -4802
	       88cc  beqz  $5, 0x8944            RUN path: out == NULL?
	       88d0    addiu $2, $zero, -0x1     DELAY SLOT: -1
	   ⚠ Read at address order alone the `j 0x8944' looks like it returns the 9 left in $2 by
	     0x88ac. It does not: the slot at 0x88c8 runs FIRST. This is METHOD 10, and it is the
	     difference between "returns 9" and "returns -4802".
	   ⚠ mm_laser_temperature_get carries the identical gate; both are patched together.
	   🔴 ONE DELIBERATE DEVIATION, AND IT IS A CRASH THE ORACLE HAS AND WE DECLINE TO COPY:
	     the oracle's not-RUN arm STORES THROUGH `$5' at 0x88bc/0x88c0 **before** its NULL test at
	     0x88cc, so stock NULL-derefs on the (not-RUN, param == NULL) call. We keep our existing
	     NULL check first, so we return -1 there where stock would oops. Every other input
	     produces byte-identical behaviour. ⛔ Do not "restore faithfulness" by reordering these
	     two tests — that reintroduces a NULL dereference reachable from an unprivileged ioctl.
	   ⚠ CONSEQUENCE, STATED: these verbs now return -4802 whenever the FSM is not at 9. That is
	     stock's behaviour, and `state_history` reaching 9 is already our documented liveness
	     observable — but it does mean a driver that fails to reach RUN reports -4802 here instead
	     of a plausible-looking temperature, which is the point of the gate. */
	if (p_ctrl->state.current_state != OPTIC_STATE_RUN) {
		memset(param, 0x00, sizeof(struct optic_temperature));
		return OPTIC_STATUS_CAL_CONFIG_INCOMPLETE;	/*@ -4802, oracle @0x88c8 */
	}

	memset(param, 0x00, sizeof(struct optic_temperature));

	/*@ oracle @0x88dc `lhu` raw (zero-extended), @0x88e0 divisor 16 as a LITERAL, @0x88e4 the checked
	   call with `&err` in the DELAY SLOT @0x88e8, @0x88f4 propagate, @0x88f8 mask AFTER the divide. */
	temp = optic_div_round_u32 ( p_ctrl->calibrate.temperature_int,
				     1 << OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
	if (sret != OPTIC_STATUS_OK)
		return sret;				/*@ oracle @0x88f4 */
	temp &= 0xFFFF;					/*@ oracle @0x88f8 */

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz4): THE ORACLE LEAVES THE OUTPUT ZEROED ON BOTH RANGE-FAIL
	   ARMS — it NEVER publishes 0xFFFF. `sb $zero,0x0($16)` / `sb $zero,0x1($16)` at 0x890c/0x8910
	   (underrun, ret -4006 @0x8918) and 0x892c/0x8930 (overflow, ret -4007 @0x8938). The 0xFFFF we used to
	   write came from the 4.5.0 header's own convention ("set to 0xFFFF if invalid"), which
	   7.5.1 does not implement — so userland saw 65535 where stock shows 0. The memset above
	   already leaves the field 0, exactly as the oracle's pre-clear does. */
	if (temp < p_ctrl->config.range.tabletemp_intcorr_min)
		return OPTIC_STATUS_INTTEMP_UNDERRUN;	/*@ -4006, oracle @0x8918 */
	if (temp > p_ctrl->config.range.tabletemp_intcorr_max)
		return OPTIC_STATUS_INTTEMP_OVERFLOW;	/*@ -4007, oracle @0x8938 */

	param->temperature = (uint16_t) temp;		/*@ oracle @0x893c */
	return sret;
}

/**
	Reads back the result of the latest external temperature measurement.
	Note, temperatures are not shiftet to use integer format.
*/
enum optic_errorcode mm_laser_temperature_get ( struct optic_device *p_dev,
   					        struct optic_temperature
   					        *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	/*@ #FAITHFUL-PORT(999zzzzzzzz4): the oracle divides through the CHECKED helper in 32 BITS
	   and masks AFTERWARDS; the computation MOVES below the memset, which is the oracle's
	   order. What was here was `uint16_t temp = raw + 8; temp >>= 4;`.
	   ⛔ Do NOT collapse it back. The rounding is NOT what differs — `+8 then >>4` and
	   `optic_div_round_u32(raw,16)` agree over 32 bits. The WIDTH differs: `uint16_t temp =
	   raw + 8` WRAPS, and GCC emitted the wrap as `ext $2,$2,0x4,0xc`, so a raw value in
	   [0xFFF8,0xFFFF] produced 0 instead of 4096 — reporting -4006 where stock reports -4007.
	   Eight raw values, but the substitution ALSO deletes the -4701/-4703 reporting the
	   oracle's helper carries. */
	enum optic_errorcode sret = OPTIC_STATUS_OK;
	uint32_t temp;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/* 999zzzzz2 — the RUN-state gate, identical to mm_die_temperature_get's above; the full
	   oracle decode and the one deliberate deviation are documented there. */
	if (p_ctrl->state.current_state != OPTIC_STATE_RUN) {
		memset(param, 0x00, sizeof(struct optic_temperature));
		return OPTIC_STATUS_CAL_CONFIG_INCOMPLETE;	/*@ -4802, oracle @0x88c8 */
	}

	memset(param, 0x00, sizeof(struct optic_temperature));

	/*@ oracle @0x899c `lhu` raw (zero-extended), @0x89a0 divisor 16 as a LITERAL, @0x89a4 the checked
	   call with `&err` in the DELAY SLOT @0x89a8, @0x89b4 propagate, @0x89b8 mask AFTER the divide. */
	temp = optic_div_round_u32 ( p_ctrl->calibrate.temperature_ext,
				     1 << OPTIC_FLOAT2INTSHIFT_TEMPERATURE, &sret );
	if (sret != OPTIC_STATUS_OK)
		return sret;				/*@ oracle @0x89b4 */
	temp &= 0xFFFF;					/*@ oracle @0x89b8 */

	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzz4): THE ORACLE LEAVES THE OUTPUT ZEROED ON BOTH RANGE-FAIL
	   ARMS — it NEVER publishes 0xFFFF. `sb $zero,0x0($16)` / `sb $zero,0x1($16)` at 0x89cc/0x89d0
	   (underrun, ret -4006 @0x89d8) and 0x89ec/0x89f0 (overflow, ret -4007 @0x89f8). The 0xFFFF we used to
	   write came from the 4.5.0 header's own convention ("set to 0xFFFF if invalid"), which
	   7.5.1 does not implement — so userland saw 65535 where stock shows 0. The memset above
	   already leaves the field 0, exactly as the oracle's pre-clear does. */
	if (temp < p_ctrl->config.range.tabletemp_extcorr_min)
		return OPTIC_STATUS_INTTEMP_UNDERRUN;	/*@ -4006, oracle @0x89d8 */
	if (temp > p_ctrl->config.range.tabletemp_extcorr_max)
		return OPTIC_STATUS_INTTEMP_OVERFLOW;	/*@ -4007, oracle @0x89f8 */

	param->temperature = (uint16_t) temp;		/*@ oracle @0x89fc */
	return sret;
}

enum optic_errorcode mm_1490_optical_voltage_get ( struct optic_device *p_dev,
					           struct optic_voltage_fine
					           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-W46 F1: sizeof(*param), NOT sizeof(struct optic_voltage). The
	   parameter is an optic_voltage_fine (now 4 bytes); optic_voltage is a
	   DIFFERENT 2-byte struct that merely happened to be the same size.
	   Clearing 2 of 4 bytes would leave two bytes of kernel stack in the
	   handler's output buffer. ⚠ Only the first 2 are copied out (size_out is
	   2, deliberately -- see the table comment), so this is defence in depth
	   rather than a live leak, and it costs nothing. */
	memset(param, 0x00, sizeof(*param));

	param->voltage_fine_val = p_ctrl->calibrate.meas_voltage_1490_rssi;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode mm_1490_optical_current_get ( struct optic_device *p_dev,
						   struct optic_current_fine
						   *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset(param, 0x00, sizeof(struct optic_current));

	param->current_fine_val = p_ctrl->calibrate.meas_current_1490_rssi;
	/*@ #FAITHFUL-999zzzg: the `is_positive` store is DELETED, and it was writing OUT OF BOUNDS.
	   This handler's parameter is `struct optic_current_fine *` but its table row (mm slot 6)
	   declares `sizeof(struct optic_current)` = 2, and the memset above uses that same 2 — so
	   optic_ll_copy allocates and copies 2 bytes while the old code wrote 3. One byte past the
	   ioctl buffer, on every call, silently.
	   ⭐ FOUND BY THE COMPILER, not by review: narrowing optic_current_fine to the oracle's 2 bytes
	   turned a latent overrun into a build error. The two types disagreeing is what hid it.
	   ⚠ AND THE ORACLE HAS NO SUCH FIELD — its mm slot 6 is 0/2 with a single uint16 reply — so
	   deleting the store is the faithful fix as well as the safe one. The sign was never something
	   stock put on the wire. (The internal calibrate sign flag is deleted too -- #FAITHFUL-PORT(446).) */

	return OPTIC_STATUS_OK;
}

enum optic_errorcode mm_1490_optical_power_get ( struct optic_device *p_dev,
						 struct optic_power *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset(param, 0x00, sizeof(struct optic_power));

	param->power_val = p_ctrl->calibrate.meas_power_1490_rssi;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode mm_1550_optical_voltage_get ( struct optic_device *p_dev,
					           struct optic_voltage_fine
					           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-W46 F1: sizeof(*param), NOT sizeof(struct optic_voltage). The
	   parameter is an optic_voltage_fine (now 4 bytes); optic_voltage is a
	   DIFFERENT 2-byte struct that merely happened to be the same size.
	   Clearing 2 of 4 bytes would leave two bytes of kernel stack in the
	   handler's output buffer. ⚠ Only the first 2 are copied out (size_out is
	   2, deliberately -- see the table comment), so this is defence in depth
	   rather than a live leak, and it costs nothing. */
	memset(param, 0x00, sizeof(*param));

	param->voltage_fine_val = p_ctrl->calibrate.meas_voltage_1550_rssi;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode mm_1550_electrical_voltage_get ( struct optic_device
                                                      *p_dev,
					              struct optic_voltage_fine
					              *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	/*@ #FAITHFUL-W46 F1: sizeof(*param), NOT sizeof(struct optic_voltage). The
	   parameter is an optic_voltage_fine (now 4 bytes); optic_voltage is a
	   DIFFERENT 2-byte struct that merely happened to be the same size.
	   Clearing 2 of 4 bytes would leave two bytes of kernel stack in the
	   handler's output buffer. ⚠ Only the first 2 are copied out (size_out is
	   2, deliberately -- see the table comment), so this is defence in depth
	   rather than a live leak, and it costs nothing. */
	memset(param, 0x00, sizeof(*param));

	param->voltage_fine_val = p_ctrl->calibrate.meas_voltage_1550_rf;

	return OPTIC_STATUS_OK;
}

/*@*
	Read back the DDMI electrical voltage.

	#FAITHFUL-PORT 7.5.1 mm_ddmi_electrical_voltage_get @0x8dcc (188 B), decoded in
	W46 §2.2/§2.3 and re-derived in W57 §5.  THREE DELAY-SLOT TRAPS, all measured:

	1. `addiu $5,$zero,0xb' sits at 0x8df8, in the DELAY SLOT of the t_src `bnez', i.e.
	   textually BEFORE the branch it belongs to, and is then OVERWRITTEN by
	   `$5 = 0xa' on the t_src == 0 path.  Reading straight down makes the shift look
	   like 10 and optic_float_init's divisor look like 11.  The shift is 11.
	2. optic_float_init's argument order is (value, DIVISOR, SHIFT) = (33, 10, 14).
	   Swapping 10 and 14 gives (33<<10)/14 = 2413 -- plausible and silently wrong.
	   The correct constant is (33<<14)/10 = 54067, i.e. 3.3 V in Q14-ish units.
	3. The divide's result is stored BEFORE its error is tested (`swl' @0x8e48 with
	   `swr' in the delay slot @0x8e50), so on vdd_scal == 0 the oracle publishes
	   optic_div_round_i32's 0 AND returns DIV_BY_ZERO.  Storing only on success would
	   diverge, so the store below is deliberately unconditional.

	Returns, all DATA: -1 (param NULL, @0x8e70) · 0 when t_src == 0 after publishing the
	constant (@0x8e5c) · the shift's error (@0x8e2c) · the divide's error incl.
	-4701 DIV_BY_ZERO for vdd_scal == 0 (@0x8e4c) · 0 when settled (@0x8e6c) ·
	-4802 while settling (@0x8e64).

	⚠ ONE DELIBERATE DEVIATION, and it is behaviourally identical on every REACHABLE
	path: the oracle zeroes only param bytes 0 and 1 (two `sb' at 0x8de8/0x8dec) of a
	4-byte payload, so on its shift-error path bytes 2-3 are whatever the caller's
	buffer held.  We memset all four.  That path is UNREACHABLE on both sides --
	meas_voltage_ddmi is a uint16_t, so `optic_shift_u32(v, 11)' peaks at
	65535<<11 = 134,215,680 and cannot overflow a uint32 -- so the only difference is
	that we do not leave two bytes undefined.  ⛔ Do not "restore faithfulness" here.

	\param p_dev Pointer to the device
	\param param Pointer to \ref optic_voltage_fine
	\return
	- OPTIC_STATUS_OK if successful
	- an error code otherwise
*/
enum optic_errorcode mm_ddmi_electrical_voltage_get ( struct optic_device *p_dev,
						      struct optic_voltage_fine
						      *param )
{
	struct optic_control *p_ctrl;
	enum optic_errorcode err = OPTIC_STATUS_OK;
	uint32_t v;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	p_ctrl = p_dev->p_ctrl;

	memset(param, 0x00, sizeof(*param));

	if (p_ctrl->config.measurement.t_src == 0) {
		param->voltage_fine_val = optic_float_init ( 33, 10, 14 );
		return OPTIC_STATUS_OK;
	}

	v = optic_shift_u32 ( p_ctrl->calibrate.meas_voltage_ddmi, 11, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	/* the store is UNCONDITIONAL on purpose -- see trap 3 above. */
	param->voltage_fine_val = optic_div_round_i32 ( (int32_t) v,
			(int32_t) p_ctrl->config.measurement.vdd_scal, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	if (p_ctrl->calibrate.measurement.ddmi_settle != 0)
		return OPTIC_STATUS_CAL_CONFIG_INCOMPLETE;

	return OPTIC_STATUS_OK;
}

/* ----------------------------- NON IOCTL ---------------------------------- */

static enum optic_errorcode optic_mm_prepare ( struct optic_control *p_ctrl,
					       const enum optic_measure_type
					       type )
{
	enum optic_errorcode ret;
	struct optic_config_measurement *cf_m = &(p_ctrl->config.measurement);
	struct optic_measurement *meas = &(p_ctrl->calibrate.measurement);
	uint8_t gain_selector, i, start, end;
	/*@ 7.5.1 moves the per-type selection of these two OUT of optic_ll_mm_prepare and into its
	 * caller: the callee takes ONE `mode' and ONE `vref' and each arm reads whichever it needs.
	 * Oracle jump table .rodata+0x680 (20 entries) gives mode only for ORACLE types 15 and 19,
	 * and vref only for ORACLE 17 and 18; every other type is passed 0/0.
	 * ⛔ #FAITHFUL-TYPEMAP -- OUR ENUM AND THE ORACLE'S ARE NOT THE SAME NUMBERING, and the
	 * comment that used to sit here had it backwards. Oracle layout vs ours:
	 *     our 15 VOLTAGE_PN      = oracle 15   gain ctrl+0x16b
	 *     our 16 POWER_RSSI_1490 = oracle 19   gain ctrl+0x16c   (mode ? 0xc00 : 0x1400)
	 *     our 17 POWER_RF_1550   = oracle 17   gain ctrl+0x16d
	 *     our 18 POWER_RSSI_1550 = oracle 18   gain ctrl+0x16f
	 *     oracle 16 = A TYPE WE DO NOT HAVE    gain ctrl+0x16e   (0x4080)
	 * ⭐ Established WITHOUT any macro value or bit name, which is why it is trustworthy: the
	 * caller's gain_selector BYTE OFFSETS. Anchored on the three types whose identity is not in
	 * dispute (15/17/18), there is exactly ONE byte between PN and 1550rf (0x16c, read by type
	 * 19) and ONE EXTRA BYTE WE DO NOT HAVE between 1550rf and 1550rx (0x16e, read by type 16).
	 * ⇒ Landing oracle type 16 (the DDMI external temperature-sensor voltage) moves EXACTLY ONE
	 * of our members -- POWER_RSSI_1490 from 16 to 19 -- while 17 and 18 KEEP their values. It
	 * is not a cascade. And its ioctl surface IS an append (mm_function_table slot 10,
	 * FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET, 0/4), so there is no ioctl-ABI ripple: the enum and
	 * the ioctl table are two different numbering spaces and only the enum moves. */
	uint32_t mm_prepare_mode = 0;
	enum optic_vref mm_prepare_vref = OPTIC_VREF_0MV;

	switch (type) {
	case OPTIC_MEASURE_GAIN_GS0:
	case OPTIC_MEASURE_GAIN_GS1:
	case OPTIC_MEASURE_GAIN_GS2:
	case OPTIC_MEASURE_GAIN_GS3:
	case OPTIC_MEASURE_GAIN_GS4:
	case OPTIC_MEASURE_GAIN_GS5:
		gain_selector = type - OPTIC_MEASURE_GAIN_GS0;
		break;
	case OPTIC_MEASURE_OFFSET_GS0:
	case OPTIC_MEASURE_OFFSET_GS1:
	case OPTIC_MEASURE_OFFSET_GS2:
	case OPTIC_MEASURE_OFFSET_GS3:
	case OPTIC_MEASURE_OFFSET_GS4:
	case OPTIC_MEASURE_OFFSET_GS5:
		gain_selector = type - OPTIC_MEASURE_OFFSET_GS0;
		break;
	case OPTIC_MEASURE_VDD_HALF:
	case OPTIC_MEASURE_VBE1:
	case OPTIC_MEASURE_VBE2:
		gain_selector = OPTIC_GAIN_SELECTOR_TEMP_INT;
		break;
	case OPTIC_MEASURE_VOLTAGE_PN:
		gain_selector = meas->gain_selector_pn;
		/*@ oracle caller arm @0x8ee8 (type 15): gain=ctrl+0x16b, mode=(ctrl+0x688==1). */
		mm_prepare_mode = (cf_m->t_src == 1);
		break;
	case OPTIC_MEASURE_VOLTAGE_DDMI:
		gain_selector = meas->gain_selector_ddmi;
		/*@ #FAITHFUL-W57 §4 -- oracle type 16. Gain byte is ctrl+0x16e
		 * (the one byte between our _1550rf at 0x16d and _1550rx at
		 * 0x16f). NEITHER mode NOR vref is passed: the callee's jump
		 * table arm 16 hardcodes its entire register value, so both
		 * stay at their 0 defaults -- consistent with the #FAITHFUL-
		 * TYPEMAP note above, which records the table as giving mode
		 * only for oracle 15/19 and vref only for oracle 17/18. */
		break;
	case OPTIC_MEASURE_POWER_RSSI_1490:
		gain_selector = meas->gain_selector_1490rx;
		/*@ #FAITHFUL (W43 §7.2): the oracle's caller hands the callee the BOOLEAN
		 * `(ctrl[0x660] == 1)' at 0x8f00-0x8f14, not the raw config value -- so on stock
		 * every out-of-range rssi_1490_mode collapses to DIFFERENTIAL. Passing the raw enum
		 * (which is what we did) only matches while the value is 0 or 1, and mm_cfg_set
		 * range-checks NOTHING but `param == NULL'.
		 * ⚠ This pairs with removing the callee's `default: return OPTIC_STATUS_POOR' -- do
		 * not land one without the other or you trade one divergence for another.
		 * ⛔ The `#BENCH_DEVIATION(mm_prepare 1490 mode)' comment that used to sit here is
		 * DELETED, not reworded: all of its claims were refuted. Our 1490 arm is oracle TYPE
		 * 19 and it DOES read mode, so passing the mode is what stock does. */
		mm_prepare_mode = (cf_m->rssi_1490_mode == OPTIC_RSSI_1490_SINGLE_ENDED);
		break;
	case OPTIC_MEASURE_POWER_RF_1550:
		gain_selector = meas->gain_selector_1550rf;
		/*@ oracle caller arm @0x8f18 (type 17): gain=ctrl+0x16d, vref=ctrl+0x66c. */
		mm_prepare_vref = cf_m->rf_1550_vref;
		break;
	case OPTIC_MEASURE_POWER_RSSI_1550:
		gain_selector = meas->gain_selector_1550rx;
		/*@ oracle caller arm @0x8f28 (type 18): gain=ctrl+0x16f, vref=ctrl+0x668. */
		mm_prepare_vref = cf_m->rssi_1550_vref;
		break;
	default:
		OPTIC_DEBUG_ERR("optic_mm_prepare: invalid type %d", type);
		return OPTIC_STATUS_POOR;
	}

	/* run mode: one measurement per channel */
	/*@ #FAITHFUL-W46 F4(d) (site H): the oracle's predicate is the SINGLE state test
	   (0x8f70-0x8f78: `lw $3,0x78c($18)' / `$2 = 9' / `bne'), with no measurement-mode
	   term. ⛔ THIS EDIT IS ORDER-DEPENDENT ON channel[POWER_RSSI_1490] == 19, which
	   999zzzzc7 landed first: with the mode term gone but channel still 9,
	   optic_mm_prepare would set start = end = 9 in RUN+RSSI mode, so nine of the ten
	   channels would keep whatever type was prepared last and mm_rssi_measure's
	   ten-channel average would be computed over the wrong M_SET. D before H, never
	   H before D. */
	if (p_ctrl->state.current_state == OPTIC_STATE_RUN) {
		if (meas->channel[type] < OPTIC_MM_CHANNELS) {
			/* usually: measure type -> channel */
			start = meas->channel[type];
			end = start;
		} else {
			/* offset, gain measurement: channel 0.. 2 */
			start = 0;
			end = meas->channel[type] - OPTIC_MM_CHANNELS;
		}
	} else {
		/* calibration mode: all channels configured identically OR
		 * internal RSSI measurement mode on all channels */
		start = 0;
		end = 9;
	}

	ret = optic_ll_mm_prepare ( type, gain_selector,
				    mm_prepare_mode, mm_prepare_vref,
				    start, end );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	for (i=start; i<=end; i++)
		meas->measure_type[i] = type;

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode mm_rssi_measure (struct optic_control *p_ctrl,
					     uint8_t i, uint8_t type, 
					     int16_t read, int32_t* p_temp)
{
	enum optic_errorcode ret;
	uint16_t voltage;
	struct optic_measurement *meas = &(p_ctrl->calibrate.measurement);
	uint8_t *gain_selector = &(meas->gain_selector_1490rx);
#if (OPTIC_OCAL_SUPPORT == ACTIVE)
	struct optic_ocal *ocal = &(meas->ocal);
#endif

#if (OPTIC_OCAL_SUPPORT == ACTIVE)
	/*@ #FAITHFUL-DEVIATION(ocal index bound) -- W350 §B.6: 7.5.1 Arm A (0x9234-0x9254) has no
	   index-vs-count test; its bound is one store per tick + optic_mm_ctrl's `==' test (0x9c3c-0x9c44).
	   Inert in sequenced execution. What it guards is cal_measure_rssi_1490_get's TIMEOUT arm (W412
	   CC-04): if that arm's optic_state_set(RUN) fails to commit, the state stays MEASURE after the
	   handler frees the buffer; since 999zzzzzzzzzzj8 the handler NULLs measure_buffer before the free,
	   so the NULL half of this test stops the store. (A concurrent second caller is NOT a route:
	   IFXOS_EventInit refuses an already-valid event and the handler returns before the buffer.) */
	if ((p_ctrl->state.current_state == OPTIC_STATE_MEASURE) &&
	    ((ocal->measure_index >= ocal->measure_number) ||
	     (ocal->measure_buffer == NULL)))
		return OPTIC_STATUS_OK;
#else
	if (meas->mode != OPTIC_MEASUREMODE_RSSI)
		return OPTIC_STATUS_OK;
#endif
	/*@ #FAITHFUL-999zzzzzzzzzzh8 (W350 §B.4 D1): no type test -- the oracle passes the LITERAL 19 to the ring engine and to
	   mm_prepare (@0x9350 / @0x9220 / @0x9380), and so does ours now; the per-channel type is unused. */
	(void) type;

	/*@ #FAITHFUL-999zzzzzzzzzzh6 (W345 §3-§5, W346 §1 rules 2/3/4/9/10, TASKS #411): THE ORACLE'S RSSI TICK.
	   Sampler anon@0x9168 mode 4: the ten channel words are summed and the ten-channel MEAN is converted
	   ONCE (`jal optic_calc_voltage` with a3 = the mean, the 1490rx gain bank in a2 -- the gain step lives
	   inside it: decrement iff |raw| >= 29492, increment iff < 6553, *voltage = 0 and +4012); the converted
	   value is PUSHED into the ring first (@0x9360) and the +4012 tested after (@0x9370), so a gain-step tick
	   pushes a ZERO -- which shortens the boxcar and, at slot 0, makes the engine keep the old average: that
	   is why stock never publishes 0 on a re-range. Ours converted every CHANNEL and threw the result away on
	   this arm (the AGC ran on one noisy channel, the value never entered the ring), fed the RAW mean into a
	   depth-2 window with a 10 % EWMA and no wrap, and returned before the push on a gain step.
	   The OCAL sweep arm (state 10) converts per channel (@0x9200) and stores one word per tick; its shape is
	   999zzzzzzzzzzh8's (W350 §B). */
#if (OPTIC_PERIODIC_RSSI == ACTIVE)
#if (OPTIC_OCAL_SUPPORT == ACTIVE)
	/*@ #FAITHFUL-999zzzzzzzzzzh8 (W350 §B.2/§B.4 D3/§B.5 F): 7.5.1 sampler Arm A (0x91b4-0x9264) -- state 10 tested FIRST
	   (@0x91bc); channel 0 converted; ONE word stored per tick; return 0 (@0x9264) so optic_mm_measure stops
	   after channel 0 and optic_mm_ctrl_rssi1490 runs its `==` test every tick. Any rc other than +4012
	   stores the (zeroed) voltage (@0x9208 -> @0x9234). Ours chose the arm on the mode, stored up to ten
	   samples per tick and returned an error without storing. */
	if (p_ctrl->state.current_state == OPTIC_STATE_MEASURE) {
		ret = optic_calc_voltage (
			OPTIC_MEASURE_POWER_RSSI_1490, OPTIC_VREF_0MV,
			&(meas->gain[*gain_selector]), read,
			gain_selector, &voltage);
		if (ret == OPTIC_STATUS_GAIN_SELECTOR_UPDATED) {
			ocal->measure_index = 0;				/* 0x9214 */
			ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_POWER_RSSI_1490);	/* 0x921c */
			if (ret != OPTIC_STATUS_OK)
				return ret;
			return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
		}
		ocal->measure_buffer[ocal->measure_index] = voltage;
		ocal->measure_index ++;
		return OPTIC_STATUS_OK;					/* 0x9264 */
	}
#endif
	/* sum up all channel values */
	*p_temp += read;
	if (i == (OPTIC_MM_CHANNELS - 1)) {
		uint8_t idx = meas->measure_index[OPTIC_MEASURE_POWER_RSSI_1490];
		int32_t sum = 0;
		uint8_t cnt;

		/* current unfiltered average of the ten channels */
		*p_temp = (int16_t) optic_int_div_rounded (*p_temp,
			OPTIC_MM_CHANNELS);
		/* ONE conversion per tick, on the mean; the gain step is inside */
		ret = optic_calc_voltage (
			OPTIC_MEASURE_POWER_RSSI_1490, OPTIC_VREF_0MV,
			&(meas->gain[*gain_selector]), (int16_t) *p_temp,
			gain_selector, &voltage);
		/*@ the oracle's ring engine anon@0x9018 with (type 19, depth 4, weight 0): push FIRST */
		meas->measure_history[OPTIC_MEASURE_POWER_RSSI_1490][idx] = (int16_t) voltage;	/*@ `lh` tap @0x9348 -- SIGNED */
		for (cnt = 0; cnt < OPTIC_MM_RSSI_AVERAGE_DEPTH; cnt++) {
			if (meas->measure_history[OPTIC_MEASURE_POWER_RSSI_1490][cnt] == 0)
				break;			/*@ sum to the first zero entry, @0x90ac */
			sum += meas->measure_history[OPTIC_MEASURE_POWER_RSSI_1490][cnt];
		}
		if (cnt > 0)				/* else KEEP the old average (n == 0) */
			meas->average[OPTIC_MEASURE_POWER_RSSI_1490] =
				(int16_t) optic_int_div_rounded (sum, cnt);
		idx = (uint8_t) (idx + 1);
		if (idx == OPTIC_MM_RSSI_AVERAGE_DEPTH)	/*@ the weight-0 wrap, @0x9104 */
			idx = 0;
		meas->measure_index[OPTIC_MEASURE_POWER_RSSI_1490] = idx;
		/*@ AFTER the push: the gain step re-arms the channel and reports 4012 (@0x9370) */
		if (ret == OPTIC_STATUS_GAIN_SELECTOR_UPDATED) {
			ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_POWER_RSSI_1490);
			if (ret != OPTIC_STATUS_OK)
				return ret;
			return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
		}
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
#else
	/* automatic gain correction in optic_calc_voltage() */
	ret = optic_calc_voltage (
		OPTIC_MEASURE_POWER_RSSI_1490, OPTIC_VREF_0MV,
		&(meas->gain[*gain_selector]), read,
		gain_selector, &voltage);
	if (ret == OPTIC_STATUS_GAIN_SELECTOR_UPDATED) {
#if (OPTIC_OCAL_SUPPORT == ACTIVE)
		ocal->measure_index = 0;
#endif
		ret = optic_mm_prepare (p_ctrl, type);
		if (ret != OPTIC_STATUS_OK)
			return ret;
		return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
	}
	if (ret != OPTIC_STATUS_OK)
		return ret;
#if (OPTIC_OCAL_SUPPORT == ACTIVE)
	ocal->measure_buffer[ocal->measure_index] = voltage;
	ocal->measure_index ++;
#endif
#endif

	return OPTIC_STATUS_IGNORE;
}

/** prepare the average array till a moving average can be used. */
static enum optic_errorcode mm_prepare_avg (struct optic_control *p_ctrl,
					     uint8_t type, int16_t read)
{
	struct optic_measurement *meas = &(p_ctrl->calibrate.measurement);
	uint8_t *m_index = meas->measure_index;
	uint8_t j;
	int32_t temp = 0;

	/* fill init-average table */
	meas->measure_history[type][m_index[type]] = read;

	/*@ 🔴 #FAITHFUL 999zzzs: THE SUM MUST INCLUDE THE SAMPLE WE JUST STORED.
	   The old bound was `j < m_index[type]`, i.e. the slot written one line above was
	   EXCLUDED. On the very first sample m_index is 0, so the loop body never ran, `j`
	   stayed 0, the `if (j > 0)` was false and average[type] was left at ZERO — and every
	   later average lagged one sample behind for the life of the walk.
	   The oracle's fill phase (anon@0x9018, 0x9058-0x90e0) walks the WHOLE window and stops
	   at the first UNFILLED slot instead:
	       sum = 0; cnt = 0;
	       while (cnt < depth) { v = history[type][cnt]; if (v == 0) break; sum += v; cnt++; }
	       if (cnt) average[type] = div_round(sum, cnt);
	   so the new sample is always counted, because it is at index m_index and every slot
	   below it is already non-zero.
	   ⚠ The oracle ADDS the terminating zero to its sum (`addu $9,$9,$8` sits in the delay
	   slot of the `beqz` at 0x90b0) but does NOT count it. Adding zero is a no-op, so the
	   loop below is equivalent rather than byte-identical — asserting the PROPERTY, not the
	   emission.
	   ⚠ The oracle also wraps the index (`idx = 0` when `weight == 0 && idx == depth`, 0x90f0/0x9104),
	   which turns the window into a ring. That arm is reachable only with weight 0 = the depth-4 RSSI
	   call site, and #FAITHFUL-999zzzzzzzzzzh6 ports it THERE, inline in mm_rssi_measure's periodic arm. This helper is
	   only ever entered with weight 1 or 5, where the oracle does not wrap either -- do not add the wrap
	   here. */
	for (j = 0; j < OPTIC_MM_AVG_DEPTH(type); j++) {
		if (meas->measure_history[type][j] == 0)
			break;
#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_MMSTACK == ACTIVE))
		OPTIC_DEBUG_ERR("optic_mm_measure(%d): hist %d",
				type, meas->measure_history[type][j]);
#endif
		temp += meas->measure_history[type][j];
	}
	if (j > 0)
		meas->average[type] = (int16_t)optic_int_div_rounded (temp, j);

	m_index[type] ++;

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode optic_mm_measure ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_measurement *meas = &(cal->measurement);
	uint8_t i, type;
	int16_t read[OPTIC_MM_CHANNELS];
	int32_t temp = 0;

	ret = optic_ll_mm_measure ( meas->measure_type, read );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	for (i=0; i < OPTIC_MM_CHANNELS; i++) {
		type = meas->measure_type[i];
		if (type >= OPTIC_MEASURE_MAX)
			continue;
		/* internal RSSI mode and RSSI state triggered from command */
		if (p_ctrl->state.current_state == OPTIC_STATE_MEASURE ||
			meas->mode == OPTIC_MEASUREMODE_RSSI) {
			ret = mm_rssi_measure (p_ctrl, i, 
				type, read[i], &temp);
			/* continue with the next value of another channel */
			if (ret == OPTIC_STATUS_IGNORE)
				continue;
			/*if (ret != OPTIC_STATUS_OK)*/
			/* check always return if not ???
			if (type != OPTIC_MEASURE_POWER_RSSI_1490)
				return OPTIC_STATUS_IGNORE;
			*/
			return ret;
		}
#if (OPTIC_PERIODIC_RSSI == ACTIVE)
		/* RSSI1490 measurement is not working in cyclic condition,
		  so ignore this value  */
		if (type == OPTIC_MEASURE_POWER_RSSI_1490)
			continue;
#endif
		/* initial measurement for buildinng up first average */
		if (meas->measure_index[type] < OPTIC_MM_AVG_DEPTH(type)) {
			ret = mm_prepare_avg (p_ctrl, type, read[i]);
			/* continue with the next value of another channel */
			continue;
		}
		/* filter new value */
		if (type > OPTIC_MEASURE_OFFSET_GS5){
			temp = meas->average[type] *
				(100 - OPTIC_MM_FILTER_FACTOR_MEASURE);
			temp += (read[i] * OPTIC_MM_FILTER_FACTOR_MEASURE);
		} else {
			/* filter gain and offset MM even more
			  in order to reduce noisy Temperature and RSSI MM */
			temp = meas->average[type] *
					(100 - OPTIC_MM_FILTER_FACTOR_GAIN_OFFS);
			temp += (read[i] * OPTIC_MM_FILTER_FACTOR_GAIN_OFFS);
		}
		meas->average[type] = (int16_t)
				optic_int_div_rounded( temp, 100 );
	}

	return OPTIC_STATUS_OK;
}

/**
	measure rx voltage for RX power measurement

	- configure M_SET for type -> optic_ll_mm_init()
	- measure raw voltage (M_RESULT)
	- correct gain, if needed .. and measure again
	- voltage_corr = voltage_measured / gain_factor[gain] * gain_correction[gain]
			 - offset_corr[gain]

*/

static enum optic_errorcode optic_mm_powervoltage_get ( struct optic_control
						        *p_ctrl,
						        const enum
						        optic_measure_type
						 	type )
{
	enum optic_errorcode ret;

	struct optic_state *state = &(p_ctrl->state);
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_measurement *meas = &(cal->measurement);
	enum optic_vref vref;
	uint8_t *p_gain_selector;
	uint16_t *p_meas_voltage;

	if (state->buffer[state->index_buffer] == OPTIC_STATE_MEASURE)
		return OPTIC_STATUS_ERR;
	
	switch (type) {
	case OPTIC_MEASURE_POWER_RSSI_1490:
		/*@ #FAITHFUL-999zzzzzzzzzzh6 (W345 §4, W346 rules 1/7/8): the oracle's publish arm for type 19 is THREE instructions --
		   `lhu $2,0x4d2($4)` @0x9410 (average[19]) / `sh $2,0x57a($4)` @0x9418 / return 0 (`move $18,$zero`
		   @0x940c, a delay slot) -- no optic_calc_voltage, no gain step, no measure_index clear, no
		   re-prepare: the value was converted when it entered the ring. Ours fell through the shared
		   conversion below, converting a second time, and returned ITS rc -- a +4012 or -4701 here stranded
		   meas_power_1490_rssi, _1550_rssi and _1550_rf, because type 19 is the first type of the walk. */
		cal->meas_voltage_1490_rssi =
			(uint16_t) meas->average[OPTIC_MEASURE_POWER_RSSI_1490];
		return OPTIC_STATUS_OK;
	case OPTIC_MEASURE_POWER_RF_1550:
		if (cal->measurement.measure_index[type] < OPTIC_MM_AVG_DEPTH(type))
			return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
		vref = p_ctrl->config.measurement.rf_1550_vref;
		p_gain_selector = &(meas->gain_selector_1550rf);
		p_meas_voltage = &(cal->meas_voltage_1550_rf);
		break;
	case OPTIC_MEASURE_POWER_RSSI_1550:
		if (cal->measurement.measure_index[type] < OPTIC_MM_AVG_DEPTH(type))
			return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
		vref = p_ctrl->config.measurement.rssi_1550_vref;
		p_gain_selector = &(meas->gain_selector_1550rx);
		p_meas_voltage = &(cal->meas_voltage_1550_rssi);
		break;
	case OPTIC_MEASURE_VOLTAGE_DDMI:
		/*@ #FAITHFUL-W46 F4(a) -- oracle selector (anon @0x93b8) arm for type 16.
		   Three things make this arm unlike its neighbours, all read off the
		   binary:
		     · vref is the LITERAL 1 (`addiu $5,$zero,0x1' @0x9438), not a config
		       field -- 17 reads ctrl+0x66c and 18 reads ctrl+0x668, but 16 reads
		       nothing. ⭐ Corroborated from the other side: the callee's jump-table
		       arm 16 hardcodes 0x4080 == VREF_VAL(1) | TSTRP, the same 1.
		     · the gain-selector pointer is ctrl+0x16e, our gain_selector_ddmi.
		     · there is NO measure_index/AVG_DEPTH gate here. The neighbours gate
		       inside this switch; for type 16 the oracle gates in the CALLER
		       (optic_mm_power_get @0xa180-0xa188), which is where F4(b) puts it.
		   ⚠ The pointer-forming addiu for this arm is at 0x943c and FALLS THROUGH
		   from 0x9438; three of the four arms' pointers sit in DELAY SLOTS, so an
		   address-ordered read assigns 0x580/0x582 to the wrong types. */
		vref = (enum optic_vref) 1;
		p_gain_selector = &(meas->gain_selector_ddmi);
		p_meas_voltage = &(cal->meas_voltage_ddmi);
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	/* automatic gain correction in optic_calc_voltage() */
	ret = optic_calc_voltage ( type, vref,
				   &(meas->gain[*p_gain_selector]),
				   meas->average[type],
				   p_gain_selector,
				   p_meas_voltage );

	if (ret == OPTIC_STATUS_GAIN_SELECTOR_UPDATED) {
		meas->measure_index[type] = 0;

		ret = optic_mm_prepare ( p_ctrl, type );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
	}

	return ret;
}

/**
   Initialize the Measurement Module (MM).

   	- Set ADC control to default values
      	  GPON_MM_SLICE_PDI.ADC = 0x004C 9262
   	- Disable all measurement channels and open all hardware switches
          GPON_MM_SLICE_PDI.M_SET_0...9 = 0x0000 0000
	- Set the measurement time interval to 1 ms
 	  (this is different from the hardware default value!)
	  GPON_MM_SLICE_PDI.M_TIME_CONFIG = 0x0000 7918
	- Reset the ADC clock divider
	  GPON_MM_SLICE_PDI.MMADC_CLK = 0x0000 0001
	  GPON_MM_SLICE_PDI.MMADC_CLK = 0x0000 0000
	- Initialize the LOS interrupt threshold
	  GPON_MM_SLICE_PDI.ALARM_CFG.LOS_CFG = 0x0000
	- Initialize the overload interrupt threshold
	  GPON_MM_SLICE_PDI.ALARM_CFG.OVERLOAD_CFG = 0xFFFF
	- Initialize MM filter paramaeters
	  GPON_MM_SLICE_PDI.MM_CFG.MM_CLKCFG = 0x0C
	  GPON_MM_SLICE_PDI.MM_CFG.MM_DECCFG = 0x0
	- prepare M_SET for channel 1,2,3 (VDD/2, VBE1, VBE2)
	- estimate gain selector for pn junction measurement (channel 4)
	- prepare M_SET for channel 4
	- Perform the measurement path calibration. optic_ll_mm_calibrate()

   \return
   - OPTIC_STATUS_OK - MM successfully initialized,
   - OPTIC_STATUS_INIT_FAIL - MM not initialized
*/
enum optic_errorcode optic_mm_init ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	uint8_t *chan = cal->measurement.channel;
	uint8_t i;

	/*@ #FAITHFUL (W45): the oracle's optic_mm_init opens with `addiu $2,$zero,0x5' @0x94c8 /
	   `sw $2,0x174($4)' @0x94e8 -- a 4-byte UNCONDITIONAL store, the FIRST store of the body,
	   ahead of every call. We wrote nothing here and were left at 0 = OPTIC_MEASUREMODE_INIT,
	   a fully functional arm, so WE START THE MM WALK WHERE STOCK WAITS.
	   ⭐ This store is also the interlock for the other half of W24 §1.6: our ours-only
	   init-time optic_mm_control call is a guaranteed NO-OP under mode 5, which is why the two
	   defects are one. */
	cal->measurement.mode = OPTIC_MEASUREMODE_NONE;

	/*@ #FAITHFUL 999zzzl: the oracle stops the measurement timer here, before it
	   touches any measurement state (optic_mm_init step 1).
	   ⚠ THE RACE A3 R5 FILED IS REFUTED, and this is a fidelity fix, not a fix for
	   that: optic_mm_init's only caller on either side is goi_init_ctrl, which
	   already calls optic_timer_stop(OPTIC_TIMER_ID_MEASURE) ahead of it
	   (drv_optic_goi.c:1111) with nothing in between that re-arms it — and
	   del_timer/timer_delete are the NON-sync variants, so no number of calls can
	   stop an in-flight tick anyway. */
	optic_timer_stop ( OPTIC_TIMER_ID_MEASURE );

	ret = optic_ll_mm_init ();
	if (ret != OPTIC_STATUS_OK)
		return ret;

	for (i=0; i<OPTIC_MM_CHANNELS; i++)
		cal->measurement.measure_type[i] = OPTIC_MEASURE_NONE;

	cal->thresh_codeword_ovl = 0xFFFF;
	cal->thresh_codeword_los = 0x0000;
	ret = optic_mm_thresh_set ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ 🔴 #FAITHFUL 999zzzl — THE LOAD-BEARING HALF OF A3 R5, and it is not the timer.
	   The oracle clears the per-type sample RING and the index array in ONE fused loop
	   (0x952c-0x9548): memset(ctrl+0x178 + 0x28*i, 0, 0x28) for i = 0..N, plus
	   ctrl[0x498+i] = 0. 0x28 = 40 = int16_t[OPTIC_MM_INIT_AVERAGE_DEPTH]. We cleared
	   ONLY the index array and never touched measure_history[][] anywhere.
	   Consequence, and it is a wrong value handed to userland: goi_init_ctrl re-runs on
	   TABLE_CALC / MODECHANGE / CALIBRATE / RUN, so with the indices zeroed but the rows
	   retained, the averaging path re-reads slots still holding the PREVIOUS mode's
	   samples until the ring refills. Temperature / power / RSSI averages immediately
	   after any mode change were contaminated with pre-change data. Stock cannot do that.
	   ⚠ Do not gate a check on a `memset` relocation appearing in our .ko — GCC may emit
	   an inline word-store loop instead, which is equally correct. */
	memset (cal->measurement.measure_history, 0,
		sizeof (cal->measurement.measure_history));
	for (i=0; i<OPTIC_MEASURE_MAX; i++)
		cal->measurement.measure_index[i] = 0;

	/*@ #FAITHFUL-999zzzzzzzzzzh9 (W359 §2.1, W350 §A.5; TASKS #413) -- 7.5.1 optic_mm_init's zero run 0x9550..0x9598,
	   WHOLE AND IN PLACE: nineteen straight-line stores directly after the ring/index loop above
	   (0x952c..0x9548) and before the channel assignment below, i.e. BEFORE optic_calc_pn_gain_sel
	   can return.  Ours ran the fourteen it had after optic_calc_pn_gain_sel, so each of that
	   function's error returns left every one of them standing where stock had zeroed it; and five
	   (0x8fc, 0x570, 0x572, 0x574, 0x576) we cleared nowhere at all.  Listed in the oracle's order.
	   optic_ctrl_reset clears every field here EXCEPT temp_measure (0x8fc) and the two *_prev words
	   (0x592 / 0x596) -- W359 §2.2, measured over its full 832-byte span; this sentence replaces the
	   "treat the rest of the group as unverified" note that stood here until the span was re-read.
	   What the zeroes MEAN (W359 §4.6, §5, §6): 0x570 and 0x572 are re-seed sentinels (the next
	   sample is taken unblended); 0x8fc restarts the 10-sample warm-up that holds off
	   optic_mm_calculate's APD-off arm; 0x574 / 0x576 are plain values -- with 0x576 = 0 the next
	   dual/single-loop pass sees |T - 0| over the threshold and runs optic_mpd_ota_calibration once,
	   which re-latches it.  That forced re-calibration is stock behaviour, not a side effect.
	   ⭐ #FAITHFUL 999zzzl (kept): goi_init_ctrl calls optic_ctrl_reset only on CALIBRATE / RUN, so on
	     TABLE_CALC / MODECHANGE / RESET this is stock's ONLY clear -- after a mode change stock's
	     cal_init_bias_current_get / _mod_current_get read 653 / 727 (dbias = dmod = 0 => the bare
	     converter offsets) until the next optic_mpd_bias_set.  A stock reading of exactly 653 / 727
	     is diagnostic of the zeroed shadow.
	   ⭐ #FAITHFUL-999zzzzzzzzzzg8 (kept): the *_prev pair is optic_mpd_stable_get's DIVISOR and zero
	     is its "no previous average yet" sentinel, tested before dividing.
	   #FAITHFUL-999zzzzzzzzzzh8 (W350 §A.4) landed the 0x57a..0x584 group, 0x578, 0x590/0x594, 0x5ac. */
	p_ctrl->temp_measure        = 0;	/*@ 0x8fc @0x9550 (u32) */
	cal->dbias                  = 0;	/*@ 0x5a8 @0x9554 */
	cal->dmod                   = 0;	/*@ 0x5aa @0x9558 */
	cal->vapd_target            = 0;	/*@ 0x5ac @0x955c */
	cal->abias_average          = 0;	/*@ 0x590 @0x9560 */
	cal->abias_average_prev     = 0;	/*@ 0x592 @0x9564 */
	cal->amod_average           = 0;	/*@ 0x594 @0x9568 */
	cal->amod_average_prev      = 0;	/*@ 0x596 @0x956c */
	cal->temperature_int_nom    = 0;	/*@ 0x570 @0x9570 */
	cal->temperature_ext_nom    = 0;	/*@ 0x572 @0x9574 */
	cal->temperature_ext        = 0;	/*@ 0x578 @0x9578 */
	cal->temperature_int        = 0;	/*@ 0x574 @0x957c */
	cal->temperature_int_ota    = 0;	/*@ 0x576 @0x9580 */
	cal->meas_voltage_1490_rssi = 0;	/*@ 0x57a @0x9584 */
	cal->meas_current_1490_rssi = 0;	/*@ 0x57c @0x9588 */
	cal->meas_voltage_1550_rf   = 0;	/*@ 0x57e @0x958c */
	cal->meas_voltage_1550_rssi = 0;	/*@ 0x580 @0x9590 */
	cal->meas_power_1490_rssi   = 0;	/*@ 0x584 @0x9594 (u32) */
	optic_rx_power_measured     = false;	/*@ #FAITHFUL-FIX(rx alarm on a measured power): the zero above is no reading */
	cal->meas_voltage_ddmi      = 0;	/*@ 0x582 @0x9598 */

	/* init channel assignment */
	for (i=OPTIC_MEASURE_OFFSET_GS0; i<=OPTIC_MEASURE_OFFSET_GS5; i++)
		chan[i] = OPTIC_CHANNEL_MEASURE_OFFSET;
	for (i=OPTIC_MEASURE_GAIN_GS0; i<=OPTIC_MEASURE_GAIN_GS5; i++)
		chan[i] = OPTIC_CHANNEL_MEASURE_GAIN;

	chan[OPTIC_MEASURE_VDD_HALF] =    OPTIC_CHANNEL_MEASURE_VDD_HALF;
	chan[OPTIC_MEASURE_VBE1] =        OPTIC_CHANNEL_MEASURE_VBE1;
	chan[OPTIC_MEASURE_VBE2] =        OPTIC_CHANNEL_MEASURE_VBE2;
	chan[OPTIC_MEASURE_VOLTAGE_PN] =  OPTIC_CHANNEL_MEASURE_VOLTAGE_PN;
	chan[OPTIC_MEASURE_POWER_RSSI_1490] =
					  OPTIC_CHANNEL_MEASURE_POWER_RSSI_1490;
	chan[OPTIC_MEASURE_POWER_RF_1550] =
					  OPTIC_CHANNEL_MEASURE_POWER_RF_1550;
	chan[OPTIC_MEASURE_POWER_RSSI_1550] =
					  OPTIC_CHANNEL_MEASURE_POWER_RSSI_1550;
	/*@ #FAITHFUL-W46 F2(d): without this, channel[16] keeps its memset 0 after the enum
	   renumber and the DDMI type would be measured on channel 0 instead of channel 9. */
	chan[OPTIC_MEASURE_VOLTAGE_DDMI] = OPTIC_CHANNEL_MEASURE_VOLTAGE_DDMI;

	/* init gain settings */
	cal->measurement.gain[0].factor =  1; /* factor= 0,25 */
	cal->measurement.gain[1].factor =  2; /* factor=  0,5 */
	cal->measurement.gain[2].factor =  4; /* factor=  1,0 */
	cal->measurement.gain[3].factor =  8; /* factor=  2,0 */
	cal->measurement.gain[4].factor = 16; /* factor=  4,0 */
	cal->measurement.gain[5].factor = 64; /* factor= 16,0 */

	for (i=0; i<6; i++) {
		cal->measurement.gain[i].correction =
					(1 << OPTIC_FLOAT2INTSHIFT_CORRFACTOR);
		cal->measurement.gain[i].offset = 0;
	}

	/* init gain selectors */
	ret = optic_calc_pn_gain_sel ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	cal->measurement.gain_selector_1490rx = OPTIC_GAIN_SELECTOR_POWER_INIT;
	cal->measurement.gain_selector_1550rf = OPTIC_GAIN_SELECTOR_POWER_INIT;
	cal->measurement.gain_selector_1550rx = OPTIC_GAIN_SELECTOR_POWER_INIT;
	/*@ #FAITHFUL-W46 F2(c): the oracle stores the SAME value to FOUR selectors in one block
	   (0x9670/0x9674/0x9678/0x967c, order 1490rx, 1550rf, 1550rx, ddmi), then 0/0/150 to
	   rssi1490, intermediate_rssi1490 and ddmi_settle at 0x9684/0x9688/0x968c. */
	cal->measurement.gain_selector_ddmi   = OPTIC_GAIN_SELECTOR_POWER_INIT;

	cal->measurement.rssi1490 = 0;
	cal->measurement.intermediate_rssi1490 = 0;
	cal->measurement.ddmi_settle = OPTIC_MM_DDMI_SETTLE_INIT;

	/*@ #FAITHFUL 999zzzl: optic_mm_init's tail is optic_mm_prepare and nothing after it.
	   ⛔ THE optic_mm_control CALL THAT USED TO BE HERE WAS OURS-ONLY 4.5.0 SCAFFOLDING.
	   The oracle's counterpart optic_mm_ctrl @0x9848 has exactly TWO callers, both
	   optic_thread_measure; optic_mm_init is not among them. And it was not inert: our
	   optic_mm_control acts when state == OPTIC_STATE_CALIBRATE — one of the states
	   goi_init_ctrl runs in — so it could call optic_mm_measure and advance the MM FSM as
	   far as optic_state_set(OPTIC_STATE_RUN) from INSIDE init. Stock never does.
	   ⚠ RISK ACKNOWLEDGED: removing an init-time FSM kick changes WHEN the
	   CALIBRATE->RUN transition first fires, which is exactly the class of change worth
	   watching on the next boot. It is landed anyway because leaving an ours-only FSM
	   advance inside init would mask any other init-order finding. */
	ret = optic_mm_prepare ( p_ctrl, OPTIC_MEASURE_GAIN_GS0 );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode optic_mm_control_run ( struct optic_control *p_ctrl)
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_measurement *meas = &(p_ctrl->calibrate.measurement);
	uint8_t measure_type, gain_select;
	static int8_t counter = OPTIC_CHANNEL_MEASURE_UPDATE_CYCLE + 1;
	static int8_t gain_select_old;
	static int8_t rssi_counter = OPTIC_CHANNEL_MEASURE_RSSI_UPDATE_CYCLE + 1;
	static uint8_t meas_type_old;

	switch (meas->mode) {
	case OPTIC_MEASUREMODE_INIT:
#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_MMTIME == ACTIVE))
		print_measure_jiffies(meas->measure_history);
#endif
		/* an internal RSSI measurement was ongoing in the step before */
		if(meas->intermediate_rssi1490) {
			/* proceed from last gain/offset measurment */
			measure_type = meas_type_old; 
			meas->intermediate_rssi1490 = 0;
		}
		else { /* after startup or any state change */
			measure_type = OPTIC_MEASURE_OFFSET_GS0 +
			gain_select_sequence[meas->gain_selector_cal_index];
		}
		ret = optic_mm_prepare ( p_ctrl, measure_type );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_VDD_HALF);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_VBE1);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_VBE2);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_VOLTAGE_PN);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*@ #FAITHFUL-W46 F4(c): DDMI sits BETWEEN VOLTAGE_PN and RF_1550, giving
		   VDD_HALF -> VBE1 -> VBE2 -> VOLTAGE_PN -> VOLTAGE_DDMI -> RF_1550 ->
		   RSSI_1550 == the oracle's walk table .rodata+0x700 = {12,13,14,15,16,17,18}.
		   ⭐ That table is a CONTIGUOUS RANGE, and it is contiguous only because 7.5.1
		   numbers DDMI 16 and RSSI-1490 19 -- which is the structural point of the
		   renumber in 999zzzzc4. Appending DDMI at 19 instead would have left the
		   walk needing a special case forever. */
		ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_VOLTAGE_DDMI);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_mm_prepare ( p_ctrl, OPTIC_MEASURE_POWER_RF_1550);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_POWER_RSSI_1550);
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/* only update if calibration was done before */
		if(meas->rssi1490 == 0) 
			counter = OPTIC_CHANNEL_MEASURE_UPDATE_CYCLE + 1;

		rssi_counter = OPTIC_CHANNEL_MEASURE_RSSI_UPDATE_CYCLE + 1;
		meas->mode = OPTIC_MEASUREMODE_PARALLEL;
		break;
	case OPTIC_MEASUREMODE_PARALLEL:
		ret = optic_mm_measure ( p_ctrl );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		/*@ #FAITHFUL-999zzzzzzzzzzh8 (W350 §H, W58 §4.2): 7.5.1 decrements the DDMI settle count ONLY here -- state 9, mode 1,
		   after the measure @0x9a64 returned 0: `lbu / beqz / addiu -1 / sb 0x4ee` @0x9a74-0x9a84, a
		   saturating decrement. The mode 0/2/3/4/5 arms do not touch it. */
		if (meas->ddmi_settle != 0)
			meas->ddmi_settle--;
#if (OPTIC_PERIODIC_RSSI == ACTIVE)
		/* trigger internal RSSI measurement */
		if (--rssi_counter <= 0) {
			/* remember actual gain/offset measurement setting */
			meas_type_old = meas->measure_type[0];

			/* prepare internal RSSI measurement */
			meas->mode = OPTIC_MEASUREMODE_RSSI;
			ret = optic_mm_prepare (p_ctrl,
						OPTIC_MEASURE_POWER_RSSI_1490);
			if (ret != OPTIC_STATUS_OK)
				return ret;
			
			/* set internal RSSI synchronization bit */
			meas->rssi1490 = 1;
			break;
		} else
#endif
		{
#if (OPTIC_MM_CALIBRATION_UPDATE == ACTIVE)
		if (--counter <= 0) {
			gain_select = meas->gain_selector_cal_index;

#if (OPTIC_MM_GAIN_CORRECTION == ACTIVE)
			/* last measurement was "offset" */
			/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§10 sibling): the oracle module reads `chip_version` at exactly two
			   sites (0x202c the optic_ctrl_reset store, 0x7c9c the ioctl getter; 4 relocations
			   module-wide), so no oracle function predicates on it -- the A11 guard was 4.5.0 scaffolding
			   for silicon this die is not (chip 0xA22), inert here and absent in stock. */
			if ((meas->measure_type[0] ==
				OPTIC_MEASURE_OFFSET_GS0 +
				gain_select_sequence[gain_select])) {
				measure_type = OPTIC_MEASURE_GAIN_GS0 +
					gain_select_sequence[gain_select];
			} else
#endif
				/* last measurement was "gain" */
				{
					gain_select_old =
						gain_select_sequence[gain_select];
					/* next offset configuration */
					meas->gain_selector_cal_index++;
					if (meas->gain_selector_cal_index >= 6)
						meas->gain_selector_cal_index=0;
					gain_select =
						meas->gain_selector_cal_index;
					measure_type = OPTIC_MEASURE_OFFSET_GS0
						+ gain_select_sequence[gain_select];
				}
				ret = optic_mm_prepare ( p_ctrl, measure_type );
				if (ret != OPTIC_STATUS_OK)
					return ret;

				meas->mode = OPTIC_MEASUREMODE_CALIBRATE;
			}
		}
		break;
	case OPTIC_MEASUREMODE_CALIBRATE:
		gain_select = meas->gain_selector_cal_index;

		if (meas->measure_type[0] == OPTIC_MEASURE_OFFSET_GS0 +
			gain_select_sequence[gain_select]) {
			/*@ #FAITHFUL-PORT(473 mm calibrate rc) — 999zzzzzzzzzzl6, W603 §0x9848 D2: 7.5.1
			   @0x9b88 DISCARDS optic_mm_calibrate's return (counter 11, mode 1, 0x4ec = 0 follow
			   @0x9b90-0x9ba4 unconditionally). Returning it froze the rotating measurement in
			   CALIBRATE after one zero-divisor (-4701) gain/offset pair. */
			(void) optic_mm_calibrate ( p_ctrl, gain_select_old);
		}

		counter = OPTIC_CHANNEL_MEASURE_UPDATE_CYCLE + 1;
#endif
		meas->mode = OPTIC_MEASUREMODE_PARALLEL;
		/* release internal RSSI synchronisation bit */
		meas->rssi1490 = 0;
		break;
#if (OPTIC_OCAL_SUPPORT == ACTIVE)
	case OPTIC_MEASUREMODE_OCAL:
		meas->gain_selector_cal_index = 0;
		ret = optic_state_set (p_ctrl, OPTIC_STATE_MEASURE);
		if (ret != OPTIC_STATUS_OK)
			return ret;
		meas->mode = OPTIC_MEASUREMODE_INIT;
		break;
#endif
	case OPTIC_MEASUREMODE_RSSI:
		ret = optic_mm_measure ( p_ctrl );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		meas->mode = OPTIC_MEASUREMODE_INIT;
		/* set syncronisation information for changes 
		 * between internal RSSI and parallel measurement modes */
		meas->intermediate_rssi1490 = 1;
		break;

	case OPTIC_MEASUREMODE_NONE:
		/*@ 7.5.1 mode 5 is a NO-OP that returns OK (state 8 @0x9890 -> 0x9c98).
		   It is deliberately NOT folded into `default', which returns -1. */
		break;

	default:
		return OPTIC_STATUS_ERR;
	}

	return ret;
}

#if (OPTIC_OCAL_SUPPORT == ACTIVE)
static enum optic_errorcode optic_mm_ctrl_rssi1490 (struct optic_control *p_ctrl)
{
	struct optic_measurement *meas = &(p_ctrl->calibrate.measurement);
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	switch (meas->mode) {
	case OPTIC_MEASUREMODE_INIT:
#if (OPTIC_CAL_RSSI1490_USE_ALL_CHANNELS == ACTIVE)
		ret = optic_mm_prepare (p_ctrl, OPTIC_MEASURE_POWER_RSSI_1490);
		if (ret != OPTIC_STATUS_OK)
			return ret;
#endif
		meas->mode = OPTIC_MEASUREMODE_PARALLEL;
		break;

	case OPTIC_MEASUREMODE_PARALLEL:
		ret = optic_mm_measure ( p_ctrl );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		if (meas->ocal.measure_index == meas->ocal.measure_number) {

				ret = optic_state_set (p_ctrl, OPTIC_STATE_RUN);
				if (ret != OPTIC_STATUS_OK)
					return ret;
				meas->mode = OPTIC_MEASUREMODE_INIT;
#ifndef OPTIC_LIBRARY
				IFXOS_EventWakeUp (&(meas->ocal.event_measure));
#endif
		}
		break;
	case OPTIC_MEASUREMODE_OCAL:
		meas->gain_selector_cal_index = 0;
		ret = optic_state_set (p_ctrl, OPTIC_STATE_MEASURE);
		if (ret != OPTIC_STATUS_OK)
			return ret;
		meas->mode = OPTIC_MEASUREMODE_INIT;
		break;


	default:
		return OPTIC_STATUS_ERR;
	}

	return OPTIC_STATUS_OK;
}
#endif

enum optic_errorcode optic_mm_control ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t state = p_ctrl->state.current_state;
	struct optic_measurement *meas = &(p_ctrl->calibrate.measurement);
	uint8_t type, gain_select;

	if (state == OPTIC_STATE_CALIBRATE) {
	    	switch (meas->mode) {
			case OPTIC_MEASUREMODE_INIT:
				ret = optic_mm_measure ( p_ctrl );
				if (ret != OPTIC_STATUS_OK)
					return ret;

				/* necessary number of measurements collected for
				   type? -> next one */
				type = meas->measure_type[0];

				/*@ #FAITHFUL-790: per-type window (oracle @0x9290:
				   5 for type >= 12, 1 below). This is THE walk
				   advance gate -- with the old flat 20 the sweep
				   needed ~380 ticks and never reached the
				   temperature types 12/13/14/15 before the FSM
				   restarted it. */
				if (meas->measure_index[type] <
					OPTIC_MM_AVG_DEPTH(type))
						return ret;

				/*@ #FAITHFUL-W57 §0 -- THE ORACLE'S SKIP IS A LOOP
				   BACK INTO THE BOUND TEST, not a straight-line
				   type++. optic_mm_ctrl @0x98c8:
				     98c8 addiu $5,$5,1      ++type
				     98cc andi  $5,$5,0xff
				     98d0 sltiu $2,$5,0x14   type < MAX(20)?
				     98d4 bnez  -> 0x98e8    in range
				     98dc sw $2,0x174($16)   else mode = CALIBRATE
				     98e8 beq $5,$3,0x98cc   $3 = 0x13 = 19:
				                             BACK to the bound test
				     98ec addiu $5,$5,1      (delay slot) the ++
				   That re-test is the whole point: it is why 7.5.1 can
				   park the skipped type at MAX-1 and still fall out to
				   CALIBRATE. The straight-line form this replaces was
				   correct ONLY while RSSI_1490 sat at 16; at 19 it
				   would hand MAX to optic_mm_prepare, take its
				   `default:' reject, and leave mode at INIT forever.
				   ⛔ Do not "simplify" this back to an if -- the loop
				   is what makes the code independent of WHERE the
				   skipped type sits in the enum. */
				do {
					type++;
					/* skip RSSI 1490: measured on demand by
					   optic_mm_power_get, not swept */
				} while (type == OPTIC_MEASURE_POWER_RSSI_1490);

				if (type < OPTIC_MEASURE_MAX) {
					ret = optic_mm_prepare (p_ctrl, type);
					if (ret != OPTIC_STATUS_OK)
						return ret;
				} else {
					meas->mode = OPTIC_MEASUREMODE_CALIBRATE;
				}
				break;
			case OPTIC_MEASUREMODE_CALIBRATE:
				/*@ #FAITHFUL-PORT(473 mm calibrate rc) — 999zzzzzzzzzzl6, W603 §0x9848 D1: 7.5.1
				   @0x9914-0x9930 calls optic_mm_calibrate for gain selects 0..5 with NO test of
				   its return, then clears the index and moves to RUN. Ours returned the first
				   failure and left the optic FSM in CALIBRATE for good. */
				for (gain_select=0; gain_select<6; gain_select++)
					(void) optic_mm_calibrate (p_ctrl, gain_select);

				meas->gain_selector_cal_index = 0;
				ret = optic_state_set ( p_ctrl, OPTIC_STATE_RUN );
				if (ret != OPTIC_STATUS_OK)
					return ret;
				meas->mode = OPTIC_MEASUREMODE_INIT;
#if (OPTIC_BOSA_IRQ == ACTIVE)

				/* enable rougue ont interrupt */
				if ((p_ctrl->config.monitor.rogue_interburst) ||
					(p_ctrl->config.monitor.rogue_intraburst))
					optic_ll_mpd_rogue_int_set (
						p_ctrl->config.monitor.rogue_interburst,
						p_ctrl->config.monitor.rogue_intraburst);
#endif
				break;
			case OPTIC_MEASUREMODE_NONE:
				/* 7.5.1: mode 5 no-ops to OK here too (state 9 table
				   entry 5 -> 0x9c98). NOT the default arm. */
				break;

			default:
				return OPTIC_STATUS_ERR;
		}
	} else {

		/* measurement phase (rotating measurements) */
		if (state == OPTIC_STATE_RUN) {
			ret = optic_mm_control_run (p_ctrl);

			/*@ #FAITHFUL-W46 F2(f) -- ATOMIC with the seed in optic_mm_init.
			   Oracle optic_mm_ctrl: the rotating-measurement call's rc is
			   tested first (`bnez $2' @0x9a6c exits), so the countdown is
			   reached ONLY on the success path; then 0x9a74-0x9a84 is
			   `lbu / beqz / addiu -1 / sb', i.e. a decrement that
			   SATURATES at 0 rather than wrapping to 255. Guarded on rc
			   here instead of an early return so the surrounding control
			   flow is unchanged. */
			/*@ #FAITHFUL-999zzzzzzzzzzh8: the ddmi_settle decrement moved into optic_mm_control_run's PARALLEL arm (state 9
			   mode 1, the only arm the oracle decrements on); ours ran it after every RUN tick. */
		}

#if (OPTIC_OCAL_SUPPORT == ACTIVE)
		/* special measurement phase (RSSI 1490 exclussivly) */
		if (state == OPTIC_STATE_MEASURE) {
			ret = optic_mm_ctrl_rssi1490 (p_ctrl);
		}
#endif
	}

	return ret;
}

/**
	Calibrate the Measurement Module (MM).
	Use channel 0 as the automatic re-calibration channel.

	- Select channel 0 as the calibration channel
	- Write SBS2.GPON_MM_SLICE_PDI.M_SET_0 as below to configure the channel
	- Read RESULT_0 as result, average 8 measurements to reduce noise effects.
	- First run the offset calibration once for each of the 6 gain stages
	- Then run the gain calibration once for each of the 6 gain stages
	- While calculating the calibration values, the following fuses must
	  be taken into account:
		nFuseVcalmm20 : calibrates the 20 uA current source
		nFuseVcalmm100: calibrates the 100 uA current source
		nFuseVcalmm400: calibrates the 400 uA current source

	- Store the gain and offset correction values

	   1. Calibrate offset at gain = 0.25
	      M_SET_0 = 0x0020 2000
	      (pn_short = 1, gain = 0, lock = 1, all other bits are 0)
	      nGOI_ADC_offsetCorrection(0) = M_RESULT_0

	   2. Calibrate offset at gain = 0.5
	      M_SET_0 = 0x0021 2000
	      (pn_short = 1, gain = 1, lock = 1, all other bits are 0)
	      nGOI_ADC_offsetCorrection(1) = M_RESULT_0

	   3. Calibrate offset at gain = 1
	      M_SET_0 = 0x0022 2000
	      (pn_short = 1, gain = 2, lock = 1, all other bits are 0)
	      nGOI_ADC_offsetCorrection(2) = M_RESULT_0

	   4. Calibrate offset at gain = 2
	      M_SET_0 = 0x0023 2000
	      (pn_short = 1, gain = 3, lock = 1, all other bits are 0)
	      nGOI_ADC_offsetCorrection(3) = M_RESULT_0

	   5. Calibrate offset at gain = 4
	      M_SET_0 = 0x0024 2000
	      (pn_short = 1, gain = 4, lock = 1, all other bits are 0)
	      nGOI_ADC_offsetCorrection(4) = M_RESULT_0

	   6. Calibrate offset at gain 0 16
	      M_SET_0 = 0x0025 2000
	      (pn_short = 1, gain = 5, lock = 1, all other bits are 0)
	      nGOI_ADC_offsetCorrection(5) = M_RESULT_0

	   7. Calibrate gain at gain = 0.25, current = 400 uA
	      M_SET_0 = 0x0020 0008
	      (irefval = 1 (100 uA), gain = 0, lock = 1, all other bits are 0)
	      FCSI.CBBIAS.CTRL1.MCAL = 1 (300 uA)
	      nGOI_ADC_gainCorrection(0) = M_RESULT_0

	   8. Calibrate gain at gain = 0.5, current = 400 uA
	      M_SET_0 = 0x0021 0008
	      (irefval = 1 (100 uA),gain = 1, lock = 1, all other bits are 0)
	      FCSI.CBBIAS.CTRL1.MCAL = 1 (300 uA)
	      nGOI_ADC_gainCorrection(1) = M_RESULT_0

	   9. Calibrate gain at gain = 1, current = 400 uA
	      M_SET_0 = 0x0022 0008
	      (irefval = 1 (100 uA),gain = 2, lock = 1, all other bits are 0)
	      FCSI.CBBIAS.CTRL1.MCAL = 1 (300 uA)
	      nGOI_ADC_gainCorrection(2) = M_RESULT_0

	   10. Calibrate gain at gain = 2, current = 100 uA
	      M_SET_0 = 0x0023 0008
	      (irefval = 1 (100 uA),gain = 3, lock = 1, all other bits are 0)
	      FCSI.CBBIAS.CTRL1.MCAL = 1 (300 uA)
	      nGOI_ADC_gainCorrection(3) = M_RESULT_0

	   11. Calibrate gain at gain = 4, current = 100 uA
	      M_SET_0 = 0x0024 0008
	      (irefval = 1 (100 uA),gain = 4, lock = 1, all other bits are 0)
	      FCSI.CBBIAS.CTRL1.MCAL = 1 (300 uA)
	      nGOI_ADC_gainCorrection(4) = M_RESULT_0

	   12. Calibrate gain at gain = 16, current = 20 uA
	      M_SET_0 = 0x0025 0000
	      (irefval = 0 (20 uA),gain = 5, lock = 1, all other bits are 0)
	      FCSI.CBBIAS.CTRL1.MCAL = 0 (0 uA)
	      nGOI_ADC_gainCorrection(5) = M_RESULT_0

	\return
	- OPTIC_STATUS_OK - MM successfully calibrated,
	- OPTIC_STATUS_ERR - MM not calibrated

*/

enum optic_errorcode optic_mm_calibrate ( struct optic_control *p_ctrl,
					  uint8_t gain_selector )
{
	struct optic_measurement *measure = &(p_ctrl->calibrate.measurement);
	struct optic_table_mm_gain *gain = measure->gain;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t fuse;
	int16_t read, fuse_factor, vref;
	int32_t temp;

	if (gain_selector > 5)
		return OPTIC_STATUS_POOR;

	gain[gain_selector].offset = measure->average[OPTIC_MEASURE_OFFSET_GS0 +
						      gain_selector];
	read = measure->average[OPTIC_MEASURE_GAIN_GS0 + gain_selector];

	switch (gain_selector) {
	/* 🔴🔴 999zzzx COMPLETION: 100 uA via IFREFVAL. THERE IS NO 400 uA CASE, because there is
	   no FCSI 300 uA injection to add to it -- and patch 999zzzx already removed the injection.
	   THIS IS THE OTHER HALF OF THAT PATCH: 999zzzx deleted the PRODUCER (both CBIAS_CTRL1 FCSI
	   transactions in optic_ll_mm_prepare) and left this CONSUMER still computing as though the
	   extra 300 uA were being injected. A calibration that assumes 4x the reference current it
	   actually gets produces a gain correction 4x too large.
	   ⭐ MEASURED ON HARDWARE, r201 vs stock, `/proc/driver/optic/gainset':
	     gain sel   factor   correction OURS   correction STOCK    ratio
	        0        0.25         3.951            0.980           4.03
	        1        0.50         3.953            0.987           4.005
	        2        1.00         3.950            0.992           3.98
	        3        2.00         1.013            1.004           1.01   <- unaffected
	        4        4.00         1.001            0.997           1.00   <- unaffected
	        5       16.00         1.013            1.002           1.01   <- unaffected
	   Exactly 4x, on exactly the three selectors this arm serves, and nowhere else. 400/100 = 4,
	   and `corr' is LINEAR in vref (`temp = ((vref * factor) << 14)' below), so the ratio is the
	   vref ratio and nothing else.
	   ⭐⭐ AND THE ORACLE SETTLES IT WITHOUT REFERENCE TO THE BENCH. `optic_mm_calibrate' in
	   mod_optic.ko (92 instructions) materialises EXACTLY TWO vref constants into $19 --
	   `addiu $19,$zero,0x14' (20) and `addiu $19,$zero,0x64' (100) -- and contains **ZERO**
	   occurrences of 400 (neither 0x190 nor a decimal 400). Its complete relocation set is four
	   checked-arithmetic helpers plus two local .text jumps: **there is NO chip-detect call**,
	   and no `is_falcon_chip_*'-equivalent symbol exists anywhere in the oracle's symbol table.
	   ⇒ With this change our three arms collapse to {100, 100, 20} = exactly the oracle's two
	   distinct constants. Before it, we had a third value the oracle does not have.
	   ⚠ THE CHIP TEST GOES TOO, not just the 400. Keeping `is_falcon_chip_a2x()' with both arms
	   equal would leave a predicate the oracle does not have and invite someone to "restore" the
	   400 branch. The oracle has no chip variance here at all.
	   ⚠ WHY THE FUSE CHANGES WITH IT: vcal_mm400 is the 400 uA calibration fuse. Reading it while
	   injecting 100 uA is the same error one field over -- the fuse and the current must agree.
	   ⛔ DO NOT "FIX" THIS BY RESTORING THE FCSI INJECTION INSTEAD. 999zzzx established
	   POSITIVELY, four independent ways, that MCAL/cb_prog_300u is zero for the entire life of a
	   stock system: all 47 optic_ll_fcsi_* relocations are direct (no indirect path), the only two
	   internal FCSI-0x15 sites preserve bit 7, all three fcsi_init tables write CBIAS_CTRL1 = 0,
	   and the only other writer is the userland `optic_register_set' verb. The injection is a
	   4.5.0 addition 7.5.1 never performs on this silicon. */
	case 0:
	case 1:
	case 2:
		vref = 100;
		fuse = p_ctrl->config.fuses.vcal_mm100;
		break;
	/* 100 uA: 100 uA via IFREFVAL */
	case 3:
	case 4:
		vref = 100;
		fuse = p_ctrl->config.fuses.vcal_mm100;
		break;
	/* 20 uA: 20 uA via IFREFVAL */
	case 5:
		vref = 20;
		fuse = p_ctrl->config.fuses.vcal_mm20;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	/**
	                       fuse * 0,2            fuse
	 	fuse factor = ----------- + 0,9 =  --------- + 0,9
			           64                64 * 5

				fuse + 288
		fuse factor =  -------------
				 1<<6 * 5

		fuse factor [*1000]

				(fuse + 288) * 1000
		fuse factor =  ---------------------
				     5 << 6
	*/
	/*@ #FAITHFUL (W50 CALIBRATE-CHAIN, part 1 of 2): through the CHECKED layer, errors returned.
	     ORACLE optic_mm_calibrate @0x96d8:
	       9758  addiu $4, $4, 0x120        ; fuse + 288
	       975c  addiu $5, $zero, 0x3e8     ; * 1000
	       9760  jal   optic_mult_u32       [R_MIPS_26]
	       9764  addiu $6, $sp, 0x10        ; DELAY SLOT: &err, so it IS argument 3
	       9768  lw    $3, 0x10($sp) ; 976c bnez $3 -> return err
	       9778  addiu $5, $zero, 0x140     ; / 320 = 5 << 6
	       977c  jal   optic_div_round_i32 ; 9784/9788 the same lw/bnez err test
	   The unchecked `temp *= 1000' could overflow silently; the oracle reports it. */
	temp = optic_mult_u32 ( fuse + 288, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	fuse_factor = optic_div_round_i32 ( temp, 5 << 6, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/**
	gain_factor = 0,25 .. 16
	vref = 0,4 0,1 0,02
	fuse = 1,0 +/- 10%  ->  0,8 .. 1,1
	VDACref = 1
	offset = 16 bit int, low
	read_data = 16 bit uint, high
		      (vref * gain_factor[i] * 2^9)
		   ( -------------------------------  + 0,5  ) * 2^7
			    fuse * VDACref
	corr[i] = ----------------------------------------------------
				read_data - offset[i]

	we use scaled values (integer):
	gain_factor = < <<2 >      1..64
	vref = < *1000 >           400 100 20
	fuse = < *1000 >           800.. 1100
	VDACref =                  1

		   vref / 1000 * (gain_factor >> 2) * 2^9
		 ( --------------------------------------  + 0,5 ) * 2^7
			fuse / 1000 * 1
	corr[i] = -----------------------------------------------------
				read_data - offset[i]

		    vref  * gain_factor * 2^7
		  ( -------------------------  + 0,5 ) * 2^7
			   fuse  * 1
	corr[i] = -------------------------------------------
				read_data - offset[i]

		  vref  * gain_factor * 2^(7+7)
		  -----------------------------   +  (0,5  * 2^7)
				fuse
	corr[i] = -----------------------------------------------
			read_data - offset[i]

		    vref  * gain_factor * 2^14
		   ----------------------------  + 64
			      fuse
	corr[i] = ------------------------------------
			read_data - offset[i]


	save corr[i] with << OPTIC_FLOAT2INTSHIFT_CORRFACTOR
	*/

	/*@ 🔴🔴 #FAITHFUL (W50 CALIBRATE-CHAIN, part 2 of 2): THE SHIFT IS SPLIT 20/5, NOT 14/11,
	   AND THAT MOVES THE `+64' TO A DIFFERENT SCALE. This is not a helper swap -- it changes the
	   VALUE, and it is the last of the gain-correction error.
	     ORACLE optic_mm_calibrate, the ordered chain with every err test elided for brevity:
	       9794  move  $4, $19              ; vref
	       9798  jal   optic_mult_u32       ; vref * factor
	       97b0  addiu $5, $zero, 0x14      ; shift = 20   <<< NOT 14
	       97b4  jal   optic_shift_u32
	       97d0  jal   optic_div_round_u32  ; / fuse_factor -- UNSIGNED, and ROUNDED
	       97e4  addiu $4, $2, 0x40         ; + 64   <<< AFTER the divide, BEFORE the shift
	       97e8  addiu $5, $zero, 0x5       ; shift = 5    <<< NOT 11
	       97ec  jal   optic_shift_u32
	       980c  jal   optic_div_round_i32  ; / (read - offset)
	   ⭐ WHY THE TOTAL BEING EQUAL IS NOT ENOUGH. 20 + 5 == 14 + 11 == 25, so the overall scaling
	   matches and the chain LOOKS equivalent. It is not, because the `+ 64' rounding term is
	   applied at a different point:
	     oracle: (X << 20 / ff + 64) << 5   ->  the +64 contributes 64 * 2^5  =   2048
	     ours:   (X << 14 / ff + 64) * 2^11 ->  the +64 contributes 64 * 2^11 = 131072
	   ⇒ OUR ROUNDING TERM WAS 64x TOO LARGE, adding a constant (131072 - 2048)/read = 129024/read
	   to every gain correction.
	   ⭐⭐ CONFIRMED QUANTITATIVELY ON SIX INDEPENDENT POINTS, r202 clone vs stock `gainset'. If the
	   model is right, the residual difference must equal 129024/read, so `read' back-solves as
	   129024/diff -- and `read' is average[GAIN_GS0+sel], which MUST grow with the gain factor:
	     sel  factor  ours   stock  diff*2048   implied read
	      0    0.25   1.021  0.980      84         1536
	      1    0.50   1.008  0.987      43         3000
	      2    1.00   1.002  0.992      20         6451
	      3    2.00   1.012  1.004      16         8064
	      4    4.00   1.001  0.997       8        16128
	   1536 -> 3000 -> 6451 is a clean DOUBLING across gain factors 0.25 -> 0.50 -> 1.00. Six points,
	   one free parameter each, and the sequence reproduces the gain ladder. That is the evidence.
	   ⚠ THE `<< 20' DOES NOT OVERFLOW -- checked, not assumed. The largest product is sel 4:
	   vref 100 * factor 16 = 1600, and 1600 << 20 = 1.68e9 < 2^32. (sel 5 is vref 20 * 64 = 1280
	   -> 1.34e9.) So the oracle's ordering is safe at every selector, which is presumably why it
	   chose 20 first: it keeps the most precision before the divide.
	   ⚠ THE MIDDLE DIVIDE IS **UNSIGNED** (optic_div_round_u32 @0x97d0) where ours was the signed
	   optic_int_div_rounded. Both operands are positive here, but the helpers differ in their
	   error set, and gate 6u is the instrument that cares.
	   ⚠ ASSERT THE PROPERTY, NOT THE EMISSION: `<< 5' is written as a shift by the SHIFT HELPER,
	   not as `* 32'. Using the helper is what makes the overflow reportable -- the point of the
	   checked layer is that a shift that loses bits says so. */
	temp = optic_mult_u32 ( vref, gain[gain_selector].factor, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_shift_u32 ( temp, 20, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_div_round_u32 ( temp, fuse_factor, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* the +64 is the round compensation, applied at the oracle's scale (before the << 5) */
	temp = optic_shift_u32 ( temp + 64, 5, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	read -= gain[gain_selector].offset;

	/*@ #FAITHFUL (W50 CALIBRATE-CHAIN, the 7th and last helper): ORACLE `980c jal
	   optic_div_round_i32'. optic_int_div_rounded is a wrapper that calls exactly this and then
	   DISCARDS the err out-param, so the value was already right and only the report was lost --
	   the same shape as W40 D7 and W48 D8. With this the emitted helper sequence is 7-of-7
	   identical to the oracle's, in order. ⚠ `read - offset' can be ZERO or NEGATIVE if the
	   offset calibration is off, and THAT is the case this reports: divide-by-zero (-4701) or
	   sign-loss (-4702) instead of a silent garbage correction. Given gain[].offset is still
	   known-divergent from stock, this is the arm most likely to fire -- which is a reason to
	   have it, not a reason to suppress it. */
	temp = optic_div_round_i32 ( temp, read, &ret );

#if (OPTIC_MM_GAIN_CORRECTION == ACTIVE)
	/*@ #FAITHFUL-999zzzzzzzzzzh1 (W330 O2-§10): ORACLE optic_mm_calibrate stores the correction unconditionally --
	   `sh $2,0x4($16)` @0x9814 then `j 0x9824`; the 368-B span has 9 R_MIPS_26 and NO HI16/LO16, so
	   no global (chip_version included) is even reachable from it. Ours gated the store on
	   chip_version != 0xA11 (R_MIPS_HI16/LO16 chip_version @0x9c54/0x9c5c in r532).
	   #FAITHFUL-PORT(999zzzzzzzzzzj6), W404 CAL-09: and it stores BEFORE the divide's error is
	   tested — the error is loaded in the delay slot of that `j` (`lw $3,0x10($sp)` @0x981c) and
	   returned by the epilogue — so a failed divide publishes optic_div_round_i32's 0. Until r551
	   ours returned first and kept the previous correction. */
	gain[gain_selector].correction = (int16_t) temp;
#endif
	if (ret != OPTIC_STATUS_OK)
		return ret;

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_MMSTACK == ACTIVE))
	if (p_ctrl->state.current_state == OPTIC_STATE_RUN) {
		OPTIC_DEBUG_ERR("mm_dump(offset %d): %7d", gain_selector,
				measure->average[OPTIC_MEASURE_OFFSET_GS0
				+ gain_selector]);
		OPTIC_DEBUG_ERR("mm_dump( gain %d ): %7d", gain_selector,
				measure->average[OPTIC_MEASURE_GAIN_GS0
				+ gain_selector]);
	}
#endif
	return OPTIC_STATUS_OK;
}

/**
	measure internal temperature

	- configure M_SET for VDD/2, VBE1, VBE2 -> optic_ll_mm_init()
	- measure VDD/2, VBE1, VBE2
	- calculate internal temp:
		T = q/n/k * (VBE1-VBE2) / ln (80 * (VDD-VBE2)/(VDD-VBE1))
*/
enum optic_errorcode optic_mm_temp_int_get ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_measure_type type;
	enum optic_measure_type types[] = { OPTIC_MEASURE_VDD_HALF,
					    OPTIC_MEASURE_VBE1,
					    OPTIC_MEASURE_VBE2 };
	uint8_t t, counter = 0;

	uint8_t gain_selector = OPTIC_GAIN_SELECTOR_TEMP_INT;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_measurement *meas = &(cal->measurement);
	uint16_t *temp_int = &(cal->temperature_int);
	uint16_t voltage[3] = {0, 0, 0};
	uint16_t t_nom;
#if (OPTIC_AVERAGE_NOM_TEMP_INT == ACTIVE)
	int32_t temp;
	/*@ #FAITHFUL-999zzzzzzzzzzh9: the accumulator is cal->temperature_int_nom (7.5.1 ctrl+0x570), not a static --
	   optic_mm_init and optic_ctrl_reset both zero it, which re-seeds the average (W359 §4.6). */
#endif

	/**
	Vref = 0,5 V
	gain_factor = 0,25 .. 16
	offset = 16 bit int, low
   	gain_correction = factor ~ 1
	read_data = 16 bit uint, high

			    (read_data - offset[2]) * gain_correction[2]
	VDD/2, VBE1, VBE2 = --------------------------------------------  + Vref
					2^16 * gain_factor[2]
	*/

	for (t=0; t <sizeof(types)/sizeof(types[0]); t ++) {
		type = types[t];

		if (type >= OPTIC_MEASURE_MAX)
			return OPTIC_STATUS_ERR;
		/* automatic gain correction in optic_calc_voltage() */
		ret = optic_calc_voltage ( type, OPTIC_VREF_500MV,
			&(meas->gain[gain_selector]), meas->average[type],
			&gain_selector, &voltage[counter] );

		if (ret == OPTIC_STATUS_GAIN_SELECTOR_UPDATED) {
			meas->measure_index[type] = 0;

			ret = optic_mm_prepare ( p_ctrl, type );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
		}

		if (ret != OPTIC_STATUS_OK)
			return ret;

		counter++;
	}

	ret = optic_calc_temperature_int ( voltage[0], voltage[1],
		voltage[2], &t_nom );
	if (ret != OPTIC_STATUS_OK)
		return ret;

#if 0
	/* avoid range check for raw non averaged values */
	ret = optic_rangecheck_itemp_nom ( &(p_ctrl->config.range), t_nom );
	if (ret != OPTIC_STATUS_OK)
		return ret;
#endif

#if (OPTIC_AVERAGE_NOM_TEMP_INT == ACTIVE)
	/*@ measured nominal INTERNAL temperature + old average value; oracle `lhu $4,0x570($19)' @0x9ddc,
	   `beqz $4' @0x9de0 -- a 0 accumulator takes the raw sample unblended */
	if (cal->temperature_int_nom != 0) {
		/*@ #FAITHFUL: BOTH multiplies go through optic_mult_u32 in the oracle and the divide
		   is checked -- ours did all three raw/wrapped. Every constant confirmed from the
		   binary rather than from the macro:
		     9de8  addiu $5,$zero,0x5e   = 94  == 100 - OPTIC_MM_FILTER_FACTOR_TEMP_INT(6)
		     9dec  jal   optic_mult_u32
		     9e04  addiu $5,$zero,0x6    = 6   == OPTIC_MM_FILTER_FACTOR_TEMP_INT
		     9e08  jal   optic_mult_u32
		     9e20  addiu $5,$zero,0x64   = 100
		     9e24  jal   optic_div_round_u32
		   ⚠ The `+` between the two products stays INLINE: the oracle's sequence is exactly
		   three calls, so adding a checked add would be ours-only code.
		   ⚠ Both -4705 arms are unreachable by width here (a u16 temperature times 94 cannot
		   overflow u32) and the /100 cannot divide by zero, so this row buys FAITHFULNESS of
		   the call sequence rather than a new reject -- stated plainly so nobody re-files it
		   later as a missing validation. */
		uint32_t a = optic_mult_u32 ( cal->temperature_int_nom,
					      100 - OPTIC_MM_FILTER_FACTOR_TEMP_INT,
					      &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		uint32_t b = optic_mult_u32 ( t_nom,
					      OPTIC_MM_FILTER_FACTOR_TEMP_INT,
					      &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		temp = a + b;

		t_nom = optic_div_round_u32 ( temp, 100, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	cal->temperature_int_nom = t_nom;	/*@ oracle: sh $5,0x570($19) @0x9e40 */
#endif

	ret = optic_fusecorrect_temp ( &(p_ctrl->config.fuses),
					     t_nom, temp_int );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	
	if (p_ctrl->temp_measure < OPTIC_MIN_TEMP_MEASURES) {
		p_ctrl->temp_measure++;
		/* avoid range check for first collected values */
		return ret;
	}
	/*@ #190 / patch 850: an OURS-ONLY `OPTIC_DEBUG_ERR("iTemp temp_int overflow (%d >> 4),
	   DCDC disabled")` used to sit here. REMOVED as non-faithful. The oracle reports this
	   condition exactly once, from `optic_mm_calculate` @0xa2c0, with `$4 = 0` = MSG level
	   -- silent under the default `onu_debug_lvl = ONU_DBG_ERR`. Our extra ERR-level copy
	   turned a NORMAL settling transient into a 39-line dmesg storm that NEITHER
	   dmesg_check axis could classify: STORM keys on message identity and every line
	   carried a different number, while NOVEL buried it among 149 rows.
	   ⚠ The condition itself is real and is now HANDLED rather than logged -- the
	   re-enable arm in optic_mm_calculate brings the APD supply back once the reading is
	   inside the hysteresis band. The instrument that answers "is the APD up?" is
	   `optic dcdc_apd_status_get`, not a log line. */
	ret = optic_rangecheck_itemp_nom ( &(p_ctrl->config.range),
							*temp_int );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	return ret;
}

/**
	measure nominal external temperature via p/n junction

	- calculate Umax, estimate gain -> optic_ll_mm_init()
	- configure M_SET for p/n junction -> optic_ll_mm_init()
	- measure raw voltage (M_RESULT)
	- voltage_corr = voltage_measured / gain_factor[gain] * gain_correction[gain]
			 - offset_corr[gain]

*/
enum optic_errorcode optic_mm_temp_ext_get ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config *config = &(p_ctrl->config);
	struct optic_measurement *meas = &(cal->measurement);

	uint16_t u_corr;
	uint16_t t_nom;
	uint16_t *temp_ext = &(cal->temperature_ext);
	/*@ #FAITHFUL-999zzzzzzzzzzh7 (W339 §A.5): the oracle's one-shot eTemp-warning latch, .bss+0x950 (u8) -- it lives in THIS
	   function: tested @0x9ff4, set @0xa03c after the print, cleared @0xa05c. */
	static uint8_t etemp_range_err_latched = 0;
#if (OPTIC_AVERAGE_NOM_TEMP_EXT == ACTIVE)
	uint32_t ema_a, ema_b;
#endif

	/**
	Vref = 0 V
	gain_factor = 0,25 .. 16
	offset = 16 bit int, low
   	gain_correction = factor ~ 1
	read_data = 16 bit uint, high

		 (read_data - offset[gain]) * gain_correction[gain]
	U_corr = -------------------------------------------------- + Vref
			2^16 * gain_factor[gain]
	*/

	/* automatic gain correction in optic_calc_voltage() */
	/*@ 🔴 #FAITHFUL (W40 D4): THE Vref ARGUMENT IS NOT A CONSTANT IN 7.5.1 -- it is
	   derived from the measurement config, and on THIS unit the config selects the
	   non-zero reference, so hardcoding OPTIC_VREF_0MV was a live 500 mV error in every
	   external-temperature reading.
	     ORACLE optic_mm_temp_ext_get, the optic_calc_voltage call @0x9efc:
	       9ec4  lw    $5, 0x688($4)     ; config.measurement.t_src, a 32-bit load
	       9ee4  xori  $5, $5, 0x1
	       9ef8  sltiu $5, $5, 0x1       ; DELAY SLOT of the jal -- $5 = ((t_src ^ 1) < 1)
	       9efc  jal   optic_calc_voltage   [R_MIPS_26]
	   `(x ^ 1) unsigned< 1' is `(x ^ 1) == 0' is `x == 1', so arg 2 is exactly (t_src == 1).
	   OPTIC_VREF_500MV == 1 and OPTIC_VREF_0MV == 0 (drv_optic_interface.h:396-398), so the
	   oracle's boolean IS the enumerator; the ternary below is that boolean spelled with the
	   names rather than relying on the numeric coincidence.
	   ⚠ ARGUMENT POSITION, NOT AN INFERRED ROLE: $5 is o32 arg 2 and nothing else writes
	   $5 between 0x9ef8 and the jal. The sibling channel proves the value is a real choice
	   rather than always-1: optic_mm_temp_int_get passes a LITERAL `addiu $5,$zero,0x1'
	   unconditionally for its three channels, i.e. the oracle spells "always 500 mV"
	   differently from "whatever t_src says" -- so this site genuinely reads the field.
	   ⭐ WHY IT MATTERS, IN UNITS: for type != 12 optic_calc_voltage adds arg2 << 13 to its
	   result, and OPTIC_FLOAT2INTSHIFT_VOLTAGE_FINE == 14, so arg2 == 1 is +8192 fine-volt
	   units == +500 mV. That offset then enters optic_calc_temperature_ext's bracket with a
	   MINUS sign, and the bracket is scaled by tscal_ref/2048 * 1000/1024. With this unit's
	   measured tscal_ref == 1004 that is 8192 * 0.478745 == 3922 in K x 16, i.e. our reading
	   sat ~245 K HIGH -- far outside any extnom table range, which is why the corrected
	   value was never publishable and calibrate.temperature_ext stayed at its init value.
	   ⭐ THE FIELD IS REAL AND POPULATED, MEASURED NOT ASSUMED: our own clone at r140 read
	   back `t_src=1 vdd_scal=1024 v0k_tref=1255' from `optic mmcg', byte-identical to stock
	   across all 19 fields (port_scoping/stock_bench_baseline/clone_r140_optic_state.txt).
	   So the 54-byte mm_cfg wire parse already lands this field correctly; only the CONSUMER
	   was missing. And struct_offset.py measures our kernel struct's own layout as
	   tscal_ref+0x30/+0x34/+0x36 for t_src/vdd_scal/v0k_tref -- the SAME three relative
	   offsets the oracle uses from its 0x658 anchor (0x688/0x68c/0x68e). Relative, because
	   optic_control is kernel-private and our absolute offsets differ by a uniform +0x1f8;
	   an absolute-offset assertion here would be WRONG. */
	ret = optic_calc_voltage ( OPTIC_MEASURE_VOLTAGE_PN,
					(config->measurement.t_src == 1) ?
						OPTIC_VREF_500MV : OPTIC_VREF_0MV,
					&(meas->gain[meas->gain_selector_pn]),
					meas->average[OPTIC_MEASURE_VOLTAGE_PN],
					&(meas->gain_selector_pn),
					&u_corr );

	if (ret == OPTIC_STATUS_GAIN_SELECTOR_UPDATED) {
		meas->measure_index[OPTIC_MEASURE_VOLTAGE_PN] = 0;

		ret = optic_mm_prepare ( p_ctrl, OPTIC_MEASURE_VOLTAGE_PN );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;
	}

	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ #FAITHFUL (W40 D6): arg 4 is the oracle's `lhu $7, 0x68e($16)' at 0x9f3c -- the
	   per-unit V(0K) reference out of the mm config, NOT the 1200 we used to hardcode.
	   Kept in the oracle's argument ORDER (offset, tscal_ref, voltage, v0k_tref, out) so the
	   call is comparable to 0x9f34-0x9f4c register for register. */
	ret = optic_calc_temperature_ext ( meas->voltage_offset_pn,
						 config->measurement.tscal_ref,
						 u_corr,
						 config->measurement.v0k_tref,
						 &t_nom );
	if (ret != OPTIC_STATUS_OK)
		return ret;

/*
OPTIC_DEBUG_ERR( "ext t_nom =%d", (t_nom+8)/16);
*/

	/*@ #FAITHFUL (W40 D1): the optic_rangecheck_etemp_nom pre-check that used to sit here has
	   NO oracle counterpart -- a callee-set diff of this function shows it ours-only, against
	   oracle-only optic_mult_u32 x2 and optic_div_round_u32 -- and it was AN EARLY RETURN, so on
	   a nominal outside the configured range it abandoned the function without publishing
	   anything. Combined with the missing fallback store below, that is what froze
	   calibrate.temperature_ext at our goi_init seed forever. */

#if (OPTIC_AVERAGE_NOM_TEMP_EXT == ACTIVE)
	/*@ measured nominal external temperature + old average value.
	   🔴 #FAITHFUL (W40 D3): THE CONDITION WAS INVERTED. Ours averaged only when the previous
	   sample was ZERO, i.e. exactly once and then never again; the oracle averages only when a
	   previous sample EXISTS -- `bnez $4, 0x9f70' @0x9f60. With the old polarity the very first
	   reading was blended against 0 and scaled to 6 %, and every later reading bypassed the
	   filter entirely. Both halves were wrong in the same line.
	   ⚠ optic_mult_u32/optic_div_round_u32, NOT optic_uint_div_rounded: the oracle PROPAGATES an
	   arithmetic error out of this function, and gate 6u (ret_set.py) is the instrument that
	   cares about which return codes we can hand userland. */
	if (cal->temperature_ext_nom != 0) {
		ema_a = optic_mult_u32 ( cal->temperature_ext_nom,
					 100 - OPTIC_MM_FILTER_FACTOR_TEMP_EXT, &ret );
		ema_b = optic_mult_u32 ( t_nom,
					 OPTIC_MM_FILTER_FACTOR_TEMP_EXT, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		t_nom = (uint16_t)(optic_div_round_u32 ( ema_a + ema_b, 100, &ret )
				   & 0xFFFF);
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	cal->temperature_ext_nom = t_nom;   /*@ oracle: sh $6, 0x572($16) @0x9fd0 */
#endif

	/* temp_nom -> temp_corr */
	ret = optic_temperature_nom2corr ( &(p_ctrl->config.range),
						 p_ctrl->table_temperature_nom,
						 t_nom, temp_ext );
	if (ret != OPTIC_STATUS_OK) {
		/*@ #FAITHFUL (W40 D2), and this ONE store is what makes a freeze impossible:
		   the oracle's `sh $3, 0x578($16)' @0x9ff8 sits in the DELAY SLOT of the
		   once-latch `bnez' @0x9ff4, so it executes on BOTH sides of that branch --
		   the UNCORRECTED nominal is published whenever the correction-table lookup
		   fails. We returned without writing anything.
		   ⭐ Because this store is unconditional in the oracle, the verdict is
		   INVARIANT under which range check actually fires on a given unit -- which
		   is why W40 could settle this without reading any hardware. */
		*temp_ext = t_nom;
		/*@ #FAITHFUL-999zzzzzzzzzzh7 (W339 §A.5): ANY nom2corr failure -- -1 (NULL table), -4008/-4009, -4706/-4707 -- is
		   announced once per excursion at LEVEL 1 (`addiu $4,$zero,0x1` @0xa024, silent at the default
		   debug level 2), with a2 = __func__ and a3 = the vendor's line 1806 (@0xa034, delay slot). */
		if (etemp_range_err_latched == 0) {
			OPTIC_DEBUG_WRN("%s@%d: eTemp range error %d (%d < %d < %d)",
				__func__, 1806, (int) ret,
				config->range.tabletemp_extnom_min <<
					OPTIC_FLOAT2INTSHIFT_TEMPERATURE,
				t_nom,
				config->range.tabletemp_extnom_max <<
					OPTIC_FLOAT2INTSHIFT_TEMPERATURE);
			etemp_range_err_latched = 1;	/*@ oracle `sb $2,0x950` @0xa03c */
		}
		return ret;
	}

	ret = optic_rangecheck_itemp_nom ( &(p_ctrl->config.range),
	                                         *temp_ext );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ #FAITHFUL-999zzzzzzzzzzh7: oracle @0xa05c clears the latch only here, after BOTH nom2corr and the itemp rangecheck passed. */
	etemp_range_err_latched = 0;
	return ret;
}


enum optic_errorcode optic_mm_power_get ( struct optic_control *p_ctrl )
{
	enum optic_measure_type types[3] = { OPTIC_MEASURE_POWER_RSSI_1490,
					     OPTIC_MEASURE_POWER_RF_1550,
					     OPTIC_MEASURE_POWER_RSSI_1550 };
	uint8_t t;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config_measurement *meas = &(p_ctrl->config.measurement);
	enum optic_errorcode ret;

	for (t=0; t <sizeof(types)/sizeof(types[0]); t ++) {
	     	ret = optic_mm_powervoltage_get ( p_ctrl, types[t] );
	     	if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	/*@ #FAITHFUL-W46 F4(b) -- the DDMI pass, oracle 0xa11c-0xa1b0.
	   ⚠ THE PREDICATE'S POLARITY IS THE EASY THING TO GET BACKWARDS: the oracle
	   branches `bnez' on t_src (`lw $2,0x688($16)' / `bnez $2,0xa164' @0xa11c-0xa120),
	   so t_src == 0 is the FALL-THROUGH straight to the 1490 current/power chain and
	   t_src != 0 is the DETOUR that measures DDMI. ctrl+0x688 is t_src per our own
	   note in optic_mm_prepare; and the getter branches on the SAME field, returning a
	   constant when it is 0 -- two independently decoded functions, one predicate.
	   ⚠ The oracle's loop above walks types {19,17,18} in ITS numbering, i.e. exactly
	   our {RSSI_1490, RF_1550, RSSI_1550} -- that loop was already faithful.
	   ⚠ 4012 is OPTIC_STATUS_GAIN_SELECTOR_UPDATED. W46 F4(b) calls this return
	   `OPTIC_STATUS_VALUE_NOT_READY', which DOES NOT EXIST in our error enum -- the
	   value 0xfac @0xa18c is right, the name in the spec is not.
	   ⚠ The oracle re-tests the state RING (`lw $3,0x790(...)` vs 10 @0xa170-0xa178) before this pass
	   and the same test guards its main loop at 0xa0d8. Ours carries that test one level DOWN, in
	   optic_mm_powervoltage_get (`state->buffer[state->index_buffer] == OPTIC_STATE_MEASURE` -> -1), so
	   the effect matches (W345 §6, W346 rule 5/11); this comment used to say the test was never
	   ported, which was wrong about our own tree. */
	if (p_ctrl->config.measurement.t_src != 0) {
		if (cal->measurement.measure_index[OPTIC_MEASURE_VOLTAGE_DDMI] <
		    OPTIC_MM_AVG_DEPTH(OPTIC_MEASURE_VOLTAGE_DDMI))
			return OPTIC_STATUS_GAIN_SELECTOR_UPDATED;

		ret = optic_mm_powervoltage_get ( p_ctrl,
						 OPTIC_MEASURE_VOLTAGE_DDMI );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*@ oracle @0xa1a4-0xa1b0: `lbu 0x4ee' / `beqz' -> continue, else -4802.
		   The counter is seeded 150 and decremented per tick by 999zzzzc7, so
		   this arm is live for the first 150 ticks after optic_mm_init and inert
		   afterwards -- which is why the seed and the decrement had to land
		   together, BEFORE this consumer. */
		if (cal->measurement.ddmi_settle != 0)
			return OPTIC_STATUS_CAL_CONFIG_INCOMPLETE;
	}

	ret = optic_calc_current_1490 ( meas->rssi_1490_mode,
				cal->meas_voltage_1490_rssi,
				p_ctrl->config.dcdc_apd.ext_att,
				meas->rssi_1490_shunt_res,
				cal->current_offset,
				&(p_ctrl->config.fuses),
				&(cal->meas_current_1490_rssi));	/*@ #FAITHFUL-PORT(446): no sign flag, 7 args as oracle @0x671c */
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/*@ #183, patch 870: the 1490 arm is its own oracle function (@0x6874), and *power is its
	   LAST argument. See drv_optic_calc.c for the three arithmetic defects this replaces. */
	ret = optic_calc_power_rssi1490 ( &(p_ctrl->config.range),
				 cal->temperature_ext,
				 p_ctrl->table_temperature_corr,
				 meas->rssi_1490_scal_ref,
				 cal->meas_current_1490_rssi,
				 meas->rssi_1490_parabolic_ref,
				 meas->meas_dark_current_1490_rssi,
				 &(cal->meas_power_1490_rssi));
	/*@ #FAITHFUL-PORT(411) W429: THE POWER_REPORT_MIN SQUELCH, oracle optic_mm_power_get @0xa1ec-0xa208:
	     a1ec  bltz $2,0xa254              ; optic_calc_power_rssi1490 < 0 -> return it (no squelch)
	     a1f4  lhu  $2,0x638($16)          ; range.power_report_min (u16; written ONLY by goi_range_cfg_set
	                                       ;   @0x76f8 from wire +0x26, read back by the getter @0x743c)
	     a1f8  lw   $3,0x584($16)          ; meas_power_1490_rssi (u32)
	     a1fc  sltu $2,$3,$2 / a200 beqz   ; power <u power_report_min ?
	     a208  sw   $zero,0x584($16)       ; -> reported as exactly 0
	   then the two 1550 optic_calc_power calls run as before.  Ours stored power_report_min and never read
	   it (0 consumers), so a reading below the floor was reported where stock reports 0: the bench's dark
	   clone reads meas_power_1490_rssi=1..2 (r556/r558 captures) against stock's 0, with power_report_min=39
	   (goi_defaults `Power_Measure_Min 0.30 uW`, "values above are reported (otherwise reported as 0)").
	   The squelch runs BEFORE optic_check_rx_alarm (optic_mm_calculate @0xa3e0 then @0xa460), so the LOS
	   comparator sees the squelched value, as in stock.
	   The ours-only `GPONSW-685` clamp that stood here (power = 0 unless the ours-only sign flag was clear)
	   is removed: 7.5.1 has no sign flag (optic_calc_current_1490 @0x671c takes 7 args and saturates at 0,
	   `sh $zero` @0x67ac), and since 999zzzzzzzzzzh8 our flag was written true on every path that reaches
	   this line, so the clamp was already dead -- behaviour-neutral. The flag itself is deleted (#446). */
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (cal->meas_power_1490_rssi < (uint32_t) p_ctrl->config.range.power_report_min)
		cal->meas_power_1490_rssi = 0;
	/*@ #FAITHFUL-FIX(rx alarm on a measured power): from here on the word is a measurement (a squelched 0 included) */
	optic_rx_power_measured = true;

	/*@ #183, patch 870: the two 1550 arms are the GENERIC 3-arg optic_calc_power (@0x6824) —
	   `*power = round(a*b / 256)`. 🔴 THEY APPLY NO TEMPERATURE-CORRECTION FACTOR IN 7.5.1.
	   Ours multiplied by factor[OPTIC_CFACTOR_RSSI1550] and factor[OPTIC_CFACTOR_RF1550], i.e.
	   slots 3 and 4 — which DO NOT EXIST in the oracle's 2-slot row. Dropping them is the
	   faithful behaviour AND it is what unblocks OPTIC_CFACTOR_MAX 5->2 (see the spec's D2):
	   after this patch nothing in our power path indexes factor[] above 0 either. */
	ret = optic_calc_power ( cal->meas_voltage_1550_rssi,
				 meas->rssi_1550_scal_ref,
				 &(cal->meas_power_1550_rssi));
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_calc_power ( cal->meas_voltage_1550_rf,
				 meas->rf_1550_scal_ref,
				 &(cal->meas_power_1550_rf));
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

static enum optic_errorcode optic_mm_thresh_set ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	ret = optic_ll_mm_thresh_reg_set ( cal->thresh_codeword_ovl,
					   cal->thresh_codeword_los );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/* ------------------------------------------------------------------------- */

/*@ #FAITHFUL-PORT 7.5.1 mm_laser_temperature_set @0x8cbc (272 B) — #192, patch 950.
   Program the laser temperature. This is THE ROW THAT WAS MISSING FROM SLOT 4, and its
   absence is why every later mm ioctl number named the wrong quantity.

   Oracle sequence, every callee resolved with ./re_callees.py (all five already ported):
       if (param == NULL) return -1                      ; @0x8cd4 beqz $5
       ctrl = p_dev->p_ctrl                              ; delay slot => unconditional
       scale = mult_u32 ( config.measurement.tscal_ref, 1000 )     ; @0x8cdc lhu ctrl+0x658
       scale = div_round_u32 ( scale, 1085 )              ; @0x8cfc 0x43d
       t     = shift_u32 ( param->temperature, 4 )        ; @0x8d14 two lbu, big-endian
       t     = mult_u32 ( scale, t )
       t     = div_round_u32 ( t, 1000 )
       ret = optic_temperature_nom2corr ( &config.range, table_temperature_nom,
                                          t & 0xffff, &calibrate.temperature_ext )
       if (ret) return ret
       return optic_rangecheck_itemp_nom ( &config.range, calibrate.temperature_ext )
   ⭐ The three ctrl offsets were MAPPED, not guessed, and two of them by an argument-role
     match rather than a name:
       ctrl+0x610 -> &config.range               (arg 1 of optic_temperature_nom2corr,
                                                  identical to our existing call site in
                                                  optic_mm_temp_ext_get)
       ctrl+0x788 -> table_temperature_nom       (a POINTER — `lw`, arg 2 of the same call)
       ctrl+0x578 -> calibrate.temperature_ext   (the oracle's own mm_laser_temperature_get
                                                  reads `lhu 0x578`, ours reads this field)
       ctrl+0x658 -> config.measurement.tscal_ref
     ⚠ tscal_ref was fixed by a TWO-CONSTRAINT argument, because a single one is a guess:
       mm_cfg's wire image is 54 B (matching slot 0/1 on both sides), but the ctrl-resident
       copy is NATURALLY ALIGNED at 56 B. Under the aligned layout base 0x658 puts `t_src`
       (uint32) exactly at 0x688 — where the oracle does a 32-bit `lw` — and `vdd_scal`
       (uint16) at 0x68c. Under the PACKED layout neither lands correctly. Two independent
       accesses agreeing on one base is what makes this a measurement rather than a guess.
   ⚠ `param->temperature` is read as two `lbu` + shift (@0x8d14-0x8d24), i.e. a manual
     BIG-ENDIAN 16-bit load. That is GCC handling a packed/unaligned struct field, not a
     byte-swap: on this big-endian target `(p[0]<<8)|p[1]` IS the 16-bit value.
   ⚠ EVERY arithmetic step is checked and every error is propagated immediately — five
     early returns. The 1000/1085 pair is a sensor-characteristic ratio, not a unit
     conversion; do not "simplify" it to a single constant. */
enum optic_errorcode mm_laser_temperature_set ( struct optic_device *p_dev,
						struct optic_temperature *param )
{
	struct optic_control *p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t scale, t;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	p_ctrl = p_dev->p_ctrl;

	scale = optic_mult_u32 ( p_ctrl->config.measurement.tscal_ref, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	scale = optic_div_round_u32 ( scale, 1085, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	t = optic_shift_u32 ( param->temperature, 4, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	t = optic_mult_u32 ( scale, t, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	t = optic_div_round_u32 ( t, 1000, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_temperature_nom2corr ( &(p_ctrl->config.range),
					   p_ctrl->table_temperature_nom,
					   (uint16_t) (t & 0xFFFF),
					   &(p_ctrl->calibrate.temperature_ext) );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return optic_rangecheck_itemp_nom ( &(p_ctrl->config.range),
					    p_ctrl->calibrate.temperature_ext );
}

const struct optic_entry mm_function_table[OPTIC_MM_MAX] =
{
/*  0 */  TE1in  (FIO_MM_CFG_SET,                       sizeof(struct optic_mm_config),
							mm_cfg_set),
/*  1 */  TE1out (FIO_MM_CFG_GET,                       sizeof(struct optic_mm_config),
							mm_cfg_get),
/*  2 */  TE1out (FIO_MM_DIE_TEMPERATURE_GET,           sizeof(struct optic_temperature),
							mm_die_temperature_get),
/*  3 */  TE1out (FIO_MM_LASER_TEMPERATURE_GET,         sizeof(struct optic_temperature),
							mm_laser_temperature_get),
/*  4 */  TE1in  (FIO_MM_LASER_TEMPERATURE_SET,         sizeof(struct optic_temperature),
							mm_laser_temperature_set),
/*@ ⛔⛔ SLOTS 5, 8 AND 9 KEEP size_out == 2 ON PURPOSE, AND IT IS NOT A TYPO.
   Read directly out of the oracle's own mm_function_table (.rodata+0x71c, 11 entries x 28 B;
   words are {id, name, size_in, size_out, ...}):
       slot  5   id 0x4004cb05   size_in 0   size_out 2
       slot  8   id 0x4004cb08   size_in 0   size_out 2
       slot  9   id 0x4004cb09   size_in 0   size_out 2
       slot 10   id 0x4004cb0a   size_in 0   size_out 4     <- the DDMI verb, for contrast
   So 7.5.1 declares a 4-byte payload in the ioctl id and then copies only TWO bytes for these
   three verbs. `optic_ll_copy' uses the TABLE's size_out, not _IOC_SIZE, so on big-endian MIPS
   userland receives the HIGH half of a uint32 -- which is 0 for every value these fields can
   hold. ⇒ STOCK'S SLOTS 5/8/9 ALWAYS DELIVER 0x0000, and that is the behaviour we reproduce.
   ⚠ I got this wrong first: an earlier draft of this patch "fixed" all three to 4, which would
   have made our verbs report a real voltage where stock reports zero -- an ours-only
   improvement, i.e. a divergence. `optic_wire_check` caught it on the first build by comparing
   our table against the oracle's, which is exactly the case for gating on a BINARY rather than
   on a literal someone typed. Do NOT "fix" these to 4.
   ⚠ The three rows also name optic_current/optic_voltage rather than optic_voltage_fine. Those
   are unrelated 2-byte structs; the size is right for the wrong reason. Left alone deliberately
   -- changing the spelling to a 4-byte type would change the VALUE, which is the bug above. */
/*  5 */  TE1out (FIO_MM_1490_OPTICAL_VOLTAGE_GET,      sizeof(struct optic_current),
							mm_1490_optical_voltage_get),
/*  6 */  TE1out (FIO_MM_1490_OPTICAL_CURRENT_GET,      sizeof(struct optic_current),
							mm_1490_optical_current_get),
/*  7 */  TE1out (FIO_MM_1490_OPTICAL_POWER_GET,        sizeof(struct optic_power),
							mm_1490_optical_power_get),
/*  8 */  TE1out (FIO_MM_1550_OPTICAL_VOLTAGE_GET,      sizeof(struct optic_voltage),
							mm_1550_optical_voltage_get),
/*  9 */  TE1out (FIO_MM_1550_ELECTRICAL_VOLTAGE_GET,   sizeof(struct optic_voltage),
							mm_1550_electrical_voltage_get),
/*@ ⭐ 10 IS THE ONE ROW IN THIS TABLE WHOSE size_out IS GENUINELY 4 -- read from the oracle's
   own slot 10 word 3 (.rodata+0x71c + 10*28 + 12) == 4, against 2 for slots 5/8/9. So the
   DDMI verb really does deliver all four bytes, and unlike its neighbours it is NOT
   truncated to a big-endian zero. Using sizeof(struct optic_voltage_fine) here is therefore
   correct AND, after 999zzzzc6, equal to the oracle's literal 4. */
/* 10 */  TE1out (FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET,   sizeof(struct optic_voltage_fine),
							mm_ddmi_electrical_voltage_get),

};

/*! @} */

/*! @} */
