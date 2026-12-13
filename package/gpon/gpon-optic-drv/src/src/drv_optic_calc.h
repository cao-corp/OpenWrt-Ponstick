/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
#ifndef _drv_optic_calc_h
#define _drv_optic_calc_h

#ifndef SYSTEM_SIMULATION
#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_goi_interface.h"
#else
#include "drv_optic_simu.h"
#endif

EXTERN_C_BEGIN


/** \defgroup OPTIC_CALC_INTERNAL Common Driver Calculation Module
   @{
*/

/* granularity of loarithm calculation in post commata binary
   digits (10 ~ 0,002)*/
#define OPTIC_LOG_GRANULARITY 10

enum optic_dcdc_type
{
	OPTIC_DCDC_APD,
	OPTIC_DCDC_CORE,
	OPTIC_DCDC_DDR,
};


int optic_in_range(void* ptr, ulong_t start, ulong_t end);
int32_t optic_int_div_rounded ( int32_t divident, int32_t divisor );

/*@ 7.5.1 CHECKED-ARITHMETIC LAYER (#193, patch 910). Every one takes a THIRD argument, an
   out-parameter for the error code — that is the whole point of the layer and it is why the
   4.5.0 two-argument spellings above cannot be the same functions.
   ⚠ The SHIFT amount is `int8_t`, not int: both stubs sign-extend it from a byte with
   `seb $5,$5` in the branch delay slot (@0x4050, @0x4034). */
uint32_t optic_div_round_u32 ( const uint32_t a, const uint32_t b,
                               enum optic_errorcode *err );
int32_t  optic_div_round_i32 ( const int32_t a, const int32_t b,
                               enum optic_errorcode *err );
int32_t  optic_div_unround_i32 ( const int32_t a, const int32_t b,
                                 enum optic_errorcode *err );
uint32_t optic_mult_u32 ( const uint32_t a, const uint32_t b,
                          enum optic_errorcode *err );
int32_t  optic_mult_i32 ( const int32_t a, const int32_t b,
                          enum optic_errorcode *err );
uint32_t optic_shift_u32 ( const uint32_t a, const int8_t s,
                           enum optic_errorcode *err );
int32_t  optic_shift_i32 ( const int32_t a, const int8_t s,
                           enum optic_errorcode *err );
uint16_t optic_shift_temp_back ( const uint16_t temperature );
enum optic_errorcode optic_float2int ( int32_t float_val,
				       uint8_t shift,
                                       uint16_t dec_factor,
                                       int16_t *ib,
                                       uint16_t *fb );
enum optic_errorcode optic_powerlevel2gainbank ( const enum optic_powerlevel
						 powerlevel,
			              		 enum optic_gainbank
			              		 *gainbank );
enum optic_errorcode optic_rangecheck_dcdc ( const struct optic_config_range
					     *range,
					     const enum optic_dcdc_type type,
					     const uint16_t dcdc_voltage );
enum optic_errorcode optic_rangecheck_itemp_nom ( const struct
						  optic_config_range *range,
					          const uint16_t itemp_nom );
enum optic_errorcode optic_rangecheck_itemp_corr ( const struct
						   optic_config_range *range,
					           const uint16_t itemp_corr );
enum optic_errorcode optic_rangecheck_etemp_nom ( const struct
						  optic_config_range *range,
					          const uint16_t etemp_nom,
					          uint16_t *temp_index );
enum optic_errorcode optic_rangecheck_etemp_corr ( const struct
						   optic_config_range *range,
					           const uint16_t extemp_corr,
					           uint16_t *temp_index );
enum optic_errorcode optic_calc_pn_gain_sel ( struct optic_control *p_ctrl );
enum optic_errorcode optic_fill_table_ipol ( struct optic_control *p_ctrl,
                                       	     const enum optic_tabletype type,
                                	     const uint16_t offset,
                                	     const uint8_t size,
                                	     const uint16_t ipol_lb,
                                	     const uint16_t ipol_ub );
enum optic_errorcode optic_fill_table_const ( struct optic_control *p_ctrl,
                                       	      const enum optic_tabletype type,
                                	      uint16_t offset,
                                	      uint8_t size,
                                	      int32_t val );

