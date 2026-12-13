/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, PMA MM Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_MM_INTERNAL Measurement Module - Internal
   @{
*/

/* activate SYSTEM_SIMULATION for using io_write and fcsi_w */

#include "drv_optic_ll_mm.h"
#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_calc.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_reg_pma.h"

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_MMTIME == ACTIVE))
static uint32_t jiff[1000];
static uint8_t jiff_index = 0;
#endif


#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_MMTIME == ACTIVE))
static void print_measure_jiffies ( int16_t measure_history[OPTIC_MEASURE_MAX]
						[OPTIC_MM_INIT_AVERAGE_DEPTH] )
{
	uint16_t type, j, t;

	for (type=0; type<OPTIC_MEASURE_MAX; type++)
		for (j=0; j<OPTIC_MM_INIT_AVERAGE_DEPTH; j++) {
			if (j % 10 == 0) {
				t = type*((OPTIC_MM_INIT_AVERAGE_DEPTH-1)/10+2);
				OPTIC_DEBUG_ERR("measure(%d, %d): <%u>",
						type, j/10, jiff[t + j/10 + 1]);
			}
			OPTIC_DEBUG_ERR("measure(%d): hist %d",
					type, measure_history[type][j]);
		}
	return;
}

#endif


enum optic_errorcode optic_ll_mm_prepare ( const enum optic_measure_type type,
					   const uint8_t gain_selector,
					   const uint32_t mode,
					   const enum optic_vref vref,
					   const uint8_t start,
					   const uint8_t end )
{
	uint32_t reg = OPTIC_MM_M_SET_RESET;
	uint8_t i;

	switch (type) {
	case OPTIC_MEASURE_GAIN_GS0:
	case OPTIC_MEASURE_GAIN_GS1:
	case OPTIC_MEASURE_GAIN_GS2:
	case OPTIC_MEASURE_GAIN_GS3:
	case OPTIC_MEASURE_GAIN_GS4:
	case OPTIC_MEASURE_GAIN_GS5:
		reg |= PMA_M_SET_ROP1490N |
		       PMA_M_SET_IREF;

		if (gain_selector >= 5)
			reg |= PMA_M_SET_IREFVAL;                    /* 20 uA */
		/*@ #FAITHFUL-NO-MCAL (W44): the chip test and the two FCSI transactions that used to
		   follow are DELETED. 7.5.1's whole types 0-5 arm is FIVE instructions with ZERO
		   calls -- `movz $3,$4,$6' @0x161a4 selecting 0x80c when gain >= 5 and 0x804
		   otherwise, where 0x8 IS PMA_M_SET_IREFVAL, i.e. exactly the conditional kept
		   above. The 296-byte function has ONE `jal' in total and it is on the error path.
		   ⛔ THE ORACLE DOES THE CBIAS/MCAL WORK **NOWHERE**, and that was established
		   POSITIVELY rather than by not finding it: all 47 optic_ll_fcsi_read/write
		   relocations live in .rel.text (none in any table, and the table-pusher's address
		   is never taken); only TWO internal sites pass FCSI address 0x15, both inside
		   optic_ll_fcsi_fuses_set, whose clear mask 0x0F77 = UICT|BGPT|BGPV PRESERVES bit 7;
		   and all three optic_ll_fcsi_init tables write CBIAS_CTRL1 = 0x0000. The only other
		   writer is optic_register_write, whose sole oracle caller is the userland verb
		   optic_register_set. ⇒ MCAL (cb_prog_300u, 300 uA) is ZERO for the entire life of a
		   stock system, so "the oracle does it elsewhere or at a different time" is EXCLUDED,
		   not merely unobserved.
		   ⚠ This IS a measurement-accuracy change -- the recurring optic_mm_control_run
		   GS0-2 samples feed reported RX power -- but it is NOT on the laser servo: MCAL is
		   the measurement module's bias prog, not TXBOSA/TXOMU/mpd. The direction is the safe
		   one: we stop writing, leaving the value stock always holds. Both FCSI return codes
		   were DISCARDED, so this cannot hand userland a code stock would not. */
		break;
	case OPTIC_MEASURE_OFFSET_GS0:
	case OPTIC_MEASURE_OFFSET_GS1:
	case OPTIC_MEASURE_OFFSET_GS2:
	case OPTIC_MEASURE_OFFSET_GS3:
	case OPTIC_MEASURE_OFFSET_GS4:
	case OPTIC_MEASURE_OFFSET_GS5:
		reg |= PMA_M_SET_PN_SHORT;
		break;
	case OPTIC_MEASURE_VDD_HALF:
		reg |= ((1<<PMA_M_SET_TS_OFFSET) &
			    PMA_M_SET_TS_MASK) |                       /* vdd */
		       ((1<<PMA_M_SET_VREF_VAL_OFFSET) &
			    PMA_M_SET_VREF_VAL_MASK);
		break;
	case OPTIC_MEASURE_VBE1:
		reg |= ((2<<PMA_M_SET_TS_OFFSET) &
			    PMA_M_SET_TS_MASK) |                      /* vbe1 */
		       ((1<<PMA_M_SET_VREF_VAL_OFFSET) &
			    PMA_M_SET_VREF_VAL_MASK);
		break;
	case OPTIC_MEASURE_VBE2:
		reg |= ((3<<PMA_M_SET_TS_OFFSET) &
			    PMA_M_SET_TS_MASK) |                      /* vbe2 */
		       ((1<<PMA_M_SET_VREF_VAL_OFFSET) &
			    PMA_M_SET_VREF_VAL_MASK);
		break;
	case OPTIC_MEASURE_VOLTAGE_PN:
		/*@ 7.5.1 arm @0x161c0: `mode' selects the internal-Vref/IREF variant.
		 * DATA: the oracle emits `addiu $3,$zero,0x4014' / `addiu $4,$zero,0x112'
		 * and then `movz $3,$4,$6' IN THE DELAY SLOT of its `j', i.e.
		 *     reg |= (mode == 0) ? 0x112 : 0x4014
		 * Both words are reproduced EXACTLY by the macros below (verified:
		 * TSTRN|TSPN|VREF == 0x112, (1<<VREF_VAL_OFFSET)|TSPN|IREF == 0x4014).
		 * `mode' for this type is `config.measurement.t_src == 1' -- the oracle's
		 * caller does `lw $6,0x688($4)' then xori/sltiu, and ctrl+0x688 is t_src
		 * (independently established in this tree by the two-constraint alignment
		 * argument recorded at drv_optic_mm.c, mm_laser_temperature_set's comment). */
		if (mode)
			reg |= ((1<<PMA_M_SET_VREF_VAL_OFFSET) &
				    PMA_M_SET_VREF_VAL_MASK) |
			       PMA_M_SET_TSPN |
			       PMA_M_SET_IREF;
		else
			reg |= PMA_M_SET_TSTRN |
			       PMA_M_SET_TSPN |
			       PMA_M_SET_VREF;
		break;
	case OPTIC_MEASURE_VOLTAGE_DDMI:
		/*@ #FAITHFUL-W57 §4 -- jump-table arm 16. The table lives at
		 * .rodata+0x5940 (20 entries, R_MIPS_32 against .text, addend
		 * in place because MIPS ET_REL is REL not RELA); entry 16 is
		 * .text 0x161d0:
		 *     161d0: j     0x1622c            ; the common tail
		 *     161d4: addiu $3,$zero,0x4080    ; DELAY SLOT = the value
		 * ⭐ It is the ONLY tail arm with neither a `movz' gain-select
		 * conditional (15, 19) nor an arg-derived shift (17, 18): the
		 * value is UNCONDITIONAL. 0x4080 decomposes exactly as
		 * (1 << PMA_M_SET_VREF_VAL_OFFSET) | PMA_M_SET_TSTRP, i.e. a
		 * vref field of 1 plus the TSTRP channel select -- and that 1
		 * is INDEPENDENTLY corroborated from the other side: the
		 * producer's type-16 arm passes the literal vref 1
		 * (0x9438: addiu $5,$zero,0x1). Two unrelated reads, same 1.
		 * ⛔ Emitted as the oracle's constant, NOT from the runtime
		 * `vref' argument -- the oracle does not read one here, and
		 * routing it through vref would silently track a value the
		 * hardware arm never sees. */
		reg |= ((uint32_t)1 << PMA_M_SET_VREF_VAL_OFFSET) |
			PMA_M_SET_TSTRP;
		break;
	case OPTIC_MEASURE_POWER_RSSI_1490:
		/*@ #FAITHFUL (W43 §7.2 / W31 §1.8a(ii)): oracle arm @0x161d8 is `movz $3,$4,$6' --
		   TOTAL on mode, with NO reject: mode ? 0xc00 : 0x1400. The inner switch and its
		   `default: return OPTIC_STATUS_POOR' were an input reject 7.5.1 does not have, and
		   they were USERLAND-OBSERVABLE: mm_cfg_set stores rssi_1490_mode with no range
		   check at all, so a FIO_MM_CFG_SET carrying 2 made every subsequent 1490 prepare
		   return -4001 on our side while stock silently measured DIFFERENTIAL.
		   ⚠ This is the half of W31 ITEM 1's callee edit that patch 999zzzt missed: the
		   signature changed and the VOLTAGE_PN arm got its `if (mode)', but this arm's
		   switch was left behind. The caller now passes the boolean to match. */
		if (mode)			/* OPTIC_RSSI_1490_SINGLE_ENDED */
			reg |= PMA_M_SET_ROP1490N |
			       PMA_M_SET_ROP1490P;
		else				/* OPTIC_RSSI_1490_DIFFERENTIAL */
			reg |= PMA_M_SET_DCDCAPD |
			       PMA_M_SET_ROP1490P;
		break;
	case OPTIC_MEASURE_POWER_RF_1550:
		reg |= ((vref << PMA_M_SET_VREF_VAL_OFFSET) &
			                 PMA_M_SET_VREF_VAL_MASK) |
			PMA_M_SET_RF1550;
		break;
	case OPTIC_MEASURE_POWER_RSSI_1550:
		reg |= ((vref << PMA_M_SET_VREF_VAL_OFFSET) &
					   PMA_M_SET_VREF_VAL_MASK) |
			PMA_M_SET_ROP1550;
		break;
	default:
		OPTIC_DEBUG_ERR("optic_ll_mm_prepare: invalid type %d", type);
		return OPTIC_STATUS_POOR;
	}

	/* prepare M_SET */
	reg |= (gain_selector << PMA_M_SET_GAIN_OFFSET) & PMA_M_SET_GAIN_MASK;

	for (i=start; i<=end; i++) {
		/* write M_SET */
		pma_w32_table(reg, gpon_mm_slice_pdi_m_set, i);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP == ACTIVE))
		OPTIC_DEBUG_ERR("optic_ll_mm_prepare: type %d, gain %d, ch %d: 0x%08X",
				type, gain_selector, i, reg);
