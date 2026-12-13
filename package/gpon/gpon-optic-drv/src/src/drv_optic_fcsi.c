/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, FCSI Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_FCSI_INTERNAL FCSI Register Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_fcsi_interface.h"


#include "drv_optic_calc.h"
#include "drv_optic_fcsi.h"
#include "drv_optic_ll_fcsi.h"

/**
   Read fcsi configuration data into the context.
*/
enum optic_errorcode fcsi_cfg_set ( struct optic_device *p_dev,
                                    const struct optic_fcsi_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	p_ctrl->config.fcsi.gvs = param->gvs;

	/*@ #FAITHFUL-PORT(473 chip leftovers) 999zzzzzzzzzzl997, W605: 7.5.1
	   @0x84f8-0x8530 stores ONE predriver set, {0x1f,0xf,0x1f,8,5,3,3,6} into ctrl+0x63c..0x643, with no
	   chip-version test (the module's only chip_version relocations are @0x202c and @0x7c9c). Those are
	   these _A21 values; the 4.5.0 A12 arm is gone. One byte per field in 7.5.1, [OPTIC_POWERLEVEL_MAX]
	   copies of it here — optic_fcsi_predriver_update reads [pl], the same value for every pl. */
	p_ctrl->config.fcsi.dd_loadn[OPTIC_POWERLEVEL_0] =   DD_LOADN_0_A21;
	p_ctrl->config.fcsi.dd_bias_en[OPTIC_POWERLEVEL_0] = DD_BIAS_EN_0_A21;
	p_ctrl->config.fcsi.dd_loadp[OPTIC_POWERLEVEL_0] =   DD_LOADP_0_A21;
	p_ctrl->config.fcsi.dd_cm_load[OPTIC_POWERLEVEL_0] = DD_CM_LOAD_0_A21;
	p_ctrl->config.fcsi.bd_loadn[OPTIC_POWERLEVEL_0] =   BD_LOADN_0_A21;
	p_ctrl->config.fcsi.bd_bias_en[OPTIC_POWERLEVEL_0] = BD_BIAS_EN_0_A21;
	p_ctrl->config.fcsi.bd_loadp[OPTIC_POWERLEVEL_0] =   BD_LOADP_0_A21;
	p_ctrl->config.fcsi.bd_cm_load[OPTIC_POWERLEVEL_0] = BD_CM_LOAD_0_A21;

	p_ctrl->config.fcsi.dd_loadn[OPTIC_POWERLEVEL_1] =   DD_LOADN_1_A21;
	p_ctrl->config.fcsi.dd_bias_en[OPTIC_POWERLEVEL_1] = DD_BIAS_EN_1_A21;
	p_ctrl->config.fcsi.dd_loadp[OPTIC_POWERLEVEL_1] =   DD_LOADP_1_A21;
	p_ctrl->config.fcsi.dd_cm_load[OPTIC_POWERLEVEL_1] = DD_CM_LOAD_1_A21;
	p_ctrl->config.fcsi.bd_loadn[OPTIC_POWERLEVEL_1] =   BD_LOADN_1_A21;
	p_ctrl->config.fcsi.bd_bias_en[OPTIC_POWERLEVEL_1] = BD_BIAS_EN_1_A21;
	p_ctrl->config.fcsi.bd_loadp[OPTIC_POWERLEVEL_1] =   BD_LOADP_1_A21;
	p_ctrl->config.fcsi.bd_cm_load[OPTIC_POWERLEVEL_1] = BD_CM_LOAD_1_A21;

	p_ctrl->config.fcsi.dd_loadn[OPTIC_POWERLEVEL_2] =   DD_LOADN_2_A21;
	p_ctrl->config.fcsi.dd_bias_en[OPTIC_POWERLEVEL_2] = DD_BIAS_EN_2_A21;
	p_ctrl->config.fcsi.dd_loadp[OPTIC_POWERLEVEL_2] =   DD_LOADP_2_A21;
	p_ctrl->config.fcsi.dd_cm_load[OPTIC_POWERLEVEL_2] = DD_CM_LOAD_2_A21;
	p_ctrl->config.fcsi.bd_loadn[OPTIC_POWERLEVEL_2] =   BD_LOADN_2_A21;
	p_ctrl->config.fcsi.bd_bias_en[OPTIC_POWERLEVEL_2] = BD_BIAS_EN_2_A21;
	p_ctrl->config.fcsi.bd_loadp[OPTIC_POWERLEVEL_2] =   BD_LOADP_2_A21;
	p_ctrl->config.fcsi.bd_cm_load[OPTIC_POWERLEVEL_2] = BD_CM_LOAD_2_A21;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_FCSI] = true;

	/*@ #FAITHFUL-999zzzzff -- WE NEVER PROGRAMMED THE FCSI TIA GAIN. We stored param->gvs into
	   config.fcsi.gvs (top of this function) and stopped; the oracle ALSO writes it to the
	   hardware here. That is the analog receive front-end gain, so the config verb appeared to
	   succeed while the TIA stayed at whatever the last writer left.
	   ORACLE (fcsi_cfg_set @0x84d4, 164 B) -- the tail is three calls in this order:
	       8544  jal optic_ll_fcsi_tia_gain_set
	       8550  jal optic_init_mpdcf          (a1 = 3 in the delay slot @0x8554)
	       855c  jal optic_state_set           (a1 = 2 in the delay slot @0x8560)
	   ⭐ THE ARGUMENT IS JUST `param->gvs', and the decode is worth recording because it looks
	   like bit-packing and is not. The oracle emits
	       8538  lbu $2,0x0($5)      ; high byte
	       853c  lbu $4,0x1($5)      ; low byte
	       8540  sll $2,$2,0x8
	       8548  or  $4,$4,$2        ; the jal's DELAY SLOT, so a0 is complete before the call
	   i.e. a byte-by-byte reassembly of ONE big-endian uint16_t -- which is how GCC loads a
	   possibly-unaligned member of a __PACKED__ struct. `struct optic_fcsi_config' is
	   `{ uint16_t gvs; uint16_t ctrl0; } __PACKED__', so param[0..1] IS gvs, and our setter's
	   signature is already `optic_ll_fcsi_tia_gain_set(const uint16_t gain)'. Reading those four
	   instructions as a shift-and-mask computation would have invented an argument.
	   ⚠ PLACEMENT IS AFTER config_read[FCSI] AND BEFORE optic_init_mpdcf, matching the oracle
	   (the flag store is @0x8534, four instructions earlier). The existing note below explains
	   why the flag must precede optic_init_mpdcf; this call sits inside that same window.
	   ⚠ rc DISCARDED, faithfully: the oracle does not test $2 after 0x8544 -- the next two
	   instructions are the argument setup for optic_init_mpdcf. Same convention as the
	   optic_init_mpdcf call below. */
	(void) optic_ll_fcsi_tia_gain_set ( param->gvs );
	/*@ 7.5.1 fcsi_cfg_set @0x84d4: `jal optic_init_mpdcf` @0x8550 with
	   `addiu $5,$zero,0x3` in the delay slot => mode 3 == OPTIC_POWERLEVEL_MAX, i.e.
	   refresh the coarse/fine ratio for ALL power levels. #192, patch 998.
	   🔴 THE ORDER IS LOAD-BEARING AND IT IS NOT COSMETIC: optic_init_mpdcf GATES on
	     config_read[FCSI] and returns -4802 if it is clear, so the line above must run
	     FIRST. The oracle sets it at @0x8534, sixteen instructions before the call.
	     Placing the call earlier would make it a silent no-op -- and since the rc is
	     discarded (see below) nothing would report it.
	   ⚠ rc DISCARDED, deliberately: the oracle does not test $2 after any of the three
	     optic_init_mpdcf call sites, and its own callee's rc is discarded inside
	     optic_init_mpdcf too. Adding propagation here would diverge. */
	(void) optic_init_mpdcf ( p_ctrl, OPTIC_POWERLEVEL_MAX );
	optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return OPTIC_STATUS_OK;
}

