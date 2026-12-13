/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, DCDC APD Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_STATUS_DCDC_APD_INTERNAL DC/DC APD Converter Module - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_calc.h"
#include "drv_optic_ll_dcdc_apd.h"

#if (defined(LINUX) && defined(__KERNEL__)) || defined(OPTIC_LIBRARY)
#if defined(OPTIC_LIBRARY)
#include <sysctrl.h>
#include <reg/sys1_reg.h>
#else
#include <falcon/sysctrl.h>
#include <falcon/sys1_reg.h>
#endif
#endif


#include "drv_optic_reg_dcdc.h"

/**
	init APD DCDC module

	- DCDC_PID_HI_B0 = 0
	- DCDC_PID_LO_B0 = 0
	- DCDC_PID_HI_B1 = 0xF6        Kp = 1/Ks
	- DCDC_PID_LO_B1 = 0
	- DCDC_PID_HI_B2 = 0x0A
	- DCDC_PID_LO_B2 = 0x01
	- DCDC_CLK_SET0 = 0x26         1440 MHz VDSL, 1000MHz non-VDSL
	- DCDC_CLK_SET1 = 0x01         bias resistance = 1
	- DCDC_PWM0 = 0xFF             Counter pre-load = 255
	- DCDC_PWM1 = 0                Static Duty Cycle Value = 0
	- DCDC_BIAS_VREG = 0x10        vreg_sel = nominal value 1.05V
	- DCDC_PDI_DIG_REF = 0x7F      v=127, nominal value 1,0V
	- DCDC_GENERAL = 0x8C          OS_EN=1, SET_LSB_DIGREF=1
	- DCDC_ADC0 = 0x62             SET_COMP2ARITH=2, SET_COMP2ARRAY=4,
	                               SET_ROM_SEL=1
	- DCDC_ADC1 = 0x12             SET_OFFSET_CAL_EN=1, SET_COMP_CURR=4
	- DCDC_ADC2 = 0x77             SET_ROM_START=7, SET_START=7
	- DCDC_CONF_TEST_ANA_NOAUTO = 0x78
	- DCDC_CONF_TEST_ANA_NOAUTO = 0
	- DCDC_DUTY_CYCLE = 0
	- DCDC_NON_OV_DELAY = 0x47
	- DCDC_ANALOG_GAIN = 0
	- DCDC_DUTY_CYCLE_MAX_SAT = 0x34
	- DCDC_DUTY_CYCLE_MIN_SAT = 0x07
	- DCDC_DUTY_CYCLE_MAX = 0xFF
	- DCDC_DUTY_CYCLE_MIN = 0
	- DCDC_ERROR_MAX = 0xFF
	- DCDC_DELAY_DEGLITCH = 0x7F   128 DCDC cycle, deglitch 15 DCDC cycles
	- DCDC_LATCH_CONTROL_NOAUTO = 0x01             CAP_CLK_MODE=1
	- DCDC_CAP_CLK_CNT = 0x80
	- DCDC_MDLL_DIVIDER = 0x03      DIVIDER=3, divide by 4
*/
enum optic_errorcode optic_ll_dcdc_apd_init ( void )
{
#if (defined(LINUX) && defined(__KERNEL__)) || defined(OPTIC_LIBRARY)
	/* fbs0/sys1 clock enable for DCDC APD */
	sys1_hw_activate ( CLKS_DCDCAPD_EN );
#endif

	/* reset */
	dcdc_apd_w8( 0x00, pdi_pid_hi_b0);
	dcdc_apd_w8( 0x00, pdi_pid_lo_b0);
	/* Kp = 1/Ks */

	dcdc_apd_w8( 0xF6, pdi_pid_hi_b1);
	dcdc_apd_w8( 0x00, pdi_pid_lo_b1);
/*
	dcdc_apd_w8( 0x91, pdi_pid_hi_b2);
	dcdc_apd_w8( 0x84, pdi_pid_lo_b2);
*/
	dcdc_apd_w8( 0x0A, pdi_pid_hi_b2);
	dcdc_apd_w8( 0x01, pdi_pid_lo_b2);