#endif
	}


	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mm_measure ( const uint8_t *measure_type,
					   int16_t *read )
{
	uint32_t reg;
	/* uint32_t reg2; */
	uint8_t i;

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_MMTIME == ACTIVE))
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	if (p_ctrl->state.current_state < OPTIC_STATE_RUN)
		jiff[jiff_index++] = jiffies;
#endif
#endif

	for (i=0; i<OPTIC_MM_CHANNELS; i++) {
		if (measure_type[i] == OPTIC_MEASURE_NONE)
			continue;

		reg = pma_r32_table(gpon_mm_slice_pdi_m_result, i);
/*
		reg2 = pma_r32_table(gpon_mm_slice_pdi_m_set, i);
		OPTIC_DEBUG_ERR("set: 0x%08x, result: %d", reg2, reg);
*/
		read[i] = (int16_t) (reg & 0xFFFF);
	}

	return OPTIC_STATUS_OK;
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
enum optic_errorcode optic_ll_mm_init ( void )
{
	uint8_t i;
	uint32_t reg;

	/* reset ADC */
	reg = OPTIC_MM_ADC_RESET;
	pma_w32(reg, gpon_mm_slice_pdi_adc);

	/* disable all MM channels */
	reg = OPTIC_MM_M_SET_RESET;
	for (i=0; i<OPTIC_MM_CHANNELS; i++) {
		pma_w32_table(reg, gpon_mm_slice_pdi_m_set, i);
	}