/**
   Returns fcsi configuration.
*/
enum optic_errorcode fcsi_cfg_get ( struct optic_device *p_dev,
				    struct optic_fcsi_config *param )
{
	struct optic_bfd bfd;
	enum optic_errorcode ret;

	/* unused parameter */
	(void)p_dev;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	ret = optic_ll_fcsi_bfd_get (&bfd);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->gvs = bfd.gvs;
	param->ctrl0 = bfd.ctrl0;

	return OPTIC_STATUS_OK;
}

/*@ #FAITHFUL-PORT 7.5.1 `fcsi_tia_gain_set` @.text 0x8460, size 0x74 (116 B) -- fcsi slot 2,
   #192, patch 999f.  Spec:
   port_scoping/OPTIC_UNSPECCED_LEAVES_ORACLE_SPEC_2026-08-12.md sections 0-6.

   🔴 THE ONE BRANCH THAT GETS MIS-TRANSCRIBED: `optic_init_mpdcf` RUNS EVEN WHEN THE
     HARDWARE WRITE FAILED.  The oracle's `bnez $2,0x84ac` @0x8490 jumps to the `move $4,$18`
     immediately BEFORE the `jal`, so both paths converge on the call and only the SHADOW
     STORE is conditional.  The natural C shape
         if (ret == OPTIC_STATUS_OK) { shadow = gvs; optic_init_mpdcf(...); }
     is NOT what the oracle does.  On the failure path the coarse/fine ratios are therefore
     recomputed from the STALE shadow -- deliberate or not, that is the behaviour, and it is
     `verified` from the single branch target and the single jal site.

   ⚠ THE RETURN IS THE LL STATUS, AND optic_init_mpdcf's rc IS DISCARDED -- the same
     convention as our three existing call sites.  The oracle saves the LL status in `$17`
     (delay slot @0x8494) and restores it with `move $2,$17` @0x84bc AFTER the mpdcf call,
     so mpdcf's own -4802 config_read early-out never reaches userland.  Propagating it
     would diverge.  Exits are exactly OPTIC_STATUS_OK and OPTIC_STATUS_INIT_FAIL, the enum
     name for the oracle's `addiu $3,$zero,-0xfa2` = -4002 inside
     optic_ll_fcsi_tia_gain_set @0x13fb8.

   ⚠ NO NULL CHECK, and that is faithful: the oracle dereferences a1 in its fourth
     instruction (`lbu $3,0x0($5)` @0x8474) with no test anywhere in the 116-byte span.
     fcsi_cfg_set above is the same shape; fcsi_cfg_get, which does check, is the outlier.

   ⚠ MODE 3 == OPTIC_POWERLEVEL_MAX is "re-derive ALL THREE channels", and that is right
     here because this verb rewrote the WHOLE 16-bit gvs word -- four packed 4-bit gain
     codes, consumed by optic_init_mpdcf as `(gvs >> (4*idx)) & 0xf`.  A mode < 3 call would
     convert only that one channel.  Oracle: `addiu $5,$zero,0x3` in the delay slot @0x84b4.

   ⚠ TAKE NO LOCK HERE.  The register lock lives INSIDE optic_ll_fcsi_write; the oracle's
     callee closure for this function is exactly {optic_ll_fcsi_tia_gain_set,
     optic_init_mpdcf} with 0 `jalr` and 0 local .text callees, so it holds nothing -- and it
     must not be called from inside another lock region. */
