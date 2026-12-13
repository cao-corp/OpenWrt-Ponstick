/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, SYS_GPON Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_SYS_GPON_INTERNAL SYS_GPON Module - Internal
   @{
*/
#include "drv_optic_ll_sys_gpon.h"
#include "drv_optic_common.h"
#include "drv_optic_register.h"
#include "drv_optic_reg_sys_gpon.h"

#if defined(LINUX) && defined(__KERNEL__)
#include <falcon/sysctrl.h>
#endif

/**
   Activate Clocks.

   \return
   - OPTIC_STATUS_OK - no errors,
   - OPTIC_STATUS_ERR - error occurs
*/
enum optic_errorcode optic_ll_sys_gpon_clockenable ( void )
{
	uint32_t reg = 0;

	reg = SYS_GPON_CLKEN_PMATX_SET | SYS_GPON_CLKEN_TOD_SET |
	      SYS_GPON_CLKEN_GPEIF_SET | SYS_GPON_CLKEN_GTCRXPDI_SET |
	      SYS_GPON_CLKEN_GTCRX_SET | SYS_GPON_CLKEN_GTCTXPDI_SET |
	      SYS_GPON_CLKEN_GTCTX_SET;

	sys_gpon_w32(reg, clken);

	reg = SYS_GPON_ACT_PMATX_SET | SYS_GPON_ACT_TOD_SET |
	      SYS_GPON_ACT_GPEIF_SET | SYS_GPON_ACT_GTCRXPDI_SET |
	      SYS_GPON_ACT_GTCRX_SET | SYS_GPON_ACT_GTCTXPDI_SET |
	      SYS_GPON_ACT_GTCTX_SET;

	sys_gpon_w32(reg, act);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP == ACTIVE))
	optic_ll_sys_gpon_dump ();
#endif
	/* GPE clocks needed */
#if defined(LINUX) && defined(__KERNEL__)
	sys_gpe_hw_activate (0);
#endif

	return OPTIC_STATUS_OK;
}

/*@*
   Reset (reboot-trigger pulse) the GTC RX (downstream) domain.
   #FAITHFUL-PORT oracle mod_optic.ko 0x14bdc optic_ll_sys_gpon_gtc_rx_reset
   (module-local): sys_gpon[rbt=0x2c] = SYS_GPON_RBT_GTCRX_TRIG (0x4). Sole caller
   is optic_rx_pma_rx_data_reset. .ko-verified (addiu $4,0x4; sw $4,0x2c($3)).
*/
enum optic_errorcode optic_ll_sys_gpon_gtc_rx_reset ( void )
{
	sys_gpon_w32 ( SYS_GPON_RBT_GTCRX_TRIG, rbt );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_sys_gpon_dump ( void )
{
	uint32_t reg;

	reg = sys_gpon_r32(clks);
	OPTIC_DEBUG_WRN("SYS GPON CLKS: 0x%08X", reg);

	reg = sys_gpon_r32(acts);
	OPTIC_DEBUG_WRN("SYS GPON ACTS: 0x%08X", reg);

	return OPTIC_STATUS_OK;
}

/*@*
   Enable/disable the NTR clock output.

   7.5.1 ORACLE optic_ll_sys_gpon_ntr_output_enable @0x14b20 — read vcc (+0xBC),
   then `enable != 0` ? OR 0x80 : (AND ~0x80, OR 0). Net: bit 7 = !!enable.
      14b28  lw    $3, 0xbc($2)
      14b2c  bnez  $4, 0x14b40      ; delay slot 14b30 always loads $4 = 0x80
      14b34  addiu $4, $zero, -0x81 ; disable path: clear mask
      14b38  and   $3, $3, $4
      14b3c  move  $4, $zero
      14b40  or    $3, $3, $4
      14b44  sw    $3, 0xbc($2)     ; returns 0 unconditionally
   0x80 is SYS_GPON_VCC_NTREN in our own register header, so this introduces no
   magic number: the datasheet-derived header and the silicon-derived oracle agree.
*/
enum optic_errorcode optic_ll_sys_gpon_ntr_output_enable ( const uint32_t enable )
{
	if ( enable )
		sys_gpon_w32_mask ( 0, SYS_GPON_VCC_NTREN_EN, vcc );
	else
		sys_gpon_w32_mask ( SYS_GPON_VCC_NTREN, 0, vcc );

	return OPTIC_STATUS_OK;
}

/*@*
   Enable/disable the 8 kHz NTR clock output.

   7.5.1 ORACLE optic_ll_sys_gpon_ntr8k_output_enable @0x14af0 — identical shape to
   the above with 0x100 / -0x101, i.e. vcc bit 8 = !!enable. 0x100 is
   SYS_GPON_VCC_NTR8KEN.
*/
enum optic_errorcode optic_ll_sys_gpon_ntr8k_output_enable ( const uint32_t enable )
{
	if ( enable )
		sys_gpon_w32_mask ( 0, SYS_GPON_VCC_NTR8KEN_EN, vcc );
	else
		sys_gpon_w32_mask ( SYS_GPON_VCC_NTR8KEN, 0, vcc );

	return OPTIC_STATUS_OK;
}

/*@*
   Select the NTR output frequency.

   7.5.1 ORACLE optic_ll_sys_gpon_ntr_freq_set @0x14b50:
      14b50  sltiu $2, $4, 0x7      ; UNSIGNED, so it also rejects any negative freq
      14b54  beqz  $2, 0x14b80
      14b80  jr    $ra              ; delay 14b84: addiu $2, $zero, -0xfae = -4014
      ...    $5 = -8 ; $6 = vcc ; $5 = $6 & -8 ; $4 = freq | $5 ; sw vcc ; return 0
   -0x8 is SYS_GPON_VCC_NTRFS_MASK (0x7) inverted, and -4014 is OPTIC_STATUS_INVAL.
   ⭐ The bound 7 is not arbitrary: the header defines exactly SEVEN NTRFS values
   (8k=0, 512k, 1024k, 1536k, 2048k, 4096k, 8192k=6), so the oracle is rejecting
   everything outside the enum. Another datasheet/silicon agreement.
*/
enum optic_errorcode optic_ll_sys_gpon_ntr_freq_set ( const uint32_t freq )
{
	if ( freq > SYS_GPON_VCC_NTRFS_8192k )
		return OPTIC_STATUS_INVAL;

	sys_gpon_w32_mask ( SYS_GPON_VCC_NTRFS_MASK,
			    freq << SYS_GPON_VCC_NTRFS_OFFSET, vcc );

	return OPTIC_STATUS_OK;
}

/*! @} */
/*! @} */