	/* 1440 MHz VDSL, 1000MHz non-VDSL */
	dcdc_apd_w8( 0x26, pdi_clk_set0);
	/* bias resistance = 1 */
	dcdc_apd_w8( 0x01, pdi_clk_set1);
	/* Counter pre-load = 255 */
	dcdc_apd_w8( 0xFF, pdi_pwm0);
	/* Static Duty Cycle Value = 0 */
	dcdc_apd_w8( 0x00, pdi_pwm1);
	/* vreg_sel = nominal value 1.05V */
	dcdc_apd_w8( 0x10, pdi_bias_vreg);
	/*@ 🔴 THE `pdi_dig_ref` WRITE IS DELETED: 7.5.1 DOES NOT TOUCH dcdc_apd+0x2c AT INIT.
	   We wrote `dcdc_apd_w8( 0x53, pdi_dig_ref )` here -- an APD reference setpoint stock never
	   programs during init. Two INDEPENDENT instruments agree, which is why this is a deletion
	   and not a question:
	     · `reg_effect --diff --fn optic_ll_dcdc_apd_init` reports exactly one STRONG row,
	       `EXTRA write 0xbe80502c = #0x53 (we do it, oracle does not)`;
	     · W54 §1.6 reached the same conclusion from the other side, by relocation census:
	       "+0x2c: 3 total -- 0x19c9c lw + 0x19cb0 sw (voltage_set), 0x19d14 lw (the GET).
	        Nothing else. NOT written by optic_ll_dcdc_apd_init (which writes 0x28 then 0x30,
	        skipping 0x2c) and NOT cleared by _exit".
	   ⭐ THE POSITIVE CONTROL IS BUILT IN: the oracle's init walks this register block in order
	   and writes the neighbours on BOTH sides -- `+0x28 = 0x10` at 0x19a44 and `+0x30 = 0x9c` at
	   0x19a4c -- while skipping 0x2c on purpose. An absent effect flanked by present ones is a
	   deliberate skip, not a hole in the tool's coverage.
	   ⚠ CONSUMER CHECKED BEFORE DELETING THE PRODUCER (the rule that cost four images): the only
	   readers of +0x2c are `optic_ll_dcdc_apd_voltage_set` (which reads it, compares against the
	   value it just computed, and writes only on a mismatch) and `optic_ll_dcdc_apd_voltage_get`.
	   With this write gone the first voltage_set sees the hardware default instead of 0x53, its
	   compare fails, and it programs the computed reference -- which is exactly what stock does.
	   Nothing reads +0x2c between init and that first voltage_set.
	   ⚠ NOT BENCH-OBSERVABLE: this is the APD receive bias, and there is no fiber and RX_LOS is
	   forced low, so nothing exercises the APD loop. The oracle is the instrument (rule 2).
	   ⚠ The commented-out `0xB2` variant that sat above this line is left in place deliberately:
	   it is evidence that the value was guesswork twice, and deleting it would erase that. */
	/* OS_EN=1, SET_LSB_DIGREF=1
	   !! instead of 0x8c: the output needs to be inverted!! */
	dcdc_apd_w8( 0x9C, pdi_general);

	/* SET_COMP2ARITH=2, SET_COMP2ARRAY=4, SET_ROM_SEL=1 */
	dcdc_apd_w8( 0x62, pdi_adc0);
	/* SET_OFFSET_CAL_EN=1, SET_COMP_CURR=4 */
	dcdc_apd_w8( 0x12, pdi_adc1);
	/* SET_ROM_START=7, SET_START=7 */
	dcdc_apd_w8( 0x77, pdi_adc2);

	dcdc_apd_w8( 0x78, pdi_conf_test_ana_noauto);
	dcdc_apd_w8( 0x00, pdi_conf_test_dig_noauto);

	dcdc_apd_w8( 0x00, pdi_duty_cycle);
	dcdc_apd_w8( 0x47, pdi_non_ov_delay);
	dcdc_apd_w8( 0x00, pdi_analog_gain);

/*	dcdc_apd_w8( 0x6C, dcdc_pdi_duty_cycle_max_sat); */
	dcdc_apd_w8( 0x34, pdi_duty_cycle_max_sat);
	dcdc_apd_w8( 0x07, pdi_duty_cycle_min_sat);
	dcdc_apd_w8( 0xFF, pdi_duty_cycle_max);
	dcdc_apd_w8( 0x00, pdi_duty_cycle_min);

	dcdc_apd_w8( 0xFF, pdi_error_max);
	/* 128 DCDC cycle, deglitch 15 DCDC cycles */
	dcdc_apd_w8( 0x07, pdi_delay_deglitch);

	/* CAP_CLK_MODE=1 */
	dcdc_apd_w8( 0x21, pdi_latch_control_noauto);

	dcdc_apd_w8( 0x80, pdi_cap_clk_cnt);
	/* DIVIDER=3, divide by 4 */
	dcdc_apd_w8( 0x03, pdi_mdll_divider);


#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_DCDC == ACTIVE))
	optic_ll_dcdc_apd_dump ();
#endif

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_dcdc_apd_exit ( void )
{
#if defined(LINUX) && defined(__KERNEL__)
	/* fbs0/sys1 clock disable for DCDC APD */
	sys1_hw_deactivate ( CLKS_DCDCAPD_EN );
#endif

	/* reset */
	dcdc_apd_w8( 0x00, pdi_pid_hi_b0);
	dcdc_apd_w8( 0x00, pdi_pid_lo_b0);
	dcdc_apd_w8( 0x00, pdi_pid_hi_b1);
	dcdc_apd_w8( 0x00, pdi_pid_lo_b1);
	dcdc_apd_w8( 0x00, pdi_pid_hi_b2);
	dcdc_apd_w8( 0x00, pdi_pid_lo_b2);


#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP == ACTIVE))
	optic_ll_dcdc_apd_dump ();
#endif

	return OPTIC_STATUS_OK;
}


/**
	Activates/deactivates APD DCDC.
*/
enum optic_errorcode optic_ll_dcdc_apd_set ( const enum optic_activation mode )
{
	uint32_t reg;
	enum optic_activation mode_actual;