	/* set measurement time interval to 1 ms = 31000  (in 31 MHz cycles) */
	reg = (OPTIC_M_TIME_CONFIG_MEAS_TIME_INIT <<
	       PMA_M_TIME_CONFIG_MEAS_TIME_OFFSET) &
	       PMA_M_TIME_CONFIG_MEAS_TIME_MASK;
	pma_w32(reg, gpon_mm_slice_pdi_m_time_config);

	/* reset ADC clock divider */
	reg = PMA_MMADC_CLK_DIV_RESET;
	pma_w32(reg, gpon_mm_slice_pdi_mmadc_clk);
	reg = 0;
	pma_w32(reg, gpon_mm_slice_pdi_mmadc_clk);

	/* init mm filter */
	reg = ((OPTIC_MM_CFG_MM_DECCFG_INIT << PMA_MM_CFG_MM_DECCFG_OFFSET) &
		                               PMA_MM_CFG_MM_DECCFG_MASK) |
	       ((OPTIC_MM_CFG_MM_CLKCFG_INIT << PMA_MM_CFG_MM_CLKCFG_OFFSET) &
			                        PMA_MM_CFG_MM_CLKCFG_MASK);
	pma_w32(reg, gpon_mm_slice_pdi_mm_cfg);

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_mm_thresh_reg_set ( const uint16_t ovl_cw,
					          const uint16_t los_cw )
{
	uint32_t reg;

	reg = ((ovl_cw << PMA_ALARM_CFG_OVERLOAD_CFG_OFFSET) &
			  PMA_ALARM_CFG_OVERLOAD_CFG_MASK) |
	      ((los_cw << PMA_ALARM_CFG_LOS_CFG_OFFSET) &
			  PMA_ALARM_CFG_LOS_CFG_MASK);

	pma_w32 ( reg, gpon_mm_slice_pdi_alarm_cfg );

	return OPTIC_STATUS_OK;
}



/*! @} */
/*! @} */
