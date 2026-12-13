/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, STATUS Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_STATUS_INTERNAL STATUS Module - Internal
   @{
*/

#include "drv_optic_ll_status.h"
#include "drv_optic_common.h"
#include "drv_optic_register.h"
#include "drv_optic_reg_status.h"

/**
   Read Fusing information from STATUS.ANALOG.

   Check how GOI fuse parameters shall be handled
   (for each parameter, store in HW registers and/or use as SW parameters)
   If no valid fuse values are stored in the device, default values shall be used.
         If all fuse values are equal to 0000 of FFFF, unfused state is assumed.
             OPTIC_DEFAULT_FUSE_VCALMM20        =  32
             OPTIC_DEFAULT_FUSE_VCALMM100       =  32
             OPTIC_DEFAULT_FUSE_VCALMM400       =  32
             OPTIC_DEFAULT_FUSE_RCALMM          = 128
             OPTIC_DEFAULT_FUSE_DCDC_APD_OFFSET =  32
             OPTIC_DEFAULT_FUSE_DCDC_APD_GAIN   =  32

   \return
   - OPTIC_STATUS_OK - no errors,
   - OPTIC_STATUS_ERR - error occurs
*/
enum optic_errorcode optic_ll_status_fuses_get ( struct optic_fuses *fuses )
{
	uint32_t reg;
	uint8_t temp;
	int8_t itemp;

	reg = status_r32(fuse0);
	if (reg != 0) {
		fuses->vcal_mm20 =  (reg & STATUS_FUSE0_VCALMM20_MASK)
				        >> STATUS_FUSE0_VCALMM20_OFFSET;
		fuses->vcal_mm100 = (reg & STATUS_FUSE0_VCALMM100_MASK)
				        >> STATUS_FUSE0_VCALMM100_OFFSET;
		fuses->vcal_mm400 = (reg & STATUS_FUSE0_VCALMM400_MASK)
				        >> STATUS_FUSE0_VCALMM400_OFFSET;
		fuses->rcal_mm =    (reg & STATUS_FUSE0_RCALMM_MASK)
				        >> STATUS_FUSE0_RCALMM_OFFSET;
	} else {
		fuses->vcal_mm20  = OPTIC_DEFAULT_FUSE_VCALMM20;
		fuses->vcal_mm100 = OPTIC_DEFAULT_FUSE_VCALMM100;
		fuses->vcal_mm400 = OPTIC_DEFAULT_FUSE_VCALMM400;
		fuses->rcal_mm    = OPTIC_DEFAULT_FUSE_RCALMM;
	}

	reg = status_r32(analog);
	if (reg != 0) {

		/* differ between old and new fuse format: A0 = 1
		   means new format */

		fuses->format = ((reg & STATUS_ANALOG_FS_MASK) >>
		     		        STATUS_ANALOG_FS_OFFSET);

		/*@ #FAITHFUL-999zzy: 7.5.1 ABORTS here. Any tag other than 1 makes it return
		   -4021, and goi_init_ctrl turns that into -4002 unconditionally, so a part
		   whose fuses it cannot parse never finishes optic init. We instead treated
		   every other tag as an OLD FUSE FORMAT and carried on with a second set of
		   bit positions -- 4.5.0 scaffolding the oracle does not have.

		   ⚠ THE TEST IS `!= 1`, NOT A RANGE: the oracle loads the literal 1 and
		   branches away on inequality (bne), so tag 0 with a NON-ZERO word is refused
		   too. Only a fully ZERO word 2 escapes, and it escapes EARLIER -- that is the
		   `reg != 0` test above, which is a separate branch in the oracle as well
		   (`148a8 beqz $2, 0x148f0` -> the defaults block, rc 0). So an unfused part
		   still gets defaults and success; only a WRONGLY-fused one is refused.

		   ⚠ THE PARTIAL WRITE IS FAITHFUL AND MUST STAY. On this path the four word-0
		   fields (vcal_mm20/100/400, rcal_mm) have ALREADY been written and the other
		   twelve are LEFT UNTOUCHED; the oracle neither zeroes nor rolls back. Do not
		   add a memset, and do not hoist this test above the word-0 block to make it
		   look tidier -- that would change the resulting optic_control state.

		   ⭐ WHY THIS CANNOT FIRE ON THIS HARDWARE, established WITHOUT a boot: stock
		   7.5.1 runs on this unit, and stock aborts optic init if the tag is neither
		   absent nor 1. So this unit's fuse word 2 is either 0 or tagged 1, and both
		   take the same path they took before this patch. The reject is a refusal we
		   were missing, not a new failure mode we are inviting.

		   ⚠ AND IT IS CONSEQUENTIAL, unlike an ignored return: goi_init_ctrl aborts on
		   this rc unconditionally (#FAITHFUL-999zzzzzzzzzze4; the run-mode guard that
		   once wrapped that return is deleted, B13/#345) -- which is exactly what the
		   oracle does at 0x82ec. */
		if (fuses->format != 1)
			return OPTIC_STATUS_FUSE_FORMAT;

		/*@ 999zzzzzzzzzzl94: the old-format `else` that followed here was dead behind the
		   return above; 7.5.1 has only this decode (@0x148bc-0x148ec). */
		fuses->temp_mm = (reg & STATUS_ANALOG_NEW_TEMPMM_MASK)
				     >> STATUS_ANALOG_NEW_TEMPMM_OFFSET;
		fuses->tbgp =    (reg & STATUS_ANALOG_NEW_TBGP_MASK)
				     >> STATUS_ANALOG_NEW_TBGP_OFFSET;
		fuses->vbgp =    (reg & STATUS_ANALOG_VBGP_MASK)
				     >> STATUS_ANALOG_VBGP_OFFSET;
		fuses->irefbgp = (reg & STATUS_ANALOG_IREFBGP_MASK)
				     >> STATUS_ANALOG_IREFBGP_OFFSET;
		fuses->gain_dac_drive = (reg &
				STATUS_ANALOG_NEW_GAINDRIVEDAC_MASK) >>
				STATUS_ANALOG_NEW_GAINDRIVEDAC_OFFSET;
		fuses->gain_dac_bias = (reg &
				STATUS_ANALOG_NEW_GAINBIASDAC_MASK) >>
				STATUS_ANALOG_NEW_GAINBIASDAC_OFFSET;
	} else {
		fuses->temp_mm        = OPTIC_DEFAULT_FUSE_TEMPMM;
		fuses->tbgp           = OPTIC_DEFAULT_FUSE_TBGP;
		fuses->vbgp           = OPTIC_DEFAULT_FUSE_VBGP;
		fuses->irefbgp        = OPTIC_DEFAULT_FUSE_IREFBGP;

		/*@ #FAITHFUL-999zzzc: the oracle has NO chip-variant branch here. Both defaults come
		   from ONE instruction and are stored back-to-back from the SAME register:
		     148f0  addiu $2, $zero, 0x10       <- the only source of either value
		     14908  sb    $2, 0x8($16)          <- gain_dac_drive
		     1490c  sb    $2, 0x9($16)          <- gain_dac_bias    ($2 untouched between)
		   ($16 = a0 = optic_ctrl+0x600, set in the caller's delay slot `addiu $4,$16,0x600`
		   at 0x82cc.)

		   ⭐ THE ABSENCE IS MEASURED, NOT ASSUMED, and this is the part worth keeping: the
		   whole function's relocation set over [0x1483c, 0x149bc) is SEVEN records and ALL
		   SEVEN are R_MIPS_26 -- three to ltq_sysctl_fuse_get and four intra-function `j`.
		   Zero HI16/LO16/R_MIPS_32 means it cannot reach any global, so it cannot read
		   chip_version; and re_callees reports 1 named callee, 0 local .text callees and 0
		   `jalr`, so it cannot delegate the decision either. 96/96 instructions accounted for.
		   `chip_version` does exist in the oracle (.bss+0x934) with exactly two sites --
		   written by optic_ctrl_reset, read by goi_ext_status_get for ioctl reporting -- and
		   is a predicate at neither.

		   ⚠ THIS WAS INERT ON THIS BOARD, WHICH IS WHY IT SURVIVED: _A22 is 16 == 0x10 and
		   is_falcon_chip_a2x() is true on our A2x part, so the value written does not change
		   here. What changes is that the non-A2x arm -- which wrote 8, a value the oracle
		   never produces -- is gone. Deleting it is faithful and it removes scaffolding that
		   was padding this function against comparison. Spec: a4_specs/W7_STATUS_FUSES_GET.md
		   §9.

		   ⛔ DO NOT HOIST THIS ABOVE THE `reg != 0` TEST. Ordering is load-bearing: the oracle
		   tests word 2 == 0 FIRST (`148a8 beqz $2,0x148f0`) and only then the format tag, so a
		   blank-fuse part reaches these defaults and returns 0. Reordering would send it to
		   -4021 instead, which goi_init_ctrl turns into the -4002 init abort. */
		fuses->gain_dac_drive = OPTIC_DEFAULT_FUSE_GAINDRIVEDAC_A22;
		fuses->gain_dac_bias  = OPTIC_DEFAULT_FUSE_GAINBIASDAC_A22;
	}

	reg = status_r32(fuse1);
	if (reg != 0) {
		/*@ #FAITHFUL-PORT(473 fuse1 decode) — 999zzzzzzzzzzl94, W608 §0x1483c: 7.5.1 decodes word 1
		   ONE way (@0x14924-0x14978) and never looks at the format tag here. Ours tested the STORED
		   fuses->format — written only when word 2 is non-zero, 0 after context init — and on a part
		   with word 2 == 0 and word 1 != 0 took 4.5.0's old layout instead (DDR offset/gain and the APD
		   offset from other bit ranges, core offset 0), i.e. other DC-DC trims than stock. */
		fuses->offset_dcdc_ddr =
				OPTIC_DEFAULT_FUSE_DCDC_DDR_OFFSET;	/*@ +0xa := 0    @0x14968 */
		fuses->gain_dcdc_ddr =
				OPTIC_DEFAULT_FUSE_DCDC_DDR_GAIN;	/*@ +0xb := 0x20 @0x1496c */

		temp = (reg & STATUS_FUSE1_OFFSET1V0DCDC_MASK) >>
			      STATUS_FUSE1_OFFSET1V0DCDC_OFFSET;

		/* 2-complement */
		temp = (temp << 3);
		itemp = (int8_t) temp;

		fuses->offset_dcdc_core = itemp / 8;			/* +0xc, signed [15:11] */

		fuses->gain_dcdc_core =
				OPTIC_DEFAULT_FUSE_DCDC_1V0_GAIN;	/*@ +0xd := 0x20 @0x14978 */

		temp = (reg & STATUS_FUSE1_OFFSETAPDDCDC_NEW_MASK) >>
			      STATUS_FUSE1_OFFSETAPDDCDC_OFFSET;

		/* 2-complement */
		temp = (temp << 3);
		itemp = (int8_t) temp;

		fuses->offset_dcdc_apd = itemp / 8;			/* +0xe, signed [10:6] */

		fuses->gain_dcdc_apd = (reg &
					STATUS_FUSE1_GAINAPDDCDC_MASK) >>
					STATUS_FUSE1_GAINAPDDCDC_OFFSET;
	} else {
		fuses->offset_dcdc_ddr  = OPTIC_DEFAULT_FUSE_DCDC_DDR_OFFSET;
		fuses->gain_dcdc_ddr    = OPTIC_DEFAULT_FUSE_DCDC_DDR_GAIN;
		fuses->offset_dcdc_core = OPTIC_DEFAULT_FUSE_DCDC_1V0_OFFSET;
		fuses->gain_dcdc_core   = OPTIC_DEFAULT_FUSE_DCDC_1V0_GAIN;
		fuses->offset_dcdc_apd  = OPTIC_DEFAULT_FUSE_DCDC_APD_OFFSET;
		fuses->gain_dcdc_apd    = OPTIC_DEFAULT_FUSE_DCDC_APD_GAIN;
	}

	return OPTIC_STATUS_OK;
}

/*@*
	Return the internal fusing-structure FORMAT selector (3 bits).

	ORACLE_FAITHFUL in VALUE / documented deviation in ACCESSOR — oracle
	optic_ll_fuse_format_get @0x14810, 44 B, NO arguments (a0 and a1 are both
	written before any read, so nothing is incoming).

	The oracle reads the word through the SoC platform helper
	`ltq_sysctl_fuse_get(2, &w)` and returns bits [31:29].  a0 = 2 is set in the
	branch DELAY SLOT at 0x14820, so the FUSE INDEX is 2 and it is applied
	unconditionally.  That helper has NO provider on kernel 6.12 — it appears
	nowhere in linux-6.12.94/arch/mips/lantiq and nowhere in our own tree — so
	this port reads the identical field out of the STATUS register block.

	THE INDEX-TO-REGISTER MAP IS MEASURED, NOT GUESSED.  The oracle's own
	optic_ll_status_fuses_get calls the same helper three times, and each call's
	bitfields match one of our STATUS registers field-for-field:
	  index 0 -> STATUS.fuse0   `ext $5,$2,0x14,0x6` = bits [25:20], which is
	            STATUS_FUSE0_VCALMM20_MASK 0x03F00000 / _OFFSET 20 exactly
	  index 1 -> STATUS.fuse1   the DCDC offset/gain group
	  index 2 -> STATUS.analog  `srl $4,$2,0x1d` then `bne $4,1` is the same
	            format test our optic_ll_status_fuses_get spells as
	            STATUS_ANALOG_FS_MASK 0xE0000000 / STATUS_ANALOG_FS_OFFSET 29
	So "index 2, bits [31:29]" IS STATUS_ANALOG_FS, bit for bit.

	THE RETURN IS DATA, NOT A STATUS.  It is a 3-bit selector and 0 is a legal
	value — it is what an unfused part reports.  Never test it against 0 as an
	error.

	The oracle finalises the value with `movz $2,$zero,$3` in the jr delay slot;
	movz MOVES WHEN rt IS ZERO, so the result is 0 when the whole word is 0.
	That guard is provably redundant (0 >> 29 is already 0).  It is kept because
	it is the same fused-vs-unfused test optic_ll_status_fuses_get applies to
	this very register, so the two readers stay visibly consistent.

	The oracle DISCARDS the helper's return status and reads sp+0x10 whether or
	not the callee wrote it (the slot is never initialised) — spec §2.18 flags
	that as a latent uninitialised-stack read.  Reading the register directly
	removes the hazard outright: there is no status to ignore.
*/
uint32_t optic_ll_fuse_format_get ( void )
{
	uint32_t reg;

	reg = status_r32 ( analog );

	if (reg == 0)
		return 0;

	return (reg & STATUS_ANALOG_FS_MASK) >> STATUS_ANALOG_FS_OFFSET;
}

/*@ #FAITHFUL-PORT(473 part type) — 999zzzzzzzzzzl94, W568 §0x12c / W599 §0x1e0 / W600 §0x27b4.
   7.5.1's anonymous part-type selector @0x12c (180 B): fuse word 0 then fuse word 2
   (`ltq_sysctl_fuse_get(0)` @0x138, `(2)` @0x144, both return codes ignored). Word 2's format
   field (bits [31:29]) zero → 1 (@0x150-0x158); otherwise the part-type field of word 0
   (bits [29:26], `and 0x3c000000` @0x168) selects 1..6, and any other value 0. The index selects a
   row of optic_chip_name[] (.rodata+0x200 in 7.5.1) for optic_version_get and
   optic_proc_version_get. The two words come from the STATUS-register shim (DEVIATIONS §F:
   index 0 → STATUS.fuse0, index 2 → STATUS.analog), in the oracle's order. */
uint8_t optic_ll_status_part_type_get ( void )
{
	uint32_t w0, w2;

	w0 = status_r32 ( fuse0 );
	w2 = status_r32 ( analog );

	if ((w2 >> 29) == 0)				/*@ @0x150-0x158 */
		return 1;

	switch (w0 & 0x3c000000) {
	case 0x00000000: return 1;			/*@ @0x180 */
	case 0x04000000: return 2;			/*@ @0x188 */
	case 0x08000000: return 3;			/*@ @0x16c/0x1c4 */
	case 0x0c000000: return 4;			/*@ @0x1b0/0x1b4 */
	case 0x10000000: return 5;			/*@ @0x19c/0x1d0 */
	case 0x14000000: return 6;			/*@ @0x1a4/0x1a8 */
	default:         return 0;			/*@ @0x1c8 */
	}
}

enum optic_errorcode optic_ll_status_chip_get ( enum optic_chip *chip )
{
	uint32_t reg;
	uint16_t ver;
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	if (chip == NULL)
		return OPTIC_STATUS_ERR;

	reg = status_r32(config);
	ver = 0xA00 + ((((reg & STATUS_CONFIG_SUBVERS_MASK) >>
				STATUS_CONFIG_SUBVERS_OFFSET) >> 2) << 8);
	ver |= ((((reg & STATUS_CONFIG_SUBVERS_MASK) >>
			 STATUS_CONFIG_SUBVERS_OFFSET) & 3) + 1);
	reg = status_r32(chipid);
	ver |= (((reg & STATUS_CHIPID_VERSION_MASK) >>
			STATUS_CHIPID_VERSION_OFFSET) << 4);

	switch (ver) {
#ifdef CONFIG_WITH_FALCON_A1X
	case 0xA11:
		*chip = OPTIC_CHIP_A11;
		break;
	case 0xA12:
		*chip = OPTIC_CHIP_A12;
		break;
#endif
#ifdef CONFIG_WITH_FALCON_A2X
	/*@ #FAITHFUL-999zzzzzzzzzzh0 (W329 O1-§5): oracle jump table .rodata 0x1a20..0x1a68, idx = ver - 0xa11:
	   idx16 (0xA21) -> 0x14a64 stores 0xa21; idx17 (0xA22) AND idx18 (0xA23) -> 0x14a74 store
	   0xa22. 4.5.0 folded all three to A21, which is why W93 saw stock read 0xA22 where we read
	   0xA21 on the same die. */
	case 0xA21:
		*chip = OPTIC_CHIP_A21;
		break;
	case 0xA22:
	case 0xA23:
		*chip = OPTIC_CHIP_A22;
		break;
#endif
	default:
		*chip = OPTIC_CHIP_UNKNOWN;
		ret = OPTIC_STATUS_ERR;
		break;
	}
	return ret;
}


/*! @} */
/*! @} */