	if (mode == OPTIC_ENABLE) {

		/* if already enabled do not enable again
		 * as it influences HW regulation */
		optic_ll_dcdc_apd_get(&mode_actual);
		if (mode_actual == OPTIC_ENABLE)
			return OPTIC_STATUS_OK;

		reg = DCDC_CONF_TEST_ANA_NOAUTO_SOFT_RES_ADC_N |
		      DCDC_CONF_TEST_ANA_NOAUTO_SOFT_RES_MDLL_N |
		      DCDC_CONF_TEST_ANA_NOAUTO_SOFT_RES_DPWM_N;
		dcdc_apd_w8( reg, pdi_conf_test_ana_noauto);

		/* perform 1-0-1 transition for pid bit */
		dcdc_apd_w8( DCDC_CONF_TEST_DIG_NOAUTO_SOFT_RES_PID_N,
				pdi_conf_test_dig_noauto);
		dcdc_apd_w8( 0x00, pdi_conf_test_dig_noauto);
		reg = DCDC_CONF_TEST_DIG_NOAUTO_SOFT_RES_PID_N |
		      DCDC_CONF_TEST_DIG_NOAUTO_SOFT_RES_RAMPUP_N;
		dcdc_apd_w8( reg, pdi_conf_test_dig_noauto);

		dcdc_apd_w8_mask( DCDC_LATCH_CONTROL_NOAUTO_NFORCE_EN,
		                  DCDC_LATCH_CONTROL_NOAUTO_CAP_CLK_MODE,
		                  pdi_latch_control_noauto);

	} else {
		dcdc_apd_w8( DCDC_LATCH_CONTROL_NOAUTO_CAP_CLK_MODE |
			     DCDC_LATCH_CONTROL_NOAUTO_NFORCE_EN,
			     pdi_latch_control_noauto);

		dcdc_apd_w8( 0x78, pdi_conf_test_ana_noauto);
		dcdc_apd_w8( 0x00, pdi_conf_test_dig_noauto);
	}

	return OPTIC_STATUS_OK;
}

/**
	Reads back DCDC APD mode (enable/disable).
*/
enum optic_errorcode optic_ll_dcdc_apd_get ( enum optic_activation *mode )
{
	uint32_t reg_ana, reg_dig;
	uint32_t reg_ana_enable, reg_dig_enable;

	reg_ana_enable = (DCDC_CONF_TEST_ANA_NOAUTO_SOFT_RES_ADC_N |
		          DCDC_CONF_TEST_ANA_NOAUTO_SOFT_RES_MDLL_N |
		          DCDC_CONF_TEST_ANA_NOAUTO_SOFT_RES_DPWM_N);
	reg_dig_enable = (DCDC_CONF_TEST_DIG_NOAUTO_SOFT_RES_PID_N |
		          DCDC_CONF_TEST_DIG_NOAUTO_SOFT_RES_RAMPUP_N);

	if (mode == NULL)
		return OPTIC_STATUS_ERR;

	reg_ana = dcdc_apd_r8( pdi_conf_test_ana_noauto);
	reg_dig = dcdc_apd_r8( pdi_conf_test_dig_noauto);

	if ((reg_ana & reg_ana_enable) != reg_ana_enable) {
		*mode = OPTIC_DISABLE;
		return OPTIC_STATUS_OK;
	}

	if ((reg_dig & reg_dig_enable) != reg_dig_enable) {
		*mode = OPTIC_DISABLE;
		return OPTIC_STATUS_OK;
	}

	*mode = OPTIC_ENABLE;

	return OPTIC_STATUS_OK;
}

/**
	Set the APD Voltage.
	This function controls the APD DC/DC converter.

	If the APD voltage is to be switched on, a voltage ramp is generated.
	If already on, and the voltage difference is < 1V,
	only the voltage values is changed.
	If already on, and the voltage change is greater than 1 V,
	the voltage shall be changed gradually to avoid overshoots
	(>1 ms wait time between the voltage steps, 1 V per step).

*/
/*@* #FAITHFUL-PORT(999zzzzzzzzz1 / F0): THE ORACLE'S ACTUAL LEAF —
    7.5.1 `optic_ll_dcdc_apd_voltage_set` @0x19c00, 208 B, FOUR scalars, no out pointer.

    ⛔ NO ARGUMENT CHECK, DELIBERATELY. There is no `beqz`/`sltiu` on $4..$7 anywhere in the
    oracle's 208-byte span — the only branches are the four `bnez $3` checked-arith error tests
    and the `beq $2,$18` register compare @0x19ca4. A zero voltage is NOT rejected here.
    ⭐ WHY THIS HAD TO BECOME A SEPARATE FUNCTION AGAIN, and it is the load-bearing half of this
    patch: everything below is UNCONDITIONAL in 7.5.1, while our ramp machine gates it behind
    `abs(regulation_error) <= 128`. The oracle needs an UNCONDITIONAL writer at TWO sites the
    gated version can never serve — `optic_bosa_init` @0xf770 (bring-up) and the 10-strike
    escape @0x12950, which BY CONSTRUCTION runs only when that regulation test has just FAILED.
    ⇒ Without this split, the escape hatch and the bring-up write are silent no-ops.
    ⚠ THE COMPARE USES THE UNMASKED SUM AND THE WRITE USES THE MASKED ONE, on both sides:
    oracle @0x19ca4 `beq $2,$18` with `$18` still 32-bit, and the `andi $18,$18,0xff` sits in
    that branch's DELAY SLOT @0x19ca8 — so it lands AFTER the comparison and only the store sees
    it. Ours matches by construction (`dcdc_apd_r8` masks, `reg_write` does not, `dcdc_apd_w8`
    masks). ⛔ Do NOT "tidy" it into a masked compare: a codeword that overflows 8 bits would
    then compare EQUAL to its own truncation and the write would be SKIPPED. */
enum optic_errorcode optic_ll_dcdc_apd_voltage_set ( const int8_t offset_dcdc_apd,
						     const uint8_t gain_dcdc_apd,
						     const uint16_t ext_att,
						     const uint16_t vapd )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t reg_write, reg_read;
	uint32_t temp;