enum optic_errorcode fcsi_tia_gain_set ( struct optic_device *p_dev,
					 const struct optic_fcsi_tia_gain *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t gvs = param->gvs;
	enum optic_errorcode ret;

	ret = optic_ll_fcsi_tia_gain_set ( gvs );

	/*@ The shadow at oracle ctrl+0x63a, `sh $2,0x63a($18)` @0x84a8 -- ONLY on success.
	   Same field fcsi_cfg_set writes (`sh $6,0x63a($16)` @0x8528). */
	if (ret == OPTIC_STATUS_OK)
		p_ctrl->config.fcsi.gvs = gvs;

	(void) optic_init_mpdcf ( p_ctrl, OPTIC_POWERLEVEL_MAX );

	return ret;
}

/* ----------------------------- NON IOCTL ---------------------------------- */

/**
	Manages FCSI predriver configuration - dependent on power level
	\remark don't call in debug mode (p_ctrl->config.debug_mode == true)

	\param p_ctrl - control context
	\param powerlevel - power level

	\return
	- OPTIC_STATUS_OK - success,
	- OPTIC_STATUS_FCSI_READTIMEOUT - read failed
	- OPTIC_STATUS_FCSI_WRITETIMEOUT - write failed
*/
static enum optic_errorcode optic_fcsi_predriver_set ( uint8_t dd_loadn, uint8_t dd_bias_en, uint8_t dd_loadp,
						uint8_t dd_cm_load, uint8_t bd_loadn, uint8_t bd_bias_en,
						uint8_t bd_loadp, uint8_t bd_cm_load );