enum optic_errorcode optic_calc_ibiasimod ( struct optic_control *p_ctrl );
enum optic_errorcode optic_calc_ith_se ( struct optic_control *p_ctrl );
enum optic_errorcode optic_temperature_nom2corr ( const struct
						  optic_config_range *range,
						  const struct
						  optic_table_temperature_nom
						  *table_temperature_nom,
						  const uint16_t temp_nom,
					          uint16_t *temp_corr );
enum optic_errorcode optic_fusecorrect_temp ( struct optic_fuses *fuses,
					      uint16_t temp_nom,
					      uint16_t *temp_corr );
enum optic_errorcode optic_check_age ( struct optic_control *p_ctrl );
#if (OPTIC_FCSI_PREDRIVER_RANGECHECK == ACTIVE)
enum optic_errorcode optic_check_predriver ( uint8_t dd_loadn,
					     uint8_t dd_bias_en,
					     uint8_t dd_loadp,
					     uint8_t dd_cm_load,
					     uint8_t bd_loadn,
					     uint8_t bd_bias_en,
					     uint8_t bd_loadp,
					     uint8_t bd_cm_load );
#endif
/*@ #FAITHFUL-FIX(rx alarm on a measured power) — DEVIATIONS §C: true once the 1490 nm POWER word (calibrate.meas_power_1490_rssi)
   holds a value optic_mm_power_get COMPUTED since it was last zeroed by optic_mm_init / optic_ctrl_reset. The two RX threshold
   arms of optic_check_rx_alarm wait for it; nothing else reads it. */
extern bool optic_rx_power_measured;
void optic_check_rx_alarm ( struct optic_control *p_ctrl );
void optic_check_tx_alarm ( struct optic_control *p_ctrl );

enum optic_errorcode optic_check_temperature_alarm ( struct optic_control
						     *p_ctrl );
enum optic_errorcode optic_calc_gain_correct ( struct optic_control *p_ctrl,
					       const bool p0,
					       const int16_t dac_coarse,
					       const int16_t dac_fine,
					       uint16_t *gain_correct );
/*@ 991 (#193) — the 7.5.1 converters HARDCODE their engineering maximum instead of taking
   it as a parameter, so these two constants replace the retired `bias_max`/`mod_max` arguments.
   Measured directly in the oracle: `addiu $5,$zero,0x4e` (78) @0x5e5c in optic_calc_bias2reg and
   `addiu $5,$zero,0x5f` (95) @0x6060 in optic_calc_mod2reg. Neither function reads ANY memory —
   the relocation census over both spans is 8 and 9 `R_MIPS_26` and nothing else, zero
   HI16/LO16/GOT — so there is no file-static and no config lookup behind them.
   ⭐ ONE SOURCE OF TRUTH, AND NOW THE ONLY ONE (#FAITHFUL-999zzzzzzzzzzi1, W380 C6b): every consumer passes these
   macros -- goi_ext_status_get, goi_ranges_get, optic_mpd_bias_get/mod_get and optic_mpd_init's
   threshold guard.  optic_mpd_biasmod_max_set and the monitor.bias_max/mod_max copies it filled are
   gone: the oracle stores 78/95 nowhere. */
#define OPTIC_CALC_BIASMAX 78
#define OPTIC_CALC_MODMAX  95

enum optic_errorcode optic_calc_bias2reg ( const uint8_t gain_dac_bias,
                                           const uint16_t ibias,
					   uint16_t *dbias );
enum optic_errorcode optic_calc_reg2bias ( const uint8_t gain_dac_bias,
					   const uint8_t bias_max,
                                           const uint16_t dbias,
					   uint16_t *bias );
enum optic_errorcode optic_calc_mod2reg ( const uint8_t gain_dac_drive,
					  const uint16_t scalefactor_mod,
                                          const uint16_t imod,
					  uint16_t *dmod );
enum optic_errorcode optic_calc_reg2mod ( const uint8_t gain_dac_drive,
					  const uint16_t scalefactor_mod,
					  const uint8_t mod_max,
                                          const uint16_t dmod,
					  uint16_t *mod );
enum optic_errorcode optic_calc_voltage ( const enum optic_measure_type type,
					  const enum optic_vref vref,
					  const struct optic_table_mm_gain
					  *gain,
					  const int16_t reg_value,
					  uint8_t *gain_selector,
					  uint16_t *voltage );
enum optic_errorcode optic_calc_temperature_int ( const uint16_t voltage_vdd,
					          const uint16_t voltage_vbe1,
					          const uint16_t voltage_vbe2,
	                                          uint16_t *t_nom );