	temp = optic_shift_u32 ( vapd,
				 OPTIC_FLOAT2INTSHIFT_EXTATT + 7, &ret );	/*@ @0x19c28 */
	if (ret != OPTIC_STATUS_OK)
		return ret;						/*@ @0x19c34 */

	temp = optic_div_round_u32 ( temp, ext_att, &ret );		/*@ @0x19c44 */
	if (ret != OPTIC_STATUS_OK)
		return ret;						/*@ @0x19c50 */

	/* ⛔ THE -384 MUST STAY BETWEEN THE DIVIDE AND THE MULTIPLY (W54): fusing that pair
	   mis-scales the term by (gain+288). */
	temp -= (3 << (OPTIC_FLOAT2INTSHIFT_VOLTAGE-2));		/*@ @0x19c58 addiu -0x180 */

	temp = optic_mult_u32 ( temp, 288 + gain_dcdc_apd, &ret );	/*@ @0x19c60, $5=$17+0x120 */
	if (ret != OPTIC_STATUS_OK)
		return ret;						/*@ @0x19c6c */

	temp = optic_div_round_u32 ( temp,
				     320 << OPTIC_FLOAT2INTSHIFT_VOLTAGE, &ret ); /*@ @0x19c80 */
	if (ret != OPTIC_STATUS_OK)
		return ret;						/*@ @0x19c8c */

	reg_write = temp + offset_dcdc_apd;				/*@ @0x19c98 addu */

	reg_read = dcdc_apd_r8 ( pdi_dig_ref );				/*@ @0x19c9c/@0x19ca0 */
	if (reg_read != reg_write) {					/*@ @0x19ca4 */
#if (OPTIC_APD_DEBUG == ACTIVE)
		OPTIC_DEBUG_ERR("writing pdi_dig_ref = %d now...", reg_write);
#endif
		/*@ 7.5.1 clears the PID controller status BEFORE moving the setpoint —
		   @0x19cac `sw $zero,0x54($4)` then @0x19cb0 `sw $18,0x2c($4)`. Both stores sit
		   INSIDE this arm, in this order, so the regulator's accumulated status is
		   discarded whenever the reference moves and never touched when it does not. */
		dcdc_apd_w8 ( 0, pdi_pid_status );			/*@ @0x19cac */
		dcdc_apd_w8 ( reg_write, pdi_dig_ref );			/*@ @0x19cb0 */
	}

	return ret;							/*@ @0x19cc4 */
}

/*@* OURS-ONLY: the SW ramp / regulation state machine that 7.5.1 keeps in the CALLER
    (`optic_dcdc_apd_voltage_set` ARM A @0x12734 / ARM B @0x12808).
    ⭐ RENAMED from `optic_ll_dcdc_apd_voltage_set` by 999zzzzzzzzz1 so a symbol-keyed instrument
    stops pairing a 568-byte state machine with the oracle's 208-byte 4-argument leaf. That
    mis-pairing is what made the 10-strike escape look portable when it was not. */