enum optic_errorcode optic_fcsi_predriver_update ( const enum optic_powerlevel
						   powerlevel,
						   const struct
						   optic_config_fcsi *fcsi )
{
	if (fcsi == NULL)
		return OPTIC_STATUS_ERR;

	return optic_fcsi_predriver_set ( fcsi->dd_loadn[powerlevel],
					  fcsi->dd_bias_en[powerlevel],
					  fcsi->dd_loadp[powerlevel],
					  fcsi->dd_cm_load[powerlevel],
					  fcsi->bd_loadn[powerlevel],
					  fcsi->bd_bias_en[powerlevel],
					  fcsi->bd_loadp[powerlevel],
					  fcsi->bd_cm_load[powerlevel]);
}

static enum optic_errorcode optic_fcsi_predriver_set ( uint8_t dd_loadn,
						uint8_t dd_bias_en,
						uint8_t dd_loadp,
						uint8_t dd_cm_load,
						uint8_t bd_loadn,
						uint8_t bd_bias_en,
						uint8_t bd_loadp,
						uint8_t bd_cm_load )
{
	enum optic_errorcode ret;

#if (OPTIC_FCSI_PREDRIVER_RANGECHECK == ACTIVE)
	ret = optic_check_predriver ( dd_loadn, dd_bias_en,
				      dd_loadp, dd_cm_load,
				      bd_loadn, bd_bias_en,
				      bd_loadp, bd_cm_load );
	if (ret != OPTIC_STATUS_OK)
		return ret;
#endif

	ret = optic_ll_fcsi_predriver_set ( dd_loadn, dd_bias_en,
					    dd_loadp, dd_cm_load,
					    bd_loadn, bd_bias_en,
					    bd_loadp, bd_cm_load );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}


/* ------------------------------------------------------------------------- */

const struct optic_entry fcsi_function_table[OPTIC_FCSI_MAX] =
{
/*  0 */  TE1in  (FIO_FCSI_CFG_SET,     sizeof(struct optic_fcsi_config),
					fcsi_cfg_set),
/*  1 */  TE1out (FIO_FCSI_CFG_GET,     sizeof(struct optic_fcsi_config),
					fcsi_cfg_get),
/*  2 */  TE1in  (FIO_FCSI_TIA_GAIN_SET, sizeof(struct optic_fcsi_tia_gain),
					fcsi_tia_gain_set),

};


/*! @} */

/*! @} */