enum optic_errorcode optic_calc_temperature_ext ( const uint16_t
						  voltage_offset_pn,
					          const uint16_t tscal_ref,
						  const uint16_t voltage,
						  const uint16_t v0k_tref,
						  uint16_t *t_nom );
enum optic_errorcode optic_calc_voltage_digitword ( struct optic_control
						    *p_ctrl,
						    const enum
						    optic_measure_type type,
						    const uint16_t voltage,
						    uint16_t *digitword );
enum optic_errorcode optic_search_apd_saturation ( struct optic_control *p_ctrl,
			                           const uint16_t vapd,
			                           uint8_t *sat );
enum optic_errorcode optic_calc_current_offset ( const uint16_t
						 rssi_1490_dark_corr,
						 const uint16_t vapd_target,
						 const uint32_t *r_diff,
						 const uint16_t
						 rssi_1490_shunt_res,
						 uint16_t *current_offset );
enum optic_errorcode optic_calc_current_1490 ( const enum optic_rssi_1490_mode
					       rssi_1490_mode,
                                               const uint16_t voltage_1490,
					       const uint16_t ext_att,
					       const uint16_t
					       rssi_1490_shunt_res,
					       const uint16_t current_offset,
					       struct optic_fuses *fuses,
                                               uint16_t *current_1490 );	/*@ #FAITHFUL-PORT(446): 7 args, as oracle @0x671c */
/*@ #183, patch 870 — 7.5.1 SPLITS the power calculation in two, and neither half looks like the
   4.5.0 generic-over-factor_index function this replaced.
     optic_calc_power            oracle @0x6824,  80 B, THREE args, no table access at all
     optic_calc_power_rssi1490   oracle @0x6874, 476 B, the parabolic 1490 path
   Derivation with every divisor and branch anchored to an instruction:
   port_scoping/TEMP_CORR_ROW_ORACLE_SPEC_2026-08-10.md and
   port_scoping/POWER_PATH_ORACLE_DUMP_2026-08-10.txt */
enum optic_errorcode optic_calc_power ( const uint16_t a,
					const uint16_t b,
					uint32_t *power );
enum optic_errorcode optic_calc_power_rssi1490 (
					const struct optic_config_range *range,
					const uint16_t temperature_ext,
					struct optic_table_temperature_corr
					*t_corr,
					const uint16_t scal_ref,
					const uint16_t meas_value,
					const int16_t parabolic_ref,
					const uint16_t dark_ref,
					uint32_t *power );
enum optic_errorcode optic_calc_thresh_current ( const uint16_t
						 rssi_1490_scal_ref,
						 const uint16_t threshold,
						 uint16_t *thresh_current );
enum optic_errorcode optic_calc_thresh_voltage_1490 ( const enum
						      optic_rssi_1490_mode
						      rssi_1490_mode,
						      const uint16_t
						      thresh_current,
					       	      const uint16_t ext_att,
					       	      const uint16_t
						      rssi_1490_shunt_res,
					       	      const uint16_t
					       	      current_offset,
						      struct optic_fuses *fuses,
						      const bool force,
						      uint16_t *thresh_voltage );
/*@ #FAITHFUL-PORT(473 calc offset) — 999zzzzzzzzzzl7: 7.5.1 optic_calc_offset @0x6c88 (was
   optic_calc_offset_and_thresh, which also computed two threshold voltages 7.5.1 never computes). */
enum optic_errorcode optic_calc_offset ( struct optic_control *p_ctrl );

enum optic_errorcode optic_calc_lol_thresh(  const uint32_t base,
					     const uint8_t limit_low,
					     const uint8_t limit_high,
					     int32_t *low_tresh,
					     int32_t *high_tresh);
uint32_t optic_ld_arithmentic ( uint32_t value );
uint32_t optic_ln_arithmentic ( uint32_t value );
int32_t optic_ln_lookuptable ( uint32_t value );
/*@* #FAITHFUL-PORT 7.5.1 optic_calc_target @0x56d8 (396 B).  Scales a target level by the
    modulation-crosstalk correction and the gain scale, and range-checks the result.
    Returns 0, -1 (result outside +-5355), or a checked-arithmetic error. */
enum optic_errorcode optic_calc_target ( struct optic_control *p_ctrl,
					 const int16_t base,
					 const uint32_t apply_mod_corr,
					 const int16_t scale,
					 int16_t *out );


/*! @} */

EXTERN_C_END

#endif