enum optic_errorcode optic_ll_dcdc_apd_ramp_step (
							 const int8_t offset_dcdc_apd,
						     const uint8_t gain_dcdc_apd,
						     const uint16_t ext_att,
						     const uint16_t vapd_desired,
						     const uint16_t vapd_min,
						     uint16_t *vapd_actual )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t vapd_read;
	int16_t regulation_error;
	uint16_t vapd_target;
	uint16_t vapd_regulation = (1 << OPTIC_FLOAT2INTSHIFT_VOLTAGE)/4;
	/* dig. representation of 1V at the ADC output, used for voltage ramp */
	uint16_t vapd_step = (1 << OPTIC_FLOAT2INTSHIFT_VOLTAGE);
	/*@ 999zzzzt apd_vapd_min_configured — THE FLOOR WAS A HARDCODED 20 V. This was
	   `uint16_t vapd_min = (20 << OPTIC_FLOAT2INTSHIFT_VOLTAGE)` = 10240, a literal, while the
	   ORACLE clamps against ctrl+0x62a — our `config.range.vapd_min`, i.e. the SAME bound this
	   unit's own calibration already uses for `optic_search_apd_saturation`'s range check.
	   So our floor and our range check could disagree: a unit calibrated below 20 V had its APD
	   target silently raised to 20 V by a constant nobody configured.
	   ⚠ IT IS NOW A PARAMETER, not a p_ctrl read. W86 STEP 1 preferred clamping in the CALLER,
	   but that is not possible here: `vapd_target' is derived INSIDE this function by the ramp /
	   regulation logic below, so the caller never holds the value being clamped. Passing the
	   bound in is the other option W86 names and it is the minimal one — this function still has
	   no p_ctrl, which keeps it a leaf.
	   ⛔ KEEP IT MIN-ONLY. Do not add a vapd_max clamp: the oracle's arm B clamps the COMPUTED
	   target against 0x62a ONLY, and that asymmetry against arm A (which clamps the MEASURED
	   voltage against both 0x62a and 0x62c) is deliberate — W81 §3.3 and W86 §6 item 3. An
	   over-high target is supposed to reach the rangecheck and come back -4504. */


	/*@ #FAITHFUL-PORT(473 apd zero target) — 999zzzzzzzzzzl92, W607 §0x126c0 (2): the
	   `vapd_desired == 0 → -1` early return that stood here is gone. 7.5.1 has no such test: with
	   T = 0 its ARM B computes `v < T+512` / `v <= T-512` as SIGNED 32-bit compares (`slt`
	   @0x12810) and clamps the new target up to vapd_min — which the arithmetic below already
	   does. Ours returned -1, and the caller's default arm then programmed nothing and stopped
	   the loop. */

	/* &vapd_read = [dig] actual DCDC Voltage at the ADC output.FdS=1V=2^9 */
	/* &regulation_error = reg.error at the ADC output, not used here at the moment */
	ret = optic_ll_dcdc_apd_voltage_get ( offset_dcdc_apd,
					      gain_dcdc_apd,
					      ext_att,
					      &vapd_read,
					      &regulation_error );
	/*@ #FAITHFUL-DEVIATION(apd measure failure stops ramp), DEVIATIONS A61 (999zzzzzzzzzzl92, W607
	   §0x126c0 (3)): 7.5.1 IGNORES this rc (@0x12710, $2 never tested) and goes on with its stack
	   slots sp+0x18/0x1a — which its leaf leaves UNWRITTEN on every failure arm (the only stores
	   are after the fifth checked helper, @0x19da4/@0x19dd0), i.e. it ramps the APD rail from
	   stack residue. We stop instead: the caller's default arm programs nothing and does not
	   re-arm the timer. */
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_ll_dcdc_apd_voltage_get(): %d", ret);
		return ret;
	}

	/* DCDC APD not ready for next step: regulation error < threshold */
	if (abs(regulation_error) > vapd_regulation) {
		/*@ #FAITHFUL-PORT(999zzzzzzzzz2 / F3): THE CALLER NEEDS THE MEASURED VOLTAGE. 7.5.1
		   keeps this decision in `optic_dcdc_apd_voltage_set`, where the measurement is a
		   stack slot the caller already owns (`sp[0x1a]`, filled by its own
		   `optic_ll_dcdc_apd_voltage_get` @0x12710) and ARM A @0x12734 reads it directly.
		   Our split puts the measurement in HERE, so it has to be handed back explicitly or
		   ARM A cannot exist at all.
		   ⚠ RAW, NOT CLAMPED: the oracle clamps in the CALLER (@0x1273c/@0x12758) and writes
		   the clamped value BACK over the same slot, because the 10-strike escape re-reads
		   it @0x1291c. Clamping here would silently change which value F4's ±1 V move is
		   measured from. */
		*vapd_actual = vapd_read;
		return OPTIC_STATUS_DCDC_APD_RAMP_WAIT;
	}

	/* SW ramp: change of the ramp target of +/- 1V respect to the read value,
	            allowed if the error is more than 1V,
	            determine direction of SW ramp */
	if (vapd_read >= (vapd_desired + vapd_step)) {
		/*if the read value is too big, reduce the target by 1V */
		vapd_target = vapd_read - vapd_step;
	}
	else
	{
		if(vapd_read <= (vapd_desired - vapd_step)) {
			/*if the read value is too low, increase the target by 1V */
			vapd_target = vapd_read + vapd_step;
		}
		else {
			/* desired value vapd_desired is kept as it is */
			vapd_target = vapd_desired;
		}
	}

	if (vapd_target < vapd_min)
		vapd_target = vapd_min;

	/**
		 VAPD * 512
		 ----------  - 3
			extAtt                 fuse_gain * 0.2
	VREF =  ---------------- * ( 0.9 + --------------- ) + fuse_offset
			   4                        64

		 VAPD * 512
		 ---------- - 3
			extAtt         288 + fuse_gain
	VREF =  --------------- * -----------------  + fuse_offset
			   4                320

	VAPD [<<OPTIC_FLOAT2INTSHIFT_VOLTAGE]
	extAtt [<<OPTIC_FLOAT2INTSHIFT_EXTATT]

		 VAPD * 512 << OPTIC_FLOAT2INTSHIFT_EXTATT
		 -----------------------------------------  - (3 <<  OPTIC_FLOAT2INTSHIFT_VOLTAGE)
								  extAtt                                                           288 + fuse_gain
	VREF =  ---------------------------------------------------------------------------------- * -------------------------------------  + fuse_offset
											   4                                             320 <<  OPTIC_FLOAT2INTSHIFT_VOLTAGE

		  VAPD << (OPTIC_FLOAT2INTSHIFT_EXTATT +7)                                                 288 + fuse_gain
	VREF = ( ------------------------------------------ - (3 <<  OPTIC_FLOAT2INTSHIFT_VOLTAGE-2) ) * ------------------------------------  + fuse_offset
						  extAtt                                                                 320 <<  OPTIC_FLOAT2INTSHIFT_VOLTAGE

	*/

	/*@ #FAITHFUL (W54, oracle optic_ll_dcdc_apd_voltage_set @0x19c00, 4 jal). All four
	   constants verified against the oracle first and all four already matched:
	     EXTATT(9) + 7 == 16 (the shift)      3 << (VOLTAGE-2) == 384 == 0x180
	     288 + gain                            320 << VOLTAGE(9) == 163840 == 0x28000
	   ⛔ THE `-384` MUST STAY BETWEEN THE DIVIDE AND THE MULTIPLY (W54: fusing that pair
	   mis-scales the term by (gain+288)). Ours already places it correctly; unchanged here.
	   ⚠ SCOPE, STATED BECAUSE THE FUNCTIONS ARE NOT THE SAME SHAPE: the oracle's `_ll_` SET is
	   208 B with 4 args, NO out pointer and NO NULL check, and contains none of the SW-ramp
	   state machine below -- 7.5.1 keeps that in the higher-level `optic_dcdc_apd_voltage_set`
	   (which is what calls this one, at 0x128e4/0x12950). THIS PATCH CONVERTS THE ARITHMETIC
	   ONLY and makes no claim about the ramp logic or the signature; that split is a separate,
	   pre-existing divergence and is not silently fixed here. */
	/*@ 🔴 #FAITHFUL-PORT(999zzzzzzzzz6 / D8): THE VOLTAGE WRITE MOVED OUT OF THIS FUNCTION,
	   AND THAT IS THE WHOLE POINT OF THE PATCH.  F0 (999zzzzzzzzz1) put the oracle's own
	   208-byte leaf here, called with the ramped target — correct as far as it went, and it
	   left the ORDER inverted, which is what D8 is.
	     · 7.5.1 programs the SATURATION FIRST and the VOLTAGE SECOND, on every path.  Its
	       ARM B is `jal optic_ll_dcdc_apd_saturation_set` @0x128d0 then
	       `jal optic_ll_dcdc_apd_voltage_set` @0x128e4 — straight-line, no branch and no
	       branch TARGET between them; its give-up path pairs @0x127e0 with @0x12950; and
	       `optic_bosa_init` pairs @0xf758 with @0xf770 in one basic block.  Three
	       independent pairings, one order (a4_specs/W160 §Q3).
	     · WE HAD IT BACKWARDS: this call ran BEFORE the caller's search + clamp +
	       saturation_set, so every ordinary APD target change programmed the new voltage
	       while the current limit was still the PREVIOUS target's.
	   ⛔ THE ORDER IS OBSERVABLE IN HARDWARE, which is why this is a defect and not a
	     refactor: the two leaves write DISJOINT registers — saturation `dcdc_apd+0x64`,
	     voltage `+0x2c`/`+0x54` — so neither masks the other and caller order IS write
	     order.  The saturation byte is the APD CURRENT LIMIT.
	   ⇒ This function now only DECIDES and publishes the target; `optic_dcdc_apd_voltage_set`
	     programs it after the saturation, at both of the sites that correspond to the
	     oracle's ARM B. */
	/*@ Publish the programmed target on BOTH arms.  ⚠ It used to be written only on the RAMP
	   arm, so a caller reading it on the CHANGE arm got a STALE value; nothing read it there
	   before, and D8 makes the caller read it on both. */
	*vapd_actual = vapd_target;

	if (vapd_target == vapd_desired) {
		/* desired voltage has been reached */
#if (OPTIC_APD_DEBUG == ACTIVE)
		OPTIC_DEBUG_ERR("OPTIC_STATUS_DCDC_APD_CHANGE vapd_desired=%d vapd_target=%d", vapd_desired, vapd_target);
#endif
		ret = OPTIC_STATUS_DCDC_APD_CHANGE;
	} else {
		/* desired voltage has not been reached, we still need to ramp with steps */
#if (OPTIC_APD_DEBUG == ACTIVE)
		OPTIC_DEBUG_ERR("OPTIC_STATUS_DCDC_APD_RAMP vapd_desired=%d vapd_target=%d", vapd_desired, vapd_target);
#endif
		/* the actual voltage is published to the top level function above, on both arms */
		ret = OPTIC_STATUS_DCDC_APD_RAMP;
	}

	return ret;
}
enum optic_errorcode optic_ll_dcdc_apd_voltage_get ( const int8_t
						     offset_dcdc_apd,
						     const uint8_t
						     gain_dcdc_apd,
						     const uint16_t ext_att,
						     uint16_t *vapd_read,
						     int16_t *regulation_error )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint32_t reg;
	uint32_t temp;
	int32_t tempi;
	int32_t pdi_error;

	if (vapd_read == NULL)
		return OPTIC_STATUS_ERR;

	if (regulation_error == NULL)
		return OPTIC_STATUS_ERR;

	/**
	         VAPD * 512
	         ----------  - 3
	            extAtt                fuse_gain * 0.2
	VREF =  ---------------- * ( 0.9 + --------------- ) + fuse_offset
	               4                        64

		 VAPD * 512
	         ---------- - 3
		    extAtt         288 + fuse_gain
	VREF =  --------------- * -----------------  + fuse_offset
                       4                320

	VAPD * 512
	---------- - 3
	   extAtt           ( VREF - fuse_offset ) * 320
	---------------  =  -----------------------------
	      4                  288 + fuse_gain

	VAPD * 512      ( VREF - fuse_offset ) * 1280
	----------  =  ------------------------------ + 3
	   extAtt             288 + fuse_gain

	           ( VREF - fuse_offset ) * 1280         extAtt
	VAPD  =  (------------------------------ + 3 ) * ------
	                  288 + fuse_gain                 512

	VAPD [<<OPTIC_FLOAT2INTSHIFT_VOLTAGE]
	extAtt [<<OPTIC_FLOAT2INTSHIFT_EXTATT]

	           ( VREF - fuse_offset ) * 1280 <<OPTIC_FLOAT2INTSHIFT_VOLTAGE
	VAPD  =  (------------------------------ -------------------------------  + 3 <<OPTIC_FLOAT2INTSHIFT_VOLTAGE ) * extAtt >> (OPTIC_FLOAT2INTSHIFT_EXTATT + 9)
	                  288 + fuse_gain

	*/

	reg = dcdc_apd_r8 ( pdi_dig_ref );
#if (OPTIC_APD_DEBUG == ACTIVE)
	OPTIC_DEBUG_ERR("optic_ll_dcdc_apd_voltage_get: digref %d", reg);
#endif

	/* the uint temp must not be negative!! */
	tempi = reg-offset_dcdc_apd;
	if (tempi < 0)
		tempi = 0;

	/*@ #FAITHFUL (W54 inverse-pair spec, oracle optic_ll_dcdc_apd_voltage_get @0x19cd0, 6 jal):
	   every arithmetic step goes through a checked helper. ⭐ ALL SIX CONSTANTS WERE VERIFIED
	   AGAINST THE ORACLE BEFORE CONVERTING and every one already matched:
	     1280 << VOLTAGE(9) == 655360 == 0xa0000     288          512 (twice)
	     3 << VOLTAGE(9)    == 1536   == 0x600       60 << 9 == 30720      1000
	   ⭐⭐ AND THE INVERSE IDENTITY HOLDS, which is W54's free self-test on the constants:
	   the SET's -384 / 163840 against the GET's +1536 / 655360, i.e. 1536 == 4*384 and
	   655360 == 4*163840. Break either and one constant is wrong. That test is not decoration:
	   999zzzzb3 found an 8x error in the mm threshold pair precisely because nobody had written
	   its identity down.
	   ⛔ THE `+1536` MUST STAY BETWEEN THE TWO DIVISIONS. W54: fusing the pair mis-scales the
	   term by 512. Ours already places it correctly (after /(288+gain), before /512) and this
	   patch does not move it -- the same class as the `<<20`/`+64`/`<<5` incident. */
	temp = optic_mult_u32 ( tempi, 1280 << OPTIC_FLOAT2INTSHIFT_VOLTAGE, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_div_round_u32 ( temp, 288 + gain_dcdc_apd, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* the additive term, BETWEEN the two divides (oracle g3 = div(g2 + 1536, 512)) */
	temp += (3 << OPTIC_FLOAT2INTSHIFT_VOLTAGE);

	temp = optic_div_round_u32 ( temp, 1 << 9, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	temp = optic_mult_u32 ( temp, ext_att, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ⚠ *vapd_read IS WRITTEN EVEN ON FAILURE, and that is the oracle's behaviour, not an
	   oversight: W54 measured the store sitting in the `bnez`'s DELAY SLOT, so it executes on
	   the error path too (the helper returns 0, so the field lands at 0). Do not "fix" this by
	   checking before storing. */
	*vapd_read = (uint16_t) optic_div_round_u32 ( temp,
					1 << OPTIC_FLOAT2INTSHIFT_EXTATT, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* register value 1 digit = 120mV */
	reg = dcdc_apd_r8 ( pdi_error_read );
	pdi_error = (int8_t) reg;

#if (OPTIC_APD_DEBUG == ACTIVE)
	OPTIC_DEBUG_ERR("optic_ll_dcdc_apd_voltage_get: "
			"pdi_error(bit) = %d, vapd_read = %d",
			pdi_error,
			*vapd_read);
#endif

	pdi_error = pdi_error * (60 << OPTIC_FLOAT2INTSHIFT_VOLTAGE); /* 60 [V] */
	/* ⚠ SIGNED here (optic_div_round_i32): pdi_error is an int8 register value scaled by
	   30720, so it is genuinely negative half the time -- the unsigned helper would be a
	   different function. The oracle's last GET call is div_round_i32 too.
	   ⚠ AND THE RETURN IS `ret`, NOT OPTIC_STATUS_OK: W54 measured the oracle loading its err
	   slot in a `j`'s delay slot and returning it without branching. */
	*regulation_error = (int16_t) optic_div_round_i32 ( pdi_error, 1000, &ret );

	return ret;
}

enum optic_errorcode optic_ll_dcdc_apd_saturation_set ( const uint8_t sat )
{
	uint32_t reg = sat;

	/* set duty cycle saturation */
	dcdc_apd_w8 ( reg, pdi_duty_cycle_max_sat );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_dcdc_apd_saturation_get ( uint8_t *sat )
{
	uint32_t reg;

	if (sat == NULL)
		return OPTIC_STATUS_ERR;

	/* set duty cycle saturation */
	reg = dcdc_apd_r8 ( pdi_duty_cycle_max_sat );
	*sat = reg & 0xFF;

	return OPTIC_STATUS_OK;
}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_DCDC == ACTIVE))
enum optic_errorcode optic_ll_dcdc_apd_dump ( void )
{
	OPTIC_DEBUG_WRN("DCDC APD #0: 0x%02X",
			dcdc_apd_r8(pdi_pid_hi_b0));
	OPTIC_DEBUG_WRN("DCDC APD #1: 0x%02X",
			dcdc_apd_r8(pdi_pid_lo_b0));
	OPTIC_DEBUG_WRN("DCDC APD #2: 0x%02X",
			dcdc_apd_r8(pdi_pid_hi_b1));
	OPTIC_DEBUG_WRN("DCDC APD #3: 0x%02X",
			dcdc_apd_r8(pdi_pid_lo_b1));
	OPTIC_DEBUG_WRN("DCDC APD #4: 0x%02X",
			dcdc_apd_r8(pdi_pid_hi_b2));
	OPTIC_DEBUG_WRN("DCDC APD #5: 0x%02X",
			dcdc_apd_r8(pdi_pid_lo_b2));

	OPTIC_DEBUG_WRN("DCDC APD #6: 0x%02X",
			dcdc_apd_r8(pdi_clk_set0));
	OPTIC_DEBUG_WRN("DCDC APD #7: 0x%02X",
			dcdc_apd_r8(pdi_clk_set1));

	OPTIC_DEBUG_WRN("DCDC APD #8: 0x%02X",
			dcdc_apd_r8(pdi_pwm0));
	OPTIC_DEBUG_WRN("DCDC APD #9: 0x%02X",
			dcdc_apd_r8(pdi_pwm1));
	OPTIC_DEBUG_WRN("DCDC APD #10: 0x%02X",
			dcdc_apd_r8(pdi_bias_vreg));
	OPTIC_DEBUG_WRN("DCDC APD #11: 0x%02X",
			dcdc_apd_r8(pdi_dig_ref));
	OPTIC_DEBUG_WRN("DCDC APD #12: 0x%02X",
			dcdc_apd_r8(pdi_general));


	OPTIC_DEBUG_WRN("DCDC APD #13: 0x%02X",
			dcdc_apd_r8(pdi_adc0));
	OPTIC_DEBUG_WRN("DCDC APD #14: 0x%02X",
			dcdc_apd_r8(pdi_adc1));
	OPTIC_DEBUG_WRN("DCDC APD #15: 0x%02X",
			dcdc_apd_r8(pdi_adc2));

	OPTIC_DEBUG_WRN("DCDC APD #16: 0x%02X",
			dcdc_apd_r8(pdi_conf_test_ana));
	OPTIC_DEBUG_WRN("DCDC APD #17: 0x%02X",
			dcdc_apd_r8(pdi_conf_test_dig));
	OPTIC_DEBUG_WRN("DCDC APD #18: 0x%02X",
			dcdc_apd_r8(pdi_conf_test_ana_noauto));
	OPTIC_DEBUG_WRN("DCDC APD #19: 0x%02X",
			dcdc_apd_r8(pdi_conf_test_dig_noauto));

	OPTIC_DEBUG_WRN("DCDC APD #20: 0x%02X",
			dcdc_apd_r8(pdi_dcdc_status));
	OPTIC_DEBUG_WRN("DCDC APD #21: 0x%02X",
			dcdc_apd_r8(pdi_pid_status));
	OPTIC_DEBUG_WRN("DCDC APD #22: 0x%02X",
			dcdc_apd_r8(pdi_duty_cycle));
	OPTIC_DEBUG_WRN("DCDC APD #23: 0x%02X",
			dcdc_apd_r8(pdi_non_ov_delay));
	OPTIC_DEBUG_WRN("DCDC APD #24: 0x%02X",
			dcdc_apd_r8(pdi_analog_gain));

	OPTIC_DEBUG_WRN("DCDC APD #25: 0x%02X",
			dcdc_apd_r8(pdi_duty_cycle_max_sat));
	OPTIC_DEBUG_WRN("DCDC APD #26: 0x%02X",
			dcdc_apd_r8(pdi_duty_cycle_min_sat));
	OPTIC_DEBUG_WRN("DCDC APD #27: 0x%02X",
			dcdc_apd_r8(pdi_duty_cycle_max));
	OPTIC_DEBUG_WRN("DCDC APD #28: 0x%02X",
			dcdc_apd_r8(pdi_duty_cycle_min));

	OPTIC_DEBUG_WRN("DCDC APD #29: 0x%02X",
			dcdc_apd_r8(pdi_error_max));
	OPTIC_DEBUG_WRN("DCDC APD #30: 0x%02X",
			dcdc_apd_r8(pdi_error_read));
	OPTIC_DEBUG_WRN("DCDC APD #31: 0x%02X",
			dcdc_apd_r8(pdi_delay_deglitch));
	OPTIC_DEBUG_WRN("DCDC APD #32: 0x%02X",
			dcdc_apd_r8(pdi_latch_control));
	OPTIC_DEBUG_WRN("DCDC APD #33: 0x%02X",
			dcdc_apd_r8(pdi_latch_control_noauto));
	OPTIC_DEBUG_WRN("DCDC APD #34: 0x%02X",
			dcdc_apd_r8(pdi_cap_clk_cnt));
	OPTIC_DEBUG_WRN("DCDC APD #35: 0x%02X",
			dcdc_apd_r8(pdi_mdll_divider));

	return OPTIC_STATUS_OK;
}
#endif

/*! @} */
/*! @} */
