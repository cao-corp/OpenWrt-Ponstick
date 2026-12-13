/******************************************************************************

                              Copyright (c) 2011
                           Lantiq Deutschland GmbH

For licensing information, see the file 'LICENSE' in the root folder of
this software module.

******************************************************************************/
/**
   \file drv_onu_lan.c
   This is the GPON Ethernet interface module program file, used for Lantiq's
   FALCON GPON Modem driver.
*/

#include "ifxos_time.h"

#include "drv_onu_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_ll_cop.h"	/*@ #FAITHFUL-999zzzzhq ONU_GPE_COP_GET / _SET */
#include "drv_onu_event_interface.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_tmu.h"
#include "drv_onu_ll_gpearb.h"
#include "drv_onu_register.h"
#include "drv_onu_timer.h"
#include <linux/jiffies.h>	/*@ #FAITHFUL-DEVIATION(host lane sync confirm): the looks' times */

/** If defined the standard PHY loop is used, otherwise a Lantiq special GPHY 
 loop is used. */
#define STD_PHY_NE_LOOP

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_LAN_INTERNAL
   @{
*/

typedef enum onu_errorcode (*lan_mode_set_t) (	struct onu_control *const ctrl,
						const struct lan_port_cfg *in);

/*@ #FAITHFUL-999zzzzl5 (task #354): oracle global_onu_locks+0xd8 == slot 9, the object
   999zzzzk0 added.  The HI16/LO16 pair @0x43a30/@0x43a44 loads it into $20 and both
   lan_loop_ctrl RMW regions pass $20 as a0. */
extern onu_lock_t gpe_cfg_lock;

/*@ #FAITHFUL-999zzzzo3 (task #366, W275/W278): THE xMII/PHY MACRO-INSTANCE INDEX, PER
   PHYSICAL LAN PORT.  The oracle keeps a 4-entry int8_t array at onu_control+0xFDD5
   (stride 1 -- W152 6's "stride 0x124" is REFUTED; 0xFDD5..0xFDD8 sits just below the
   12-byte portmap blob at 0xFDD9).  13 accesses in the whole module, all at displacement
   -0x22b off ctrl+0x10000: SEVEN `sb' writers plus the initialiser, and SIX `lb' readers.
   The value is derived from lan_port_cfg's gmux_mode (wire +0x0C) at CONFIG time and says
   which GPHY / xMII macro instance this LAN port is wired to; -1 means "no interface
   configured on this port" and five of the six readers reject it with -0x177c
   (LAN_STATUS_NOT_INITIALIZED = -6012).
   ⚠ OURS COMPUTED IT FROM THE PORT INDEX AT EVERY USE SITE (`port_num & 1',
   `(~param->index) & 1'), which is only the same answer when the mux happens to map port
   n to instance n&1.  On this board lan_port_cfg_set is given gmux_mode explicitly by
   stock's lan.sh (port_mux=4 for the SGMII lane), so the two disagree.
   PROCESS 17: this is a divergent onu_control offset, so it becomes a FILE-STATIC.  BSS,
   i.e. zero, is the FAITHFUL initial state -- the oracle's onu_control is zeroed and only
   lan_cfg_set writes the -1s (`ori $fp,$zero,0xfdd5' @0x42c80, `addiu $23,$zero,-1'
   @0x42c84, `sb $23,0x0($2)' @0x42c9c, i=0..3).  Do NOT give it a {-1,...} initialiser:
   that would change what a reader sees before lan_cfg_set has ever run. */
STATIC int8_t lan_xmii_idx[ONU_GPE_MAX_ETH_UNI];

/*@ #FAITHFUL-999zzzzo4 (task #366, W275 §2.4 / W278): the oracle's loop engine is a SEPARATE
   function from the ABI handler.  `lan_loop_cfg_set' @0x47904 is a 164-byte wrapper that does the
   range / mux / en_fct rejections and then TAIL-JUMPS (`j 0x436ac' @0x47998) with
   `addiu $5,$zero,0x1' in the delay slot; the body is `lan_loop_ctrl' @0x436ac (1648 B, named by
   its own __func__ at .rodata+0x1c4cc, printed by the arg-check @0x4370c).  Arg1 is the
   autoneg-restart gate (`move $20,$5' @0x4373c, `beqz $20,0x43a0c' @0x439a8).  We had merged the
   two, which is why the SECOND caller could not be ported: it needs arg1 = 0. */
STATIC enum onu_errorcode lan_loop_ctrl(struct onu_control *ctrl,
					const bool restart_aneg,
					const struct lan_loop_cfg *param);
STATIC enum onu_errorcode lan_port_loops_clear(struct onu_control *ctrl,
					       const uint8_t idx);
/*@ #FAITHFUL-999zzzzzzzzz7 (W379 R2.2): the shared en_fct's tail, defined with the en_fct below. */
STATIC enum onu_errorcode lan_port_worker_tail(struct onu_control *ctrl, const uint8_t port, const bool enable);

/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894 (V3 items 1/2/11): the per-port handler slots of 7.5.1's LAN port
   record P(p) = ctrl+0xfdf0+0x124p, as FILE-STATICS (PROCESS 17: divergent onu_control offsets; BSS zero = the oracle's
   zeroed onu_control). P+0x18 (en_fct) and P+0x1c (poll) stay ctrl->lan_port_en_fct[] / ctrl->lan_port_sts_fct[].
     P+0x10  lan_pwr_down_fct[]   the en_fct's PHY power-down call (`lw 0x10($fp)' @0x48bd8/0x48c2c, `jalr' @0x48c94 /
             @0x48cd0). Written ONLY by fephy_config_set (@0x47fa4), sgmii_config_set (@0x48ea4) and rxmii_config_set
             (@0x492c8) -- the only `sw ...,-0x200(' in the module -- and NEVER cleared: a gphy or xmii port that was
             earlier fephy/sgmii/rxmii keeps calling phy_pwr_down_set, as in 7.5.1. Do not add a clear.
     P+0x14  lan_hw_enable_fct[]  the interface's hw-enable leaf (`jalr' @0x48850 enable, @0x48b68 disable), written by
             all five setups (@0x47d54 gphy, @0x47f70 fephy, @0x48e70 sgmii, @0x49294 rxmii, @0x49670 xmii).
     P+0x20  lan_link_change_fct[] the link-change hook lan_phy_poll calls (`lw $2,0x20($19)' @0x47640, `jalr'
             @0x4766c): sgmii_link_change (@0x48fb8), xmii_link_change for rxmii and xmii (@0x49460 / @0x49808), NULL
             for gphy and fephy (`sw $zero' @0x47e14 / @0x48064). */
static enum onu_errorcode (*lan_pwr_down_fct[ONU_GPE_MAX_ETH_UNI])(struct onu_control *ctrl, const int8_t phy_addr,
								   const bool enable);
static int (*lan_hw_enable_fct[ONU_GPE_MAX_ETH_UNI])(struct onu_control *ctrl, const uint8_t port, const bool enable);
static enum onu_errorcode (*lan_link_change_fct[ONU_GPE_MAX_ETH_UNI])(struct onu_control *ctrl, const uint8_t port,
								      const struct lan_link_status *st);
/*@ the ONE en_fct every setup installs (oracle anon@0x48720) and the ONE PHY poll (anon@0x47408), both defined with the
   SGMII layer below; phy_is_lantiq is used by lan_phy_capability_cfg_apply, which precedes it. */
STATIC int lan_port_en(struct onu_control *ctrl, const uint8_t port_num, const bool enable);
STATIC enum onu_errorcode lan_phy_poll(struct onu_control *ctrl, const uint8_t port);
STATIC enum onu_errorcode phy_is_lantiq(struct onu_control *ctrl, const int8_t phy_addr);

STATIC enum onu_errorcode lan_phy_loop_enable_set(struct onu_control *ctrl,
		const int8_t phy_addr, const bool fe, const bool ne);
STATIC enum onu_errorcode lan_phy_mode_control_set(struct onu_control *ctrl,
						   const int8_t phy_addr,
						   const enum lan_mode_speed
						   speed,
						   const enum lan_mode_duplex
						   duplex);
STATIC enum onu_errorcode lan_phy_fw_ver_get(struct onu_control *ctrl,
					     const int8_t phy_addr,
					     struct gphy_fw_version *fw_ver);
STATIC enum onu_errorcode lan_phy_wol_cfg_apply(struct onu_control *ctrl,
						const uint8_t port_num);
STATIC enum onu_errorcode lan_phy_init(struct onu_control *ctrl, const uint8_t port, const int8_t mdio);

STATIC enum onu_errorcode lan_phy_capability_cfg_apply(struct onu_control *ctrl,
						       int8_t phy_addr,
						       const struct
						       lan_port_capability_cfg
						       *param)
{
	enum onu_errorcode ret;
	uint32_t an_adv = 0;
	uint32_t gctrl = 0;
	uint32_t eee_set = 0;
	uint32_t eee_clear = 0;

	/* advertise pause */
	if (param->asym_pause)
		an_adv |= MDIO_PHY_AN_ADV_PS_ASYM;
	if (param->sym_pause)
		an_adv |= MDIO_PHY_AN_ADV_PS_SYM;

	/* advertise mode */
	if (param->mbit_10) {
		if (param->half_duplex)
			an_adv |= MDIO_PHY_AN_ADV_XBT_HDX;
		if (param->full_duplex)
			an_adv |= MDIO_PHY_AN_ADV_XBT_FDX;
	}

	if (param->mbit_100) {
		if (param->half_duplex)
			an_adv |= MDIO_PHY_AN_ADV_DBT_HDX;
		if (param->full_duplex)
			an_adv |= MDIO_PHY_AN_ADV_DBT_FDX;
	}

	ret = lan_mdio_access(ctrl,
			      phy_addr,
			      MDIO_PHY_AN_ADV,
			      MDIO_PHY_AN_ADV_TAF_MASK,
			      an_adv,
			      NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) AN_ADV set failed, %d!",
			      phy_addr, ret);
		return ret;
	}

	if (param->mbit_1000) {
		if (param->half_duplex)
			gctrl |= MDIO_PHY_MODE_GCTRL_MBTHD;
		if (param->full_duplex)
			gctrl |= MDIO_PHY_MODE_GCTRL_MBTFD;
	}

	ret = lan_mdio_access(ctrl,
			      phy_addr,
			      MDIO_PHY_MODE_GCTRL,
			      MDIO_PHY_MODE_GCTRL_MBTHD |
			      MDIO_PHY_MODE_GCTRL_MBTFD,
			      gctrl,
			      NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) GCTRL set failed, %d!",
			      phy_addr, ret);
		return ret;
	}

	/*@ #FAITHFUL-PORT(475 an_adv lantiq gate) — 999zzzzzzzzz8894, V3 item 6: 7.5.1's phy_an_adv_set @0x424e0 calls
	   phy_is_lantiq (`jal' @0x4260c) between the GCTRL write and the MMD 7.0x3c EEE advertisement; a non-Lantiq PHY
	   (`bnez' @0x42614) gets a level-1 print ($LC11 @0x4267c) and rc 0 (`move $2,$zero' @0x42684), no MMD access. */
	if (phy_is_lantiq(ctrl, phy_addr) != ONU_STATUS_OK) {
		ONU_DEBUG_WRN("EEE function is not implemented for non-Lantiq PHYs");
		return ONU_STATUS_OK;
	}

	/* advertise eee - not implemented, see GPONSW-768 */
	if (param->eee)
		eee_set = MMD_EEE_AN_ADV_EEE_100BTX |
			MMD_EEE_AN_ADV_EEE_1000BT;
	else
		eee_clear = MMD_EEE_AN_ADV_MASK;

	ret = lan_mmd_access(ctrl,
		   phy_addr,
		   MMD_ANEG_SEL,
		   MMD_EEE_AN_ADV,
		   eee_clear,
		   eee_set,
		   NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) AN_ADV set failed, %d!",
			      phy_addr, ret);
		return ret;
	}

	return ONU_STATUS_OK;
}

int32_t lan_wire751_mdio_get(const uint8_t port);

/*@ #FAITHFUL-999zzzzw4 (W391 §5): 7.5.1 reads a port's MDIO address as `lb ctrl+0xFE1F+0x124p' (12 sites) — the low
   byte of the mdio_dev_addr lan_port_cfg_set stored (wire +0x08, `slti 0x20' @0x448f4, record copy @0x44e38-0x44e94),
   i.e. our lan_wire751_mdio_get(). ctrl->mdio_dev_addr[] is written only by lan_cfg_set, whose 7.5.1 marshal fills
   it with -1, so every copper-PHY consumer here saw "no PHY" whatever `onu lanpcs' configured. */
static int8_t phy_addr_get(struct onu_control *ctrl, const uint8_t uni_port_id)
{
	(void)ctrl;
	return (int8_t)lan_wire751_mdio_get(uni_port_id & 0x3);
}

enum onu_errorcode lan_gphy_firmware_download(struct onu_device *p_dev,
					      const struct lan_gphy_fw *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/* deactivate all GPHYs for FW download modules*/
	sys_eth_hw_deactivate(SYS_ETH_DEACT_GPHY1 |
			      SYS_ETH_DEACT_GPHY0);

	/* deactivate all GPHYs for FW download modules*/
	sys_eth_hw_deactivate(SYS_ETH_DEACT_GPHY1 |
			      SYS_ETH_DEACT_GPHY0);

	if (onu_gphy_firmware_download(ctrl, param->fw_name) != 0)
		return LAN_STATUS_ERR;

	return ONU_STATUS_OK;
}

/** The lan_init function is called upon GPON startup to provide initial
    settings for the Ethernet interface hardware module. All interfaces are
    deactivated.
*/

/** Hardware Programming Details
   Disable all clocks:
   - SYS_ETH.CLKLR.GPHY0MII2
   - SYS_ETH.CLKLR.GPHY1MII2
   - SYS_ETH.CLKLR.xMII
   - SYS_ETH.CLKLR.SGMII
   - SYS_ETH.CLKLR.GPHY0
   - SYS_ETH.CLKLR.GPHY1
   - SYS_ETH.CLKLR.MDIO
   - SYS_ETH.CLKLR.GMAC0
   - SYS_ETH.CLKLR.GMAC1
   - SYS_ETH.CLKLR.GMAC2
   - SYS_ETH.CLKLR.GMAC3
   Deactivate all modules:
   - SYS_ETH.DEACT.xMII
   - SYS_ETH.DEACT.SGMII
   - SYS_ETH.DEACT.GPHY0
   - SYS_ETH.DEACT.GPHY1
   - SYS_ETH.DEACT.MDIO
   - SYS_ETH.DEACT.GMAC0
   - SYS_ETH.DEACT.GMAC1
   - SYS_ETH.DEACT.GMAC2
   - SYS_ETH.DEACT.GMAC3
   Deactivate the multiplexer:
   - SYS_ETH.GMUXC.GMAC0
   - SYS_ETH.GMUXC.GMAC1
   - SYS_ETH.GMUXC.GMAC2
   - SYS_ETH.GMUXC.GMAC3

*/
enum onu_errorcode lan_init(struct onu_device *p_dev)
{
	/*@ 999zzzzc3: `ctrl` is now needed for the state reset at the tail — the oracle keeps it in
	   $17 across the whole body and reads `p_dev+0x2d94` for it at @0x42a8c. */
	struct onu_control *ctrl = p_dev->ctrl;

	/* disable clocks*/
	sys_eth_hw_clk_disable(SYS_ETH_CLKCLR_GPHY1MII2 |
			       SYS_ETH_CLKCLR_GPHY0MII2);

	/* deactivate all modules*/
	sys_eth_hw_deactivate(SYS_ETH_DEACT_xMII |
			      SYS_ETH_DEACT_SGMII |
			      SYS_ETH_DEACT_GPHY1 |
			      SYS_ETH_DEACT_GPHY0 |
			      SYS_ETH_DEACT_MDIO |
			      SYS_ETH_DEACT_GMAC3 |
			      SYS_ETH_DEACT_GMAC2 |
			      SYS_ETH_DEACT_GMAC1 |
			      SYS_ETH_DEACT_GMAC0);

	/* correct PLL setting for gphy */
	eim_w32(0x27, top_pdi.gphy_cfg_pll);
	if (is_falcon_chip_a2x()) {
		/* enable 25MHz strobe for internal timeouts */
		eim_w32_mask(0, EIM_EIM_STRB_GEN1_CTL_EN,
			top_pdi.eim_strb_gen1_ctl);
	}

	/*@ 🔴 #FAITHFUL-PORT(999zzzzc3 / W170 §6): W170 GAP 3: lan_init's FOUR AUTOPOLL DISABLES
	   AND ITS STATE RESET. Our `lan_init` was 108 B against the oracle's 184 B, and the
	   callee-set delta was EXACTLY `eim_phy_autopoll_enable_set x4` — steps 1-5 above all
	   matched one-for-one. Verified in the binary personally, not taken from the spec:
	       42a5c  addiu $4,$zero,0x3     slot 3
	       42a60  jal   eim_phy_autopoll_enable_set
	       42a64  move  $5,$zero         <- DELAY SLOT: enable = 0
	       ... slots 2, 1, 0 identically, `move $5,$zero` in every delay slot ...
	   ⭐ IT IS THE **DISABLE** DIRECTION, AND PORTING IT REDUCES NOISE rather than adding it.
	     Getting this backwards was the live risk: our shared en_fct `lan_port_en` already reproduces
	     the oracle's ENABLE for a lane whose stored MDIO address is -1, so bits get SET in
	     `eim+0x190` and, until now, NOTHING EVER CLEARED THEM across a LAN re-init. The GPHY
	     MDIO autopoll on this board polls a copper PHY that does not exist (CLAUDE.md's
	     "inert-noisy" REFUTED entry), so leaving it armed is pure noise.
	   ⚠ The function has ZERO branch instructions in the oracle, so this is straight-line and
	     NOT a loop over ports — four separate calls, highest slot first. Order preserved. */
	(void)eim_phy_autopoll_enable_set(3, false);
	(void)eim_phy_autopoll_enable_set(2, false);
	(void)eim_phy_autopoll_enable_set(1, false);
	(void)eim_phy_autopoll_enable_set(0, false);

	/*@ 🔴 THE ORACLE'S STEP 10, WHICH NO EDGE INSTRUMENT CAN SEE BECAUSE IT IS A STORE AND NOT
	   A CALL: `sb $zero,-0x214($3)` @0x42a9c with `$3 = ctrl + 0x10000`, i.e. it clears the
	   byte at `ctrl+0xFDEC` — the LAN-CONFIGURED flag, which W170 §6 measures as the FIRST
	   test in both `lan_port_cfg_set` (@0x44890) and `lan_port_capability_cfg_set` (@0x44458),
	   each returning -6012 when it is zero. ⇒ After a re-`lan_init`, STOCK REJECTS EVERY LAN
	   ioctl with -6012 until the interface is reconfigured, and we ACCEPTED them.
	   ⭐ THE FLAG IS lan_cfg_configured_get() — drv_onu_gpe.c's lan_led_capability shadow, raised by lan_cfg_set's
	     tail, cleared here. Since 999zzzzw5 (W396) EVERY LAN gate tests it, in the oracle's order; lan_mux_mode (a
	     4.5.0 field the old lan_cfg_set stored before its MDIO -1 exit) is no longer a gate and has no reader but
	     lan_cfg_get's internal copy, which lan_cfg_get_751 does not put on the wire. */
	ctrl->lan_mux_mode = LAN_MUX_UNDEFINED;
	/*@ #FAITHFUL-999zzzzv7 (W374 D11): the store @0x42a9c IS a clear of ctrl+0xFDEC. */
	lan_cfg_configured_clear();

	return ONU_STATUS_OK;
}

/** The lan_cfg_set function is used to provide basic configurations of the
   Ethernet interface hardware module.
*/

/** Hardware Programming Details
   General procedure:
   1. enable clock(s)
   2. configure mode(s)
   3. activate

   eLAN_interfaceMuxMode defines the selected interface mode. Depending on this,
   the configuration is done.

   \remark For FPGA, only single GMII mode is available
	   (eLAN_interfaceMuxMode = LAN_MUX_GMII).

   Check configuration values
   (option bUNI_PortEnable0..3, option nUNI_PortMode0..3)
   - SYS_ETH.CLKEN.GMAC[n] = SET if bGMAC_Enable == true
   - SYS_ETH.CLKEN.MDIO    = SET if mdio_en == true
   - SYS_ETH.CLKEN.xMII    = SET if bMII_Enable == true
   - SYS_ETH.DRC.MDC       = check bMDIO_DataRateFast
   - SYS_ETH.DRC.xMII0

   - LAN_TOP_PDI.GPHY_CFG_ADDR_0 = set MDIO address for GPHY 0 or EPHY 0/1
   - LAN_TOP_PDI.GPHY_CFG_ADDR_1 = set MDIO address for GPHY 1 or EPHY 2/3

   - SYS_ETH.GMUXC.GMAC0..3 = depending on interface multiplex mode

   - LAN.MAC_CTRL_0.GMII   = depending on interface multiplex mode
   - LAN.MAC_CTRL_0.FDUP   = EN (AUTO is not supported by HW)
   - LAN.MAC_CTRL_0.FCS    = EN

   - LAN.LAN_MII_PDI_[n].MII_CFG = depending on interface multiplex mode
   - LAN.LAN_MII_PDI_[n].MII_CFG = depending on interface multiplex mode
   - LAN.LAN_MII_PDI_[n].BUFF.TXB_EN = 1
   - LAN.LAN_MII_PDI_[n].BUFF.RXB_EN = 1

   - SYS_ETH.ACT.GMAC[n]   = SET if bGMAC_Enable == true
   - SYS_ETH.ACT.MDIO      = SSET if mdio_en == true
   - SYS_ETH.ACT.xMII      = SET if bMII_Enable == true
   - SYS_ETH.ACT.xMII      = SET if one of the xMII ports is used,
			     else SYS_ETH.DEACT.xMII = CLR
   - SYS_ETH.ACT.SGMII     = SET if one of the SGMII ports is used,
			     else SYS_ETH.DEACT.SGMII = CLR
   - SYS_ETH.ACT.GPHY0     = SET if GPHY 0 is used,
			     else SYS_ETH.DEACT.GPHY0 = CLR
   - SYS_ETH.ACT.GPHY1     = SET if GPHY 1 is used,
			     else SYS_ETH.DEACT.GPHY1 = CLR
   - SYS_ETH.ACT.MDIO      = SET
   - SYS_ETH.ACT.GMAC0     = SET if LAN port 0 is used,
			     else SYS_ETH.DEACT.GMAC0 = CLR
   - SYS_ETH.ACT.GMAC1     = SET if LAN port 1 is used,
			     else SYS_ETH.DEACT.GMAC1 = CLR
   - SYS_ETH.ACT.GMAC2     = SET if LAN port 2 is used,
			     else SYS_ETH.DEACT.GMAC2 = CLR
   - SYS_ETH.ACT.GMAC3     = SET if LAN port 3 is used,
			     else SYS_ETH.DEACT.GMAC3 = CLR

   In case of RGMII mode:
   - LAN.LAN_MII_PDI_0.PCDU.TXDLY = config parameter from flash
   - LAN.LAN_MII_PDI_0.PCDU.RXDLY = config parameter from flash
   - Poll until LAN.LAN_MII_PDI_0.PCDU.TXLOCK == LOCKED
   - Poll until LAN.LAN_MII_PDI_0.PCDU.RXLOCK == LOCKED
*/
/*@ #FAITHFUL-999zzzzu2 (W326) — ctrl+0xFDE8 = fw_mode: ONE writer (lan_cfg_set @0x42c48, wire word 0, stored after the
   -5 range test @0x42b50 and before the MDIO clock work that can fail with -1) and TWO readers (lan_cfg_get @0x42e78 ->
   wire word 0; the anonymous FE-PHY port handler @0x47ec8, which refuses with -6006 unless fw_mode == 1). A file-static
   like the other wire shadows. (999zzzzw5 moved it up here, next to its writer.) */
static uint32_t lan_wire751_fw_mode;

/*@ #FAITHFUL-999zzzzw5 (W395): 7.5.1's lan_cfg_set @0x42b18 (712 B), on the 16-B wire, line for line. The 4.5.0 body
   this replaces took the internal struct lan_cfg: a mux switch over six gmac tables (the 7.5.1 marshal always passed
   mux 4), a per-port MDIO-address block the oracle does not have (eim_gphy_cfg_addr_set / eim_phy_addr_set /
   eim_phy_autopoll_enable_set x4, two silent -5 exits the marshal could never reach), a dead mdio_dev_addr store, and
   a GPHY firmware choice keyed on that constant mux instead of fw_mode. */
enum onu_errorcode lan_cfg_set(struct onu_device *p_dev,
			       const struct lan_cfg_751 *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	const bool fw_22f = (param->fw_mode == 1);		/*@ `bne wire+0,1' @0x42ba4 */
	uint32_t gphy_fw_addr = ctrl->lan_gphy_fw_ram_addr;	/*@ ctrl+0x10308 @0x42b9c */
	uint8_t i;

	/*@ unsigned `< 6' (`sltiu $2,$2,6' @0x42b50), so MDIO_MODE_SPEED_UNDEFINED (-1) is rejected too;
	   the level-2 assert print precedes the -5 in the `j' delay slot @0x42b88 */
	if (param->mdio_data_rate >= 6) {
		ONU_DEBUG_ASSERT751("lan_cfg_set", 224, "param->mdio_data_rate < MDIO_MODE_SPEED_DEFAULT || param->mdio_data_rate > MDIO_MODE_SPEED_20M");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ the RAM image only if its version tag at +8 matches (memcmp @0x42bb8 "22F" / @0x42bdc "11G") AND its address is
	   non-zero (@0x42d90 / @0x42da0); otherwise the A12 ROM copy — 7.5.1 has no chip-revision test here */
	if (memcmp(ctrl->lan_gphy_fw_version + 8, fw_22f ? "22F" : "11G", 3) != 0 ||
	    gphy_fw_addr == 0) {
		gphy_fw_addr = fw_22f ? GPHY_22F_FIRMWARE_A12_ROM_ADDR	/*@ 0xBF024000 @0x42bf8 */
				      : GPHY_11G_FIRMWARE_A12_ROM_ADDR;	/*@ 0xBF018000 @0x42bec */
		/*@ This is not an error message; it means the fw is overridden by the ROM version.
		   #FAITHFUL-DEVIATION(print level info) (DEVIATIONS B44, 999zzzzzzzzz99z98): ERR in 7.5.1 (@0x42c04 li $a0,2); ours at KERN_INFO,
		   the same gate — the image ships no phy11g.bin, so every boot takes this arm. */
		ONU_DEBUG_ERR_INFO("GPHY Firmware loaded from ROM (%X)", gphy_fw_addr);	/*@ @0x42c0c */
	}

	sys_eth_gphy_boot_addr_set(0, gphy_fw_addr);		/*@ @0x42c18 */
	sys_eth_gphy_boot_addr_set(1, gphy_fw_addr);		/*@ @0x42c24 */

	lan_wire751_fw_mode = param->fw_mode;			/*@ `sw' in the clkdis delay slot @0x42c48 */
	sys_eth_hw_clk_disable(SYS_ETH_CLKCLR_MDIO_CLR);	/*@ ltq_sysctl_clkdis(1,0x80) @0x42c44 */
	sys_eth_hw_activate(SYS_ETH_ACT_MDIO);			/*@ ltq_sysctl_activate(1,0x80) @0x42c50 */
	/* ...sleep a little bit, otherwise 1st MDIO access fails */
	IFXOS_MSecSleep(10);					/*@ @0x42c58 */

	/*@ #FAITHFUL-999zzzzgk: 7.5.1 checks this return (`bnez' @0x42c6c) and refuses with -1, printing the LITERAL -1
	   (`addiu $6,$zero,-0x1' @0x42d84) — eim_mdio_clock_rate_set's only failure value */
	if (eim_mdio_clock_rate_set((enum mdio_mode_speed)param->mdio_data_rate) != 0) {
		ONU_DEBUG_ERR("MDIO speed set failed, ret=%d", -1);
		return ONU_STATUS_ERR;
	}

	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		/*@ #FAITHFUL-999zzzzo3 writer 0: `sb $23,0x0($2)' @0x42c9c, the first store of the 4-port loop */
		lan_xmii_idx[i] = -1;
		/*@ #FAITHFUL-540: the PHYSICAL lane (`subu $4,$22(=3),$18') @0x42cb4 */
		eim_short_preamble_enable_set((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - i),
					      param->mdio_short_preamble_en != 0);
	}

	/*@ #FAITHFUL-PORT (task #134, patch 890): the LED-shadow defaults (0x42cbc-0x42d54) and ctrl+0xFDEC = 1 (`sb 1'
	   @0x42d6c, the last store before the epilogue), on this success path only. */
	lan_led_cfg_defaults_apply();

	return ONU_STATUS_OK;
}

/*@* The lan_cfg_get function is used to read back the basic configuration
    of the Ethernet interface hardware module.
*/
/** Hardware programming details: See lan_cfg_set.
*/
enum onu_errorcode lan_cfg_get(struct onu_device *p_dev, struct lan_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint8_t i;
	bool short_preamble_en;

	if (!lan_cfg_configured_get())		/*@ ctrl+0xFDEC @0x42e08 -> -0x177c; #FAITHFUL-999zzzzw5 (W396) */
		return LAN_STATUS_NOT_INITIALIZED; /*@ #FAITHFUL D-wave2: oracle @0x42de0 */

	param->mdio_short_preamble_en = false;

	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		/*@ #FAITHFUL-999zzzzu3 (W326 §4c): the oracle's GET (@0x42de0) has a 3-function callee closure --
		   eim_short_preamble_enable_get, eim_mdio_clock_rate_get, sys_eth_mdio_is_active -- and
		   the module has no phy-address reader at all; the 7.5.1 wire (struct lan_cfg_751) carries
		   no per-port address. The internal field is left at its not-configured value. */
		param->mdio_dev_addr[i] = ONU_LAN_MDIO_ADDR_NULL;
		/* get short preamble setting*/
		eim_short_preamble_enable_get(i, &short_preamble_en);
		/* check if at least one port has an enabled short preamble*/
		if (short_preamble_en)
			param->mdio_short_preamble_en = true;
	}

	/* get MDIO data rate*/
	/*@ #178/999zv: ORACLE @0x42de0 reads it from the EIM block. The SYS_ETH reader is
	   A1x-only and returned UNDEFINED (-1) here — the 4294967295 r118 reported. */
	param->mdio_data_rate = eim_mdio_clock_rate_get();
	/* check if MDIO is active*/
	param->mdio_en = sys_eth_mdio_is_active();

	/* get mux_mode from the internal ONU context*/
	param->mux_mode = ctrl->lan_mux_mode;

	return ONU_STATUS_OK;
}

STATIC void lan_egress_port_enable(struct onu_control *ctrl, const uint32_t uni_port_id, bool ena)
{
	uint32_t epn;

	/*@ #FAITHFUL-490: oracle net-enable helper @0x433f4 (personally disasm-verified
	   @0x43400-0x43414: `$4 = 3 - port` feeds octrll_port_get) resolves the EPN of
	   the PHYSICAL octrll (Option-B logical-UNI -> 3-idx inversion, same as the
	   verified counter/status getters). Passing the logical id armed octrll0's
	   EPN 64 while the SGMII MAC drains octrll3/EPN 67 (live EPT dump: port 64
	   epe=1 sbid=NIL, port 67 epe=0 vs stock port 67 epe=1 sbid=0x43) -> TX
	   frames enqueued to qid 128 were never scheduled out (octrll txpcnt=0). */
	if (octrll_port_get(ONU_GPE_MAX_ETH_UNI - 1 - uni_port_id, &epn) != 0)
		return;

	/*@ #FAITHFUL-DEVIATION(tmu poll fail loud) (W721): void, like the octrll failure above; a timed-out
	   port enable does not go on to enable enqueue behind it. */
	if(ena) {
		if (tmu_egress_port_enable(epn, ena) != 0)
			return;
		gpe_enqueue_enable(ctrl, epn, ena);
	} else {
		gpe_enqueue_enable(ctrl, epn, ena);
		if (tmu_egress_port_enable(epn, ena) != 0)
			return;
	}
}

STATIC enum onu_errorcode phy_pwr_down_set(struct onu_control *ctrl,
					   const int8_t phy_addr,
					   const bool enable)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	/* read-modify-write*/
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
				MDIO_PHY_MODE_CONTROL_PWR_DOWN,
				enable ? MDIO_PHY_MODE_CONTROL_PWR_DOWN : 0,
				NULL);
	if (ret != 0) {
		ONU_DEBUG_ERR("MDIO(%d) mode control register modify failed!",
			      phy_addr);
		return ret;
	}

	return ret;
}

/** Returns Organizationally Unique Identifier (OUI) assigned to to the PHY */
STATIC enum onu_errorcode phy_oui_get(struct onu_control *ctrl,
				      const int8_t phy_addr,
				      uint32_t *oui)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t reg_phyid[2];
	uint32_t local_oui;
	uint16_t i;

	if (!oui || !ctrl)
		return ONU_STATUS_ERR;

	/* Get PHYID1, PHYID2 register*/
	for (i = 0; i < 2; i++) {
		ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_PHYID1 + i, 0, 0,
				      &reg_phyid[i]);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("MDIO(%d) PHYID%u register read failed!",
				      phy_addr, i);
			return ret;
		}
	}

	reg_phyid[1] &= MDIO_PHY_PHYID2_OUI;
	local_oui = onu_bit_rev((reg_phyid[0] << 16) | reg_phyid[1]);
	*oui = local_oui << 2;

	return ret;
}

STATIC enum onu_errorcode phy_is_lantiq(struct onu_control *ctrl,
					const int8_t phy_addr)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t oui = 0;

	ret = phy_oui_get(ctrl, phy_addr, &oui);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) PHY OUI get failed!", phy_addr);
		return ret;
	}

	/* non-Lantiq PHY */
	if (oui != MDIO_PHY_LTQ_OUI)
		ret = ONU_STATUS_ERR;

	return ret;
}

STATIC enum onu_errorcode phy_lpi_rxckst_enable(struct onu_control *ctrl,
						const int8_t phy_addr,
						const bool enable)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	if (phy_is_lantiq(ctrl, phy_addr) != ONU_STATUS_OK)
		/* skip non-Lantiq PHYs*/
		return ret;

	ret = lan_mmd_access(ctrl, phy_addr,
			     MMD_EEE_SEL, MMD_EEE_CTRL1,
			     MMD_EEE_CTRL1_RXCKST_EN,
			     enable ? MMD_EEE_CTRL1_RXCKST_EN : 0,
			     NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_CTRL1 set failed!", phy_addr);
		return ret;
	}

	return ret;
}

/*@ #FAITHFUL-PORT (#178, patch 999zx) — the LPI wrapper: FOUR divergences, one function.
   ORACLE: the name-stripped static @0x47c00 (llvm-objdump labels it `lan_loop_cfg_set+0x2fc`
   — the COMPANION TRAP; lan_loop_cfg_set ends well before it). Decoded instruction by
   instruction and personally re-verified against the .ko:

     47c00  sltiu $2,$4,0x4   ; 47c04 beqz -> 47c70: `jr $ra` + `addiu $2,$zero,-0x1`
     47c14  addiu $16,$zero,0x3
     47c18  subu  $16,$16,$4        <-- lane = 3 - port
     47c2c  jal   eim_mac_lpi_enable(lane, enable)
     47c38  jal   tmu_low_power_idle_cfg_get(lane, sp+0x10)     <-- READ-MODIFY-WRITE
     47c40  addiu $2,$zero,0x2
     47c44  movz  $2,$zero,$17      <-- movz moves when $17 == 0: enable ? 2 : 0
     47c50  jal   tmu_low_power_idle_cfg_set(lane, sp+0x10)
     47c54  sw    $2,0x10($sp)      <-- DELAY SLOT, UNCONDITIONAL: thx (struct offset 0)

   WHAT WAS WRONG HERE, all four measured against that:
     1. NO LANE INVERSION. We passed the LOGICAL uni index straight through, so LPI was
        programmed on the WRONG LANE (0<->3, 1<->2). ⭐ Our own tree already applies this
        exact Option-B inversion, with oracle citations, at `eim_duplex_mode_set(3 - port_num)`
        / `eim_speed_mode_set(3 - port_num)` / `iqm_iqueue_enable_set(3-port)` /
        `ictrll_pcnt_get(3 - idx)` — this call site simply never got it.
     2. NO RANGE CHECK. The oracle returns literal -1 (= ONU_STATUS_ERR) for port >= 4; we
        returned OK unconditionally. `eim_mac_lpi_enable` then masks with `andi 0x3` and
        silently programs a wrapped lane.
     3. THE TMU STRUCT WAS BUILT FROM SCRATCH, NOT READ-MODIFY-WRITTEN. The oracle calls
        tmu_low_power_idle_cfg_get FIRST and overwrites ONLY `thx`, PRESERVING tof/ton as the
        hardware has them. We overwrote all three with 4.5.0 constants, so enabling LPI also
        silently rewrote two timers stock never touches here.
     4. thx WAS 1, THE ORACLE USES 2 (`addiu $2,$zero,0x2` + `movz`).

   ⚠ `movz rd,rs,rt` moves WHEN rt IS ZERO — inverting it would flip the enable sense. The
   store at 47c54 is in a BRANCH DELAY SLOT and is therefore UNCONDITIONAL.
   ⚠ NOT a bug in ours: `struct tmu_low_pwr_idle_params` has exactly three fields and the old
   code set all three, so there was never an uninitialised-stack read here — checked, refuted. */
STATIC enum onu_errorcode lan_port_lpi_enable(struct onu_control *ctrl,
					      const uint8_t port_num,
					      const bool enable)
{
	struct tmu_low_pwr_idle_params lpi;
	uint8_t lane;

	if (port_num >= ONU_GPE_MAX_ETH_UNI)
		return ONU_STATUS_ERR;

	lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - port_num);

	eim_mac_lpi_enable(lane, enable);

	tmu_low_power_idle_cfg_get(lane, &lpi);
	lpi.thx = enable ? ONU_TMU_LPI_THX : 0;
	tmu_low_power_idle_cfg_set(lane, &lpi);

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 8: 7.5.1's fephy_hw_enable leaf anon@0x4347c (396 B),
   installed in P+0x14 by fephy_config_set (@0x47f70) and called by the shared en_fct lan_port_en with the per-port lock
   held. Re-read 2026-09-27: two 4-entry stack tables indexed by X = lan_xmii_idx[port] (stores @0x434a0-0x434fc, `sll
   $17,2' @0x43584) -- A (activate) = {0x100,0x200,0x100,0x200}, C (clken) = {0x100,0x100,0x1000000,0x2000000} -- and
   {1,2,4,8} indexed by 3 - port (`lw 0x10/0x30($18)'). port >= 4 -> the assert print (line 0x24b @0x43524), -5;
   X == -1 -> -6012 (`beq $17,-1' @0x4354c), no print. enable: print(1, "phyLAN(%u) fephy_hw_%s", port, "enable")
   @0x4357c, clken(1, C[X] | 1<<(3-p)) @0x435a4, activate(1, A[X] | 1<<(3-p)) @0x435b8 -- NO GPHY reboot. disable:
   print @0x435d8, clkdis(1, 1<<(3-p)) @0x435e4. X is 0..3 whenever this leaf is installed (fephy_config_set stores
   min(gmux, 3) together with it; every other X writer stores -1, 0 or 1). It replaces the 4.5.0 fephy_port_enable
   (port-indexed fused GMAC|GPHY masks, an extra sys_eth_gphy_reboot, GMAC0<<p clock-gated on disable). */
STATIC int fephy_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	static const uint32_t act_x[4] = { 0x100, 0x200, 0x100, 0x200 };		/*@ sp+0x18.. */
	static const uint32_t clk_x[4] = { 0x100, 0x100, 0x1000000, 0x2000000 };	/*@ sp+0x38.. */
	int8_t x;

	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {						/*@ @0x434ac */
		ONU_DEBUG_ASSERT751("fephy_hw_enable", 587, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	x = lan_xmii_idx[port];								/*@ `lb -0x22b' @0x4353c */
	if (x == -1)
		return LAN_STATUS_NOT_INITIALIZED;
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) fephy_hw_%s", port, "enable");
		sys_eth_hw_clk_enable(clk_x[x] | (1u << (3 - port)));
		sys_eth_hw_activate(act_x[x] | (1u << (3 - port)));
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) fephy_hw_%s", port, "disable");
	sys_eth_hw_clk_disable(1u << (3 - port));
	return 0;
}

/*@ #FAITHFUL-999zzzzv7 (W374 D4): fw_mode (oracle ctrl+0xFDE8) is a file-static defined with the 7.5.1 lan_cfg wire
   marshal below; declared here for fephy_config_set's gate (a tentative definition, same object). */
static uint32_t lan_wire751_fw_mode;

STATIC enum onu_errorcode fephy_config_set(struct onu_control *const ctrl,
					   const struct lan_port_cfg *in)
{
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	/*@ #FAITHFUL-PORT(W33 lan leaf port bound) — 999zzzzzzzzz886: 7.5.1's first test, in+0 `sltiu 0x4' @0x47e84. */
	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("fephy_config_set", 616, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ #FAITHFUL-999zzzzv7 (W374 D4): the oracle's first test after the uni bound -- `lw $6,-0x218($3)' (ctrl+0xFDE8, fw_mode)
	   @0x47ec8, `bne $6,$3(=1),0x48094' @0x47edc -> -0x1776. The FE-PHY firmware is the only one this
	   handler can drive. */
	if (lan_wire751_fw_mode != 1)
		return LAN_STATUS_NO_SUPPORT;

	if (in->mode != LAN_MODE_EPHY || in->speed_mode > LAN_MODE_SPEED_100)
		return LAN_STATUS_NO_SUPPORT;

	/*@ #FAITHFUL-999zzzzo3 writers 2-4 -- oracle fephy_config_set @0x47e64 stores through a
	   THREE-WAY branch whose combined effect is min(gmux_mode, 3):
	     47f14  bnez $3,0x47f24     gmux_mode == 0 ...
	     47f20  sb   $zero,-0x22b($5)                 ... store 0   (delay slot of `j 0x47f40')
	     47f24  beq  $3,$6(=1),0x47f34    gmux_mode == 1 ...
	     47f2c  bne  $3,$4(=2),0x47f3c    ... or == 2 ...
	     47f38  sb   $3,-0x22b($5)        ... store gmux_mode        (delay slot)
	     47f3c  sb   $7(=3),-0x22b($5)    otherwise store 3
	   ⚠ THE VALUE DOMAIN IS {0,1,2,3}, NOT {0,1}: W271 5.1's "boolean" reading is REFUTED
	   (it had only looked at the two booleanising writers).  gmux_mode >= 7 is already
	   rejected by lan_port_cfg_set, so the `> 3' arm covers 4,5,6. */
	lan_xmii_idx[in->index] = (in->gmux_mode > 3) ? 3 : (int8_t)in->gmux_mode;
	/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 13: P+0x14 = fephy_hw_enable (@0x47f70) and P+0x10 =
	   phy_pwr_down_set (@0x47fa4), both stored before the EIM calls (@0x47fac). */
	lan_hw_enable_fct[in->index] = fephy_hw_enable;
	lan_pwr_down_fct[in->index] = phy_pwr_down_set;

	/*@ #FAITHFUL-999zzzzv7 (W374 D5): no port disable here -- fephy_config_set @0x47e64 (0x250 B) calls only onu_debug_print,
	   eim_duplex/flow/speed/fcs and the LPI helper anon@0x47c00 (re_callees), no `jal 0x48720', no jalr.
	   The port is switched afterwards by lan_port_cfg_set's en_fct call, as for gphy. */
	/*@ #FAITHFUL-999zzzzv4 (W374 B.2): every EIM MAC-lane argument is the PHYSICAL lane 3 - uni, as in all
	   five oracle handlers -- fephy_config_set `subu $19,$7(=3),$2' @0x47ed0, `andi 0xff' in the
	   delay slot @0x47ee0, then duplex/flow/speed/fcs($19) @0x47fac/0x47fbc/0x47fcc/0x47fd8.
	   This body passed the logical index. in->index < 4 is enforced by lan_port_cfg_set, the
	   only caller, so lane is 0..3; each setter also bounds its own lane (< ONU_GPE_MAX_ETH_UNI). */
	/* set duplex mode*/
	eim_duplex_mode_set(lane, in->duplex_mode);
	/* set flow control*/
	eim_flow_ctrl_set(lane, in->flow_control_mode);
	/* set speed mode*/
	eim_speed_mode_set(lane, in->speed_mode);
	/* set fcs*/
	eim_fcs_enable(lane, true);

	/*@ V3 item 13: the shared en_fct (@0x4800c), the shared poll (@0x4803c), no link-change hook (`sw $zero' @0x48064),
	   then the LPI helper. */
	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = NULL;

	if (lan_port_lpi_enable(ctrl, in->index,
				in->lpi_enable) != ONU_STATUS_OK)
		return LAN_STATUS_ERR;

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 7: 7.5.1's gphy_hw_enable leaf anon@0x480b4 (276 B),
   P+0x14 via gphy_config_set (@0x47d54). Re-read 2026-09-27: port >= 4 -> the assert print (line 0x29f @0x480f8), -5;
   X == -1 -> -6012 (`beq $16,-1' @0x48120), no print. enable: print(1, "phyLAN(%u) gphy_hw_%s", port, "enable")
   @0x48150, sys_eth_gphy_reboot(X & 0xff) @0x48158 UNCONDITIONALLY, activate(1, 1<<(3-p)) @0x48168. disable: print
   @0x48188, deactivate(1, 0x100<<X) @0x48198, deactivate(1, 1<<(3-p)) @0x481a8. It replaces the 4.5.0 gphy_port_enable:
   the sys_eth_hw_is_activated gate on the reboot, the is_falcon_chip_a2x() gate and the GMAC0<<(p&1) masks are gone. */
STATIC int gphy_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	int8_t x;

	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {						/*@ @0x480bc */
		ONU_DEBUG_ASSERT751("gphy_hw_enable", 671, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	x = lan_xmii_idx[port];								/*@ `lb -0x22b' @0x48110 */
	if (x == -1)
		return LAN_STATUS_NOT_INITIALIZED;
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) gphy_hw_%s", port, "enable");
		sys_eth_gphy_reboot((uint8_t)x);
		sys_eth_hw_activate(1u << (3 - port));
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) gphy_hw_%s", port, "disable");
	sys_eth_hw_deactivate(SYS_ETH_ACT_GPHY0 << x);
	sys_eth_hw_deactivate(1u << (3 - port));
	return 0;
}

STATIC enum onu_errorcode gphy_config_set(struct onu_control *const ctrl,
					  const struct lan_port_cfg *in)
{
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	/*@ #FAITHFUL-PORT(W33 lan leaf port bound) — 999zzzzzzzzz886: 7.5.1's first test, in+0 `sltiu 0x4' @0x47c98. */
	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("gphy_config_set", 698, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->mode != LAN_MODE_GPHY || in->speed_mode == LAN_MODE_SPEED_200
				      || in->speed_mode == LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;

	/*@ #FAITHFUL-999zzzzo3 writer 1 -- oracle gphy_config_set @0x47c78:
	     47d14  lwr $3,0xf($16)     $3 = param->gmux_mode (wire +0x0C)
	     47d20  sltu $3,$zero,$3    booleanise
	     47d24  sb   $3,-0x22b($2)  $2 = ctrl+0x10000+pport
	   i.e. 0 for gmux GPHY0_GMII, 1 for anything else this handler serves.  It sits
	   before every eim_* call in the body, which is where it goes here. */
	lan_xmii_idx[in->index] = (in->gmux_mode != 0);
	/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 12: P+0x14 = gphy_hw_enable (@0x47d54), before the EIM
	   calls (@0x47d5c). No P+0x10 store and no en_fct call in this setup. */
	lan_hw_enable_fct[in->index] = gphy_hw_enable;

	/*@ #FAITHFUL-999zzzzv4 (W374 B.2): the EIM MAC lane is 3 - uni -- gphy_config_set `addiu $4,$zero,3' @0x47cdc,
	   `subu $19,$4,$2' @0x47ce4, `andi $19,$19,0xff' (delay slot) @0x47cf0, and $19 is the $4 of all four
	   calls (@0x47d5c/0x47d6c/0x47d7c/0x47d88). `in->index & 1' named the wrong MAC for every uni but 1
	   (0 -> 0 not 3, 2 -> 0 not 1, 3 -> 1 not 0).
	   #FAITHFUL-999zzzzv7 (W374 D6): the 4.5.0 sys_eth_gphy_data_rate_set(index & 1, speed) that followed is GONE. The
	   oracle has no such function; gphy_config_set's callee closure is these four setters plus the LPI
	   helper; and the module's ONLY writers of the SYS_ETH data-rate register are sys_eth_xmii_data_rate_set
	   and sys_eth_sgmii_data_rate_set (the two ltq_sysctl_drc_set references module-wide, both tail calls)
	   -- neither reached from the GPHY path (gphy_hw_enable @0x480b4: activate/deactivate/gphy_reboot). */
	/* set duplex mode*/
	eim_duplex_mode_set(lane, in->duplex_mode);
	/* set flow control*/
	eim_flow_ctrl_set(lane, in->flow_control_mode);
	/* set speed mode*/
	eim_speed_mode_set(lane, in->speed_mode);
	/* set fcs*/
	eim_fcs_enable(lane, true);

	/*@ V3 item 12: the shared en_fct (@0x47dbc), the shared poll (@0x47dec), no link-change hook (`sw $zero' @0x47e14),
	   then the LPI helper. */
	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = NULL;

	if (lan_port_lpi_enable(ctrl, in->index,
				in->lpi_enable) != ONU_STATUS_OK)
		return LAN_STATUS_ERR;

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 11: 7.5.1's rxmii/xmii link-change hook anon@0x447ec
   (100 B), P+0x20 via rxmii_config_set (@0x49460) and xmii_config_set (@0x49808). Its only caller is lan_phy_poll
   (`jalr' @0x4766c, inside the clkdis/clken bracket), which bounds the port first; the hook has no bound of its own.
   Re-read 2026-09-27: cfg.speed (`lw -0x1d0' = cfg+0x1c @0x44810) != 0 -> return 0 (@0x4481c); else
   sys_eth_xmii_data_rate_set(X & 1 (`lb -0x22b' @0x44820, `andi 1' @0x44834), st->speed (`lw 0x8($6)' @0x44824))
   @0x44830, rc discarded, return 0. It replaces the 4.5.0 rxmii_phy_status_update, whose other behaviours (status read
   on the logical lane, commit on a link-bit change only, a MAC reboot on every link-up) lan_phy_poll does not have. */
STATIC enum onu_errorcode xmii_link_change(struct onu_control *ctrl, const uint8_t port,
					   const struct lan_link_status *st)
{
	if (ctrl->lan_port_cfg[port].speed_mode != LAN_MODE_SPEED_AUTO)
		return ONU_STATUS_OK;
	(void)sys_eth_xmii_data_rate_set((uint8_t)(lan_xmii_idx[port] & 0x1), st->speed);
	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 9: 7.5.1's rxmii_hw_enable leaf anon@0x479a8 (312 B),
   P+0x14 via rxmii_config_set (@0x49294). Re-read 2026-09-27: port >= 4 -> the assert print (line 0x2ea @0x479ec), -5;
   X == -1 -> -6012 (`beq $16,-1' @0x47a18), no print. enable: print(1, "phyLAN(%u) rxmii_hw_%s", port, "enable")
   @0x47a40, activate(1, 0x800) @0x47a4c, activate(1, 1<<(3-p)) @0x47a60, eim_xmii_reset(X, 0) @0x47a6c,
   eim_xmii_enable(X, 1) @0x47a78. disable: print @0x47a98, activate(1, 0x800) @0x47aa4 (ACTIVATE, not deactivate --
   V3 §0.3), eim_xmii_enable(X, 0) @0x47ab0, clkdis(1, 1<<(3-p)) @0x47ac0. It replaces the 4.5.0 rxmii_port_enable
   (0x800 activated before the leaf, GMAC0<<p masks). */
STATIC int rxmii_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	int8_t x;

	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {						/*@ @0x479b0 */
		ONU_DEBUG_ASSERT751("rxmii_hw_enable", 746, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	x = lan_xmii_idx[port];								/*@ `lb -0x22b' @0x47a04 */
	if (x == -1)
		return LAN_STATUS_NOT_INITIALIZED;
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) rxmii_hw_%s", port, "enable");
		sys_eth_hw_activate(SYS_ETH_ACT_xMII);
		sys_eth_hw_activate(1u << (3 - port));
		eim_xmii_reset((uint8_t)x, false);
		eim_xmii_enable((uint8_t)x, true);
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) rxmii_hw_%s", port, "disable");
	sys_eth_hw_activate(SYS_ETH_ACT_xMII);
	eim_xmii_enable((uint8_t)x, false);
	sys_eth_hw_clk_disable(1u << (3 - port));
	return 0;
}

STATIC enum onu_errorcode rxmii_config_set(struct onu_control *const ctrl,
					   const struct lan_port_cfg *in)
{
	uint8_t xmii_idx;
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);
	bool phy_mode = false;
	enum eim_gmii_mode gmii_mode = EIM_GMII_MODE_GMII;
	enum eim_xmii_mode xmii_mode;
	enum eim_xmii_clk_rate xmii_clk_rate = EIM_XMII_CLK_RATE_125MHZ;

	/*@ #FAITHFUL-PORT(W33 lan leaf port bound) — 999zzzzzzzzz886: 7.5.1's first test, in+0 `sltiu 0x4' @0x49128. */
	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("rxmii_config_set", 795, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->speed_mode == LAN_MODE_SPEED_200 ||
	    in->speed_mode == LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;

	switch (in->mode) {
	case LAN_MODE_RMII_PHY:
		/*@ #FAITHFUL-999zzzzv7 (W374 D8): `beqz $2(speed),…' @0x49198 and `beqz duplex' @0x491a8, both -> -0x1776. */
		if (in->speed_mode == LAN_MODE_SPEED_AUTO ||
		    in->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO)
			return LAN_STATUS_NO_SUPPORT;
		phy_mode = true;
		/*@ #FAITHFUL-FIX(fallthrough marker) — INTENTIONAL, verified per-site; emits NO code. */
		fallthrough;
	case LAN_MODE_RMII_MAC:
		gmii_mode = EIM_GMII_MODE_MII;
		xmii_mode = in->mode == LAN_MODE_RMII_MAC ?
				      EIM_XMII_MODE_RMIIM : EIM_XMII_MODE_RMIIP;
		xmii_clk_rate = EIM_XMII_CLK_RATE_50MHZ;
		break;
	case LAN_MODE_RGMII_MAC:
		if (in->tx_clk_dly > EIM_RGMII_CLK_DELAY_MAX  ||
		    in->rx_clk_dly > EIM_RGMII_CLK_DELAY_MAX)
			return LAN_STATUS_NO_SUPPORT;

		xmii_mode = EIM_XMII_MODE_RGMII;
		/*@ #FAITHFUL-999zzzzv7 (W374 D7): RGMII programs GMII mode 0 -- every mode-5 arm reaches `move $23,$zero' @0x4923c,
		   and $23 is eim_gmii_mode_set's $5 (delay slot @0x492f0). The 4.5.0 GMII (2) was ours. */
		gmii_mode = EIM_GMII_MODE_AUTO;

		xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_10   ?
				EIM_XMII_CLK_RATE_2P5MHZ : xmii_clk_rate;
		xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_100  ?
				EIM_XMII_CLK_RATE_25MHZ  : xmii_clk_rate;
		xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_AUTO ?
				EIM_XMII_CLK_RATE_AUTO   : xmii_clk_rate;
		break;
	default:
		return LAN_STATUS_NO_SUPPORT;
	}

	/*@ #FAITHFUL-999zzzzo3 writer 6 -- oracle rxmii_config_set @0x490f8:
	     49250  lwr  $19,0xf($16)   $19 = param->gmux_mode
	     4925c  xori $19,$19,0x5
	     49260  sltu $19,$zero,$19  => (gmux_mode != 5), i.e. 0 for xMII0, 1 for xMII1
	     49264  sb   $19,-0x22b($2)
	   and it precedes the `jal 0x48720' port-disable @0x492d4 (lan_port_en below). */
	lan_xmii_idx[in->index] = (in->gmux_mode != 5);
	/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 14: P+0x14 = rxmii_hw_enable (@0x49294) and P+0x10 =
	   phy_pwr_down_set (@0x492c8), both before the disable call -- which therefore runs THIS type's leaf and power-down,
	   as 7.5.1's does. */
	lan_hw_enable_fct[in->index] = rxmii_hw_enable;
	lan_pwr_down_fct[in->index] = phy_pwr_down_set;
	/*@ #FAITHFUL-999zzzzv4 (W374 B.2): the xMII-side index of every eim_xmii_* call and of
	   sys_eth_xmii_data_rate_set is THIS value -- the oracle keeps it in $19 and passes it to
	   eim_xmii_mode_set @0x492f8, jitter_buf @0x49310, clk_dly @0x4939c, xmii_data_rate @0x493b4 and
	   clk_rate @0x493c0. Ours used `in->index & 1'. Just stored as 0/1, so it is bounded by construction
	   (the setters also mask with & 0x1). */
	xmii_idx = (uint8_t)lan_xmii_idx[in->index];

	/*@ #FAITHFUL-999zzzzv7 (W374 D8): ONE port disable, `jal 0x48720' with $6 = 0 (`move $6,$zero' @0x4929c) @0x492d4 --
	   the 4.5.0 enable-then-disable pair had an enable the oracle does not perform. */
	(void)lan_port_en(ctrl, in->index, false);

	/*@ #FAITHFUL-999zzzzv4: MAC lane 3 - uni -- `addiu $2,$zero,3' / `subu $18,$2,$18' / `andi 0xff' @0x492dc-0x492e4,
	   then gmii @0x492ec, flow @0x49338, fcs @0x49344, duplex @0x49354, speed @0x49364, all on $18. */
	eim_gmii_mode_set(lane, gmii_mode);
	eim_xmii_mode_set(xmii_idx, xmii_mode);

	if (!phy_mode) {
		eim_flow_ctrl_set(lane, in->flow_control_mode);
		eim_fcs_enable(lane, true);
		eim_duplex_mode_set(lane, in->duplex_mode);
		eim_speed_mode_set(lane, in->speed_mode);

		if (lan_port_lpi_enable(ctrl, in->index,
					in->lpi_enable) != ONU_STATUS_OK)
			return LAN_STATUS_ERR;
	}

	eim_xmii_jitter_buf_enable(xmii_idx, true, true);

	if (in->mode == LAN_MODE_RGMII_MAC)
		eim_xmii_clk_dly_set(xmii_idx, in->tx_clk_dly, in->rx_clk_dly);

	if (in->speed_mode != LAN_MODE_SPEED_AUTO)
		sys_eth_xmii_data_rate_set(xmii_idx, in->speed_mode);

	eim_xmii_clk_rate_set(xmii_idx, xmii_clk_rate);

	/*@ V3 item 14: the shared en_fct (@0x493f8), the shared poll (@0x4942c), the xMII link-change hook (@0x49460). */
	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = xmii_link_change;

	return ONU_STATUS_OK;
}

#if ONU_GPE_MAX_ETH_UNI >= 3
/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 10: 7.5.1's xmii_hw_enable leaf anon@0x47ae0 (288 B),
   P+0x14 via xmii_config_set (@0x49670). Re-read 2026-09-27: port >= 4 -> the assert print (line 0x379 @0x47b40), -5;
   NO X test (the leaf never reads lan_xmii_idx; xmii_config_set stores 0). enable: print(1, "phyLAN(%u) xmii_hw_%s",
   port, "enable") @0x47b68, activate(1, 0x800) @0x47b74, activate(1, {1,2,4,8}[3-p]) @0x47b94, eim_xmii_reset(0, 0)
   @0x47ba0, eim_xmii_enable(0, 1) @0x47bac. disable: print @0x47bcc, activate(1, 0x800) @0x47bd8, eim_xmii_enable(0, 0)
   @0x47be4. It replaces the 4.5.0 xmii_port_enable: 0x800 activated before the lock, GMAC0<<p, and an
   eim_gmii_mode_get + sys1_clko_enable(bitmap) block the leaf does not have (7.5.1 switches the CLKO driver ON in
   xmii_config_set and never off; the ctrl->lan_gmii_clko_status bitmap had no other reader or writer). */
STATIC int xmii_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {						/*@ @0x47b04 */
		ONU_DEBUG_ASSERT751("xmii_hw_enable", 889, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) xmii_hw_%s", port, "enable");
		sys_eth_hw_activate(SYS_ETH_ACT_xMII);
		sys_eth_hw_activate(1u << (3 - port));
		eim_xmii_reset(EIM_GMII_XMII_IDX, false);
		eim_xmii_enable(EIM_GMII_XMII_IDX, true);
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) xmii_hw_%s", port, "disable");
	sys_eth_hw_activate(SYS_ETH_ACT_xMII);
	eim_xmii_enable(EIM_GMII_XMII_IDX, false);
	return 0;
}

STATIC enum onu_errorcode xmii_config_set(struct onu_control *const ctrl,
					  const struct lan_port_cfg *in)
{
	bool phy_mode = false, turbo = false;
	enum eim_gmii_mode gmii_mode = EIM_GMII_MODE_MII;
	enum eim_xmii_clk_rate xmii_clk_rate = EIM_XMII_CLK_RATE_125MHZ;
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	/*@ #FAITHFUL-PORT(W33 lan leaf port bound) — 999zzzzzzzzz886: 7.5.1's first test, in+0 `sltiu 0x4' @0x494c0. */
	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("xmii_config_set", 917, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->speed_mode == LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;
	/*@ #FAITHFUL-999zzzzv4 (W374 B.2): the oracle's second test -- `beq $3,$4(=6),0x4980c' @0x49528 -> -0x1776. This
	   handler drives only xMII instance 0 (every eim_xmii_* call passes a literal 0), so a gmux 6 (xMII1)
	   request is refused. Unreachable while ours dispatched on lan_mux_mode; lan_port_cfg_set's per-call
	   selector (below) can now route gmux 6 + modes 8..13 here, exactly as the oracle's table does. */
	if (in->gmux_mode == GMAC_xMII1)
		return LAN_STATUS_NO_SUPPORT;
	/*@ #FAITHFUL-999zzzzv7 (W374 D9): the PHY-side modes 9/11/13 need speed and duplex set -- `and $6,$3,-3' / `beq $6,9'
	   @0x4953c/0x49540 or `mode == 13' @0x49548, then `beqz speed' @0x49550 / `beqz duplex' @0x49560,
	   all -> -0x1776. */
	if ((in->mode == LAN_MODE_GMII_PHY || in->mode == LAN_MODE_MII_PHY ||
	     in->mode == LAN_MODE_TMII_PHY) &&
	    (in->speed_mode == LAN_MODE_SPEED_AUTO ||
	     in->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO))
		return LAN_STATUS_NO_SUPPORT;

	switch (in->mode) {
	case LAN_MODE_GMII_PHY:
		phy_mode = true;
		if (in->speed_mode == LAN_MODE_SPEED_200)
			return LAN_STATUS_NO_SUPPORT;
		/*@ #FAITHFUL-FIX(fallthrough marker) — INTENTIONAL, verified per-site; emits NO code. */
		fallthrough;
	case LAN_MODE_GMII_MAC:
		gmii_mode = EIM_GMII_MODE_GMII;
		break;
	case LAN_MODE_MII_PHY:
		phy_mode = true;
		/*@ #FAITHFUL-FIX(fallthrough marker) — INTENTIONAL, verified per-site; emits NO code. */
		fallthrough;
	case LAN_MODE_MII_MAC:
		if (in->speed_mode == LAN_MODE_SPEED_200 ||
		    in->speed_mode == LAN_MODE_SPEED_1000)
			return LAN_STATUS_NO_SUPPORT;
		break;

	case LAN_MODE_TMII_PHY:
		phy_mode = true;
		/*@ #FAITHFUL-FIX(fallthrough marker) — INTENTIONAL, verified per-site; emits NO code. */
		fallthrough;
	case LAN_MODE_TMII_MAC:
		if (in->speed_mode != LAN_MODE_SPEED_200)
			return LAN_STATUS_NO_SUPPORT;
		xmii_clk_rate = EIM_XMII_CLK_RATE_50MHZ;
		turbo = true;
		break;
	case LAN_MODE_TBI_MAC:
	case LAN_MODE_TBI_PHY:
		/**
		\todo clarify how to handle these modes*/
	default:
		return LAN_STATUS_NO_SUPPORT;
	}

	xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_10   ?
				EIM_XMII_CLK_RATE_2P5MHZ : xmii_clk_rate;
	xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_100  ?
				EIM_XMII_CLK_RATE_25MHZ  : xmii_clk_rate;

	/*@ #FAITHFUL-999zzzzo3 writer 7 -- oracle xmii_config_set @0x49494 stores a CONSTANT 0
	   (`sb $zero,-0x22b($2)' @0x49614, on the single point where all arms converge),
	   even though this handler serves gmux 5 AND 6.  Stated as measured and deliberately
	   NOT explained away: it is why our EIM_GMII_XMII_IDX (= 0) uses in this body were
	   already right and are left alone.  It precedes the `jal 0x48720' @0x4967c. */
	lan_xmii_idx[in->index] = 0;

	/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 15: 7.5.1's order, re-read 2026-09-27 -- P+0x14 =
	   xmii_hw_enable (@0x49670), en_fct(p, 1) (`$6 = 1' @0x4963c, `jal 0x48720' @0x4967c), eim_gmii_mode_set (@0x49688),
	   eim_xmii_mode_set (@0x49694), en_fct(p, 0) (@0x496ac), and only then, for GMII (`bne $20,2' @0x496b8),
	   ltq_sysctl_clko_enable(1) (@0x496c0, `$4 = 1' in the delay slot). Ours ran enable+disable back to back BEFORE the two
	   mode sets and had no CLKO call. No P+0x10 store in this setup.
	   ⚠ The CLKO call: 7.5.1 imports ltq_sysctl_clko_enable from its 3.10 kernel, which the 6.12 kernel does not export;
	   this tree's counterpart is sys1_clko_enable(true) (set CLKOC_OEN, KAPI_IMPORT_TRIAGE row 7 "GONE-SHIMMED"). That the
	   shim equals the 3.10 body is INFERENCE -- the body is in the kernel, not in the oracle (V3 residual 3). */
	lan_hw_enable_fct[in->index] = xmii_hw_enable;
	(void)lan_port_en(ctrl, in->index, true);

	/*@ #FAITHFUL-999zzzzv4: MAC lane 3 - uni -- `addiu $18,$zero,3' @0x49500, `subu $18,$18,$2' @0x49504, `andi 0xff'
	   (delay slot) @0x49514; gmii @0x49688, flow @0x496fc ($4 set in the delay slot @0x496cc), fcs @0x49708,
	   duplex @0x49718, speed @0x49728. The xMII-side calls keep EIM_GMII_XMII_IDX (the oracle's literal 0). */
	eim_gmii_mode_set(lane, gmii_mode);
	eim_xmii_mode_set(EIM_GMII_XMII_IDX, phy_mode ?  EIM_XMII_MODE_MIIP :
							 EIM_XMII_MODE_MIIM);

	(void)lan_port_en(ctrl, in->index, false);
	if (gmii_mode == EIM_GMII_MODE_GMII)
		sys1_clko_enable(true);

	if (!phy_mode) {
		eim_flow_ctrl_set(lane, in->flow_control_mode);
		eim_fcs_enable(lane, true);
		eim_duplex_mode_set(lane, in->duplex_mode);
		eim_speed_mode_set(lane, in->speed_mode);

		if (lan_port_lpi_enable(ctrl, in->index,
					in->lpi_enable) != ONU_STATUS_OK)
			return LAN_STATUS_ERR;
	}

	eim_xmii_jitter_buf_enable(EIM_GMII_XMII_IDX, true, true);
	if (in->speed_mode != LAN_MODE_SPEED_AUTO)
		sys_eth_xmii_data_rate_set(EIM_GMII_XMII_IDX, in->speed_mode);
	eim_xmii_clk_rate_set(EIM_GMII_XMII_IDX, xmii_clk_rate);

	/*@ V3 item 15: the shared en_fct (@0x497a0), the shared poll (@0x497d4), the xMII link-change hook (@0x49808). */
	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = xmii_link_change;

	return ONU_STATUS_OK;
}
#endif

#if ONU_GPE_MAX_ETH_UNI >= 4
/*@ --- MA5671A / FALC ON-S host-lane support (absent in 4.5.0) ---------------
 * The SFP host SerDes lane (GLP regfile, phys 0x1D808C00) and TBI PCS (phys 0x1D808800).
 * #FAITHFUL-PORT(442), W454: 7.5.1 reaches both through its onu_probe-mapped pointers — `sgmii`
 * (eim_sgmii_init / eim_sgmii_tx_amplitude_get/_set, e.g. @0x52d40 lui/lw sgmii) and `sxgmii`
 * (eim_sgmii_init's TBI tail, carrier_ext, autoneg, rxaneg, tbisync) — so we do too. The values are
 * identical to the old KSEG1 literals (ioremap of a low-512MB uncached range returns CKSEG1ADDR), so no
 * register address, value or order changes; what changes is that the blocks are now CLAIMED.
 */
#define ONU_GLP_SERDES ((unsigned long)sgmii)
#define ONU_TBI_PCS    ((unsigned long)sxgmii)
#define glp_w32(v, o) reg_w32((v), (unsigned long *)(ONU_GLP_SERDES + (o)))
#define glp_r32(o)    reg_r32((unsigned long *)(ONU_GLP_SERDES + (o)))
#define tbi_w32(v, o) reg_w32((v), (unsigned long *)(ONU_TBI_PCS + (o)))
#define tbi_r32(o)    reg_r32((unsigned long *)(ONU_TBI_PCS + (o)))

/*@ ===== #FAITHFUL-PORT (task #68, patch 930): SGMII TX amplitude + SyncE squelch =====
   Oracle decode: port_scoping/SYNCE_CFG_SET_ORACLE_SPEC.md §3-§5. Prototypes and the per-function
   rationale are in drv_onu_ll_eim.h. These sit here, immediately after the glp_* macros, because
   the oracle's `sgmii` base IS our ONU_GLP_SERDES (the mapped `sgmii` pointer since #442). */

#define SGMII_TX_AMPL_REG	0x74		/* oracle: sgmii + 0x74 */
#define SGMII_TX_AMPL_MASK	0x00007FF0UL	/*@ oracle andi 0x7ff0 @0x52d5c */
#define SGMII_TX_AMPL_ON	0x00000700UL	/*@ oracle xori/ori 0x700 @0x52d60 / @0x52d10 */
#define SGMII_TX_AMPL_CLR	0xFFFF800FUL	/*@ oracle addiu $3,$zero,-0x7ff1 @0x52d00 */

uint32_t eim_sgmii_tx_amplitude_get(void)
{
	/*@ oracle @0x52d44 lw sgmii base; @0x52d50 onu_register_read(base + 0x74);
	   @0x52d5c andi 0x7ff0 ; @0x52d60 xori 0x700 ; @0x52d64 sltiu <1
	   => 1 iff the field equals 0x700, else 0. */
	return ((glp_r32(SGMII_TX_AMPL_REG) & SGMII_TX_AMPL_MASK) == SGMII_TX_AMPL_ON) ? 1 : 0;
}

void eim_sgmii_tx_amplitude_set(const uint8_t enable)
{
	uint32_t reg = glp_r32(SGMII_TX_AMPL_REG) & SGMII_TX_AMPL_CLR;

	/*@ oracle @0x52cec beqz splits the two paths; BOTH clear the field with 0xFFFF800F and only
	   the enable path ORs 0x700 back in (@0x52d10 ori vs @0x52d34 plain and). */
	if (enable)
		reg |= SGMII_TX_AMPL_ON;

	glp_w32(reg, SGMII_TX_AMPL_REG);
}

void lan_sgmii_intf_squelch_force(const uint8_t squelch)
{
	uint32_t cur = eim_sgmii_tx_amplitude_get();

	/*@ oracle @0x4a2fc: bne cur, (squelch & 0xff) -> return with NO register access.
	   So the postcondition is "amplitude != squelch"; when that already holds, do nothing. */
	if (cur != (uint32_t)(squelch & 0xff))
		return;

	/*@ oracle @0x4a304 beqz cur: 0 -> set(1) @0x4a31c, non-0 -> set(0) @0x4a310. Both tail jumps. */
	eim_sgmii_tx_amplitude_set(cur ? 0 : 1);
}

/*@ #FAITHFUL-999zzzzzzzzz7 (#475, W558 §INPUTS): the oracle's FOUR CONTROLLER-GLOBAL SGMII words — base ctrl+0x10000
   with NO 0x124 per-port multiply on any path (DATA): +0x32c the SerDes rate, +0x330 the sync-miss counter (u8), +0x331
   the aneg-try counter (u8; 6 = decoded), +0x334 the ACTIVE autoneg mode (seeded from cfg, rewritten by the swap).
   Ours kept the two counters per port (the SoC has one SerDes, so it was unobservable, but it is not the oracle's shape).
   ctrl+0x1xxxx -> file-static (PROCESS 17). The per-port "active" byte (P+0) is ctrl->lan_port_en_status[], shared
   with the other four workers — the old SGMII-only sgmii_active[] is gone. */
/*@ #FAITHFUL-540 (task #86/#91): the oracle's SGMII rate machinery, which our port had
   no equivalent of. CL37/1000BASE-X carries NO speed field, so the oracle never decodes
   a speed from the aneg word: the resolved speed handed to the link-up commit is ALWAYS
   the global rate cache at ctrl+0x1032C (single read @0x4705c -> stat[2] @0x47068).
   That cache is
     * SEEDED on a FRESH port activate with `speed_mode ? speed_mode : 4`
       (sub_42FA8 @0x42fd0-0x42fe8, reached only as sgmii_hw_enable's tail-call @0x47350,
        and skipped when the port-active flag B+0x00 is already set @0x473a0), and
     * HUNTED: after 9 consecutive TBI-sync misses the oracle TOGGLES it 4<->5
       ("SERDES: switch speed to 1000" @0x4312c / "...2500" @0x43148) and re-brings the
       lane up, every ~4.5 s until sync. THAT is how stock reaches whatever rate the far
       end needs — 1000 into a 1G-forced router cage, 2500 into the 2.5G bench converter
       — from the SAME configured speed_mode=5.
   Ours derived sts.speed from the configured `mode` (mode 15 != SGMII_FAST => 1000), so
   every link-up commit programmed 1G and the 2.5G bench lane went dead. The oracle's
   default is .bss 0 and data_rate_set(0) writes nothing, so a literal 4 can only come
   from the seed or the hunt, never from "no information". */
static enum lan_mode_speed sgmii_rate_sel = LAN_MODE_SPEED_AUTO;	/* G+0x32c */
static uint8_t sgmii_sync_miss;						/* G+0x330 */
static uint8_t sgmii_aneg_try;						/* G+0x331 */
static uint32_t sgmii_autoneg_cache;					/* G+0x334 */
/*@ #FAITHFUL-DEVIATION(host lane sync confirm) — DEVIATIONS §B B62, W1437 part SG: a loss of RECEIVE sync on a lane that
   is up is confirmed before the link is taken down, and a lane taken down is watched for its sync between polls.
   7.5.1 (anon@0x46e84 / @0x47174, ORA2 Q3) commits {0,0,4} at the FIRST reading with TBISTAT bit 3 clear: the egress
   port and the enqueue go off (anon@0x46d74 -> anon@0x433f4) and come back only at a later 500-ms poll, so every
   loss costs at least half a second of traffic to the router. A tester's 2.5G lane lost sync at 1.28 % of the polls,
   ~2,200 times a day, each one-poll long: ~18 minutes a day without traffic to his router. The bit is LIVE, not
   latched (bench spare, r687, 14 trials: a stretch of lost sync ended before the read leaves nothing), so a
   reading out of sync is a lane really out of sync at that instant — and our receive side losing sync says nothing
   about our transmit side. So:
     · a regular poll that finds an UP lane out of sync reads the bit again at once; if it is back, nothing happens;
     · else nothing is committed yet: the timer LOOKS again 4, 12, 28, 60 and 124 ms after the reading
       (sgmii_look_confirm_ms, one HZ-250 tick doubling); sync back at a look = nothing happens; still out at the
       fifth = 7.5.1's out-of-sync step runs THERE (the miss count, the commit that takes the link down);
     · once down, the timer looks every 20 ms for 10 s (then only the 500-ms poll, as 7.5.1): a SERDES look that
       finds sync takes the partner's page if it is there (the link comes back at once), counting nothing
       otherwise; an SGMII look runs the poll's in-sync step. The 9-miss rate hunt, the 5-try AN fallback and
       every autonegotiation step keep 7.5.1's order and its 500-ms grid: misses and tries are counted by the
       regular polls only.
   The poll runs in the timer kthread timer/onu-6 on CPU0 (gpon island) under lan_lock[port]; a look is a firing of
   the SAME timer slot between two regular polls (lan_poll_look_port / lan_poll_next_ms, called by onu_timer_exec),
   so nothing sleeps or spins in the poll and the regular grid keeps its 500 ms. Meanwhile /proc/driver/onu/host_lane
   shows link=up with in_sync=no and look=confirming (a loss being confirmed), then link=down look=down. */
#define SGMII_LOOK_CONFIRM_N	5
static const uint8_t sgmii_look_confirm_ms[SGMII_LOOK_CONFIRM_N] = { 4, 8, 16, 32, 64 };	/* looks at +4, 12, 28, 60, 124 ms */
#define SGMII_LOOK_DOWN_MS	20	/* the look's step while the link is down after a confirmed loss ... */
#define SGMII_LOOK_DOWN_N	500	/* ... for at most 10 s; then the regular poll alone */
enum { SGMII_LOOK_NONE, SGMII_LOOK_CONFIRM, SGMII_LOOK_DOWN };
static struct {
	unsigned long since;	/* jiffies of the reading that began the loss */
	unsigned long grid_due;	/* jiffies the next regular poll is due (set when a regular poll re-arms) */
	uint16_t step;		/* looks done in this phase */
	uint8_t phase;		/* SGMII_LOOK_* */
	uint8_t port;		/* the lane the phase belongs to */
	bool open;		/* a confirmed loss whose sync has not come back yet */
	bool next;		/* the timer's next firing is a look */
	bool regular;		/* the running firing is the regular poll */
	bool tick;		/* the running poll call is a look (set by the timer with the port's lock held) */
} sgmii_look;
/*@ #FAITHFUL-DEVIATION(host lane counters) — DEVIATIONS §B B56, W1338 (TASKS #784, W1309 §4.1): what the host lane's poll decided, since load.
   7.5.1 keeps none of it (its only trace is ONU_DEBUG_WRN prints, silent at the ERR default). MEMORY ONLY: plain
   stores beside the oracle's own steps; read by lan_host_lane_get for /proc/driver/onu/host_lane. Writers (the LAN
   poll timer, sgmii_bringup / sgmii_mode_swap from the port ioctls) and the reader run on the CPU0 island.
   #FAITHFUL-DEVIATION(host lane sync confirm) (B62) adds the looks, the losses by how long they lasted and the
   receive-error sum; #FAITHFUL-DEVIATION(host lane rx errors) (B63) is the counter they read. */
static struct {
	uint32_t polls;		/* SERDES + SGMII poll runs (past the port check), looks not included */
	uint32_t looks;		/* the timer's reads between polls (B62) */
	uint32_t sync_losses;	/* a reading (poll or look) out of sync right after one in sync */
	uint32_t loss_gone[SGMII_LOOK_CONFIRM_N + 1];	/* losses of an UP lane over by the immediate second read [0], by look k [k] */
	uint32_t loss_down[3];	/* losses confirmed (the link taken down), by how long sync stayed away: <= 1 s, <= 10 s, longer */
	uint32_t rx_code_errors;	/* RXERR summed by the regular polls: 8b/10b decoder errors (clears on read, saturates at 255) */
	uint32_t rx_code_errors_full;	/* regular polls whose RXERR read 255: the sum is then a lower bound */
	uint32_t rekicks;	/* the 9-miss re-bring-up (sgmii_bringup, not fresh) */
	uint32_t rate_switches;	/* of those, the ones that switched the rate 1000 <-> 2500 */
	uint32_t bringups;	/* fresh bring-ups: a port (re)configuration */
	uint32_t an_pages;	/* a partner's AN page read (rxaneg rc 0) by a poll */
	uint32_t an_fallbacks;	/* the 5-poll no-page fallback: AN off, a forced full-duplex link */
	uint32_t fallback_resumes;	/* B65: links given back at once on the session's fallback after a loss */
	uint32_t sgmii_swaps;	/* swaps between the SERDES and the SGMII poll (sgmii_mode_swap) */
	int8_t an;		/* ANEGCTL bit 2 as this driver last wrote it: -1 never since load, 0 off, 1 on */
	int8_t in_sync;		/* the last poll's TBISTAT sync bit: -1 no poll yet, 0 out of sync, 1 in sync */
	uint8_t by_fallback;	/* the SERDES poll's last decision: 0 a page, 1 the fallback */
} sgmii_lane = { .an = -1, .in_sync = -1 };
_Static_assert(LAN_HOST_LANE_GONE_N == SGMII_LOOK_CONFIRM_N + 1, "the view's loss classes are the second read + each confirm look");

/*@ #FAITHFUL-DEVIATION(host lane fallback resume) — DEVIATIONS §B B65, W1438 part LR (TASKS #859): after a loss, a lane whose
   partner has sent NO autonegotiation page in this link session and whose decision in it was the fallback gets that same
   decision back the moment its sync returns, instead of after 7.5.1's wait.
   7.5.1 (anon@0x46e84): the out-of-sync step clears the AN try count (@0x46f5c), so every return of sync runs tries 1..5 on
   the 500-ms polls (@0x46fd4, rxaneg @0x46ff4: no page = -1, NO commit) and only the poll after them commits the fallback
   (@0x47020-0x47058, page 0x4020): ~3 s with the router port down after the lane is back (bench spare, r687: sync back
   within 20 ms of the restore, the port down 2.95 s more). A partner that never sends a page gets the same forced link at the
   end of every such wait.
   The LINK SESSION is everything since the last sgmii_bringup call — a fresh bring-up (a port (re)configuration, the enable
   of a disabled port) or the 9-miss re-kick, rate-switching or not: sgmii_session_start clears it there. `paged` = any
   poll or look read a partner's page in it (every an_pages++ site); `fallback` = the SERDES poll took the try-5 fallback
   in it. The resume (sgmii_fallback_resume) needs both answers right AND the port committed down; it commits the fallback's
   own status (page 0x4020: the same speed, duplex and flow as the decision it repeats) and leaves 7.5.1's counting alone:
   a regular poll still makes its try (aneg_try t+1), the tries 1..5 still read the partner's page on the 500-ms polls, and
   the try-5 fallback still runs at 7.5.1's poll (a commit of the same status = nothing changes). So a page that arrives
   after the resume is taken at the next regular poll's try, as 7.5.1 takes it, and from then on `paged` holds the wait. */
static struct {
	bool paged;	/* a partner's AN page was read in this link session */
	bool fallback;	/* the SERDES poll took the try-5 fallback in this link session */
	/*@ #FAITHFUL-DEVIATION(host lane counters) — B56, W1438 part LR2: when the session's FIRST page was read, for the view
	   only (read by lan_host_lane_get and by nothing that decides). first_try: 0 none yet; 1..5 the SERDES try that read
	   it — or, when first_look, the try a B62 look pre-empted (tries made + 1: the look took the page within 20 ms of seeing
	   the sync, before that try's poll); 1 on the SGMII poll (which has no tries). */
	uint8_t first_try;
	bool first_look;
} sgmii_session;

static void sgmii_session_start(void)
{
	sgmii_session.paged = false;
	sgmii_session.fallback = false;
	sgmii_session.first_try = 0;					/*@ #FAITHFUL-DEVIATION(host lane counters) */
	sgmii_session.first_look = false;
}

static bool sgmii_fallback_resume(const struct onu_control *ctrl, const uint8_t port)
{
	return sgmii_session.fallback && !sgmii_session.paged && ctrl->lan_link_status[port].up != 1;
}

/*@ #FAITHFUL-DEVIATION(host lane sync confirm): a confirmed loss is over — its sync is back; classed by its length. */
static void sgmii_loss_close(void)
{
	const unsigned int ms = jiffies_to_msecs(jiffies - sgmii_look.since);

	sgmii_lane.loss_down[ms <= 1000 ? 0 : ms <= 10000 ? 1 : 2]++;
	sgmii_look.open = false;
}

/*@ #FAITHFUL-DEVIATION(host lane sync confirm) + (host lane counters): the SERDES / SGMII poll's sync reading (7.5.1: one
   eim_sgmii_tbisync_get, @0x46f1c / @0x471c8), counted, and whether the poll goes on. Returns true when the poll must
   return at once having committed nothing (a loss being confirmed, a look at a lane still dark, a look left over);
   false = the poll runs its 7.5.1 step with *sync (0 in sync, else out). Called on the CPU0 island under lan_lock[port]. */
static bool sgmii_lane_sync(struct onu_control *ctrl, const uint8_t port, int *sync)
{
	const bool look = sgmii_look.tick;
	const int s = eim_sgmii_tbisync_get();

	if (look) {
		sgmii_lane.looks++;
	} else {
		const uint32_t e = eim_sgmii_rxerr_get();	/* B63: its one reader */

		sgmii_lane.polls++;
		sgmii_lane.rx_code_errors += e;
		if (e >= RXERR_RXERRC_MASK)
			sgmii_lane.rx_code_errors_full++;
	}
	if (s != 0 && sgmii_lane.in_sync == 1)
		sgmii_lane.sync_losses++;
	sgmii_lane.in_sync = s == 0;
	if (s == 0 && sgmii_look.open)
		sgmii_loss_close();
	*sync = s;
	if (sgmii_look.phase == SGMII_LOOK_DOWN && ctrl->lan_link_status[port].up == 1)
		sgmii_look.phase = SGMII_LOOK_NONE;		/* the link is back: the looks end */

	switch (sgmii_look.phase) {
	case SGMII_LOOK_CONFIRM:				/* a loss of an up lane, not committed: any reading confirms */
		if (s == 0) {
			sgmii_lane.loss_gone[sgmii_look.step + 1]++;
			sgmii_look.phase = SGMII_LOOK_NONE;
			return false;				/* back: the in-sync step (nothing new on an up lane) */
		}
		if (++sgmii_look.step < SGMII_LOOK_CONFIRM_N)
			return true;
		sgmii_look.phase = SGMII_LOOK_DOWN;		/* confirmed: 7.5.1's out-of-sync step runs now */
		sgmii_look.step = 0;
		sgmii_look.open = true;
		return false;
	case SGMII_LOOK_DOWN:
		if (!look)
			return false;				/* a regular poll: 7.5.1's step, misses and tries counted */
		sgmii_look.step++;
		return s != 0;					/* dark: nothing; back: the in-sync step (a page if there) */
	default:
		if (look)
			return true;				/* a look left over from a phase that ended: nothing */
		if (s == 0 || ctrl->lan_link_status[port].up != 1)
			return false;				/* in sync, or nothing up to hold: 7.5.1's step */
		if (eim_sgmii_tbisync_get() == 0) {		/* gone by an immediate second read */
			sgmii_lane.loss_gone[0]++;
			sgmii_lane.in_sync = 1;
			*sync = 0;
			return false;
		}
		sgmii_look.phase = SGMII_LOOK_CONFIRM;
		sgmii_look.port = port;
		sgmii_look.step = 0;
		sgmii_look.since = jiffies;
		return true;
	}
}
/*@ #FAITHFUL-520: defined with the patch-500 wire shadows further down. */
int32_t lan_wire751_mdio_get(const uint8_t port);

/*@ #FAITHFUL-AUDIT A-invtx/invrx: the 7.5.1 `lanpcs` passes invtx/invrx (SerDes TX/RX
   polarity) which the 4.5.0 struct lacks; cli_lan_port_cfg_set used to (void)-drop them.
   Store them here (driver-internal, no ABI struct change) so sgmii_serdes_init can apply
   them exactly as oracle eim_sgmii_init does (a1->0x64 bit1, arg3->0xa4 bit2). */
static uint8_t sgmii_invtx[ONU_GPE_MAX_ETH_UNI];
static uint8_t sgmii_invrx[ONU_GPE_MAX_ETH_UNI];
static void sgmii_polarity_set(const uint8_t port, const uint8_t invtx, const uint8_t invrx)
{
	if (port < ONU_GPE_MAX_ETH_UNI) {
		sgmii_invtx[port] = invtx ? 1 : 0;
		sgmii_invrx[port] = invrx ? 1 : 0;
	}
}

STATIC void sgmii_serdes_init(struct onu_control *ctrl, const uint8_t port_num)
{
	/*@ #FAITHFUL-AUDIT 2026-07-18: verbatim READ-MODIFY-WRITE transplant of oracle
	   eim_sgmii_init@0x5260c (personally traced with relocations, llvm-objdump -d -r).
	   Replaces the hand-captured absolute-write snapshot. Key corrections vs the snapshot:
	   every GLP write is RMW (preserving the runtime/reset bits the snapshot clobbered);
	   the oracle NEVER writes 0x68/0x88/0x8c/0x90/0x94 (deleted phantom "2nd lane"); 0x64 =
	   rd&0xffffff95 (+bit1 iff invtx), NOT set-bit0; 0x84 = rd&~0x1, NOT absolute 0x20.
	   a0=(speed==2500)?2:1 ; a1=invtx ; arg3=invrx (oracle caller @0x431bc). The TBI-tail
	   0x3c/0x48/0x14 writes are on the sxgmii(TBI) base — oracle-correct, kept (the audit's
	   "misroute to TBI" finding was refuted by my reloc trace). */
	/*@ #FAITHFUL-AUDIT a0-source (CORRECTED AGAIN 2026-09-12, #386, oracle @0x43198-0x431b0,
	   personally disassembled):
	     43198: lw   $4, 0x32c($18)     ; the ONE cached per-device resolved speed
	     431a4: xori $4, $4, 0x5
	     431b0: movn $2, $3, $4         ; a0 = 2 when the cache reads 5 (2500), else 1
	   a0 comes from THE RATE CACHE (dev+0x1032c) — the same word the oracle hands to
	   sys_eth_sgmii_data_rate_set at @0x4317c (`lw $4,0x32c($2)` @0x43178). Our cache is
	   `sgmii_rate_sel`, so read THAT.
	   ⚠ THE COMMENT ABOVE THIS ONE USED TO SAY EXACTLY THIS AND THE CODE DID SOMETHING
	     ELSE: it named dev+0x1032c as the source and then resolved a0 from `mode`
	     (SLOW -> 1G, everything else -> 2.5G). `mode` cannot express 1G on a TBI lane, so
	     every TBI config (14/15) pinned the presets to 2.5G no matter what speed_mode
	     said — the #386 defect, measured on the bench 2026-09-12.
	   ⚠ The hazard the old text describes is REAL and this fix is what actually removes
	     it: DRC and presets now read ONE value, so they cannot disagree. Deriving a0 from
	     raw cfg speed_mode (an even older revision) is what broke the lane at
	     speed_mode=AUTO; the cache is never AUTO once seeded, so that trap is gone. */
	const int a0    = (sgmii_rate_sel == LAN_MODE_SPEED_2500) ? 2 : 1;
	const int invtx = sgmii_invtx[port_num];
	const int invrx = sgmii_invrx[port_num];
	const uint32_t v34 = (a0 == 2) ? 0xffff : 0x0;
	const uint32_t v38 = (a0 == 2) ? 0xdf   : 0x0;
	const uint32_t v3c = (a0 == 2) ? 0x32   : 0x42;
	const uint32_t v58 = (a0 == 2) ? 0x200  : 0x2200;
	const uint32_t v5c = (a0 == 2) ? 0x17b  : 0x2e;
	const uint32_t vac = (a0 == 2) ? 0x204  : 0x104;
	/*@ #FAITHFUL-AUDIT (re-audit): 0x50/0xa4/0x64 base values are ALSO a0-dependent in the
	   oracle — 2.5G(a0=2) values below are byte-identical to before (no bench change); the
	   1000M(a0=1) branch was silently dropped (verified vs eim_sgmii_init). */
	const uint32_t v50 = (a0 == 2) ? 0x800  : 0x0;
	const uint32_t va4 = (a0 == 2) ? 0xf02  : 0x8f02;
	const uint32_t v64 = (a0 == 2) ? 0x0    : 0x40;

	/* --- GLP SerDes regfile (base 0x1D808C00), RMW, oracle write order --- */
	glp_w32((glp_r32(0x34) & 0xffff0000) | v34, 0x34);
	glp_w32((glp_r32(0x38) & 0xffffff00) | v38, 0x38);	/* first */
	glp_w32((glp_r32(0x38) & 0xfffffcff) | 0x100, 0x38);	/* second */
	glp_w32((glp_r32(0x3c) & 0xffffff8d) | v3c, 0x3c);
	glp_w32((glp_r32(0x50) & 0xffffc7ff) | v50, 0x50);
	glp_w32( glp_r32(0x54) | 0x4000, 0x54);
	glp_w32((glp_r32(0x58) & 0xffffddff) | v58, 0x58);
	glp_w32(v5c, 0x5c);					/* absolute (oracle) */
	/*@ PMA STARTUP_CTRL 8-step ramp (absolute, oracle @0x527a8-0x5281c) */
	glp_w32(0x425, 0x2c); glp_w32(0x421, 0x2c); glp_w32(0x423, 0x2c); glp_w32(0x403, 0x2c);
	glp_w32(0x443, 0x2c); glp_w32(0x453, 0x2c); glp_w32(0x45b, 0x2c); glp_w32(0x65b, 0x2c);
	/* RX-lane 0xa4 pulse: (rd&0xffff00fd)|0xf02 -> udelay -> clear bit1 [-> +bit2 if invrx] */
	glp_w32((glp_r32(0xa4) & 0xffff00fd) | va4, 0xa4);
	onu_udelay(1);
	glp_w32(glp_r32(0xa4) & ~0x2, 0xa4);
	if (invrx)
		glp_w32(glp_r32(0xa4) | 0x4, 0xa4);
	glp_w32((glp_r32(0xac) & 0xfffffc88) | vac, 0xac);
	glp_w32((glp_r32(0xb0) & 0xffff0000) | 0x4, 0xb0);
	glp_w32((glp_r32(0x64) & 0xffffff95) | v64, 0x64);
	if (invtx)
		glp_w32(glp_r32(0x64) | 0x2, 0x64);
	glp_w32( glp_r32(0x84) & ~0x1, 0x84);
	glp_w32((glp_r32(0x6c) & 0xffff0000) | 0x1fff, 0x6c);
	glp_w32((glp_r32(0x70) & 0xffff00ff) | 0x800, 0x70);
	glp_w32((glp_r32(0x74) & 0xffff800f) | 0x700, 0x74);
	/*@ --- TBI PCS tail (base 0x1D808800), RMW per oracle 0x52a28-0x52a8c --- */
	tbi_w32((tbi_r32(0x3c) & 0xfffffff8) | 0x2, 0x3c);	/* rx elastic buffer */
	tbi_w32((tbi_r32(0x48) & 0xfffffff8) | 0x2, 0x48);	/* tx elastic buffer */
	tbi_w32((tbi_r32(0x14) & 0xfffffffc) | 0x2, 0x14);	/* ENTBI */
	/*@ #FAITHFUL-999zzzzzzzzz7 (#475, W550 D1/D3): eim_sgmii_init ENDS HERE (`move $2,$zero' @0x52ab8, 24 writes).
	   The carrier extension, advertisement, ANEGCTL and ANEG restart pulse that used to follow belong to the autoneg
	   DISPATCH (sgmii_bringup, oracle @0x431cc-0x4328c) and to the mode swap's tail (@0x433c8, the restart's ONLY
	   caller). Run here they fired on EVERY bring-up: a restart stock never sends and a hard-coded 0x1E0 advertisement
	   where 7.5.1 builds the word from the configured duplex and flow control. */
	/*@ #FAITHFUL-999zzzzs5 — THE RAW GMAC3 BLOCK THAT USED TO SIT HERE IS GONE. It did
	   `*(0xBD8000AC) |= 0x183` and `*(0xBD8000B4) |= 0xd` — two absolute-address writes that the
	   oracle's eim_sgmii_init @0x5260c (1208 B, 13 stores) does not make AT ALL, and `0x183`
	   occurs ZERO times as an immediate anywhere in mod_onu.ko 7.5.1. Every bit it set is now
	   accounted for, each by the function the oracle gives it to:
	     · GMII bus mode (0x3)  -> eim_gmii_mode_set @0x51b64, from sgmii_config_set. Forcing it
	       here was the #386 defect: it pinned the MAC to 2.5G on every SerDes init and the LAN
	       poll re-runs that init on every sync-miss re-kick.
	     · PADEN (0x100) and FCS (0x80) -> NOTHING NEEDS TO WRITE THEM. Measured on stock
	       2026-09-13: the three UNCONFIGURED lanes read 0x180 at +0x34, so both bits are the
	       register's RESET DEFAULT; only the configured lane differs, and only in the GMII field.
	       The OR was writing bits that were already set. (FCS is additionally set by
	       eim_fcs_enable from sgmii_config_set, so it is covered twice over.)
	     · jumbo (0x8 at +0x3c) -> eim_mac_jumbo_enable @0x523a4, which the oracle calls from
	       lan_port_cfg_set @0x44f98 and which this bundle ports. Stock's unconfigured lanes read
	       0x5 there and the configured one reads 0xd, so bit 3 is the only bit in play; the old
	       `| 0xd` also re-set 0x5, which was already the default.
	   ⛔ DO NOT REINTRODUCE A RAW WRITE HERE. It is invisible to every caller-set instrument we
	     have — `already_done`/`re_callees` list callers of the eim_* accessors, and a
	     `onu_register_write` to an absolute address appears in none of them. That is precisely
	     why this defect survived so long, and why it took a register poke on two firmwares to
	     find (LESSONS F.18). */
}

/*@* #FAITHFUL-PORT eim_sgmii_rxaneg_get — oracle @0x5254c, 192 B (W107 §1).
 *
 * ⭐ WHY THIS EXISTS: it was the single largest `reg_effect --diff --union` finding on mod_onu.
 * FOUR of the six registers 7.5.1 touches and our port touched NOWHERE were in this one function:
 * sxgmii `+0x08` / `+0x0c` reads, and the `+0x2c` read AND write. (`+0x24` we already read.)
 *
 * ⛔⛔ THE `+0x2c` WRITE IS A WRITE-1-TO-CLEAR ACKNOWLEDGE, and every part of how it is written
 * here is load-bearing. Write back EXACTLY the value just read, to the SAME address,
 * UNCONDITIONALLY, and BEFORE the zero test. It is a mask of the bits just read, not a constant.
 * Do NOT write 0, ~istat or 0xffffffff, and do NOT move it inside the `istat != 0` branch —
 * each of those either drops a latch stock keeps or clears one stock does not.
 * (W107 established W1C as the only semantics under which the instruction does anything: a plain
 * write-back of the value just read is otherwise a no-op. `a0` is set in the write's own delay
 * slot @0x52598 and the `beqz` is at @0x5259c, i.e. AFTER — that ordering is DATA.)
 *
 * ⚠ BOTH sources are masked to 8 bits. A prior spec claimed the `andi 0xffff` discards nothing;
 * W107 refuted that — the high source is truncated to 8 bits, so the word is
 * `((h & 0xFF) << 8) | (l & 0xFF)`, not `(h << 8) | l`.
 * ⚠ The output is the RAW link-partner base page. Do not decode it in here; the oracle does not.
 * ⚠ The debug print is oracle level 1, which is SILENT at our init level (ONU_DBG_ERR), matching
 *   stock — and it fires only when `istat != 0`. Its format string has no trailing newline.
 */
/*@* #FAITHFUL-PORT phy_led_c_set — oracle @0x42030, 332 B (W108 §6).
 *
 * Named `lan_phy_led_c_set` here to match this file's existing `lan_phy_*` convention (our
 * `lan_mmd_access` / `lan_phy_fw_ver_get` are the same renames of the oracle's `phy_mmd_access` /
 * `phy_fw_ver_get`, both already carrying RENAME verdicts in ko_audit's LEDGER).
 *
 * SEVEN parameters, in the oracle's positional order. Its caller passes
 * `(ctrl, phy_addr, in[1], in[2], in[3], in[4], in[5])` @0x44034, and the field names come from
 * that caller's OWN validation strings, i.e. `abi_string` grade rather than inference.
 *
 * ⛔ THREE GATES, AND ALL THREE RETURN 0 — NOT AN ERROR. A port that turns any of them into a
 * failure code changes an ioctl's answer:
 *   G1 `phy_addr == -1` (no PHY on this port) -> return 0, and make NO bus access at all.
 *   G2 `lan_phy_fw_ver_get` rc != 0           -> return THAT rc unchanged (`bnez $2,0x42160`,
 *                                                delay slot restores $ra; $2 is passed through).
 *   G3 firmware field `(fw_ver >> 8) & 0x7f < 3` -> return 0 and write NO LED register
 *                                                (`bnez $2,0x42078` @0x420b0).
 * ⚠ G3 is a FIRMWARE CAPABILITY GATE, not an error: an older PHY firmware simply has no LED
 *   configuration registers, so stock silently does nothing. Do not log, do not fail.
 *
 * The two writes both go to MMD devad 0x1F with `clr_mask = 0xFFFF` (a full replace, not an RMW)
 * and a NULL out-pointer (`sw $zero,0x18($sp)` @0x42134):
 *     reg 0x01E0 <- (nacs & 7) | ((slow_blink_freq & 3) << 4) | ((fast_blink_freq & 3) << 6)
 *     reg 0x01E1 <- (complex_blink & 7) | ((scan & 7) << 4)
 * ⚠ THE MASKS ARE NOT DECORATION even though the caller already range-checks every field: W108
 *   notes `phy_led_i_set` shares this exact code shape, and the masks are what make the two
 *   independent of their callers' validation. Keep them.
 * ⚠ 0x01E0 takes the two FREQUENCY fields and 0x01E1 the two STATE fields — the pairing is not
 *   the argument order, so do not "tidy" it into one expression per argument.
 * ⚠ A failing write returns its rc immediately (`bnez $2,0x4215c` @0x42144); success is 0.
 */
enum onu_errorcode lan_phy_led_c_set(struct onu_control *ctrl,
				    const int8_t phy_addr,
				    const uint32_t scan,
				    const uint32_t nacs,
				    const uint32_t complex_blink,
				    const uint32_t slow_blink_freq,
				    const uint32_t fast_blink_freq)
{
	enum onu_errorcode ret;
	struct gphy_fw_version fw_ver;
	uint16_t val;

	memset(&fw_ver, 0, sizeof(fw_ver));

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)		/* G1, oracle: return 0, no bus access */
		return ONU_STATUS_OK;

	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw_ver);
	if (ret != ONU_STATUS_OK)			/* G2, oracle passes the rc through */
		return ret;

	/*@ G3, capability gate -> silent 0. W108 gives the field as MDIO reg 0x1E bits [14:8]; on
	   BIG-ENDIAN MIPS that is exactly `struct gphy_fw_version.major` (release:1 occupies bit 15,
	   major:7 bits 14..8, minor:8 bits 7..0), so our already-decoded struct field IS the oracle's
	   shift-and-mask — and the two agreeing is independent corroboration of the bit range. */
	if (fw_ver.major < 3)
		return ONU_STATUS_OK;

	val = (uint16_t)((nacs & 7)
			 | ((slow_blink_freq & 3) << 4)
			 | ((fast_blink_freq & 3) << 6));
	ret = lan_mmd_access(ctrl, phy_addr, 0x1f, 0x01e0, 0xffff, val, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	val = (uint16_t)((complex_blink & 7) | ((scan & 7) << 4));
	return lan_mmd_access(ctrl, phy_addr, 0x1f, 0x01e1, 0xffff, val, NULL);
}

/*@* #FAITHFUL-PORT phy_led_i_set — oracle @0x4217c, 372 B (W108 §7).
 *
 * The INDIVIDUAL-LED sibling of lan_phy_led_c_set. Same shape, same MMD device, and it shares one
 * 16-byte `.rodata` template block with the c-variant covering regs 0x01E0..0x01E3 — which is why
 * W108 insists the masks below stay even though the caller already range-checks every field.
 *
 * ⛔⛔ THE ONE THING NOT TO UNIFY WITH THE C-VARIANT: `phy_addr == -1` returns **0** in
 * lan_phy_led_c_set and **-6006** here. Both were read from the same construct on both sides, so
 * the asymmetry is deliberate in 7.5.1. Folding the two functions together would change one of the
 * two answers, and this one is the userland-visible half.
 *
 * FOUR GATES, in oracle order:
 *   G1 `phy_addr == -1`                 -> -6006 (LAN_STATUS_NO_SUPPORT)
 *   G2 `lan_led_index >= 3`             -> -5    (the 7.5.1 range-error literal)
 *   G3 fw-version read fails            -> that rc, unchanged
 *   G4 firmware major < 3               -> 0, SILENTLY, writing no LED register (a CAPABILITY
 *                                          gate, not an error: an older PHY firmware has no LED
 *                                          configuration registers and stock just does nothing)
 * Then two MMD 0x1F writes, `clr_mask = 0xFFFF` (full replace), NULL out-pointer:
 *   reg 0x01E2 + 2*i  <-  ((on         & 0xF) << 4) | (fast_blink & 0xF)
 *   reg 0x01E3 + 2*i  <-  ((slow_blink & 0xF) << 4) | (pulse      & 0xF)
 * ⚠ THE FIELD PAIRING IS NOT THE ARGUMENT ORDER — `on` pairs with `fast_blink`, `slow_blink` with
 *   `pulse`. W111 confirmed it independently from the caller's register allocation (the two pairs
 *   are non-adjacent there too). Do not "tidy" it into one expression per argument.
 * ⚠ i ∈ [0,2] ⇒ 0x01E2/0x01E3, 0x01E4/0x01E5, 0x01E6/0x01E7.
 * ⚠ EACH CALL SLEEPS: lan_mmd_access -> the autopoll suspend/restore pair, which does
 *   IFXOS_MSecSleep(20) and then tail-calls IFXOS_MSecSleep(40), WITH ctrl->mdio_lock HELD
 *   (W111 §2.5). Two writes here ⇒ ~120 ms per ioctl. Faithful, but never call this from an
 *   atomic context.
 */
enum onu_errorcode lan_phy_led_i_set(struct onu_control *ctrl,
				     const int8_t phy_addr,
				     const uint32_t lan_led_index,
				     const uint32_t on,
				     const uint32_t slow_blink,
				     const uint32_t fast_blink,
				     const uint32_t pulse)
{
	enum onu_errorcode ret;
	struct gphy_fw_version fw_ver;
	uint16_t val;

	memset(&fw_ver, 0, sizeof(fw_ver));

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)		/* G1 — NOT 0, unlike the c-variant */
		return (enum onu_errorcode)LAN_STATUS_NO_SUPPORT;

	if (lan_led_index >= 3)				/* G2 */
		return ONU751_VALUE_RANGE_ERR;

	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw_ver);
	if (ret != ONU_STATUS_OK)			/* G3 — pass the rc through */
		return ret;

	if (fw_ver.major < 3)				/* G4 — silent capability gate */
		return ONU_STATUS_OK;

	val = (uint16_t)(((on & 0xf) << 4) | (fast_blink & 0xf));
	ret = lan_mmd_access(ctrl, phy_addr, 0x1f,
			     (uint16_t)(0x01e2 + 2 * lan_led_index), 0xffff, val, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	val = (uint16_t)(((slow_blink & 0xf) << 4) | (pulse & 0xf));
	return lan_mmd_access(ctrl, phy_addr, 0x1f,
			      (uint16_t)(0x01e3 + 2 * lan_led_index), 0xffff, val, NULL);
}

/*@* #FAITHFUL-PORT phy_eee_status_get — oracle @0x426b0, 352 B (W108 §7, CONFIRMED IN FULL by
 * W110 §11 from the caller's side — both routes agree on every displacement).
 *
 * THREE PURE READS, all on MMD device 3 (the oracle's own names come from its `.rodata`):
 *   reg 0x01 EEE_STAT1   -> five 1-bit fields
 *   reg 0x14 EEE_CAP     -> a RAW 16-bit value
 *   reg 0x16 EEE_WAKERR  -> a RAW 16-bit value
 * ⚠ Reads, not RMW: `clr_mask = 0` and `set = 0` is what makes lan_mmd_access a pure read.
 *
 * ⛔ THE FIVE BIT POSITIONS ARE 6, 8, 9, 10, 11 — NOT 6,7,8,9,10. There is a GAP at bit 7, and
 * the store ORDER in the oracle is scrambled (bit 11 is stored FIRST), so reading the stores in
 * address order without matching each `sb`'s source register to its `ext` produces a wrong map.
 * W108 matched by register; W110 then confirmed the same five bits independently from the
 * caller's readbacks. Each is a 1-bit `ext`, so every byte is 0 or 1 — a MASK would be wrong.
 *
 * ⚠ THE OUTPUT STRUCT HAS A HOLE AT +5 that nobody writes and nobody reads. It is kept so every
 * displacement and `sizeof` matches the oracle: u8 at +0..+4, hole at +5, u16 at +6 and +8.
 * Do NOT pack it — the oracle stores the two u16s with an aligned `sh`.
 * ⚠ NO NULL CHECK AND NO `phy_addr == -1` SPECIAL CASE — W108 bounded that absence over the whole
 *   352-byte span with a positive control. Do not add either.
 */
enum onu_errorcode lan_phy_eee_status_get(struct onu_control *ctrl,
					  const int8_t phy_addr,
					  struct lan_eee_status *out)
{
	enum onu_errorcode ret;
	uint16_t v = 0;

	ret = lan_mmd_access(ctrl, phy_addr, 3, 0x0001, 0, 0, &v);	/* EEE_STAT1 */
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_STAT1 get failed, %d!", phy_addr, ret);
		return ret;
	}
	out->phy_txclk   = (uint8_t)((v >> 6)  & 1);
	out->phy_rx_ind  = (uint8_t)((v >> 8)  & 1);
	out->phy_tx_ind  = (uint8_t)((v >> 9)  & 1);
	out->phy_rx_rcvd = (uint8_t)((v >> 10) & 1);
	out->phy_tx_rcvd = (uint8_t)((v >> 11) & 1);

	v = 0;
	ret = lan_mmd_access(ctrl, phy_addr, 3, 0x0014, 0, 0, &v);	/* EEE_CAP */
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_CAP get failed, %d!", phy_addr, ret);
		return ret;
	}
	out->eee_capability = v;			/* RAW 16 bits, no mask, no shift */

	v = 0;
	ret = lan_mmd_access(ctrl, phy_addr, 3, 0x0016, 0, 0, &v);	/* EEE_WAKERR */
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_WAKERR get failed, %d!", phy_addr, ret);
		return ret;
	}
	out->wake_err_cnt = v;				/* RAW 16 bits */
	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode eim_sgmii_rxaneg_get(uint16_t *out)
{
	uint32_t tbistat, istat, h, l;

	tbistat = tbi_r32(0x24);		/* [1] unconditional; used ONLY by the print */
	istat   = tbi_r32(0x2c);		/* [2] unconditional */
	tbi_w32(istat, 0x2c);			/* [3] W1C ack — see the block comment */

	if (istat == 0)
		return ONU_STATUS_ERR;		/* *out UNTOUCHED on this path (oracle -1) */

	/*@ #FAITHFUL-PORT(print level): eim_sgmii_rxaneg_get passes $a0 = 1 in the DELAY SLOT of
	   `jal onu_debug_print` @0x525b0 (`addiu $4,$zero,0x1` @0x525b4) — ONU_DBG_WRN, not MSG (W444). */
	ONU_DEBUG_WRN("tbi_pdi_istat %2X tbistat %02X", istat, tbistat);

	h = tbi_r32(0x08);			/* [4] rxanegh, only when istat != 0 */
	l = tbi_r32(0x0c);			/* [5] rxanegl */
	if (out)
		*out = (uint16_t)(((h & 0xFF) << 8) | (l & 0xFF));
	return ONU_STATUS_OK;
}

/*@ ==================================================================================================================
   #FAITHFUL-999zzzzzzzzz7 (#475, W558 — the 7.5.1 SGMII host lane, decoded to instruction level from the oracle
   2026-09-27; W550 D1-D4). Everything from here to sgmii_config_set is the oracle's anonymous LAN layer:
     sgmii_link_change  anon@0x46c50  P+0x20 fptr        sgmii_status_commit anon@0x46d74
     sgmii_bringup      anon@0x42fa8  fresh + re-kick     sgmii_mode_swap     anon@0x432b8
     sgmii_sgmii_poll   anon@0x47174  autoneg 1/2         sgmii_serdes_poll   anon@0x46e84  autoneg 3
     lan_phy_poll       anon@0x47408  autoneg 0 / PHY     sgmii_hw_enable     anon@0x472d0  P+0x14 fptr
     lan_port_en        anon@0x48720  the ONE shared en_fct of all five interface types (999zzzzzzzzz8894) + its tail
                                      lan_port_worker_tail
   It REPLACES sgmii_phy_status_update (one callback that ran the mode-3 path for every autoneg mode, reported link-up
   on TBI sync alone, pulsed an ANEG restart on every bring-up and advertised a hard-coded 0x1E0) and a 4.5.0
   SGMII port-enable that re-initialised the lane on EVERY enable, opened TMU egress before link-up and clock-gated
   0x400 on disable where 7.5.1 deactivates 1<<(3-port) and 0x400. Pinned by gate 2ip (gate_473.py) clauses L-P.
   ================================================================================================================== */

STATIC enum onu_errorcode sgmii_sgmii_poll(struct onu_control *ctrl, const uint8_t port);
STATIC enum onu_errorcode sgmii_serdes_poll(struct onu_control *ctrl, const uint8_t port);
STATIC enum onu_errorcode lan_phy_poll(struct onu_control *ctrl, const uint8_t port);

/*@ oracle anon@0x46c50 (292 B), W558 §5: program rate/duplex/speed for a link that came up. */
STATIC enum onu_errorcode sgmii_link_change(struct onu_control *ctrl, const uint8_t port,
					    const struct lan_link_status *st)
{
	uint32_t s;

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_port_update", 1023, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	/*@ the oracle passes (speed, duplex) into a format naming (link_status, phy_duplex) — @0x46cec, kept. */
	ONU_DEBUG_WRN("sgmii_port_update link_status=%d phy_duplex=%d", (int)st->speed, (int)st->duplex);
	s = (uint32_t)ctrl->lan_port_cfg[port].speed_mode;		/*@ cfg+0x1c @0x46cf4 */
	if (s >= 6 || !((1u << s) & 0x31))				/*@ only AUTO / 1000 / 2500 (@0x46cfc-0x46d0c) */
		return ONU_STATUS_OK;
	(void)sys_eth_sgmii_data_rate_set(st->speed);			/*@ @0x46d1c, rc ignored */
	if ((int8_t)lan_wire751_mdio_get(port) != -1)			/*@ `seb' of cfg+0x8's low byte @0x46d20 */
		return ONU_STATUS_OK;
	eim_duplex_mode_set((uint8_t)(3 - port), st->duplex);		/*@ @0x46d40 */
	eim_speed_mode_set((uint8_t)(3 - port), st->speed);		/*@ @0x46d4c */
	return ONU_STATUS_OK;
}

/*@ oracle anon@0x46d74 (272 B), W558 §4: commit a new status; ANY change takes egress down first, an "up" re-arms it. */
STATIC void sgmii_status_commit(struct onu_control *ctrl, const uint8_t port, const struct lan_link_status *st)
{
	if (memcmp(&ctrl->lan_link_status[port], st, sizeof(*st)) == 0)	/*@ @0x46dc0 */
		return;
	memcpy(&ctrl->lan_link_status[port], st, sizeof(*st));		/*@ @0x46de8-0x46dfc */
	lan_egress_port_enable(ctrl, port, false);			/*@ @0x46e08 */
	if (st->up != 1)						/*@ @0x46e18 */
		return;
	(void)sgmii_link_change(ctrl, port, st);			/*@ DIRECT jal @0x46e28, not via P+0x20 */
	sys_eth_hw_activate(1u << (3 - port));				/*@ ltq_sysctl_activate(1, link << (3-p)) @0x46e3c */
	lan_egress_port_enable(ctrl, port, true);			/*@ tail @0x46e64 */
}

/*@ the callback map both installers use (@0x43018-0x430d8 in the bring-up, @0x49000-0x490d4 in the setup):
   autoneg 0 -> the PHY/SFP callback · 1,2 -> SGMII · 3 -> SERDES · anything larger -> the PHY/SFP one (as 0). */
STATIC void sgmii_poll_install(struct onu_control *ctrl, const uint8_t port, const uint32_t m)
{
	if (m == SGMII_NO_ANEG)
		ctrl->lan_port_sts_fct[port] = lan_phy_poll;
	else if (m < SGMII_SERDES_ANEG)
		ctrl->lan_port_sts_fct[port] = sgmii_sgmii_poll;
	else if (m == SGMII_SERDES_ANEG)
		ctrl->lan_port_sts_fct[port] = sgmii_serdes_poll;
	else
		ctrl->lan_port_sts_fct[port] = lan_phy_poll;
}

/*@ oracle anon@0x42fa8 (784 B), W558 §11: the SerDes bring-up. `fresh' = from sgmii_hw_enable (seed + install), else
   the re-kick from sgmii_serdes_poll after 9 sync misses (the 4<->5 rate hunt, only at 2.5G, mode 15, active
   autoneg 3 — at 1G the re-kick does nothing). NO autoneg restart and NO autoneg enable here (W550 D1). */
STATIC int sgmii_bringup(struct onu_control *ctrl, const uint8_t port, const bool fresh)
{
	const struct lan_port_cfg *cfg = &ctrl->lan_port_cfg[port];
	const uint8_t eidx = (uint8_t)(3 - port);

	sgmii_session_start();							/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
	if (fresh) {
		sgmii_rate_sel = cfg->speed_mode ? cfg->speed_mode : LAN_MODE_SPEED_1000;	/*@ movn @0x42fe4 */
		sgmii_sync_miss = 0;						/*@ @0x42ff4 */
		sgmii_lane.bringups++;						/*@ #FAITHFUL-DEVIATION(host lane counters) */
		sgmii_look.phase = SGMII_LOOK_NONE;				/*@ #FAITHFUL-DEVIATION(host lane sync confirm): */
		sgmii_look.open = false;					/* a port (re)configuration starts over */
		sgmii_autoneg_cache = (uint32_t)cfg->autoneg_mode;		/*@ @0x42ff8 */
		if (lan_wire751_mdio_get(port) == ONU_LAN_MDIO_ADDR_NULL)	/*@ `bne $3,-1' @0x43008 (the whole word) */
			sgmii_poll_install(ctrl, port, sgmii_autoneg_cache);
	} else {
		if (cfg->speed_mode != LAN_MODE_SPEED_2500)			/*@ @0x430e4 */
			return 0;
		if (cfg->mode != LAN_MODE_TBI_PHY)				/*@ @0x430f8 */
			return 0;
		if (sgmii_autoneg_cache != SGMII_SERDES_ANEG)			/*@ @0x43110 */
			return 0;
		if (sgmii_rate_sel == LAN_MODE_SPEED_1000) {
			sgmii_rate_sel = LAN_MODE_SPEED_2500;			/*@ @0x43148 */
			ONU_DEBUG_WRN("SERDES: switch speed to 2500");
		} else if (sgmii_rate_sel == LAN_MODE_SPEED_2500) {
			sgmii_rate_sel = LAN_MODE_SPEED_1000;			/*@ @0x4312c */
			ONU_DEBUG_WRN("SERDES: switch speed to 1000");
		} else {
			return 0;
		}
		sgmii_lane.rate_switches++;					/*@ #FAITHFUL-DEVIATION(host lane counters) */
		sys_eth_hw_deactivate(SYS_ETH_DEACT_SGMII);			/*@ @0x4315c */
		sys_eth_hw_activate(SYS_ETH_ACT_SGMII);				/*@ @0x43168 */
	}
	(void)sys_eth_sgmii_data_rate_set(sgmii_rate_sel);			/*@ @0x4317c, rc ignored */
	sgmii_aneg_try = 0;							/*@ @0x4318c */
	sgmii_serdes_init(ctrl, port);						/*@ eim_sgmii_init @0x431bc (always 0) */
	eim_sgmii_rxerr_count_enable();						/*@ #FAITHFUL-DEVIATION(host lane rx errors) */

	switch (sgmii_autoneg_cache) {						/*@ dispatch on G+0x334 @0x431cc */
	case SGMII_MAC_ANEG:
	case SGMII_PHY_ANEG:
		eim_sgmii_autonegotiation_setup(sgmii_autoneg_cache);		/*@ @0x431f8 */
		sgmii_lane.an = 1;						/*@ #FAITHFUL-DEVIATION(host lane counters): ANEGCTL 0x35 */
		eim_flow_ctrl_set(eidx, cfg->flow_control_mode ? cfg->flow_control_mode
							       : LAN_FLOW_CONTROL_MODE_NONE);	/*@ `?: 4' @0x43214 */
		break;
	case SGMII_SERDES_ANEG:
		eim_flow_ctrl_set(eidx, cfg->flow_control_mode);		/*@ RAW, no default (@0x43224) */
		eim_serdes_autonegotiation_setup((uint32_t)cfg->duplex_mode,
						 (uint32_t)cfg->flow_control_mode);	/*@ @0x43238 */
		sgmii_lane.an = 1;						/*@ #FAITHFUL-DEVIATION(host lane counters): ANEGCTL 0x37 */
		break;
	default:								/*@ 0 and > 3 (the j @0x431f0) */
		if (cfg->mode == LAN_MODE_SGMII_SLOW || cfg->mode == LAN_MODE_SGMII_FAST)
			eim_sgmii_carrier_ext_set(0);				/*@ @0x43274 */
		else if (cfg->mode == LAN_MODE_TBI_MAC)
			eim_sgmii_carrier_ext_set(1);				/*@ @0x43284 */
		break;
	}
	return 0;
}

/*@ oracle anon@0x432b8 (316 B), W558 §7 (= W237 §6.1): the TBI_AUTODETECT swap, a no-op unless the port's mode is 15. */
STATIC void sgmii_mode_swap(struct onu_control *ctrl, const uint8_t port, const uint32_t mode)
{
	const struct lan_port_cfg *cfg = &ctrl->lan_port_cfg[port];

	if (cfg->mode != LAN_MODE_TBI_PHY)					/*@ @0x43308 */
		return;
	eim_flow_ctrl_set((uint8_t)(3 - cfg->index), cfg->flow_control_mode ? cfg->flow_control_mode
									   : LAN_FLOW_CONTROL_MODE_NONE);	/*@ @0x43334 */
	sgmii_aneg_try = 0;							/*@ @0x4334c, always */
	if (mode == SGMII_MAC_ANEG) {
		ctrl->lan_port_sts_fct[port] = sgmii_sgmii_poll;		/*@ @0x43370 */
		eim_sgmii_autonegotiation_setup(SGMII_MAC_ANEG);		/*@ @0x43374 */
		sgmii_lane.an = 1;						/*@ #FAITHFUL-DEVIATION(host lane counters) */
		sgmii_lane.sgmii_swaps++;
		sgmii_autoneg_cache = SGMII_MAC_ANEG;				/*@ @0x43380 */
	} else if (mode == SGMII_SERDES_ANEG) {
		ctrl->lan_port_sts_fct[port] = sgmii_serdes_poll;		/*@ @0x43390 */
		eim_serdes_autonegotiation_setup((uint32_t)cfg->duplex_mode,
						 (uint32_t)cfg->flow_control_mode);	/*@ @0x433a0 */
		sgmii_lane.an = 1;						/*@ #FAITHFUL-DEVIATION(host lane counters) */
		sgmii_lane.sgmii_swaps++;
		sgmii_autoneg_cache = SGMII_SERDES_ANEG;			/*@ @0x433a8 */
	} else {
		return;								/* no restart */
	}
	eim_sgmii_autoneg_restart();						/*@ tail @0x433c8 — its ONLY caller (D1) */
}

/*@ oracle anon@0x47174 (348 B), W558 §8: the SGMII (autoneg 1/2) poll. Link from the partner page; bit 15 is never
   tested; page 0x4001 or bit 0 clear swaps back to SERDES. No counters, no restart here. */
STATIC enum onu_errorcode sgmii_sgmii_poll(struct onu_control *ctrl, const uint8_t port)
{
	struct lan_link_status st = { 0, (enum lan_mode_duplex)3, (enum lan_mode_speed)6 };	/*@ @0x47198-0x471a4 */
	uint16_t page = 0;
	int sync;								/*@ #FAITHFUL-DEVIATION(host lane counters) */

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_status_update_with_aneg", 1091, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	/*@ the reading (@0x471c8), counted; #FAITHFUL-DEVIATION(host lane sync confirm): an up lane's loss is confirmed first */
	if (sgmii_lane_sync(ctrl, port, &sync))
		return ONU_STATUS_OK;						/* nothing committed */
	if (sync == 0) {							/*@ synced (@0x471d8) */
		if (eim_sgmii_rxaneg_get(&page) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;					/*@ -1, NO commit (@0x4729c) */
		sgmii_lane.an_pages++;						/*@ #FAITHFUL-DEVIATION(host lane counters) */
		if (!sgmii_session.paged)					/*@ #FAITHFUL-DEVIATION(host lane counters) */
			sgmii_session.first_try = 1;				/* the SGMII poll: no tries */
		sgmii_session.paged = true;					/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
		ONU_DEBUG_WRN("SGMII: rxaneg %04X", page);			/*@ @0x47200 */
		if (page == 0x4001 || !(page & 1)) {
			sgmii_mode_swap(ctrl, port, SGMII_SERDES_ANEG);		/*@ @0x47220 */
		} else {
			st.up = 1;						/*@ @0x47240 */
			switch ((page >> 10) & 3) {				/*@ `ext 10,2' @0x47234 */
			case 0: st.speed = LAN_MODE_SPEED_10; break;
			case 1: st.speed = LAN_MODE_SPEED_100; break;
			case 2: st.speed = LAN_MODE_SPEED_1000; break;
			default: st.up = 0; st.speed = (enum lan_mode_speed)6; goto commit;
			}
			st.duplex = (page & 0x1000) ? LAN_PHY_MODE_DUPLEX_FULL : LAN_PHY_MODE_DUPLEX_HALF;
		}
	}
commit:
	sgmii_status_commit(ctrl, port, &st);					/*@ @0x47288 */
	return ONU_STATUS_OK;
}

/*@ oracle anon@0x46e84 (752 B), W558 §9: the SERDES / 1000BASE-X (autoneg 3) poll. Counters are controller-global.
   ⛔ Three oracle behaviours a reader will want to "fix", all DATA (W558 §9 a-c): a page with neither 0x20 nor 0x40
   commits link=1 duplex=0 and returns -1; a duplex mismatch commits link=1 with the PARTNER's duplex, skips flow
   control and returns -1; the aneg-try >= 6 and the rxaneg-failure paths return -1 WITHOUT a commit. */
STATIC enum onu_errorcode sgmii_serdes_poll(struct onu_control *ctrl, const uint8_t port)
{
	struct lan_link_status st = { 0, (enum lan_mode_duplex)0, LAN_MODE_SPEED_1000 };	/*@ @0x46eb4-0x46ec0 */
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t cfg_flow, cfg_duplex, fl, ps1, ps2;
	uint16_t page = 0;
	uint8_t t;
	int sync;								/*@ #FAITHFUL-DEVIATION(host lane counters) */
	bool resume = false;							/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_status_update_serdes_aneg", 1182, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	cfg_flow = (uint32_t)ctrl->lan_port_cfg[port].flow_control_mode;	/*@ cfg+0x18 @0x46f18 */
	cfg_duplex = (uint32_t)ctrl->lan_port_cfg[port].duplex_mode;		/*@ cfg+0x14 @0x46f20 */

	/*@ the reading (@0x46f1c), counted; #FAITHFUL-DEVIATION(host lane sync confirm): an up lane's loss is confirmed first */
	if (sgmii_lane_sync(ctrl, port, &sync))
		return ONU_STATUS_OK;						/* nothing committed */
	if (sync != 0) {							/* NOT synced */
		uint8_t n;

		ONU_DEBUG_WRN("SERDES: sync timeout %d", sgmii_sync_miss);	/* the value BEFORE the increment */
		n = (uint8_t)(sgmii_sync_miss + 1);
		sgmii_sync_miss = n;
		if (sgmii_aneg_try != 0) {
			sgmii_aneg_try = 0;					/*@ @0x46f5c */
			if (n == 0) {						/* unreachable on this code — kept */ /*@ W558 §9 */
				eim_sgmii_autoneg_enable(1);			/*@ @0x46f60 */
				sgmii_lane.an = 1;				/*@ #FAITHFUL-DEVIATION(host lane counters) */
				n = sgmii_sync_miss;
			}
		}
		if (n >= 9) {							/*@ @0x46f6c */
			sgmii_lane.rekicks++;					/*@ #FAITHFUL-DEVIATION(host lane counters) */
			(void)sgmii_bringup(ctrl, port, false);			/*@ @0x46fa4 */
			sgmii_sync_miss = 0;					/*@ @0x46fa8 */
		}
		goto commit;							/* st = {0,0,4} */
	}

	t = sgmii_aneg_try;
	/*@ #FAITHFUL-DEVIATION(host lane sync confirm): a LOOK that finds the lane back takes the partner's page if it is there
	   (the try 7.5.1 would make at its next poll, so the link comes back now) and else counts and commits nothing: the
	   miss count, the tries and the try-5 fallback stay on the regular polls, at 7.5.1's times.
	   #FAITHFUL-DEVIATION(host lane fallback resume) (B65): ... unless this link session's decision was the fallback and
	   no page came in it — then the fallback's status is committed now (`resume`), the counts untouched. */
	if (sgmii_look.tick && (t >= 5 || eim_sgmii_rxaneg_get(&page) != ONU_STATUS_OK)) {
		if (!sgmii_fallback_resume(ctrl, port))
			return ONU_STATUS_ERR;					/* NO commit, as 7.5.1's -1 paths */
		resume = true;
	}
	sgmii_sync_miss = 0;							/*@ @0x46fc0 */
	if (resume) {
		/* B65, a look: the session's decision, below (a look counts no try) */
	} else if (sgmii_look.tick) {
		sgmii_lane.an_pages++;						/*@ #FAITHFUL-DEVIATION(host lane counters) */
		if (!sgmii_session.paged) {					/*@ #FAITHFUL-DEVIATION(host lane counters): */
			sgmii_session.first_try = (uint8_t)(t + 1);		/* the try this look pre-empted */
			sgmii_session.first_look = true;
		}
		sgmii_session.paged = true;					/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
		sgmii_lane.by_fallback = 0;
		ONU_DEBUG_WRN("SERDES: rxaneg %04X", page);
	} else if (t < 5) {
		sgmii_aneg_try = (uint8_t)(t + 1);				/*@ @0x46fd4 */
		ONU_DEBUG_WRN("SERDES: \taneg timeout %d", t + 1);		/*@ @0x46fd8 */
		if (eim_sgmii_rxaneg_get(&page) != ONU_STATUS_OK) {
			if (!sgmii_fallback_resume(ctrl, port))		/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
				return ONU_STATUS_ERR;				/*@ -1, NO commit (@0x46ff4) */
			resume = true;						/* the try is counted all the same */
		} else {
			sgmii_lane.an_pages++;					/*@ #FAITHFUL-DEVIATION(host lane counters) */
			if (!sgmii_session.paged)				/*@ #FAITHFUL-DEVIATION(host lane counters): */
				sgmii_session.first_try = (uint8_t)(t + 1);	/* the try that read it, 1..5 */
			sgmii_session.paged = true;				/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
			sgmii_lane.by_fallback = 0;
			ONU_DEBUG_WRN("SERDES: rxaneg %04X", page);		/*@ @0x47000 */
		}
	} else if (t == 5) {
		eim_sgmii_autoneg_enable(0);					/*@ @0x47024 */
		sgmii_lane.an = 0;						/*@ #FAITHFUL-DEVIATION(host lane counters) */
		sgmii_lane.an_fallbacks++;
		sgmii_lane.by_fallback = 1;
		sgmii_session.fallback = true;					/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
		page = 0x4020;							/*@ @0x47020 */
		ONU_DEBUG_WRN("SERDES: fallback rxaneg %04X", page);		/*@ @0x47038 */
	} else {
		return ONU_STATUS_ERR;						/*@ t >= 6: -1, NO commit (@0x47018) */
	}

	if (resume) {								/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
		sgmii_lane.fallback_resumes++;
		page = 0x4020;							/*@ the fallback's page, as @0x47020 */
	} else {
		sgmii_aneg_try = 6;						/*@ @0x47058, always */
	}
	if (page & 1) {
		sgmii_mode_swap(ctrl, port, SGMII_MAC_ANEG);			/*@ @0x4710c */
		goto commit;							/* st = {0,0,4}, ret 0 */
	}
	st.speed = sgmii_rate_sel;						/*@ the rate cache @0x4705c/0x47068 */
	st.up = 1;								/*@ @0x47078 */
	ps1 = (page >> 7) & 1;
	ps2 = (page >> 8) & 1;
	fl = cfg_flow;
	if (cfg_flow == 2)
		fl = (ps1 && ps2) ? 2 : 4;					/*@ @0x470bc-0x470cc */
	else if (cfg_flow < 2)
		fl = ps1 ? 3 : (ps2 ? 1 : 4);					/*@ @0x4709c-0x470ac */
	else if (cfg_flow == 3)
		fl = ps1 ? 3 : 4;						/*@ @0x470b0-0x470b8 */
	if (!(page & 0x60)) {							/*@ @0x470d0 */
		ret = ONU_STATUS_ERR;
		goto commit;
	}
	st.duplex = (page & 0x20) ? LAN_PHY_MODE_DUPLEX_FULL : LAN_PHY_MODE_DUPLEX_HALF;
	if (cfg_duplex != 0 && (uint32_t)st.duplex != cfg_duplex) {		/*@ @0x470f4 */
		ret = ONU_STATUS_ERR;
		goto commit;
	}
	eim_flow_ctrl_set((uint8_t)(3 - port), fl);				/*@ @0x4713c */
	ret = ONU_STATUS_OK;
commit:
	sgmii_status_commit(ctrl, port, &st);					/*@ @0x47120 */
	return ret;
}

/*@ #FAITHFUL-DEVIATION(host lane counters) — DEVIATIONS §B B56, W1338: the host lane's state and counters for /proc/driver/onu/host_lane. The lane is
   the lowest port polled by the SERDES or SGMII callback, else the lowest port with no MDIO PHY on the fixed (autoneg 0)
   callback. Memory only (the callbacks, the rate cache, the AN try count, sgmii_lane); called on the CPU0 island. */
void lan_host_lane_get(const struct onu_control *ctrl, struct lan_host_lane *out)
{
	uint8_t p;

	memset(out, 0, sizeof(*out));
	out->port = -1;
	for (p = 0; p < ONU_GPE_MAX_ETH_UNI && out->port < 0; p++) {
		if (ctrl->lan_port_sts_fct[p] == sgmii_serdes_poll)
			out->poll = LAN_HOST_LANE_SERDES;
		else if (ctrl->lan_port_sts_fct[p] == sgmii_sgmii_poll)
			out->poll = LAN_HOST_LANE_SGMII;
		else
			continue;
		out->port = (int8_t)p;
	}
	for (p = 0; p < ONU_GPE_MAX_ETH_UNI && out->port < 0; p++)
		if (ctrl->lan_port_sts_fct[p] == lan_phy_poll && lan_wire751_mdio_get(p) == ONU_LAN_MDIO_ADDR_NULL) {
			out->poll = LAN_HOST_LANE_FIXED;
			out->port = (int8_t)p;
		}
	out->speed = (uint8_t)sgmii_rate_sel;
	out->an = sgmii_lane.an;
	out->in_sync = sgmii_lane.in_sync;
	out->decision = out->poll != LAN_HOST_LANE_SERDES ? LAN_HOST_LANE_DEC_NONE
		      : sgmii_aneg_try < 6 ? LAN_HOST_LANE_DEC_PENDING
		      : sgmii_lane.by_fallback ? LAN_HOST_LANE_DEC_FALLBACK : LAN_HOST_LANE_DEC_PAGE;
	out->polls = sgmii_lane.polls;
	out->sync_losses = sgmii_lane.sync_losses;
	out->rekicks = sgmii_lane.rekicks;
	out->rate_switches = sgmii_lane.rate_switches;
	out->bringups = sgmii_lane.bringups;
	out->an_pages = sgmii_lane.an_pages;
	out->an_fallbacks = sgmii_lane.an_fallbacks;
	out->sgmii_swaps = sgmii_lane.sgmii_swaps;
	out->fallback_resumes = sgmii_lane.fallback_resumes;		/*@ #FAITHFUL-DEVIATION(host lane fallback resume) */
	out->an_first_try = sgmii_session.first_try;			/*@ #FAITHFUL-DEVIATION(host lane counters) (LR2) */
	out->an_first_look = sgmii_session.first_look;
	/*@ #FAITHFUL-DEVIATION(host lane sync confirm) (B62) + (host lane rx errors) (B63) */
	out->link = out->port < 0 ? -1 : ctrl->lan_link_status[out->port].up == 1;
	out->look = sgmii_look.phase;
	out->looks = sgmii_lane.looks;
	for (p = 0; p < LAN_HOST_LANE_GONE_N; p++) {
		out->loss_gone[p] = sgmii_lane.loss_gone[p];
		out->loss_gone_ms[p] = p ? (uint16_t)(out->loss_gone_ms[p - 1] + sgmii_look_confirm_ms[p - 1]) : 0;
	}
	for (p = 0; p < 3; p++)
		out->loss_down[p] = sgmii_lane.loss_down[p];
	out->loss_down_open = sgmii_look.open;
	out->rx_code_errors = sgmii_lane.rx_code_errors;
	out->rx_code_errors_full = sgmii_lane.rx_code_errors_full;
}

/*@ #FAITHFUL-DEVIATION(host lane sync confirm) — DEVIATIONS §B B62: the LAN poll timer's three questions (onu_timer_exec,
   drv_onu_common.c). Timer kthread timer/onu-6, CPU0 island.
   lan_poll_look_port: what this firing is — a LOOK at that port (>= 0), the regular poll of every port
   (LAN_POLL_REGULAR), or nothing (LAN_POLL_NONE: a look armed for a phase that has since ended, or for a port no longer
   enabled on the SERDES / SGMII poll — no poll then runs off the regular grid). */
int lan_poll_look_port(struct onu_control *ctrl)
{
	const uint8_t p = sgmii_look.port;

	sgmii_look.regular = !sgmii_look.next;
	if (sgmii_look.regular)
		return LAN_POLL_REGULAR;
	sgmii_look.next = false;
	if (sgmii_look.phase == SGMII_LOOK_NONE || p >= ONU_GPE_MAX_ETH_UNI || !ctrl->lan_port_en_status[p] ||
	    (ctrl->lan_port_sts_fct[p] != sgmii_serdes_poll && ctrl->lan_port_sts_fct[p] != sgmii_sgmii_poll)) {
		sgmii_look.phase = SGMII_LOOK_NONE;
		return LAN_POLL_NONE;
	}
	return p;
}

/* ... the look's own call is marked while the timer holds the port's lock (a port ioctl's poll, under the same lock,
   is never taken for a look) ... */
void lan_poll_look_mark(const bool on)
{
	sgmii_look.tick = on;
}

/*@ ... and in how many ms the timer fires next: after a regular poll 500 (ONU_TIMER_LAN_PORT_POLL_VALUE, 7.5.1's re-arm
   @0x21008) unless a look is due before it; after a look, the look after it or the rest of the way to the regular
   poll, so the regular polls keep their 500-ms grid (a look is never armed past it). */
uint32_t lan_poll_next_ms(void)
{
	const unsigned long now = jiffies;
	uint32_t d = 0;

	if (sgmii_look.regular)
		sgmii_look.grid_due = now + msecs_to_jiffies(ONU_TIMER_LAN_PORT_POLL_VALUE);
	if (sgmii_look.phase == SGMII_LOOK_CONFIRM)
		d = sgmii_look_confirm_ms[sgmii_look.step];
	else if (sgmii_look.phase == SGMII_LOOK_DOWN && sgmii_look.step < SGMII_LOOK_DOWN_N)
		d = SGMII_LOOK_DOWN_MS;
	else if (sgmii_look.phase == SGMII_LOOK_DOWN)
		sgmii_look.phase = SGMII_LOOK_NONE;		/* 10 s of looks: the regular poll alone from here */
	sgmii_look.next = d && time_before(now + msecs_to_jiffies(d), sgmii_look.grid_due);
	if (sgmii_look.next)
		return d;
	if (sgmii_look.regular)
		return ONU_TIMER_LAN_PORT_POLL_VALUE;
	return time_before(now, sgmii_look.grid_due) ? jiffies_to_msecs(sgmii_look.grid_due - now) : 0;
}

/*@ oracle anon@0x47408 (792 B), W558 §10: the autoneg-0 / PHY-autopoll poll. An SFP/SGMII lane (mdio == -1) reports
   {enabled byte, configured duplex, configured speed} with NO register read; a PHY lane reads the EIM autopoll
   status under mdio_lock. The only callback that honours the loop force-link byte (P+0x84). */
STATIC enum onu_errorcode lan_phy_poll(struct onu_control *ctrl, const uint8_t port)
{
	static const uint32_t clk_tab[4] = { 1, 2, 4, 8 };			/*@ sp+0x18 @0x47460-0x47470 */
	struct lan_link_status st = { 0, (enum lan_mode_duplex)3, (enum lan_mode_speed)6 };
	const uint8_t eidx = (uint8_t)(3 - port);
	int err = 0;
	int8_t mdio;
	uint8_t en;

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_link_status_update", 377, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (lan_xmii_idx[port] == -1)						/*@ `lb -0x22b' @0x474c4 */
		return LAN_STATUS_NOT_INITIALIZED;				/*@ -6012 @0x476c4 */
	mdio = (int8_t)lan_wire751_mdio_get(port);				/*@ `lb -0x1e1' @0x474ec */
	en = ctrl->lan_port_en_status[port] ? 1 : 0;				/*@ P+0 @0x474f4 */

	if (mdio == -1) {
		st.up = en;							/*@ @0x474f8-0x47508 */
		st.duplex = ctrl->lan_port_cfg[port].duplex_mode;
		st.speed = ctrl->lan_port_cfg[port].speed_mode;
	} else if (en) {
		bool ape = false;
		uint32_t s = 0;

		_onu_lock_get(&ctrl->mdio_lock, "&ctrl->mdio_lock");		/*@ @0x4752c */
		if (eim_phy_autopoll_enable_get(eidx, &ape) != 0 || !ape ||
		    eim_phy_autopoll_status_get(eidx, &s) != 0) {
			onu_lock_release(&ctrl->mdio_lock);
			err = -1;
		} else {
			if ((s & 0x60) == 0x60) {				/*@ @0x4756c */
				static const enum lan_mode_speed sp[4] = {
					LAN_MODE_SPEED_10, LAN_MODE_SPEED_100,
					LAN_MODE_SPEED_1000, LAN_MODE_SPEED_AUTO };	/*@ 0x00/0x08/0x10/0x18 @0x47578-0x475b4 */

				st.up = 1;
				st.speed = sp[(s >> 3) & 3];
				st.duplex = (s & 4) ? LAN_PHY_MODE_DUPLEX_FULL : LAN_PHY_MODE_DUPLEX_HALF;
			}
			onu_lock_release(&ctrl->mdio_lock);
		}
	}
	if (st.up == 0 && ctrl->lan_force_link[port]) {			/*@ P+0x84 @0x475e4-0x47608 */
		st.up = 1;
		st.duplex = (enum lan_mode_duplex)3;
		st.speed = (enum lan_mode_speed)6;
	} else if (err) {
		return ONU_STATUS_ERR;						/*@ @0x4760c */
	}
	if (memcmp(&ctrl->lan_link_status[port], &st, sizeof(st)) == 0)	/*@ @0x47620 */
		return ONU_STATUS_OK;
	if (ctrl->lan_link_status[port].up != st.up && lan_link_change_fct[port]) {	/*@ @0x47638/0x47644 */
		const uint32_t m = clk_tab[3 - port];				/*@ @0x47650 */

		sys_eth_hw_clk_disable(m);					/*@ ltq_sysctl_clkdis(1, m) @0x47658 */
		(void)lan_link_change_fct[port](ctrl, port, &st);		/*@ @0x4766c */
		sys_eth_hw_clk_enable(m);					/*@ @0x47678 */
	}
	lan_egress_port_enable(ctrl, port, st.up != 0);				/*@ @0x4768c */
	ctrl->lan_link_status[port] = st;					/*@ @0x476a0-0x476b4 */
	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzzzzzz7 (W379 R2.2, W558 §13 @0x48b78-0x48bbc): the shared en_fct's TAIL, run with the per-port lock
   held and only after a zero rc: the enabled byte (P+0), the normalised cfg enable (P+0x28), on enable the loop
   "already reported" latch (ctrl+0x102b5+port), and — only when the line is enabled (ctrl+0xfd79) — an immediate
   status update whose rc becomes the worker's. Called only by the shared en_fct lan_port_en. */
STATIC enum onu_errorcode lan_port_worker_tail(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	ctrl->lan_port_en_status[port] = enable;				/*@ sb @0x48b80 */
	ctrl->lan_port_cfg[port].uni_port_en = enable;				/*@ sw, delay slot @0x48b88 */
	if (enable)
		lan_loop_det_latch_clear(port);					/*@ @0x48b98 */
	if (ctrl->ploam_fsm_enable)						/*@ `lbu -0x287' @0x48ba4 */
		return onu_lan_status_update(ctrl, port);			/*@ @0x48bb4 */
	return ONU_STATUS_OK;							/*@ `sw $zero,0x4c' delay slot @0x48bac */
}

/*@ oracle anon@0x472d0 (312 B), W558 §6: the SGMII hw-enable fptr (P+0x14). A repeated enable of an already-enabled
   port only re-activates 0x400 and does NOT re-run the bring-up (the P+0 gate @0x473a0, W550 D4). */
STATIC int sgmii_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_hw_enable", 1449, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) sgmii_hw_%s", port, "enable");	/*@ @0x4736c */
		sys_eth_hw_activate(SYS_ETH_ACT_SGMII);				/*@ @0x47378 */
		if (ctrl->lan_port_en_status[port])				/*@ @0x473a0 */
			return 0;
		return sgmii_bringup(ctrl, port, true);				/*@ tail @0x47350 */
	}
	ONU_DEBUG_WRN("phyLAN(%u) sgmii_hw_%s", port, "disable");		/*@ @0x473c4 */
	sys_eth_hw_deactivate(1u << (3 - port));				/*@ @0x473dc */
	sys_eth_hw_deactivate(SYS_ETH_DEACT_SGMII);				/*@ @0x473e8 */
	return 0;
}

/*@ oracle anon@0x48720 (1604 B), W558 §13 + #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894 (V3 item 2): the ONE en_fct,
   installed in P+0x18 (ctrl->lan_port_en_fct[]) by all five interface setups and called directly by sgmii_config_set
   (@0x48eb0), rxmii_config_set (@0x492d4) and xmii_config_set (@0x4967c, @0x496ac). Re-read 2026-09-27 instruction by
   instruction; the addresses are at each step. The interface-specific work is in the two slots the setups fill:
   P+0x10 lan_pwr_down_fct[] (phy_pwr_down_set for fephy/sgmii/rxmii) and P+0x14 lan_hw_enable_fct[] (the *_hw_enable
   leaf). The PHY-init arm (mdio != -1) is lan_phy_init; a failed PHY-init returns -1 with no autopoll enable and no
   tail (@0x48af8-0x48b10).
   THIS BOARD (SGMII, mdio -1, P+0x10 = phy_pwr_down_set, P+0x14 = sgmii_hw_enable) runs exactly what the SGMII-only
   sgmii_port_enable it replaces ran, in the same order with the same arguments. */
STATIC int lan_port_en(struct onu_control *ctrl, const uint8_t port_num, const bool enable)
{
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - port_num);
	const char *what = enable ? "enable" : "disable";
	int8_t mdio;
	int ret;

	if (port_num >= ONU_GPE_MAX_ETH_UNI)					/*@ @0x48754, NO print */
		return -1;
	ONU_DEBUG_WRN("LAN(%u) port_%s", port_num, what);			/*@ @0x48bfc / @0x48c44 */
	_onu_lock_get(&ctrl->lan_lock[port_num], "&lan_port->lock");		/*@ @0x48c14 / @0x48c5c */

	if (!enable && ctrl->lan_port_cfg[port_num].mode != LAN_MODE_OFF) {	/*@ `lw 0x34($fp)' @0x48c1c */
		ret = lan_port_loops_clear(ctrl, port_num);			/*@ @0x4878c-0x487b4 */
		if (ret != ONU_STATUS_OK)
			goto release;
	}

	if (lan_pwr_down_fct[port_num]) {					/*@ P+0x10 `lw 0x10($fp)' @0x48bd8 / @0x48c2c */
		mdio = (int8_t)lan_wire751_mdio_get(port_num);			/*@ `lb -0x1e1' @0x487e4 */
		ONU_DEBUG_WRN("LAN(%u) port_phy_%s", port_num, what);		/*@ @0x48c80 / @0x48cbc */
		ret = lan_pwr_down_fct[port_num](ctrl, mdio, !enable);		/*@ `jalr' @0x48c94 ($6 = 0) / @0x48cd0 ($6 = 1) */
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("LAN(%u) phy %s failed", port_num, what);	/*@ level 2 @0x48808 */
			goto release;
		}
	}

	iqm_iqueue_enable_set(lane, enable);					/*@ {3,2,1,0}[port] @0x48830 / @0x48d04 / @0x48d24 */

	if (enable) {
		ret = lan_hw_enable_fct[port_num] ?				/*@ P+0x14 @0x48840 */
			lan_hw_enable_fct[port_num](ctrl, port_num, true) : 0;	/*@ `jalr' @0x48850, rc parked sp+0x4c */
		mdio = (int8_t)lan_wire751_mdio_get(port_num);			/*@ re-read `lb -0x1e1' @0x4887c */
		if (mdio != -1 && lan_phy_init(ctrl, port_num, mdio) != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("LAN(%u) updating phy settings failed", port_num);	/*@ level 2 @0x48b00 */
			ret = -1;						/*@ @0x48b08 */
			goto release;
		}
		eim_phy_autopoll_enable_set(lane, true);			/*@ @0x48b20 */
	} else {
		eim_phy_autopoll_enable_set(lane, false);			/*@ @0x48b38 */
		lan_egress_port_enable(ctrl, port_num, false);			/*@ @0x48b48 */
		onu_udelay(3300);						/*@ 0xce4 @0x48b50 */
		ret = lan_hw_enable_fct[port_num] ?				/*@ P+0x14 @0x48b58; NULL -> the tail (@0x48ce8) */
			lan_hw_enable_fct[port_num](ctrl, port_num, false) : 0;	/*@ `jalr' @0x48b68 */
	}
	if (ret == 0)								/*@ @0x48b78 */
		ret = lan_port_worker_tail(ctrl, port_num, enable);

release:
	onu_lock_release(&ctrl->lan_lock[port_num]);
	return ret;
}

STATIC enum onu_errorcode sgmii_config_set(struct onu_control *const ctrl,
					   const struct lan_port_cfg *in)
{
	enum gpe_arb_mode arb_mode;
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	/*@ #FAITHFUL-PORT(W33 lan leaf port bound) — 999zzzzzzzzz886: 7.5.1's first test, in+0 `sltiu 0x4' @0x48d84. */
	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_config_set", 1478, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* MA5671A -6006 fix: accept 7.5.1 TBI modes (14/15) as well as the
	   4.5.0 SGMII_SLOW/FAST (3/4). Clause-37 SERDES autoneg is now ENABLED
	   (tbi[0x10]=0x37 + RANEG restart in sgmii_serdes_init, advertising 0x1E0)
	   — required for lct0 packet RX; forced-off 0x33 caused SSDERR (#52-RX/task#56). */
	if (in->mode != LAN_MODE_SGMII_SLOW && in->mode != LAN_MODE_SGMII_FAST &&
	    in->mode != LAN_MODE_TBI_MAC && in->mode != LAN_MODE_TBI_PHY)
		return LAN_STATUS_NO_SUPPORT;

	/*@ #FAITHFUL-999zzzzv7 (W374 D12): the oracle's three refusals, and no others (sgmii_config_set @0x48dc0-0x48e30):
	     mode 4 (SGMII_FAST) needs speed 5   `bne $3,4' @0x48dd8, `beq speed,5' @0x48dec else -0x1776 @0x48df8
	     speed 5 needs MAC 3 (uni 0)         `bne $18,$4(=3),0x490d8' @0x48e14
	     mode 15 (TBI_PHY) needs autoneg     `lwl/lwr 0x28' (autoneg_mode) + `beqz' @0x48e24-0x48e2c
	   The 4.5.0 `speed in {AUTO,1000,2500}' filter is gone: the oracle accepts 10/100/200 on modes 3/14/15. */
	if (in->mode == LAN_MODE_SGMII_FAST && in->speed_mode != LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;
	if (in->speed_mode == LAN_MODE_SPEED_2500 && lane != 3)
		return LAN_STATUS_NO_SUPPORT;
	if (in->mode == LAN_MODE_TBI_PHY && (uint32_t)in->autoneg_mode == SGMII_NO_ANEG)
		return LAN_STATUS_NO_SUPPORT;

	/*@ #FAITHFUL-520 (LAN_PORT_CFG_SET_ORACLE_SPEC.md §4): oracle sub_48D64 order is
	   DEACTIVATE -> arbiter -> EIM MAC (duplex/flow/speed/fcs) -> SGMII data rate ->
	   gmii_mode. Ours skipped the whole EIM MAC block and keyed the arbiter off `mode`
	   instead of `speed_mode`. */
	/*@ #FAITHFUL-999zzzzo3 writer 5 -- oracle sgmii_config_set @0x48d64 stores a constant 0
	   (`sb $zero,-0x22b($2)' @0x48e3c) on every surviving arm, immediately before the
	   `move $6,$zero' @0x48e44 that arms the `jal 0x48720' port-disable @0x48eb0. */
	lan_xmii_idx[in->index] = 0;

	/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 16: P+0x14 = sgmii_hw_enable (@0x48e70) and P+0x10 =
	   phy_pwr_down_set (@0x48ea4), BOTH before the disable call (@0x48eb0) -- stored after it, the board's disable would
	   find a NULL leaf and skip sgmii_hw_enable(0). */
	lan_hw_enable_fct[in->index] = sgmii_hw_enable;
	lan_pwr_down_fct[in->index] = phy_pwr_down_set;
	lan_port_en(ctrl, in->index, false);				/*@ oracle @0x48eb0 */

	/*@ oracle @0x48eb8-0x48ef4: arbiter mode is keyed on SPEED == 2500, and is set with
	   the plain mode-set (never gpearb_init's block reset), and only when it differs. */
	arb_mode = gpearb_mode_get();
	if (in->speed_mode == LAN_MODE_SPEED_2500) {
		if (arb_mode != ARB_MODE_GIG2_5)
			gpearb_mode_set(ARB_MODE_GIG2_5);
	} else if (arb_mode != ARB_MODE_DEFAULT) {
		gpearb_mode_set(ARB_MODE_DEFAULT);
	}

	/*@ oracle @0x48f04-0x48f30, all on the PHYSICAL lane (3 - index):
	   duplex, flow control, speed (a verified no-op for 3/2500), FCS on. */
	eim_duplex_mode_set(lane, in->duplex_mode);
	eim_flow_ctrl_set(lane, in->flow_control_mode);
	eim_speed_mode_set(lane, in->speed_mode);
	eim_fcs_enable(lane, true);

	/*@ oracle @0x48f44: the argument is (speed == AUTO ? 1000 : speed) — NOT a
	   mode-derived 2500. The rate actually used is re-applied from the DETECTED
	   status at link-up (see the status-commit below / oracle sub_46C50). */
	sys_eth_sgmii_data_rate_set(in->speed_mode == LAN_MODE_SPEED_AUTO ?
							LAN_MODE_SPEED_1000 :
							in->speed_mode);

	/*@ oracle @0x48f50: gmii_mode = 3 for the 2.5G lane, 0 otherwise. */
	eim_gmii_mode_set(lane, in->speed_mode == LAN_MODE_SPEED_2500 ?
					EIM_GMII_MODE_GMII_2500 :
					EIM_GMII_MODE_AUTO);

	/*@ #FAITHFUL-999zzzzzzzzz7 (W558 §12): the setup's last three stores, in the oracle's order — P+0x18 the en_fct
	   (@0x48f88), P+0x20 the link-change fptr (@0x48fb8), P+0x1c the poll callback: the PHY/SFP one when a PHY is
	   configured, else the autoneg-mode map (@0x49000/0x49060/0x49098/0x490d4). P+0x14 and P+0x10 were stored before
	   the disable call above. */
	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	lan_link_change_fct[in->index] = sgmii_link_change;
	/*@ #FAITHFUL-PORT(473 sgmii mdio word) — 999zzzzzzzzz85, W569 §20: the WHOLE word (`lwl/lwr 0x8($16)' +
	   `beq $2,-1' @0x48fc8), as sgmii_bringup's own test (@0x43008) — not its sign-extended low byte. */
	if (lan_wire751_mdio_get(in->index) != ONU_LAN_MDIO_ADDR_NULL)
		ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	else
		sgmii_poll_install(ctrl, in->index, (uint32_t)in->autoneg_mode);

	/*@ #130: the 4.5.0 `onu_timer_start(ONU_TIMER_LAN_PORT_POLL, …)` that used to
	   be here is REMOVED — it is an arming site the oracle does not have, and it
	   is the source of the recurring "timer 5 is pending" boot line.

	   Enumerated EXHAUSTIVELY from relocations: the oracle has 19 call sites of
	   onu_timer_start (all 19 resolved to their containing function; add_timer and
	   del_timer each have exactly ONE relocation in the whole module, both inside
	   onu_timer_start/_stop, so it was never inlined and the list is complete).
	   Only TWO of the 19 pass the LAN_PORT_POLL index (oracle idx 6):
	     - onu_line_enable_set     @0x1f114  ($4=6, $5=0x1f4=500 ms), guarded by a
	       .bss once-flag at +0x577c which the delay slot sets, and followed by
	       idx 3 (COUNTER, 1000 ms) and idx 5 (STUCK_WD, 1000 ms) — the exact trio,
	       in the exact order, that our own onu_line_enable_set arms;
	     - onu_timer_exec_LAN_PORT_POLL @0x21010 — the body's own tail re-arm.
	   NO lan/sgmii config function is among the 19. So the oracle's poll starts at
	   line-enable, not at LAN_PORT_CFG_SET.

	   Why it logged: this site fires during lan.sh, long before omcid enables the
	   line, so by the time the once-gated arm in onu_line_enable_set runs the timer
	   is already pending — and onu_timer_start (oracle @0x4cbb8: timer_pending() then printk, else
	   add_timer; ours: hrtimer_is_queued() under local_irq_save, 999zzzzy5/#422) skips AND logs. The
	   printk is FAITHFUL — the oracle prints the same "timer %d is pending" string
	   from the same branch — which is exactly why silencing it would be the wrong
	   fix: stock's dmesg contains ZERO of these lines because stock never collides.
	   Removing the extra arm makes ours match, and keeps the log line available as
	   a real signal.

	   ⚠ ACCEPTANCE: this DELAYS the first LAN status poll from lan.sh to
	   line-enable, so it moves carrier bring-up timing — the most fragile
	   subsystem here. The bar is unchanged: carrier=1 plus bidirectional ping
	   (./verify_clone.sh). */

	return ONU_STATUS_OK;
}
#endif

/*@ #FAITHFUL-999zzzzv4 (W374 B.1) -- THE ORACLE'S HANDLER SELECTION, keyed on THIS CALL's gmux_mode and mode.
   lan_port_cfg_set @0x44850: `lwl/lwr $2,0xc/0xf($16)' @0x44d24/0x44d2c (gmux), `lwr $3,0x13($16)' @0x44d38
   (mode), `sltiu $4,$2,7' @0x44d30, table .rodata+0x1c070 (`lui 0x2'/`addiu -0x3f90' @0x44d3c/0x44d44),
   `jr $2' @0x44d50; entries (R_MIPS_32 .text) 0x44d58 0x44d64 0x44d58 0x44d64 0x44d9c 0x44d78 0x44d78:
     gmux 0,2  mode 1 -> gphy_config_set (0x47c78, `addiu $18,$18,0x7c78' @0x44dc8)
               mode 2 -> fephy_config_set (0x47e64, @0x44d74)            [arm 0x44d58 falls into 0x44d64]
     gmux 1,3  mode 2 -> fephy_config_set                                (`bne $3,2' @0x44d68)
     gmux 4    mode 3,4,14,15 -> sgmii_config_set (0x48d64, @0x44dc0; `sllv'/`andi 0x1803' @0x44dac/0x44db0)
     gmux 5,6  mode 5..7 -> rxmii_config_set (0x490f8, @0x44dd0); mode 8..13 -> xmii_config_set (0x49494, @0x44d98)
   every other combination -> 0x45068 `addiu $18,$zero,-0x1776' = -6006 (LAN_STATUS_NO_SUPPORT), with no
   print. The five handler names are the oracle's own __func__ strings (.rodata+0x1c43c/0x1c418/0x1c558/
   0x1c47c/0x1c45c, passed as $6 of each handler's -5 print).
   ⚠ THIS REPLACES six 4.5.0 per-INDEX tables selected by the GLOBAL ctrl->lan_mux_mode. On the 7.5.1 wire
     lan_mux_mode is always LAN_MUX_GPHY2_GMII_SGMII (lan_cfg_set_751), whose table sent uni 1/3 to gphy and
     uni 2 to xmii whatever gmux the caller asked for; the oracle has no such table and no ctrl field in the
     selection. (lan_mux_mode is no longer even a gate: 999zzzzw5 moved every LAN gate onto ctrl+0xFDEC.)
   ⚠ THIS BOARD IS UNCHANGED: stock lan.sh configures only uni 0 with gmux 4 and mode 3/14/15 (SFP board,
     decode_sgmii_mode), and omcid sends gmux 4 + mode 14/15; both the old table (gphy2_gmii_sgmii[0]) and
     this selector return sgmii_config_set, which is called with the same (ctrl, param).
   Returned as a pointer and called through it, as the oracle's `jalr $18' does -- which also keeps each
   handler an out-of-line symbol for the gates that disassemble them by name (2bz, 2hh). */
STATIC lan_mode_set_t lan_port_config_set_select(const uint32_t gmux_mode,
						  const enum lan_mode_interface mode)
{
	switch (gmux_mode) {
	case GMAC_GPHY0_GMII:
	case GMAC_GPHY1_GMII:
		if (mode == LAN_MODE_GPHY)
			return gphy_config_set;
		return (mode == LAN_MODE_EPHY) ? fephy_config_set : NULL;
	case GMAC_GPHY0_MII2:
	case GMAC_GPHY1_MII2:
		return (mode == LAN_MODE_EPHY) ? fephy_config_set : NULL;
#if ONU_GPE_MAX_ETH_UNI >= 4
	case GMAC_SGMII:
		if (mode == LAN_MODE_SGMII_SLOW || mode == LAN_MODE_SGMII_FAST ||
		    mode == LAN_MODE_TBI_MAC || mode == LAN_MODE_TBI_PHY)
			return sgmii_config_set;
		return NULL;
#endif
	case GMAC_xMII0:
	case GMAC_xMII1:
		if (mode >= LAN_MODE_RGMII_MAC && mode <= LAN_MODE_RMII_PHY)
			return rxmii_config_set;
#if ONU_GPE_MAX_ETH_UNI >= 3
		if (mode >= LAN_MODE_GMII_MAC && mode <= LAN_MODE_TMII_PHY)
			return xmii_config_set;
#endif
		return NULL;
	default:
		return NULL;
	}
}

/*@ #FAITHFUL-999zzzzv7 (W374 D2): the 7.5.1 wire shadows are needed at the oracle's single store point, which precedes the
   handler; they are defined (with their initialiser) beside lan_port_cfg_set_751 below. */
static int32_t lan_wire751_mdio_shadow[ONU_GPE_MAX_ETH_UNI];
static uint32_t lan_wire751_inv_shadow[ONU_GPE_MAX_ETH_UNI][2];

/*@ #FAITHFUL-999zzzzv7 (W374 D2/D1): THE ORACLE'S ONE STORE -- the 0x34-byte wire copy into ctrl+0xFE14+uni*0x124
   (@0x44e38-0x44e94 on the configure path, @0x44c34-0x44c90 on the mode-0 path). Ours spreads that
   record over lan_port_cfg[], the mdio / invtx / invrx shadows and the SerDes polarity table, so all four
   are written here, together, at the oracle's point: after validation and BEFORE the handler. */
STATIC void lan_port_cfg_store(struct onu_control *ctrl, const struct lan_port_cfg *param,
			       const int32_t mdio_dev_addr, const uint32_t invtx,
			       const uint32_t invrx)
{
	memcpy(&ctrl->lan_port_cfg[param->index], param, sizeof(struct lan_port_cfg));
	lan_wire751_mdio_shadow[param->index] = mdio_dev_addr;
	lan_wire751_inv_shadow[param->index][0] = invtx;
	lan_wire751_inv_shadow[param->index][1] = invrx;
#if ONU_GPE_MAX_ETH_UNI >= 4
	sgmii_polarity_set((uint8_t)param->index, (uint8_t)invtx, (uint8_t)invrx);
#endif
}

/** The lan_port_cfg_set function is used to provide basic configurations of
   per-port functionality of the Ethernet interface hardware module.
*/

/*@* Hardware Programming Details
   - index: select one of the UNI ports (0 to 3)
   - gmux_mode + mode (eInterfaceMode): chosen PER CALL, as in 7.5.1 -- see
	lan_port_config_set_select() (999zzzzv4, W374). gmux 0/2 + GPHY, gmux 0-3 + EPHY,
	gmux 4 + SGMII/TBI, gmux 5/6 + RGMII/RMII or (gmux 5 only) GMII/MII/TMII; any other
	pair is LAN_STATUS_NO_SUPPORT. The GMAC used is 3 - index (sys_eth_gmac_mux_set).
	The 4.5.0 fixed per-port option list (selected by lan_cfg_set's mux_mode) is gone.

   - ePhySpeed: If a PHY is connected, the speed can be selected
		The application SW shall set this to "auto", if no PHY is
		connected.
		The driver ignores this setting in non-PHY configurations.
		If 1000BASE-T is selected in 4 x EPHY mode (option 1), an error
		code (LAN_STATUS_NO_SUPPORT) is responded.
   - phy_duplex: If a PHY is connected, the duplex mode can be selected
		The application SW shall set this to "auto", if no PHY is
		connected.
		The driver ignores this setting in non-PHY configurations.
		\remark ePhySpeed and phy_duplex can be either both in auto
		mode or both must be set to one of the manual modes.
		Otherwise an error code is reported (LAN_STATUS_NO_SUPPORT).
   - nMaxFrameSize: The accepted frame size can be limited. If the given value
		is larger than the physical limit, the physical limit is
		used and an error code is responded
		(ONU751_VALUE_RANGE_ERR, the literal -5 that 7.5.1 returns).
   - bgressLoopbackEnable: Enables the egress loop function, available for all
		physical ports.
   - bIngressLoopbackEnable: Enables the ingress loop function, available for
		PHY and SGMII ports only. The error code is set
		to LAN_STATUS_NO_SUPPORT, if incorrectly
		selected.
*/
enum onu_errorcode lan_port_cfg_set(struct onu_device *p_dev,
				    const struct lan_port_cfg *param,
				    const int32_t mdio_dev_addr,
				    const uint32_t invtx, const uint32_t invrx)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	lan_mode_set_t config_set;
	struct lan_port_cfg port_cfg_curr;

	/*@ #FAITHFUL-999zzzzv4 (W374 B.1 step 1): the oracle's FIRST test -- `lbu $2,-0x214($2)' (ctrl+0xFDEC, the
	   LAN-configured byte) @0x44890, `bnez' @0x4489c, else `addiu $18,$zero,-0x177c' in the delay slot
	   @0x448a8 -- before any -5.
	   #FAITHFUL-999zzzzv7 (W374 D11): read from that flag's own shadow (raised by lan_cfg_set's tail, cleared by lan_init),
	   no longer from the lan_mux_mode approximation, which lan_cfg_set set BEFORE its MDIO-clock -1 exit. */
	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	/*@ #FAITHFUL-999zzzzv7 (W374 D10): every oracle -5 here first prints the violated condition at level 2 through
	   onu_debug_print(2, "%s [%d] : %s", "lan_port_cfg_set", <line>, $LCnn) -- lines 0x675..0x689, texts
	   $LC32..$LC41 (fn_literals.py). Rendered with this tree's convention for those wrappers: the condition
	   text at ERR level (cf. gpe_aging_time_set, 999zzzzt2). */
	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1653, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	/*@ #FAITHFUL-999zzzzv7 (W374 D3): wire +0x08, `slti $2,$2,0x20' @0x448f4 -- SIGNED, so -1 (no PHY) passes. */
	if (mdio_dev_addr > 31) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1654, "in->mdio_dev_addr > 31");
		return ONU751_VALUE_RANGE_ERR;
	}
	/*@ #FAITHFUL-999zzzzv4 (W374 B.1 steps 4-5): gmux_mode `sltiu <7' @0x44934 and mode `sltiu <0x10' @0x44974,
	   each returning the literal -5 (@0x44968 / @0x449a8); the jump table's own gmux < 7 (-6006, @0x44d30)
	   is dead in the oracle. */
	if (param->gmux_mode >= 7) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1655, "in->gmux_mode > LAN_MODE_GMUX_XMII1");
		return ONU751_VALUE_RANGE_ERR;
	}
	if ((uint32_t)param->mode > LAN_MODE_TBI_PHY) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1656, "in->mode > LAN_MODE_TBI_AUTODETECT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->speed_mode > LAN_MODE_SPEED_2500) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1657, "in->speed_mode > LAN_MODE_SPEED_2500");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->duplex_mode > LAN_PHY_MODE_DUPLEX_HALF) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1658, "in->duplex_mode > LAN_PHY_MODE_DUPLEX_HALF");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->flow_control_mode > LAN_FLOW_CONTROL_MODE_NONE) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1659, "in->flow_control_mode > LAN_FLOW_CONTROL_MODE_NONE");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ #FAITHFUL-999zzzzv4 (W374 B.1 step 9): speed and duplex are both AUTO or both set, else the literal -5
	   (@0x44a6c-0x44ae0, lines 0x67d / 0x67f). */
	if (param->speed_mode == LAN_MODE_SPEED_AUTO &&
	    param->duplex_mode != LAN_PHY_MODE_DUPLEX_AUTO) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1661, "in->speed_mode == LAN_MODE_SPEED_AUTO && in->duplex_mode != LAN_PHY_MODE_DUPLEX_AUTO");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO &&
	    param->speed_mode != LAN_MODE_SPEED_AUTO) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1663, "in->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO && in->speed_mode != LAN_MODE_SPEED_AUTO");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->max_frame_size > ONU_GPE_MAX_ETHERNET_FRAME_LENGTH) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1673, "hw_max_frame_size > ONU_GPE_MAX_ETHERNET_FRAME_LENGTH");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ get the current config -- the oracle snapshots the stored record into sp+0x18 here, BEFORE the
	   mode split (@0x44b44-0x44b78), and both arms read the snapshot's mode. */
	memcpy(&port_cfg_curr, &ctrl->lan_port_cfg[param->index],
		sizeof(struct lan_port_cfg));

	/*@ #FAITHFUL-999zzzzv7 (W374 D1): THE MODE-0 ARM -- `bnez $4(mode),0x44c94' @0x44b74 not taken:
	     lw $2,-0x1f8(ctrl+0x10000+uni*0x124) @0x44b94  the en_fct slot (ctrl+0xFE08); its ONLY writers in the
	          module are the five handlers, each storing anon@0x48720 (@0x47dbc/0x4800c/0x48f88/0x493f8/0x497a0),
	          i.e. our lan_port_en_fct[], which only the handlers set either;
	     beqz -> 0x448a4 -> -0x177c;  jalr (ctrl, uni, $6=0 delay slot) @0x44ba0;  bltz -> return rc @0x44ba8;
	     old mode != 0 -> event_add(ctrl, 0x14, {uni, 0}, 8) @0x44bdc;  store @0x44c34-0x44c90;  return rc.
	   No mux-steal, no handler selection, no frame-length tail. ⚠ Before v7 ours sent mode 0 through the
	   selector to -6006.
	   #FAITHFUL-999zzzzw3 (W386 §4): NO lan_force_link store on any path of this function — 7.5.1's
	   lan_port_cfg_set has no non-stack byte store at all; the force-link byte is written only by lan_loop_ctrl
	   and the en_fct DISABLE arm (@0x4878c). Ours used to clear it here and on the configure arm, cancelling a
	   lan_loop_cfg_set egress loop's forced link that stock keeps. */
	if (param->mode == LAN_MODE_OFF) {
		if (ctrl->lan_port_en_fct[param->index] == NULL)
			return LAN_STATUS_NOT_INITIALIZED;
		ret = ctrl->lan_port_en_fct[param->index](ctrl, param->index, false);
		if ((int32_t)ret < 0)
			return ret;
		if (port_cfg_curr.mode != LAN_MODE_OFF) {
			uint32_t ev[2];

			ev[0] = param->index;
			ev[1] = 0u;
			if (event_add(ctrl, ONU_EVENT_LAN_PORT_INIT, &ev[0], sizeof(ev)) != 0)
				ONU_DEBUG_ERR("LAN(%d) port init event add failed!", param->index);
		}
		lan_port_cfg_store(ctrl, param, mdio_dev_addr, invtx, invrx);
		return ret;
	}

	/*@ #FAITHFUL-490 (task #86/#17 ROOT CAUSE): 7.5.1 programs the GMAC mux
	   PER-PORT from lan_port_cfg's gmux field (input word @+0xc, oracle
	   lan_port_cfg_set @0x44850) — 4.5.0's global lan_cfg_set tables are
	   stale and muxed SGMII onto GMAC0. Personally disasm-verified:
	   (a) STEAL pass @0x44c94-0x44d20: if another GMAC(3-i) currently owns
	       the requested source, an ACTIVE owner (stored mode != OFF) is a
	       -6015 conflict (@0x45060 li -0x177f); an idle owner is handed our
	       GMAC's old source (mux swap) and the loop exits (@0x44d10).
	   (b) gmux range check < 7. 🔴 RE-CORRECTED 999zzzzv4 (W374): the -6006 at the jump table
	       (@0x44d30/0x45068 li -0x1776) is DEAD -- the validation block rejects gmux >= 7 first with the
	       literal -5 (@0x44934), and that is now where ours rejects it (top of this function).
	       🔴 CORRECTED 999zzzm/n: this line used to read "-6026 (… li -0x178a)" and the
	       code below FOLLOWED THE COMMENT. The bytes at 0x45068 are
	       `24 12 e8 8a` = `addiu $18,$zero,-0x1776` = **-6006**, and -0x178a occurs
	       ZERO times in the whole oracle module while -0x1776 occurs EIGHTEEN times.
	       ⚠ 0xe88a is the low half of the INSTRUCTION WORD, not the immediate — the
	       immediate is 0xe88a interpreted signed, i.e. -0x1776. Reading -0x178a out of
	       it is exactly the transcription slip a comment cannot catch and a count can.
	   (c) sys_eth_gmac_mux_set(3 - index, gmux) AFTER the cfg store
	       (@0x44e9c, a1 = param+0xc in the jal delay slot).
	   Live-validated 2026-07-23 before codify: hand-poking GMUXC 0x524 ->
	   0x4520 (SGMII->GMAC3) made wire frames enter ictrll3 (rxpcnt 0->6,
	   first RX ingress ever) with DRS re-latching GMAC3=2.5G instantly. */
	{
		enum gmac_mux_mode cur_mux, other_mux;
		uint8_t i2;

		sys_eth_gmac_mux_get((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 -
					       param->index), &cur_mux);
		for (i2 = 0; i2 < ONU_GPE_MAX_ETH_UNI; i2++) {
			if (i2 == param->index)
				continue;
			sys_eth_gmac_mux_get((uint8_t)(ONU_GPE_MAX_ETH_UNI -
						       1 - i2), &other_mux);
			if (other_mux != (enum gmac_mux_mode)param->gmux_mode)
				continue;
			if (ctrl->lan_port_cfg[i2].mode != LAN_MODE_OFF)
				/*@ 999zzzzgl: the same -6015 the capability setter
				   returns; now named instead of cast. Oracle
				   @0x45064 `addiu $18,$zero,-0x177f`. */
				return LAN_STATUS_CONFIG_CONFLICT;
			sys_eth_gmac_mux_set((uint8_t)(ONU_GPE_MAX_ETH_UNI -
						       1 - i2), cur_mux);
			break;
		}
	}

	port_cfg_curr.max_frame_size = param->max_frame_size;
	/*@ #FAITHFUL-999zzzzv4 (W374 B.1): the handler is chosen from THIS call's gmux/mode AFTER the mux-steal
	   pass and BEFORE the unchanged-config early-out (jump table @0x44d30-0x44dd0, memcmp @0x44df0). */
	config_set = lan_port_config_set_select(param->gmux_mode, param->mode);
	if (config_set == NULL)
		return LAN_STATUS_NO_SUPPORT;	/*@ oracle 0x45068 `addiu $18,$zero,-0x1776' */
	/*@ if only the max_frame_size was changed bypass the complete reconfiguration.
	   #FAITHFUL-999zzzzv7 (W374 D2): the oracle's memcmp is over the whole 0x34-byte wire (`addiu $6,$zero,0x34' @0x44dec),
	   so the three wire-only fields take part too. */
	if (memcmp(&port_cfg_curr, param, sizeof(struct lan_port_cfg)) != 0 ||
	    lan_wire751_mdio_shadow[param->index] != mdio_dev_addr ||
	    lan_wire751_inv_shadow[param->index][0] != invtx ||
	    lan_wire751_inv_shadow[param->index][1] != invrx) {
		/*@ #FAITHFUL-999zzzzv7 (W374 D2): THE ORACLE'S ORDER, all BEFORE `jalr $18' @0x44ee0:
		     store the record          @0x44e08-0x44e94
		     sys_eth_gmac_mux_set(3 - uni, gmux)    @0x44e9c  (#FAITHFUL-490; `lwr $5,0xf' in the delay slot)
		     phy != -1: eim_gphy_cfg_addr_set(gmux & 0xff, phy & 0xff) @0x44ec0,
		                eim_phy_addr_set(3 - uni, phy & 0xff)          @0x44ed4
		   Ours stored and muxed only AFTER a successful handler, and never programmed the PHY address here.
		   ⚠ So a FAILED handler now leaves the new record stored and the mux set, exactly as stock does. */
		lan_port_cfg_store(ctrl, param, mdio_dev_addr, invtx, invrx);
		sys_eth_gmac_mux_set((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
				     (enum gmac_mux_mode)param->gmux_mode);
		if (mdio_dev_addr != ONU_LAN_MDIO_ADDR_NULL) {
			eim_gphy_cfg_addr_set((uint8_t)param->gmux_mode, (uint8_t)mdio_dev_addr);
			eim_phy_addr_set((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
					 (uint8_t)mdio_dev_addr);
		}

		/*@ #FAITHFUL-999zzzzv4: `jalr $18' @0x44ee0 with $5 = param in its delay slot @0x44ee4.
		   #FAITHFUL-999zzzzgm: a failure is announced ($LC43, level 2 @0x44f00) and returned at once
		   (`j 0x45070'), skipping everything below. */
		ret = config_set(ctrl, param);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("LAN(%u) config set failed", param->index);
			return ret;
		}

		if (param->uni_port_en) {
			uint32_t ovfl;
			/*@ #FAITHFUL-490: oracle @0x44f1c-0x44f28 shifts the OVFL enable by the PHYSICAL
			   port (8 << (3-p), sllv via $fp=3-index). */
			if (is_falcon_chip_a1x())
				ovfl = EIM_EIM_IER_A1X_LAN_IG_OVFL_0_EN
					<< (ONU_GPE_MAX_ETH_UNI - 1 - param->index);
			else
				ovfl = EIM_EIM_IER_A2X_LAN_IG_OVFL_0_EN
					<< (ONU_GPE_MAX_ETH_UNI - 1 - param->index);
			eim_central_interrupt_enable_set (0x0, ovfl);
		}
		/*@ #FAITHFUL-FIX(lan_port_en_fct slot guard) -- the SLOT is tested, as the oracle does at both indirect
		   call sites (`lw $2,-0x1f8($2)' + `beqz' @0x44b94/0x44b98 and @0x44f54/0x44f58). A NULL slot is
		   `j 0x44e00' -> rc 0 and the tail below. */
		if (ctrl->lan_port_en_fct[param->index] != NULL)
			ret = ctrl->lan_port_en_fct[param->index](ctrl,
				param->index, param->uni_port_en);
	}

	/*@ #FAITHFUL-999zzzzv7 (W374 D2): THE TAIL RUNS WHATEVER en_fct RETURNED -- `move $18,$2' @0x44f74 falls straight into
	   0x44f78; the memcmp-equal path joins it at the same address with rc 0. Ours ran it only on OK. */
	if (eim_mac_frame_length_get() < param->max_frame_size)
		eim_mac_frame_length_set(param->max_frame_size);

	/*@ #FAITHFUL-PORT(999zzzzs5): oracle @0x44f94-0x44f9c eim_mac_jumbo_enable((3 - index) & 0xff, 1). */
	eim_mac_jumbo_enable((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
			     true);

	/*@ #FAITHFUL-520 (task #93): oracle @0x44fb4 passes `3 - pport' (`subu $4,$2,$3' with $2=3). */
	ictrll_max_size_pdu_type0_set(
		(uint16_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
		param->max_frame_size);
	ctrl->lan_port_cfg[param->index].max_frame_size =
						param->max_frame_size;

	/*@ 🔴 #FAITHFUL-PORT(999zzzzc4) -- W170 GAP 4a -- THE LAN PORT-INIT TRANSITION EVENT, ONU_EVENT_LAN_PORT_INIT
	   (id 20) with {pport, flag} / len 8. On THIS arm only the OFF -> on transition is possible (mode 0 is
	   the arm above), so it is the oracle's second site: `beq old,new -> return' @0x45004, `bnez old -> return'
	   @0x4500c, then {uni, 1} and event_add @0x45034 -- the LAST act, after the tail.
	   ⚠ A FAILED event_add does not change the return (W170 fact 15): it prints ($LC42) and falls through.
	   #FAITHFUL-999zzzzv7: moved here from inside the configure block (it ran before the mux / en_fct / tail). */
	if (port_cfg_curr.mode == LAN_MODE_OFF) {
		uint32_t ev[2];

		ev[0] = param->index;
		ev[1] = 1u;
		if (event_add(ctrl, ONU_EVENT_LAN_PORT_INIT, &ev[0], sizeof(ev)) != 0)
			ONU_DEBUG_ERR("LAN(%d) port init event add failed!", param->index);
	}

	return ret;
}

/*@* The lan_port_cfg_get function is used to read back the basic per-port
   configuration of the Ethernet interface hardware module.
*/
/** Hardware programming details: See lan_port_cfg_set.
*/
enum onu_errorcode lan_port_cfg_get(struct onu_device *p_dev,
				    const struct lan_port_index *in,
				    struct lan_port_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (!lan_cfg_configured_get())		/*@ ctrl+0xFDEC FIRST @0x46428; #FAITHFUL-999zzzzw5 (W396) */
		return LAN_STATUS_NOT_INITIALIZED;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_get", 1804, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;	/*@ oracle @0x464xx returns literal -5, not -6008 (D-wave1) */
	}

	memcpy(	out, &ctrl->lan_port_cfg[in->index],
		sizeof(struct lan_port_cfg));

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-500 (task #43/#89): 52-byte 7.5.1 WIRE marshal for the magic-7
   nr 3/4 ioctls. The internal struct lan_port_cfg keeps the 4.5.0 field order
   (all in-tree/CLI callers untouched); only the ioctl boundary translates.
   Raw-memcpy of the 40-B internal struct (pre-500) put flow_control_mode at
   wire +0x10 where omcid reads `mode` as its "port is configured" gate ->
   deterministic "lan port 0 isn't configured yet" + "LCT create failed"
   (ME 83 me_init -16), skipping the whole LAN_PORT row-0 punt config.
   mdio_dev_addr / invtx / invrx have no internal field; they are shadowed
   here (file-static, per the divergent-offsets->FILE-STATIC rule) so omcid's
   GET->modify->SET cycles round-trip them, and invtx/invrx feed the same
   polarity table the CLI path uses (oracle applies them in eim_sgmii_init).
   #FAITHFUL-999zzzzw6: ZERO-initialised, as 7.5.1's is. Its field (ctrl+0xFE1F+0x124p) lives in the .bss
   onu_control that onu_init memsets, and its only writer is lan_port_cfg_set's record copy (12 readers, all `lb`;
   lan_init writes only ctrl+0xFDEC). So an unconfigured port reads MDIO address 0 — stock `onu lanpcg 1` says
   mdio_dev_addr=0 — not the -1 this array was seeded with from 2026-07 (#FAITHFUL-500) to r536. */
static int32_t lan_wire751_mdio_shadow[ONU_GPE_MAX_ETH_UNI];	/* .bss — see above */
static uint32_t lan_wire751_inv_shadow[ONU_GPE_MAX_ETH_UNI][2];

/*@ #FAITHFUL-520: the link-up commit needs the per-port MDIO address to decide
   whether to re-apply the EIM MAC duplex/speed (oracle sub_46C50 tests
   `(s8)mdio == -1` @0x46d20/0x46d28). */
int32_t lan_wire751_mdio_get(const uint8_t port)
{
	if (port >= ONU_GPE_MAX_ETH_UNI)
		return ONU_LAN_MDIO_ADDR_NULL;
	return lan_wire751_mdio_shadow[port];
}

enum onu_errorcode lan_port_cfg_set_751(struct onu_device *p_dev,
					const struct lan_port_cfg_751 *param)
{
	struct lan_port_cfg cfg;
	enum onu_errorcode ret;

	memset(&cfg, 0, sizeof(cfg));
	cfg.index = param->index;
	cfg.uni_port_en = param->uni_port_en;
	cfg.mode = (enum lan_mode_interface)param->mode;
	cfg.duplex_mode = (enum lan_mode_duplex)param->duplex_mode;
	cfg.flow_control_mode =
		(enum lan_mode_flow_control)param->flow_control_mode;
	cfg.speed_mode = (enum lan_mode_speed)param->speed_mode;
	cfg.tx_clk_dly = param->tx_clk_dly;
	cfg.rx_clk_dly = param->rx_clk_dly;
	cfg.max_frame_size = param->max_frame_size;
	cfg.lpi_enable = param->lpi_enable;
	cfg.autoneg_mode = (enum sgmii_autoneg_mode)param->autoneg_mode;
	cfg.gmux_mode = param->gmux_mode;

	/*@ #FAITHFUL-999zzzzv7 (W374 D2/D3): the wire-only fields go IN; lan_port_cfg_store writes their shadows at the oracle's
	   store point (before the handler) instead of here after a successful return. */
	ret = lan_port_cfg_set(p_dev, &cfg, param->mdio_dev_addr,
			       param->invtx, param->invrx);
	return ret;
}

enum onu_errorcode lan_port_cfg_get_751(struct onu_device *p_dev,
					const struct lan_port_index *in,
					struct lan_port_cfg_751 *out)
{
	struct lan_port_cfg cfg;
	enum onu_errorcode ret;

	memset(&cfg, 0, sizeof(cfg));
	ret = lan_port_cfg_get(p_dev, in, &cfg);
	if (ret != (enum onu_errorcode)ONU_STATUS_OK)
		return ret;

	memset(out, 0, sizeof(*out));
	out->index = cfg.index;
	out->uni_port_en = cfg.uni_port_en;
	out->mdio_dev_addr = lan_wire751_mdio_shadow[in->index];
	out->gmux_mode = cfg.gmux_mode;
	out->mode = (uint32_t)cfg.mode;
	out->duplex_mode = (uint32_t)cfg.duplex_mode;
	out->flow_control_mode = (uint32_t)cfg.flow_control_mode;
	out->speed_mode = (uint32_t)cfg.speed_mode;
	out->tx_clk_dly = cfg.tx_clk_dly;
	out->rx_clk_dly = cfg.rx_clk_dly;
	out->max_frame_size = cfg.max_frame_size;
	out->lpi_enable = cfg.lpi_enable;
	out->autoneg_mode = (uint32_t)cfg.autoneg_mode;
	out->invtx = lan_wire751_inv_shadow[in->index][0];
	out->invrx = lan_wire751_inv_shadow[in->index][1];

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzu2 (W326, TASKS #407 / #90): the 16-B FIO_LAN_CFG_SET/GET wire. Since 999zzzzw5 lan_cfg_set itself
   takes this wire (it is 7.5.1's body), so the SET marshal is a pass-through kept only because the ioctl table, the CLI
   and abi_wire_check name it. fw_mode (ctrl+0xFDE8) lives above lan_cfg_set; the LAN-init gate is ctrl+0xFDEC =
   lan_cfg_configured_get() at every site (999zzzzw5, W396). */
enum onu_errorcode lan_cfg_set_751(struct onu_device *p_dev,
				   const struct lan_cfg_751 *in)
{
	return lan_cfg_set(p_dev, in);
}

enum onu_errorcode lan_cfg_get_751(struct onu_device *p_dev, struct lan_cfg_751 *out)
{
	struct lan_cfg cfg;
	enum onu_errorcode ret;

	memset(&cfg, 0, sizeof(cfg));
	ret = lan_cfg_get(p_dev, &cfg);				/* keeps the -6012 not-initialised gate */
	if (ret != ONU_STATUS_OK)
		return ret;

	out->fw_mode = lan_wire751_fw_mode;			/*@ @0x42e78 */
	out->mdio_data_rate = (uint32_t)cfg.mdio_data_rate;	/*@ @0x42e54 eim_mdio_clock_rate_get */
	out->mdio_short_preamble_en = cfg.mdio_short_preamble_en;	/*@ @0x42e1c-0x42e4c, OR over the ports */
	out->mdio_en = cfg.mdio_en;				/*@ @0x42e60 sys_eth_mdio_is_active */
	return ONU_STATUS_OK;
}

/** The lan_port_enable function is used to enable a single UNI port.
*/

/** Hardware Programming Details
   - index: select one of the UNI ports (0 to 3)
*/
enum onu_errorcode lan_port_enable(struct onu_device *p_dev,
				   const struct lan_port_index *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t ovfl;

	/*@ #FAITHFUL-999zzzzw4 (W393 §2): the oracle's assert print @0x46b90 (level 2), and the gate is the
	   LAN-configured flag ctrl+0xFDEC (`lbu -0x214' @0x46ba8), not lan_mux_mode. */
	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_enable", 1821, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR; /*@ #FAITHFUL D-wave2 */
	}

	if (!lan_cfg_configured_get() ||
	    ctrl->lan_port_en_fct[param->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;
	if (is_falcon_chip_a1x())
		ovfl = EIM_EIM_IER_A1X_LAN_IG_OVFL_0_EN << (ONU_GPE_MAX_ETH_UNI - 1 - param->index); /*@ #FAITHFUL D-wave2: oracle @0x46be4 */
	else
		ovfl = EIM_EIM_IER_A2X_LAN_IG_OVFL_0_EN << (ONU_GPE_MAX_ETH_UNI - 1 - param->index); /*@ #FAITHFUL D-wave2: oracle @0x46be4 */
	eim_central_interrupt_enable_set (0x0, ovfl);

	/*@ #FAITHFUL-999zzzzzzzzz7: the enable flags are the worker's to write (lan_port_worker_tail, oracle @0x48b80/
	   @0x48b88); 7.5.1's lan_port_enable maps a non-zero rc to -6099 and stores nothing (@0x46c1c-0x46c4f). */
	if (ctrl->lan_port_en_fct[param->index](ctrl, param->index,
						true) != 0)
		return LAN_STATUS_ERR;
	return ONU_STATUS_OK;
}

/** The lan_port_disable function is used to disable a single UNI port.
*/

/** Hardware Programming Details
   - index: select one of the UNI ports (0 to 3)
*/
enum onu_errorcode lan_port_disable(struct onu_device *p_dev,
				    const struct lan_port_index *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/*@ #FAITHFUL-999zzzzw4 (W393 §2): assert print @0x45f1c (level 2); gate = ctrl+0xFDEC (`lbu -0x214' @0x45f34). */
	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_disable", 1844, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR; /*@ #FAITHFUL D-wave2 */
	}

	if (!lan_cfg_configured_get() ||
	    ctrl->lan_port_en_fct[param->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	/*@ #FAITHFUL-999zzzzo4 THE TWO OURS-ONLY STATEMENTS THAT USED TO BE HERE ARE GONE, AND
	   REMOVING THEM IS WHAT MAKES THE PORTED CLEAR WORK AT ALL.
	   The oracle's lan_port_disable @0x45ee4 is 168 bytes and does exactly four things: the
	   `sltiu $2,$5,0x4' range check (-5), `lbu $3,-0x214($3)' == 0 -> -0x177c, `lw
	   $2,-0x1f8($2)' == 0 -> -0x177c, then `jalr $2' with `move $6,$zero' in the delay slot
	   and `movz $3,$zero,$2' @0x45f70 mapping a non-zero rc to -0x17d3.  It clears NO
	   force-link byte and memsets NO loop config -- both of those happen inside the `+0x18'
	   body, on the `+0x34 != 0' arm, which is where lan_port_loops_clear now puts them.
	   ⚠ AND LEAVING THE memset HERE WOULD HAVE MADE THE PORT A NO-OP: 999zzzzm7 gave
	   lan_loop_ctrl the oracle's `memcmp' early-out against ctrl->lan_loop_cfg[index], so
	   zeroing the cache first makes the incoming all-zero request compare EQUAL and the
	   function returns ONU_STATUS_OK without touching a single register.  A producer deleted
	   needs its consumers checked; this is the same check run in the other direction. */
	/*@ #FAITHFUL-999zzzzzzzzz7: the worker's tail stores the flags (see lan_port_enable). */
	if (ctrl->lan_port_en_fct[param->index](ctrl, param->index,
						false) != 0)
		return LAN_STATUS_ERR;
	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode lan_loop_support_get(	enum lan_mode_interface mode,
						bool *phy, bool *mac, bool *mii,
						bool *sgmii)
{
	*phy   = true;
	*mac   = true;
	*mii   = false;
	*sgmii = false;

	/*@ #FAITHFUL-999zzzzn6 THE TWO TBI MODES BELONG TO THE SGMII ARM, NOT TO THE
	   xMII/MAC ARMS.  Follows 999zzzzm7, which ported the row walk in the same body.
	   ORACLE: lan_loop_ctrl dispatches this switch through a 16-entry jump table at
	   .rodata+0x1C030, reached by `lw $2,-0x1dc($18)' @0x43764 (= ctrl+0xFE24 +
	   pport*0x124, our lan_port_cfg[].mode), `sltiu $3,$2,0x10' @0x43768 (>= 16 =>
	   `addiu $fp,$zero,-0x1776' @0x43c70), `sll $2,$2,0x2' @0x43774 + `lw $2,0x0($2)'
	   @0x43780 + `jr $2' @0x43784.  Read out of .rodata (R_MIPS_32 against .text at
	   0x1c030..0x1c06c), the 16 targets partition the modes into exactly four groups
	   plus the reject, and each target sets three flag registers whose meaning is fixed
	   by the guards that consume them -- $18 by `beqz $18,0x43a0c' @0x4391c (the PHY
	   block), $22 by `beqz $22,0x4391c' @0x438e0 (eim_mii_loop_enable), $21 by
	   `beqz $21,0x43a24' @0x43a0c (eim_sgmii_loop_enable):
	     mode 0                -> 0x43c64  return -0x177c (NOT_INITIALIZED)
	     modes 1,2             -> 0x4379c  $18=1        phy only
	     modes 3,4,14,15       -> 0x4378c  $21=1        SGMII only  <=== 14 and 15 HERE
	     modes 5,6,8,10,12     -> 0x43c84  all zero     MAC modes
	     modes 7,9,11,13       -> 0x43c74  $22=1,$18=1  PHY + xMII
	   ⚠ Each group's flags are set across a branch and its DELAY SLOT (e.g. 0x4378c
	   `addiu $21,$zero,0x1' / `move $22,$zero' / `j 0x43c90' / `move $18,$zero'), so the
	   delay-slot instruction is part of the arm, not of the next one.
	   OURS had LAN_MODE_TBI_PHY (15) in the xMII arm and LAN_MODE_TBI_MAC (14) in the
	   MAC arm -- the only two entries of the sixteen that differed.  Consequence on
	   hardware: on a TBI port a loop request drove eim_mii_loop_enable and the PHY
	   block and never touched eim_sgmii_loop_enable, i.e. the wrong block entirely.
	   TBI and SGMII share the SerDes on this part, which is why 7.5.1 groups them.
	   ⚠ `*mac' is computed by this helper and never read, on BOTH sides: the oracle
	   calls eim_mac_loop_enable unconditionally @0x43818, outside every guard, and so
	   do we.  Left exactly as it is. */
	switch (mode) {
	case LAN_MODE_GPHY:
	case LAN_MODE_EPHY:
		break;
	case LAN_MODE_RMII_PHY:
	case LAN_MODE_GMII_PHY:
	case LAN_MODE_MII_PHY:
	case LAN_MODE_TMII_PHY:
		*mii = true;
		break;
	case LAN_MODE_SGMII_SLOW:
	case LAN_MODE_SGMII_FAST:
	case LAN_MODE_TBI_MAC:
	case LAN_MODE_TBI_PHY:
		*sgmii = true;
		*phy   = false;
		break;
	case LAN_MODE_RGMII_MAC:
	case LAN_MODE_RMII_MAC:
	case LAN_MODE_GMII_MAC:
	case LAN_MODE_MII_MAC:
	case LAN_MODE_TMII_MAC:
		*phy = false;
		break;
	case LAN_MODE_OFF:
	default:
		return LAN_STATUS_NOT_INITIALIZED;
	}

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzl5 THE TWO SLOT-9 LOCK REGIONS THIS RMW HAD NO COUNTERPART FOR (task #354).
   THE ORACLE BODY.  Loop config lives in the UNNAMED function at .text+0x436ac..0x43d1c
   (llvm-objdump labels it `mdio_data_write+0x44'; that FUNC symbol is only the nearest
   preceding one, it ends at 0x436ac).  Its own name is DATA, not a guess: the range-check
   print @0x4370c passes $6 = .rodata+0x1c4cc = `lan_loop_ctrl' with $LC13
   `param->pport >= ONU_LAN_MAX', so the oracle's lan_loop_ctrl is our lan_loop_cfg_set.
   ⇒ W259 §4.1's "no counterpart function in our tree at all" for these six sites is REFUTED:
   the counterpart is this file's lan_loop_cfg_set, ported by 999zzzzhq, which cited these very
   addresses.  What it lacked was the lock, and only the lock.
   THE TWO REGIONS.  The oracle does the LAN-port-table read-modify-write twice, as two INLINED
   static helpers whose __func__ strings survive as the a3 (worst-holder) argument of
   onu_spin_lock_release -- which is why W238 §3.1 could name them without a FUNC symbol:
     `lan_port_ingress_loop_enable' (.rodata+0x1c4ac)  get @0x43a70  rel @0x43ad4 and @0x43cb8
     `lan_port_mac_swap_enable'     (.rodata+0x1c490)  get @0x43b10  rel @0x43b70 and @0x43cd8
   Naming our helpers the same makes __func__ yield those literals with no explicit-a3 spelling,
   exactly as the oracle produced them; GCC inlines a one-caller static, so the emitted shape is
   the oracle's single body again.  Object at both gets is $20 = global_onu_locks+0xd8 (SLOT 9,
   our gpe_cfg_lock); mode is `addiu $5,$zero,0x1' @0x43a64 and @0x43b08 == ONU_LOCK_MODE_NONE at
   all six sites, ZERO at mode 4; a2 is `addiu $6,$sp,0x6c' preceded by `sw $zero,0x6c($sp)',
   i.e. a zeroed flags local.
   POSITION, read not assumed.  get @0x43a70 is AFTER the entry is filled (`addiu $23,$zero,0x43'
   / `addiu $22,$zero,0x3f' / `sw $17,0x20($sp)') and BEFORE gpe_table_entry_intresp @0x43a90.
   The intresp-failure edge `bnez $2,0x43ca8' @0x43a98 lands on release @0x43cb8 and then jumps
   into the SAME error print at @0x43ae8 -- so the oracle announces an intresp failure too, which
   ours silently did not.  The success edge releases @0x43ad4 AFTER gpe_table_entry_intcmd
   @0x43ab8 and only THEN tests `beqz $fp,0x43b00' -- release first, print second.
   NESTING IS THE ORACLE'S OWN SHAPE, so 999zzzzhq's stated residual is retired here: the oracle
   holds slot 9 across calls that themselves take slot 6 (global_onu_locks+0x90, our
   gpe_table_entry_int{cmd,resp}).  That was never a double-acquire -- two different objects --
   and since 999zzzzi0/999zzzzi9 it cannot be one in any case: at mode 1 onu_spin_lock_get
   @0x4cc7c branches past local_bh_disable to `mfc0 $3,$9' + `sw $3,0x8($16)' + return 0.  It
   acquires nothing, disables nothing, calls nothing, so there is no lock order to violate, no
   sleep-under-lock question, and lock_audit has no region to walk.
   ⚠ NOT CHANGED HERE, and both are listed in W266 §4: (1) the oracle iterates the LAN-port table
   rows `for (i = 0; i < *(u8*)(ctrl+0xfdd9); i++) if (*(u8*)(ctrl+0xfdda+i) == param->index)'
   (bound @0x43a34, compare @0x43a50/@0x43a54, index written from $17 @0x43a94) and uses i, not
   param->index, as entry.index; ours does one row.  (2) On an intcmd failure the oracle returns
   the raw callee code ($fp @0x43ac8, `move $2,$fp' @0x43cec) where ours returns LAN_STATUS_ERR.
   Both are handler-shape items with their own blast radius (reg_effect / ret_set), not lock
   parity, and neither is touched by this patch. */
/*@ #FAITHFUL-999zzzzm7 THE LOGICAL->PHYSICAL PORT MAP, MOVED UP FROM ITS lan_cnt_update
   DECLARATION SO lan_loop_cfg_set CAN SEE IT (it sits ~250 lines below).  Same two lines,
   verbatim, not a second copy -- the pair down there is deleted by this patch.
   ORACLE: the map is ctrl+0xFDD9 (u8 count) + ctrl+0xFDDA[11] (u8 entries), written as ONE
   12-byte unaligned blob by onu_portmap_set @0x1f2c8-0x1f2f0 (`ori $2,$zero,0xfdd9' /
   `addu $2,$7,$2' with $7 = p_dev->ctrl from `lw $7,0x2d94($4)', then swl/swr x3) and the
   count clamped to 0xb by `addiu $2,$zero,0xb' + `sb $2,-0x227($16)' @0x1f318/@0x1f31c.
   Our onu_control layout diverges from 7.5.1's, so this is NOT an onu_control member here:
   it is the file-global onu_lport2pport in drv_onu_abi751_stubs.c, which is what
   FIO_ONU_PORTMAP_GET/_SET already read and write.  Same 12 bytes, same clamp. */
struct onu_portmap { uint8_t cnt_lport; uint8_t map[11]; };
extern struct onu_portmap onu_lport2pport;

STATIC enum onu_errorcode lan_port_ingress_loop_enable(struct onu_control *ctrl,
						       const uint32_t index,
						       const uint32_t en)
{
	struct gpe_table_entry lpe;
	enum onu_errorcode lret;
	unsigned long flags = 0;

	memset(&lpe, 0, sizeof(lpe));
	lpe.id       = ONU_GPE_LAN_PORT_TABLE_ID;
	lpe.instance = ONU_GPE_ALL_PE_MASK;
	lpe.index    = index;

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);	/*@ oracle @0x43a70 */

	lret = gpe_table_entry_intresp(ctrl, &lpe, ONU_GPE_COP_GET);
	if (lret != ONU_STATUS_OK) {
		onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
							/*@ oracle @0x43cb8, a3 __func__ */
		ONU_DEBUG_ERR("LAN(%d) port ingress loop set failed!", index);
							/*@ oracle $LC15 @0x43af0 */
		return lret;
	}

	lpe.data.message.data[3] &= ~(1u << 29);	/*@ oracle ins $2,$21,0x1d,0x1 @0x43aac */
	if (en)
		lpe.data.message.data[3] |= (1u << 29);

	lret = gpe_table_entry_intcmd(ctrl, &lpe, ONU_GPE_COP_SET);

	onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
							/*@ oracle @0x43ad4, a3 __func__ */
	if (lret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("LAN(%d) port ingress loop set failed!", index);
		return lret;		/*@ #FAITHFUL-999zzzzm7 oracle @0x43ac8/@0x43cec */
	}

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzl5: the oracle's second inlined helper, byte-identical to the first except
   for `ins $2,$21,0x1e,0x1' @0x43b48 (bit 30) and the $LC16 text @0x43b9c.  Same object, same
   mode, same positions: get @0x43b10, release @0x43b70 (success edge) and @0x43cd8 (the
   intresp-failure edge reached by `bnez $2,0x43cc8' @0x43b34). */
STATIC enum onu_errorcode lan_port_mac_swap_enable(struct onu_control *ctrl,
						   const uint32_t index,
						   const uint32_t en)
{
	struct gpe_table_entry lpe;
	enum onu_errorcode lret;
	unsigned long flags = 0;

	memset(&lpe, 0, sizeof(lpe));
	lpe.id       = ONU_GPE_LAN_PORT_TABLE_ID;
	lpe.instance = ONU_GPE_ALL_PE_MASK;
	lpe.index    = index;

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);	/*@ oracle @0x43b10 */

	lret = gpe_table_entry_intresp(ctrl, &lpe, ONU_GPE_COP_GET);
	if (lret != ONU_STATUS_OK) {
		onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
							/*@ oracle @0x43cd8, a3 __func__ */
		ONU_DEBUG_ERR("LAN(%d) port MAC swapping set failed!", index);
							/*@ oracle $LC16 @0x43b9c */
		return lret;
	}

	lpe.data.message.data[3] &= ~(1u << 30);	/*@ oracle ins $2,$21,0x1e,0x1 @0x43b48 */
	if (en)
		lpe.data.message.data[3] |= (1u << 30);

	lret = gpe_table_entry_intcmd(ctrl, &lpe, ONU_GPE_COP_SET);

	onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
							/*@ oracle @0x43b70, a3 __func__ */
	if (lret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("LAN(%d) port MAC swapping set failed!", index);
		return lret;		/*@ #FAITHFUL-999zzzzm7 oracle @0x43b60/@0x43cec */
	}

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999zzzzo4 THE LOOP-CLEAR THE ORACLE RUNS WHEN A LAN PORT IS DISABLED.
   In 7.5.1 this lives inside the shared `lan_port[].+0x18' hw enable/disable body
   `anon@0x48720' (1604 B, installed at all five `*_config_set' sites, reached by `jalr' from
   lan_port_enable @0x46c1c with a2=1 and lan_port_disable @0x45f64 with a2=0).  Decoded
   instruction by instruction:
     4877c  bnez $21,0x48c30            a2 != 0 -> ENABLE arm
     48bec  onu_debug_print(1, $LC65 "LAN(%u) port_%s", idx, $LC12 "disable")
     48c14  jal _onu_lock_get(&lan_port[idx].lock, $LC66)      <<< the per-port semaphore
     48c1c  lw   $2,0x34($fp)           $fp = ctrl+0xFDF0+idx*0x124  =>  ctrl+0xFE24+idx*0x124
     48c20  bnez $2,0x4878c             THE GATE: only when it is non-zero
     48c28  j 0x48bdc                   ... otherwise skip the clear entirely
     4878c  sb   $zero,0x84($fp)        lan_force_link[idx] = false
     48790  move $5,$zero               a1 = 0  -> do NOT restart autonegotiation
     48798..487b0  sw $zero,0x24..0x3c($sp)     a 32-byte all-zero lan_loop_cfg
     487b4  jal  0x436ac                lan_loop_ctrl(ctrl, 0, &param)
     487b8  sw   $18,0x20($sp)          DELAY SLOT: param.index = idx
     487bc  beqz $2,0x48bd8 / j 0x48810 -> onu_lock_release, `move $2,$16' => rc propagated raw
   It is BEFORE every other call in that body: before the `+0x10' phy_pwr_down_set jalr @0x48cd0,
   before the `+0x14' leaf jalr @0x48b68, before all MDIO, before onu_lan_status_update @0x48bb4.

   ⭐ WHAT `+0x34' IS, RESOLVED FROM OUR SIDE AS W275 §3.1 ASKED.  0xFDF0 + 0x34 = 0xFE24, and
   lan_loop_ctrl's own mode dispatch reads exactly that word: `lw $2,-0x1dc($18)' @0x43764 with
   $18 = ctrl+0x10000+pport*0x124, then `sltiu $3,$2,0x10' @0x43768 into the 16-entry jump table
   at .rodata+0x1C030 (W271 §5.3).  Sixteen modes ⇒ it is `enum lan_mode_interface', i.e. OUR
   `ctrl->lan_port_cfg[idx].mode', and LAN_MODE_OFF is 0 (drv_onu_types.h:409).  So the gate reads
   "only if an interface has actually been configured on this port".
   ⚠ Resolved by MEANING, not by carrying the displacement across: our onu_control is a set of
   parallel per-port arrays, not the oracle's 0x124-stride struct, so there is no `+0x34' here to
   look up with struct_offset.

   WHY IT GOES IN A HELPER RATHER THAN FIVE COPIES: 7.5.1 has ONE `+0x18' body for all five modes;
   our port split that role across five `*_port_enable' functions (they are what
   `ctrl->lan_port_en_fct[]' holds, and lan_port_enable/lan_port_disable call them exactly as the
   oracle `jalr's `+0x18').  🔴 W271 §5.2 called them the oracle's `+0x14' leaves and concluded the
   host was unidentifiable; the SLOT says otherwise -- the oracle's `+0x14' leaves are
   `*_hw_enable', reached FROM `anon@0x48720', while `lan_port_disable' @0x45ee4 reads `+0x18'
   (`lw $2,-0x1f8($2)' @0x45f58) and that is our `lan_port_en_fct'. */
STATIC enum onu_errorcode lan_port_loops_clear(struct onu_control *ctrl,
					       const uint8_t idx)
{
	struct lan_loop_cfg clr;

	if (ctrl->lan_port_cfg[idx].mode == LAN_MODE_OFF)
		return ONU_STATUS_OK;		/*@ oracle @0x48c20 falls through to 0x48bdc */

	ctrl->lan_force_link[idx] = false;	/*@ oracle sb $zero,0x84($fp) @0x4878c */

	memset(&clr, 0, sizeof(clr));		/* oracle sw $zero,0x24..0x3c($sp) */
	clr.index = idx;			/*@ oracle sw $18,0x20($sp) @0x487b8 */

	return lan_loop_ctrl(ctrl, false, &clr);	/*@ oracle jal 0x436ac @0x487b4 */
}

/** The LAN_LooptCfgSet function is used to enable a diagnostic loop.
*/

/** Hardware Programming Details
	- mux_mode
	- mode
	- index
	- mac_egress_loop_en
	- mii_ingress_loop_en
	- sgmii_ingress_loop_en
	- phy_ingress_loop_en
	- phy_egress_loop_en
*/
enum onu_errorcode lan_loop_cfg_set(struct onu_device *p_dev,
				    const struct lan_loop_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_loop_cfg_set", 2068, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;	/*@ #FAITHFUL D-wave3: oracle @0x47904 */
	}

	if (!lan_cfg_configured_get() ||	/*@ ctrl+0xFDEC @0x47964, then the slot @0x4798c (999zzzzw5, W396) */
	    ctrl->lan_port_en_fct[param->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	/*@ #FAITHFUL-999zzzzo4: the oracle wrapper ends here and TAIL-JUMPS into the body with
	   arg1 = 1 (`j 0x436ac' @0x47998, `addiu $5,$zero,0x1' in the delay slot), i.e. the ABI
	   path always DOES restart autonegotiation. */
	return lan_loop_ctrl(ctrl, true, param);
}

/*@ #FAITHFUL-999zzzzo4 the un-merged body: oracle lan_loop_ctrl @0x436ac..0x43d1c. */
STATIC enum onu_errorcode lan_loop_ctrl(struct onu_control *ctrl,
					const bool restart_aneg,
					const struct lan_loop_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	bool phy = false, mii = false, sgmii = false, mac = false;

	/*@ The body re-checks the index itself: `lwl/lwr $17,0x0($6)' @0x436d8, `sltiu $2,$17,0x4'
	   @0x436e0, and on failure a level-2 print with __func__ = "lan_loop_ctrl" @0x4370c then
	   `addiu $fp,$zero,-0x5' @0x43718.  It does NOT re-check mux / en_fct -- those two live
	   only in the wrapper (@0x47964, @0x4798c), which is why they moved up and this did not. */
	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_loop_ctrl", 1964, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;	/*@ oracle @0x436e0 -> @0x43718 */
	}

	/*@ #FAITHFUL-999zzzzm7 THE "NOTHING CHANGED" EARLY-OUT, WHICH OURS DID NOT HAVE.
	   ORACLE lan_loop_ctrl: `ori $4,$zero,0xfe48' @0x43734 + `addu $4,$18,$4' (with
	   $18 = pport*0x124, built by `sll $2,$17,0x6' / `sll $18,$17,0x3' / addu / addu /
	   `sll $18,$18,0x2' @0x4371c-0x43730) + `addu $4,$19,$4' @0x43740 gives
	   ctrl+0xFE48+pport*0x124 -- the SAME slot the trailing 32-byte swl/swr copy
	   @0x43c20-0x43c60 writes.  `move $5,$6' @0x43744 = param, `addiu $6,$zero,0x20'
	   @0x4374c = 32 = sizeof(struct lan_loop_cfg), then `jal memcmp' @0x43748 and
	   `beqz $2,0x43ce8' @0x43750 with `move $fp,$zero' @0x43754 in the DELAY SLOT:
	   identical config => return ONU_STATUS_OK, touching NO hardware at all.
	   It sits AFTER the range/mux/en_fct rejections and BEFORE the mode switch, which is
	   where it goes here.  Our storage for that slot is ctrl->lan_loop_cfg[index] (the
	   array this function's own trailing memcpy already writes); the oracle displacement
	   is NOT carried across -- our onu_control layout differs. */
	if (memcmp(&ctrl->lan_loop_cfg[param->index], param,
		   sizeof(struct lan_loop_cfg)) == 0)
		return ONU_STATUS_OK;

	ret = lan_loop_support_get(ctrl->lan_port_cfg[param->index].mode,
				   &phy, &mac, &mii, &sgmii);
	if (ret != ONU_STATUS_OK)
		return ret;

	/*@ #FAITHFUL-PORT(999zzzzx3), W403 LL-16: MAC swap needs a loop. With mac_egress (+0x04) zero the
	   oracle tests +0x08..+0x18 (@0x437ac-0x437f4), and only when all five are zero too does it read
	   mac_swap_en (+0x1c, @0x437fc) — `bnez $2,0x43ce8` @0x43804 with `addiu $fp,$zero,-0x177f` in the
	   delay slot: return -6015 before any register write or the config store. */
	if (!param->mac_egress_loop_en && !param->mii_ingress_loop_en &&
	    !param->sgmii_ingress_loop_en && !param->phy_ingress_loop_en &&
	    !param->phy_egress_loop_en && !param->lan_port_ingress_loop_en &&
	    param->mac_swap_en)
		return LAN_STATUS_CONFIG_CONFLICT;

	/*@ #FAITHFUL-PORT(999zzzzx3), W403 LL-15: the MAC loop is per MAC LANE, `3 - index` — the oracle
	   builds `addiu $4,$zero,3` / `subu $4,$4,$17` on every path (@0x43c9c/0x43ca4, @0x4380c/0x43810,
	   @0x437c8) and `andi $4,$4,0xff` @0x43814 before `jal eim_mac_loop_enable` @0x43818, like every
	   other per-lane EIM call in this file. Until r551 ours passed the logical index, so on this board
	   (uni 0 = MAC 3) the loop landed on MAC 0 and lan_port_loops_clear cleared MAC 0. */
	eim_mac_loop_enable((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
			    param->mac_egress_loop_en);
	if (param->phy_egress_loop_en || param->mac_egress_loop_en) {
		ctrl->lan_force_link[param->index] = true;
		if (ctrl->lan_link_status[param->index].up == false)
			ctrl->lan_port_sts_fct[param->index] (ctrl, param->index);
	}
	else
		ctrl->lan_force_link[param->index] = false;
	if (mii) {
		/*@ #FAITHFUL-999zzzzo3 reader 2 -- oracle lan_loop_ctrl @0x436ac:
		     438fc  lb   $4,-0x22b($2)   $2 = ctrl + (pport & 0xff), `lui $3,0x1' folded
		     43904  beq  $4,$2(=-1),0x43c64 -> `j 0x43ce8' + `addiu $fp,$zero,-0x177c'
		     43908  andi $4,$4,0x1       (delay slot) -- HERE it IS `& 1'
		     43914  jal  eim_mii_loop_enable(v & 1, !!param->[0x8])
		   Ours passed `(~param->index) & 1' -- the bitwise COMPLEMENT of the logical
		   port, which is neither the oracle's value nor a macro instance.  The -1 exit
		   skips the trailing 32-byte config copy (@0x43c20-0x43c60 lies before 0x43ce8),
		   so a plain `return' is faithful. */
		const int8_t xmii = lan_xmii_idx[param->index];

		if (xmii == -1)
			return LAN_STATUS_NOT_INITIALIZED;

		eim_mii_loop_enable((uint8_t)(xmii & 0x1),
				    param->mii_ingress_loop_en);
	}

	if (phy) {
		if (lan_phy_loop_enable_set(ctrl,
				phy_addr_get(ctrl, param->index),
				param->phy_ingress_loop_en, 
				param->phy_egress_loop_en) != 0) {
			ONU_DEBUG_ERR("LAN(%d) port PHY loop set failed!",
				      param->index);
			return LAN_STATUS_ERR;
		}
		/*@ restart auto-negotiation.
		   #FAITHFUL-999zzzzo4: gated on arg1, which the loop-CLEAR caller passes as 0.
		   Oracle `beqz $20,0x43a0c' @0x439a8, $20 = a1 saved by `move $20,$5' @0x4373c;
		   0x43a0c is the sgmii test, i.e. the whole phy_mdio_access @0x43a00 is skipped
		   and $fp keeps the value the phy_loop_enable_set arm left it. */
		if (restart_aneg)
			ret = lan_mdio_access(ctrl,
				phy_addr_get(ctrl, param->index),
				MDIO_PHY_MODE_CTRL,0,
				MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART, NULL);
	}

	if (sgmii)
		eim_sgmii_loop_enable(!!param->sgmii_ingress_loop_en);	/*@ #FAITHFUL D-wave3: oracle booleanizes */

	/*@ #FAITHFUL-999zzzzhq LAN-PORT-TABLE LOOP + MAC-SWAP, PREVIOUSLY DISCARDED. The CLI
	   parsed lan_port_ingress_loop_en and mac_swap_en off the wire into LOCALS and threw
	   them away, so two userland-settable LAN features returned success and did nothing.
	   The ABI struct already carried both fields at +0x18 and +0x1c -- exactly where the
	   oracle reads them (`lwl/lwr $21,0x18($16)' @0x43a5c/@0x43a68).
	   THE ORACLE does each as an inline read-modify-write on the LAN port table, in the
	   unnamed body llvm-objdump labels `mdio_data_write+0x3f8' (that symbol is NOT the
	   owner -- nearest preceding only):
	     43a74  addiu $23,$zero,0x43     entry.id = 0x43 = PE_MIN_ID + 3 (LAN_PORT)
	     43a78  addiu $22,$zero,0x3f     entry.instance = 0x3F = ALL_PE
	     43a84  addiu $6,$zero,0x5       cmd 5 = ONU_GPE_COP_GET
	     43a90  jal   gpe_table_entry_intresp
	     43a94    sw  $17,0x20($sp)      DELAY SLOT: entry.index = the port
	     43aa0  lw    $2,0x34($sp)       data word 3 (entry+0x1c)
	     43aa4  sltu  $21,$zero,$21      BOOLEANISE the argument
	     43aac  ins   $2,$21,0x1d,0x1    bit 29 := !!lan_port_ingress_loop_en
	     43ab8  jal   gpe_table_entry_intcmd     (cmd 0 = SET)
	   and the MAC-swap copy @0x43b14-0x43b58 is byte-identical except
	     43b48  ins   $2,$21,0x1e,0x1    bit 30 := !!mac_swap_en
	   Each failure is announced at LEVEL 2, i.e. it PRINTS on stock (onu_debug_lvl = 2):
	   $LC15 'LAN(%d) port ingress loop set failed!' @0x43af0 and $LC16
	   'LAN(%d) port MAC swapping set failed!' @0x43b9c.
	   ⚠ RAW WORD OP ON PURPOSE, as in 999zzzzho: gpe_lan_port_table is bitfields and the
	   struct IS the wire format (#304), so naming bits 29/30 would stake this on my own bit
	   accounting rather than on the oracle's own `ins' operands.
	   ⚠ THE "RESIDUAL, STATED" THAT USED TO END THIS COMMENT IS RETIRED BY 999zzzzl5, WHICH
	   REFUTED BOTH HALVES OF IT.  It read: "the oracle holds onu_spin_lock_get ACROSS
	   read-modify-write (@0x43a70 / @0x43ad4), making the RMW atomic.  Ours cannot: our
	   gpe_table_entry_intresp/intcmd take mailbox_lock INTERNALLY, so an external acquire
	   would double-acquire."  (1) The objects DIFFER -- the RMW takes global_onu_locks+0xd8
	   (slot 9) and the table calls take +0x90 (slot 6), so it was never the same lock; the
	   oracle nests exactly this pair itself.  (2) Since 999zzzzi0/999zzzzi9 the primitive is
	   the oracle's, and at ONU_LOCK_MODE_NONE it acquires NOTHING (@0x4cc8c branches past
	   local_bh_disable to a CP0-Count stamp), so "atomic" was never what the region bought on
	   either side -- what it buys is the hold-time profiler entry.  The two regions now live
	   in lan_port_ingress_loop_enable / lan_port_mac_swap_enable above, named for the oracle's
	   own a3 literals. */
	{
		/*@ `ret' carries the lan_mdio_access result from the phy branch above, as the
		   oracle's $fp does (`move $fp,$2' @0x43a08 after phy_mdio_access, `move $2,$fp'
		   @0x43cec).  #FAITHFUL-PORT(473 loop ctrl rc) — 999zzzzzzzzz882, RV1 row 19 / W569
		   §24: the row walk writes the SAME $fp (`move $fp,$2' in the delay slot @0x43a9c,
		   again @0x43ac8 / @0x43b38 / @0x43b60), so a matched row pair REPLACES the
		   aneg-restart rc with its own (0 on success). The comment that stood here said the
		   opposite ("clobbering it would swallow an aneg failure") — that is what 7.5.1 does. */
		enum onu_errorcode lret;
		uint8_t loop_lport;

		/*@ #FAITHFUL-999zzzzm7 THE ROW WALK.  Ours drove exactly one LAN-port-table
		   row, the PHYSICAL port param->index.  The oracle walks the LOGICAL ports
		   and drives every row whose map entry names this physical port:
		     43a34  lbu $4,-0x227($2)   $2 = ctrl+0x10000  => bound  = cnt_lport
		     43a50  lbu $2,-0x226($2)   $2 = ctrl+0x10000+$17 => map[i]
		     43a54  bne $2,$3,0x43bac   $3 = param->pport (lwl/lwr @0x43a24/@0x43a38)
		     43a94  sw  $17,0x20($sp)   DELAY SLOT: entry.index = i, NOT param->pport
		     43bac  addiu $17,$17,0x1 / andi $17,$17,0xff      i++ (u8)
		     43bb4  sltu  $2,$17,$4  / bnez $2,0x43a48         i < bound
		   and it RE-READS the bound after the two calls (`lbu $4,-0x227($18)' @0x43b84,
		   $18 = ctrl+0x10000 rebuilt @0x43b7c), i.e. the load is in the loop condition,
		   not hoisted -- which is what a plain C `i < onu_lport2pport.cnt_lport' emits.
		   No `break': the oracle falls through to i++ after a successful pair, so every
		   matching row is driven.  Same reverse-portmap shape as drv_onu_gpe.c:2022
		   (lan_port_mac_cfg_set) and :18351.
		   ⚠ TODAY THIS IS BEHAVIOURALLY IDENTICAL and that is not a reason to skip it:
		   the default map is the identity {cnt=4, 0,1,2,3} (live-unit `onu onupg'), where
		   the only match is i == param->index.  It diverges after any FIO_ONU_PORTMAP_SET,
		   which is exactly the argument already made for lan_cnt_update below.
		   ⚠ The failure print now carries the LOGICAL index, as the oracle's does
		   (`move $6,$17' @0x43af4 and @0x43ba0), not the physical one. */
		for (loop_lport = 0;
		     loop_lport < onu_lport2pport.cnt_lport;
		     loop_lport++) {
			if (onu_lport2pport.map[loop_lport] != param->index)
				continue;

			lret = lan_port_ingress_loop_enable(ctrl, loop_lport,
						param->lan_port_ingress_loop_en);
			if (lret != ONU_STATUS_OK)
				return lret;

			lret = lan_port_mac_swap_enable(ctrl, loop_lport,
						param->mac_swap_en);
			if (lret != ONU_STATUS_OK)
				return lret;
			ret = lret;	/* $fp = the last intcmd's rc (473 loop ctrl rc) */
		}
	}

	memcpy(	&ctrl->lan_loop_cfg[param->index], param,
		sizeof(struct lan_loop_cfg));

	return ret;
}

/*@* The lan_loop_cfg_get function is used to read back the per-port loop
    settings of the Ethernet interface hardware module.
*/
/** Hardware programming details: See lan_loop_cfg_set.
*/
enum onu_errorcode lan_loop_cfg_get(struct onu_device *p_dev,
				    const struct lan_port_index *in,
				    struct lan_loop_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_loop_cfg_get", 2088, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;	/*@ oracle @0x46514 returns -5 (D-wave1) */
	}

	if (!lan_cfg_configured_get() ||	/*@ ctrl+0xFDEC @0x4656c, then the slot @0x46594 (999zzzzw5, W396) */
	    ctrl->lan_port_en_fct[in->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	memcpy(	out, &ctrl->lan_loop_cfg[in->index],
		sizeof(struct lan_loop_cfg));

	return ONU_STATUS_OK;
}

/** The lan_port_status_get function provides a summary of status information
   that is available per port for the GPON Ethernet interface hardware module.
*/
/** Hardware Programming Details
	- index: select one of the UNI ports (0 to 3)
	- link_status: If a PHY is active on the selected port, the link status
		       is reported. If no PHY is active on the port, the status
		       is set to LAN_PHY_STATUS_NONE. Any change of the PHY
		       status is indicated by an interrupt. The interrupt
		       service routine checks the PHY status via MDIO access
		       and updates the status information.
		       If external PHYs are connected, on or more external
		       interrupt lines must be provided through GPIO pins.
		       The interrupt service routine is application dependent.
	- bPortEnabled: indicates if the port is active
*/
enum onu_errorcode lan_port_status_get(struct onu_device *p_dev,
				       const struct lan_port_index *in,
				       struct lan_port_status *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct lan_port_cfg lan_port_cfg;
	uint32_t act;

	if (!lan_cfg_configured_get())		/*@ ctrl+0xFDEC @0x450c4; #FAITHFUL-999zzzzw5 (W396) */
		return LAN_STATUS_NOT_INITIALIZED;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_status_get", 2159, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;	/*@ oracle @0x4510c returns -5 (D-wave1) */
	}

	if (ctrl->lan_port_en_fct[in->index] == NULL)	/*@ the slot @0x4512c */
		return LAN_STATUS_NOT_INITIALIZED;

	memcpy(	&lan_port_cfg, &ctrl->lan_port_cfg[in->index],
		sizeof(struct lan_port_cfg));

	out->index = in->index;
	out->mode = lan_port_cfg.mode;
	out->uni_port_en = lan_port_cfg.uni_port_en;
	out->phy_duplex = LAN_PHY_MODE_DUPLEX_AUTO;
	if (lan_port_cfg.mode == LAN_MODE_OFF) {
		out->link_status = LAN_PHY_STATUS_OFF;
		return ONU_STATUS_OK;
	}

	act = ctrl->lan_link_status[in->index].up;

	if (act) {
		enum lan_mode_speed speed;

		/*@ oracle @0x451ac passes (3 - index): logical UNI index → physical GMAC
		   (same Option-B reversal as the SGMII config side; D-wave1). */
		if (sys_eth_gmac_data_rate_get(ONU_GPE_MAX_ETH_UNI - 1 - in->index, &speed) !=0 ) {
			/*
			ONU_DEBUG_ERR("GMAC(%d) data rate status get failed!",
					in->index);
			return LAN_STATUS_ERR;
			*/
			out->link_status = LAN_PHY_STATUS_UNKNOWN;
			return ONU_STATUS_OK;
		}

		switch (speed) {
		case LAN_MODE_SPEED_10:
			out->link_status = LAN_PHY_STATUS_10_UP;
			break;
		case LAN_MODE_SPEED_100:
			out->link_status = LAN_PHY_STATUS_100_UP;
			break;
		case LAN_MODE_SPEED_1000:
			out->link_status = LAN_PHY_STATUS_1000_UP;
			break;
		case LAN_MODE_SPEED_2500:
			/*@ #FAITHFUL task #66 (A3): this case was MISSING, so a 2.5G lane fell to
			   `default` and we reported LAN_PHY_STATUS_UNKNOWN (255) where the oracle
			   reports 5. Oracle lan_port_status_get@0x450a0: `beq $2,$3(=5), 0x45234`
			   @0x4520c then `addiu $2,$zero,5` @0x45234.
			   ⚠ This is NOT cosmetic on this board — the bench host lane is 2.5G
			   (2SG-010I-V20 converter, 1G never syncs), so this is the speed we
			   actually run and 255 is what we have been reporting for it all along. */
			out->link_status = LAN_PHY_STATUS_2500_UP;	/* wire value 5 */
			break;
		default:
			out->link_status = LAN_PHY_STATUS_UNKNOWN;
			break;
		}
		out->phy_duplex = ctrl->lan_link_status[in->index].duplex;
	} else {
		out->link_status = LAN_PHY_STATUS_DOWN;
	}

	return ONU_STATUS_OK;
}

/*@* The function is used to read the LAN-based counters.
*/
enum onu_errorcode lan_counter_get(struct onu_device *p_dev,
				   const struct lan_cnt_interval *in,
				   struct lan_counters *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	/*@ #FAITHFUL-PORT(473 lan counter reply) — 999zzzzzzzzz882, W584: 7.5.1 prints the assert text ($LC44, level 2)
	   and returns -5 with `out' UNTOUCHED (no store in 0x48288-0x482b4). The handler memset is gone (A33's shape);
	   the CLI wrapper zeroes its own stack reply instead, #FAITHFUL-DEVIATION(cli out zero), DEVIATIONS A67. */
	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_counter_get", 2260, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;	/*@ oracle @0x482xx returns -5 (D-wave1) */
	}

	onu_interval_counter_update(ctrl, (uint16_t)in->index,
				    LAN_COUNTER, in->reset_mask, in->curr,
				    false,	/*@ fec_tick: ORACLE lan_counter_get, `sw $zero,0x1c($sp)` @0x482F4 (jal DELAY SLOT) */
				    &out->val);

	memcpy(&out->interval, in, sizeof(struct lan_cnt_interval));

	return ONU_STATUS_OK;
}

/** The lan_counter_reset function is used to reset the OCTRLL-based
    counters.
*/
enum onu_errorcode lan_counter_reset(struct onu_device *p_dev,
				     const struct lan_cnt_interval *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_counter_reset", 2279, "param->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;	/*@ #FAITHFUL D-wave3: oracle @0x48210 */
	}

	onu_interval_counter_update(ctrl, (uint16_t)param->index,
				    LAN_COUNTER, param->reset_mask,
				    (param->curr != 0),
				    false,	/*@ fec_tick: ORACLE @0x4823C */
				    NULL);	/*@ #FAITHFUL D-wave3: oracle @0x48214 */

	return ONU_STATUS_OK;
}

/*@* The function is used to read the LAN-based counter thresholds.
*/
enum onu_errorcode lan_counter_threshold_get(struct onu_device *p_dev,
					     const struct lan_port_index *in,
					     struct lan_cnt_threshold *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		/*@ #FAITHFUL-999zzzzt7 (W325 W4-§23): ORACLE @0x46664-0x46690 prints the assertion text through
		   onu_debug_print(ONU_DBG_ERR, ...) ($LC44 @.rodata 0x12b14) and returns -5 with `out`
		   UNTOUCHED. Ours zeroed all 372 B here and printed nothing. The zeroing moves to the
		   CLI wrapper cli_lan_counter_threshold_get (DEVIATIONS A21's shape: the handler stays
		   byte-faithful, the wrapper stops formatting kernel stack); the ioctl path returns the
		   io_buf residue exactly as stock does. */
		ONU_DEBUG_ASSERT751("lan_counter_threshold_get", 2297, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(	&out->threshold,
		&ctrl->lan_cnt[0][ONU_COUNTER_THRESHOLD][in->index],
		sizeof(struct lan_cnt_val));

	out->index = in->index;

	return ONU_STATUS_OK;
}

/** The lan_counter_threshold_set function is used to write the LAN-based
    counter thresholds.
*/
enum onu_errorcode lan_counter_threshold_set(struct onu_device *p_dev,
					     const struct lan_cnt_threshold *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_counter_threshold_set", 2316, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &ctrl->lan_cnt[0][ONU_COUNTER_THRESHOLD][in->index],
	     &in->threshold,
	     sizeof(struct lan_cnt_val));

	return ONU_STATUS_OK;
}

/*@* The function is used to read the LAN-based counter threshold crossing
    alarms (TCA).
*/
enum onu_errorcode lan_tca_get(	struct onu_device *p_dev,
				const struct uni_port_id *in,
				struct lan_tca *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->uni_port_id >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_tca_get", 2337, "in->pport >= ONU_LAN_MAX");
		/* clear the WHOLE 372-byte payload, echo included — the old
		   sizeof(struct lan_cnt_val) left the pport slot as stale io_buf */
		memset(out, 0x00, sizeof(struct lan_tca));
		return ONU751_VALUE_RANGE_ERR;
	}

	/* echo the requested port at out+0, then the counter block at out+4 */
	out->pport = in->uni_port_id;

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &out->tca,
	     &ctrl->lan_cnt[1][ONU_COUNTER_THRESHOLD][in->uni_port_id],
	     sizeof(struct lan_cnt_val));

	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-999q (task #161) -- the LOGICAL->PHYSICAL LAN port map, and the 6th getter.
   ORACLE lan_cnt_update @0x49838 (1604 B): `0x49884 lbu $3,-0x226($3)` with the base biased
   `lui $2,0x1` + `addu` reads *(u8*)(ctrl + 0xFDDA + index) -- the portmap array. It is
   stored to sp+0x190 in the DELAY SLOT of `beqz $4,0x49940` @0x49890, i.e. UNCONDITIONALLY
   on both arms of the curr branch, which is why we compute it before the curr test.
   ctrl+0xFDD9 is a u8 count (clamped to 11 by onu_portmap_set @0x1f318) and ctrl+0xFDDA[]
   the 11-entry map -- the 12-byte FIO_ONU_PORTMAP_GET/_SET blob. Our port models that with
   the file-static onu_lport2pport (drv_onu_abi751_stubs.c), default {cnt=4, 0,1,2,3} taken
   from the live unit's own `onu onupg`, which is the identity map.
   ⚠ THE ORACLE INDIRECTS, IT DOES NOT SUBTRACT FROM THE RAW INDEX. `3 - map[index]` and
   `3 - index` coincide ONLY under the identity map and diverge after any PORTMAP_SET, so the
   indirection is ported literally rather than folded to `3 - index`. */
/*@ #FAITHFUL-999zzzzm7: `struct onu_portmap' + `extern onu_lport2pport' MOVED UP, to just
   above lan_port_ingress_loop_enable -- lan_loop_cfg_set needs them too and it comes first.
   A C struct tag cannot be re-declared at file scope, so this is a move, not a copy. */
extern enum onu_errorcode lan_egress_discard_total(struct onu_control *ctrl, uint8_t uni,
						   void *out8);

enum onu_errorcode lan_cnt_update(struct onu_control *ctrl,
				  const uint8_t index,
				  const uint64_t reset_mask,
				  const bool curr,
				  void *p_data)
{
	struct octrll_counter octrll_cnt;
	struct ictrll_counter ictrll_cnt;
	struct mac_counter mac_cnt;
	struct sce_lan_counter sce_cnt;
	struct lan_cnt_val *lan_data = (struct lan_cnt_val *)p_data;
	uint64_t *dest, *threshold, *shadow, *tca;
	uint64_t *src;
	uint64_t egr_disc = 0;
	uint8_t i, k, ret = 0;
	uint8_t lport, phys;

	if (index >= ONU_GPE_MAX_ETH_UNI)
		return ONU751_VALUE_RANGE_ERR;

	/*@ #FAITHFUL-999q: ORACLE @0x49884 / @0x49894 -- resolve the physical lane BEFORE the
	   curr branch (the oracle's store sits in that branch's delay slot, so it is
	   unconditional). `phys` feeds ONLY the three per-port REGISTER-BLOCK getters; `lport`
	   feeds the two TABLE getters; the raw `index` feeds every DESTINATION. See the split
	   table above each call site.
	   ⚠ The oracle leaves the octrll arg UNMASKED (`subu $4,$4,$3` @0x498fc, no andi), so a
	   map entry > 3 yields a negative $a0 that octrll_counter_get's own `sltiu $2,$4,0x4`
	   rejects with -1. Ours is a uint8_t, so the same input wraps to 0xFC..0xFF and is
	   rejected by the same `>= ONU_GPE_MAX_ETH_UNI` bound -> identical outcome (src=shadow),
	   reached differently. ictrll/eim ARE masked in the oracle (`andi $4,$4,0xff` @0x49a24,
	   @0x49bf0), which a uint8_t gives us for free. */
	lport = onu_lport2pport.map[index];
	phys  = (uint8_t)(3u - lport);

	if (curr)
		k = ctrl->current_counter ? 1 : 0;
	else
		k = ctrl->current_counter ? 0 : 1;

	if (curr) {
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].tx;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].tx;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].tx;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].tx;
		/*@ ORACLE @0x49908: $a0 = 3 - map[index]  (`subu $4,$4,$3` @0x498fc) */
		src = octrll_counter_get(phys, &octrll_cnt) != 0 ?
				shadow : (uint64_t *) &octrll_cnt;
		for (i = 0; i < sizeof(octrll_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].rx;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].rx;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].rx;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].rx;
		/*@ ORACLE @0x49a38: $a0 = (3 - map[index]) & 0xff */
		ictrll_counter_get(phys, &ictrll_cnt);
		/*@ ORACLE @0x49a48: $a0 = map[index] RAW -- the portmap indirection WITHOUT
		   the inversion (`lbu $4,0x190($sp)` @0x49a40, no subu follows; both delay-slot
		   and next-insn writes target $23/$21, not $4). This is an IQM QUEUE number
		   (callee: iqm + (a0<<5) + 0x2c), not a port, so it is not inverted.
		   ⚠ AND IT DIFFERS FROM lan_total_counter_get, which passes the RAW ioctl index
		   here (`lw $4,0x0($17)` @0x45484, itself a delay slot). Two sibling functions,
		   two spellings; both ported as the oracle writes them, not unified. */
		ictrll_cnt.buffer_overflow =
			(uint64_t)iqm_iqueue_discard_counter_get((uint32_t)lport);
		src = (uint64_t *) &ictrll_cnt;
		for (i = 0; i < sizeof(ictrll_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].sce;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].sce;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].sce;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].sce;
		src = sce_lan_cnt_get(ctrl, index, &sce_cnt) != 0 ?
				shadow : (uint64_t *) &sce_cnt;
		for (i = 0; i < sizeof(sce_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].mac;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].mac;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].mac;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].mac;
		/*@ ORACLE @0x49c04: $a0 = (3 - map[index]) & 0xff */
		eim_mac_cnt_get(phys, &mac_cnt);
		src = (uint64_t *) &mac_cnt;
		for (i = 0; i < sizeof(mac_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		/*@ 🔴 #FAITHFUL-999q -- THE ENTIRE 5th COUNTER BLOCK, ABSENT BEFORE THIS PATCH.
		   The oracle makes **5** onu_counter_value_update calls here (0x499ac, 0x49a94,
		   0x49b6c, 0x49c4c, **0x49d0c**); we made 4. The 5th accumulates ONE slot fed by
		   a 6th getter -- the anon @0x452b8 that our tree already implements as
		   lan_egress_discard_total (same jal target as lan_total_counter_get's @0x454c4).
		   ⭐ The storage ALREADY EXISTED and was never filled: struct lan_cnt_val's last
		   member `tx_drop_events` sits at +0x168, and 14+7+9+15+1 = 46 u64 = 0x170 =
		   exactly the oracle's per-port stride (`addiu $7,$zero,0x2e` @0x49dec = 46 reset
		   slots; memcpy len 0x170). Our lan_cnt[2][3][4] therefore already lands on every
		   oracle address -- ACC 0xC000, THRESHOLD 0xC5C0, SHADOW 0xCB80, bank +0x1140.
		   Same shape as #155: no new storage needed, only the missing write.
		   ⚠ `movn $18,$19,$2` @0x49cec moves WHEN $2 IS NONZERO, so a FAILED getter
		   selects the shadow -- identical to the octrll arm above. (movn, not movz: the
		   sense is the opposite of the movz trap recorded in CLAUDE.md.)
		   a1 = map[index] (`lbu $5,0x190($sp)` @0x49c94), the table index, not inverted. */
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].tx_drop_events;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].tx_drop_events;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].tx_drop_events;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].tx_drop_events;
		src = lan_egress_discard_total(ctrl, lport, &egr_disc) != ONU_STATUS_OK ?
				shadow : &egr_disc;
		ret |= onu_counter_value_update(&dest[0], threshold[0], &tca[0],
						&shadow[0], src[0]);

		/*@ #FAITHFUL-999q: ORACLE @0x49d2c passes `addiu $6,$sp,0x190` = the MAPPED byte
		   (a3 = 1 byte, `addiu $7,$zero,0x1` @0x49d30 is that jal's delay slot), NOT the
		   raw index. Identical under the identity map; correct under any other. */
		if (ret)
			event_add(ctrl, ONU_EVENT_LAN_TCA,
				  &lport, sizeof(lport));
	}
	if (p_data) {
		memcpy(lan_data, &ctrl->lan_cnt[k][ONU_COUNTER_ACC][index],
		       sizeof(struct lan_cnt_val));
	}
	/*@ 🔴🔴 #151-SIBLINGS (999p) — THE WORST OF THE FIVE, AND THE ONLY ONE WHERE THE SHIFT
	   WAS ACTUALLY WRONG RATHER THAN MERELY UNFAITHFUL.
	   (a) NO `if (curr)` GATE. ORACLE @0x49838: the real curr branch is
	       `beqz $4,0x49940` @0x49890 ($4 = `lbu 0x1fb($sp)` = curr); its arm computes the
	       complement bank (`sltiu $2,$2,0x1` @0x49968) and `j 0x49d48` @0x49978 — the DATA
	       test, both of whose arms converge on the reset loop head @0x49DE4. So stock DOES
	       clear the previous interval and we silently did nothing.
	       ⚠ DO NOT mistake `beqz $2,0x49e44` @0x49870 for the curr branch: $2 there is
	       `sltiu $2,$22,0x4` @0x49844, the UNI index bounds check, and 0x49E44 is the
	       `addiu $18,$zero,-0x5` range-error exit. curr is merely loaded in its delay slot.
	       I misread exactly that branch once before checking it.
	   (b) `1ULL << i`, NOT `1 << i`. This loop runs to **46** slots (oracle
	       `addiu $7,$zero,0x2e` @0x49DEC, memcpy len 0x170 = 46*8), so for i >= 31 the old
	       `1 << i` was undefined — and on MIPS `sllv` uses only the low 5 bits of the shift,
	       so slots 32..45 ALIASED mask bits 0..13: resetting slot 0 also zeroed slot 32, and
	       slots 32..45 could never be reset at all. The oracle does a real 64-bit shift
	       (`srlv`/`sllv` pair with the `andi $5,$2,0x20` high-half select @0x49DFC). */
	dest = (uint64_t *) &ctrl->lan_cnt[k][ONU_COUNTER_ACC][index];
	tca = (uint64_t *) &ctrl->lan_cnt[1][ONU_COUNTER_THRESHOLD][index];
	for (i = 0; i < sizeof(struct lan_cnt_val) / sizeof(uint64_t); i++) {
		if (reset_mask & (1ULL << i)) {
			dest[i] = 0;
			tca[i] = 0;
		}
	}

	return ret ? ONU_STATUS_TCA : ONU_STATUS_OK;
}

/** The wol_cfg_set function is used to provide basic configurations of
   per-port WoL functionality of the Ethernet interface hardware module.
*/

/** Hardware Programming Details
   This function is available only for ports that use the on-chip GPHY.
   - index: Selects the port to be configured; the selected UNI port
		     must be configured as a GPHY or EPHY port.
		     The index defines the MDIO address that is used
		     to configure the WoL function.
   - MAC address: A MAC address must always be configured if the WoL function
                  shall be used.
      - WOLAD10.AD0 = wol_addr(0)
      - WOLAD10.AD1 = wol_addr(1)
      - WOLAD32.AD2 = wol_addr(2)
      - WOLAD32.AD3 = wol_addr(3)
      - WOLAD54.AD4 = wol_addr(4)
      - WOLAD54.AD5 = wol_addr(5)
   - Password: The password is optional. If no password shall be used, an
               all-zero password shall be programmed.
      - WOLPW10.PW0 = wol_password(0)
      - WOLPW10.PW1 = wol_password(1)
      - WOLPW32.PW2 = wol_password(2)
      - WOLPW32.PW3 = wol_password(3)
      - WOLPW54.PW4 = wol_password(4)
      - WOLPW54.PW5 = wol_password(5)
   - Password enable: If (wol_password_en == If false), set WOLPWnn to
                     all-zero and ignore the values given by wol_password.
   - wol_interrupt_en: t.b.d.
*/
enum onu_errorcode wol_cfg_set(struct onu_device *p_dev,
			       const struct wol_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	struct gphy_fw_version fw_ver;
	int8_t phy_addr;
	uint32_t mask;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("wol_cfg_set", 2491, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get())		/*@ ctrl+0xFDEC @0x45560; #FAITHFUL-999zzzzw5 (W396) */
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_en_fct[param->index] == NULL)	/*@ the slot @0x45584 */
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_cfg[param->index].mode != LAN_MODE_GPHY &&
	    ctrl->lan_port_cfg[param->index].mode != LAN_MODE_EPHY)
		return LAN_STATUS_NO_SUPPORT;

	phy_addr = phy_addr_get(ctrl, param->index);

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return LAN_STATUS_NO_SUPPORT;

	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw_ver);
	if (ret != ONU_STATUS_OK)
		return ret;

	if (fw_ver.major < GPHY_FW_MAJOR_NUM_WOL_SUPPORT)
		return LAN_STATUS_NO_SUPPORT;

	/* configure WOL interrupt*/
	if (is_falcon_chip_a1x()) {
		mask = param->index & 0x2 ? EIM_EIM_IER_A1X_GPHY1_IEN_EN :
					    EIM_EIM_IER_A1X_GPHY0_IEN_EN;
	} else {
		mask = param->index & 0x2 ? EIM_EIM_IER_A2X_GPHY1_IEN_EN :
					    EIM_EIM_IER_A2X_GPHY0_IEN_EN;
	}

	eim_central_interrupt_enable_set(
			param->wol_interrupt_en ? 0x0  : mask,
			param->wol_interrupt_en ? mask : 0x0);

	memcpy(&ctrl->lan_wol_cfg[param->index], param, sizeof(struct wol_cfg));

	ret = lan_phy_wol_cfg_apply(ctrl, param->index);

	return ret;
}

/*@* The wol_cfg_get function is used to read back the Wol
   configuration of the Ethernet interface hardware module.
*/
/** Hardware programming details: See wol_cfg_set.
*/
enum onu_errorcode wol_cfg_get(struct onu_device *p_dev,
			       const struct lan_port_index *in,
			       struct wol_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("wol_cfg_get", 2538, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get())		/*@ ctrl+0xFDEC @0x4673c; #FAITHFUL-999zzzzw5 (W396) */
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_en_fct[in->index] == NULL)	/*@ the slot @0x46764 */
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_cfg[in->index].mode != LAN_MODE_GPHY &&
	    ctrl->lan_port_cfg[in->index].mode != LAN_MODE_EPHY &&
	    ctrl->lan_port_cfg[in->index].mode != LAN_MODE_RGMII_MAC)
		return LAN_STATUS_NO_SUPPORT;

	memcpy(out, &ctrl->lan_wol_cfg[in->index], sizeof(struct wol_cfg));

	return ONU_STATUS_OK;
}

/** The wol_status_get function provides a summary of status information
   that is available per port for the Wol function.
*/
/** Hardware Programming Details
   This function is available only for ports that use the on-chip GPHY.
   The per-port status information is read from the following hardware
   registers:
   - index: Selects the UNI port to be configured; the selected UNI
		     port must be configured as a GPHY or EPHY port.
		     The index defines the MDIO address that is used
		     to configure the WoL function.
   - wol_sts: Read the PHY's interrupt status register (t.b.d.).
*/
enum onu_errorcode wol_status_get(struct onu_device *p_dev,
				  const struct lan_port_index *in,
				  struct wol_status *out)
{
	(void)p_dev;
	(void)in;

	memset(out, 0x00, sizeof(*out));

	return ONU_STATUS_NOT_IMPLEMENTED;
}

/** The mdio_data_read function provides read access to an external or
   internal Ethernet PHY.
*/
/** Hardware Programming Details
   The information is read from the following hardware registers:
   - addr_dev: selected device address
   - addr_reg: selected register address
   - data: read data
*/
enum onu_errorcode mdio_data_read(struct onu_device *p_dev,
				  const struct mdio *in,
				  struct mdio_read *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mdio_access(ctrl, in->addr_dev, in->addr_reg,
				0, 0, &out->data);
}

/** The mdio_data_write function provides write access to an external or
   internal Ethernet PHY.
*/

/** Hardware Programming Details
   - addr_dev: selected device address
   - addr_reg: selected register address
   - data: data to be written
*/
enum onu_errorcode mdio_data_write(struct onu_device *p_dev,
				   const struct mdio_write *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mdio_access(ctrl, param->addr_dev, param->addr_reg,
				0xFFFF, param->data, NULL);
}

/** The mdio_enable function is used to enable the
	internal and/or external MDIO bus interface.
*/

/** Hardware Programming Details
   - mode == MDIO_INTERNAL: enable only the internal MDIO bus,
				  do not touch the MDIO pin configuration
   - mode == MDIO_EXTERNAL: enable the internal MDIO bus and enable
				  the MDIO pins (MDIO, MDC)
*/
enum onu_errorcode mdio_enable(struct onu_device *p_dev,
			       const struct mdio_en *param)
{
	(void)p_dev;

	switch (param->mode) {
	case MDIO_EXTERNAL:
		sys_eth_ext_phy(true, SYS_ETH_EXTPHYC_CLKSEL_F25);
		/*@ #FAITHFUL-FIX(fallthrough marker) — INTENTIONAL, verified per-site; emits NO code. */
		fallthrough;
	case MDIO_INTERNAL:
		sys_eth_hw_activate(SYS_ETH_ACT_MDIO);
		break;
	default:
		return ONU751_VALUE_RANGE_ERR;
	}

	return ONU_STATUS_OK;
}

/** The mdio_disable function is used to disable the
	internal and/or external MDIO bus interface.
*/

/*@* Hardware Programming Details
   - mode == MDIO_INTERNAL: gate the MDIO module clock (ltq_sysctl_clkdis(1, 0x80))
   - mode == MDIO_EXTERNAL: release the external-PHY pins (sys_eth_ext_phy(0, 1)) AND then gate the MDIO
				  clock exactly as MDIO_INTERNAL does
   #FAITHFUL-PORT(473 mdio disable fallthrough) — 999zzzzzzzzz882, V2 §7b / W584: mdio_disable @0x484c8, mode 1
   calls sys_eth_ext_phy @0x484e8 and falls into 0x484f0 = the mode-0 block's ltq_sysctl_clkdis @0x484f4 — the
   mirror of mdio_enable's fall-through above. The old text here ("do not touch the internal MDIO bus") was the
   4.5.0 description and 7.5.1 does the opposite.
*/
enum onu_errorcode mdio_disable(struct onu_device *p_dev,
				const struct mdio_dis *param)
{
	(void)p_dev;

	switch (param->mode) {
	case MDIO_EXTERNAL:
		sys_eth_ext_phy(false, SYS_ETH_EXTPHYC_CLKSEL_F25);
		/*@ #FAITHFUL-FIX(fallthrough marker) — INTENTIONAL (473 mdio disable fallthrough); emits NO code. */
		fallthrough;
	case MDIO_INTERNAL:
		sys_eth_hw_clk_disable(SYS_ETH_CLKCLR_MDIO_CLR);
		break;
	default:
		return ONU751_VALUE_RANGE_ERR;
	}

	return ONU_STATUS_OK;
}



/** The mdio_data_read function provides read access to an external or
   internal Ethernet PHY.
*/
enum onu_errorcode mmd_data_read(struct onu_device *p_dev,
				  const struct mmd *in,
				  struct mmd_read *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mmd_access(ctrl, in->addr_dev, in->mmd_sel,
		in->mmd_addr, 0, 0, &out->data);
}

/** The mdio_data_write function provides write access to an external or
   internal Ethernet PHY.
*/

/** Hardware Programming Details
   - addr_dev: selected device address
   - addr_reg: selected register address
   - data: data to be written
*/
enum onu_errorcode mmd_data_write(struct onu_device *p_dev,
				   const struct mmd_write *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mmd_access(ctrl, param->addr_dev, param->mmd_sel,
		param->mmd_addr, 0xFFFF, param->data, NULL);
}


enum onu_errorcode lan_mdio_access(struct onu_control *ctrl,
				   const int8_t a_dev,
				   const uint8_t a_reg,
				   uint16_t mask_clear,
				   uint16_t mask_set,
				   uint16_t *data)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t reg_data = 0;

	if (a_dev == ONU_LAN_MDIO_ADDR_NULL) {
		if (data)
			*data = 0xFFFF;
		return ONU_STATUS_OK;
	}

	/* lock mdio access */
	_onu_lock_get(&ctrl->mdio_lock, "&ctrl->mdio_lock");
	while (1) {
		if (mask_clear || mask_set) {
			if (eim_mdio_data_read(a_dev, a_reg, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}

			reg_data = (reg_data & ~mask_clear) | mask_set;

			if (eim_mdio_data_write(a_dev, a_reg, reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
		} else if (data) {
			if (eim_mdio_data_read(a_dev, a_reg, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
		} else {
			ret = ONU_STATUS_ERR;
			break;
		}

		if (data)
			*data = reg_data;

		break;
	}
	/* unlock mdio access */
	onu_lock_release(&ctrl->mdio_lock);

	return ret;
}


enum onu_errorcode lan_mmd_access(struct onu_control *ctrl,
				   const int8_t a_dev,
				   const uint8_t mmd_sel,
				   const uint16_t mmd_addr,
				   uint16_t mask_clear,
				   uint16_t mask_set,
				   uint16_t *data)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t reg_data = 0;
	uint16_t mmd_ctrl;
	/* autopoll disabling */
	bool do_restore = false;
#ifdef CONFIG_WITH_FALCON_A2X
	uint8_t port_id;
	uint32_t restore_val;
#endif

	if (a_dev == ONU_LAN_MDIO_ADDR_NULL) {
		if (data)
			*data = 0xFFFF;
		return ONU_STATUS_OK;
	}

	/* lock mdio access */
	_onu_lock_get(&ctrl->mdio_lock, "&ctrl->mdio_lock");
#ifdef CONFIG_WITH_FALCON_A2X
	if (is_falcon_chip_a2x()) {
		if (!eim_phy_autopoll_force_current(a_dev,
				&port_id, &restore_val))
			do_restore = true;
	}
#endif
	while (1) {
		mmd_ctrl = mmd_sel | (0<<14); /* function "address" = 00b */
		if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_CTRL, mmd_ctrl) != 0) {
			ret = ONU_STATUS_ERR;
			break;
		}
		if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_DATA, mmd_addr) != 0) {
			ret = ONU_STATUS_ERR;
			break;
		}
		mmd_ctrl = mmd_sel | (1<<14); /* function "data" = 01b */
		if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_CTRL, mmd_ctrl) != 0) {
			ret = ONU_STATUS_ERR;
			break;
		}
		if (mask_clear || mask_set) {
			if (eim_mdio_data_read(a_dev, MDIO_PHY_MMD_DATA, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
			reg_data = (reg_data & ~mask_clear) | mask_set;
			if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_DATA, reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
		} else if (data) {
			if (eim_mdio_data_read(a_dev, MDIO_PHY_MMD_DATA, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
			*data = reg_data;
		} else {
			ret = ONU_STATUS_ERR;
			break;
		}
		break;
	}

#ifdef CONFIG_WITH_FALCON_A2X
	if (is_falcon_chip_a2x() && do_restore) {
		eim_phy_autopoll_restore_settings(port_id, restore_val);
	}
#endif
	/* unlock mdio access */
	onu_lock_release(&ctrl->mdio_lock);

	return ret;
}

enum onu_errorcode lan_port_capability_cfg_set(struct onu_device *p_dev,
					       const struct
					       lan_port_capability_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	int8_t phy_addr;

	/*@ #FAITHFUL-999zzzzw5 (W396): 7.5.1 tests ctrl+0xFDEC FIRST (@0x44458, -0x177c via $18 @0x447bc) — ours had no
	   gate at all — and its three -5 exits print the assert texts $LC13 / $LC27 / $LC28 (lines 0xa76/0xa77/0xa79). */
	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_set", 2678, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->full_duplex == false && param->half_duplex == false) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_set", 2679, "!param->full_duplex && !param->half_duplex");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->mbit_10 == false &&
	    param->mbit_100 == false &&
	    param->mbit_1000 == false) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_set", 2681, "!param->mbit_10 && !param->mbit_100 && !param->mbit_1000");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*@ #FAITHFUL-999zzzzgj: 7.5.1 also rejects a capability set that does not
	   ADVERTISE the mode the port is configured for. Ours accepted those.
	   Oracle lan_port_capability_cfg_set @0x44428 (964 B against our 632):
	     44570  lw $8,-0x1dc($7)   beqz -> skip BOTH checks   (enable gate)
	     4457c  lw $7,-0x1d0($7)   speed mode, tested 1 / 2 / 4
	     445f0  lw $4,-0x1d8($4)   duplex mode, tested 1 / 2
	   each failing arm printing at level 2 and returning -0x177f (-6015).
	   ⭐ THE ORACLE GROUPS PER-PORT STATE IN ONE 260-BYTE CONTEXT (index scaled
	   `sll $5,$3,0x6` then `+ $3` then `<<2` = idx*65*4) where we keep several
	   parallel arrays -- lan_port_cfg[4] stride 40, then lan_loop_cfg,
	   lan_link_status, lan_force_link. There is no struct of ours to match, so
	   this maps by MEANING, which is CLAUDE.md's rule for exactly this case.
	   ⭐⭐ AND OUR OWN ENUMS CONFIRM THE DECODE INDEPENDENTLY: the mapping was
	   derived from which capability bit each arm tests (`bnez` on mbit_10 /
	   mbit_100 / mbit_1000 and on full_duplex / half_duplex), and
	   drv_onu_types.h then assigns exactly those numbers --
	   LAN_MODE_SPEED_10 = 1, _100 = 2, _1000 = 4; LAN_PHY_MODE_DUPLEX_FULL = 1,
	   _HALF = 2. The two speed values with no capability bit, 200 (3) and
	   2500 (5), are precisely the ones the oracle's chain skips.
	   ✅ The EEE arm ($LC31 @0x44688) IS ported now, by 999zzzzhg below — see the
	   decode there. ⚠ THIS PARAGRAPH USED TO SAY IT "warns rather than rejecting"
	   AND THAT WAS WRONG: it is true that the arm never sets -6015, but the
	   epilogue @0x447c4 is `move $2,$18` and $18 was already -0x1776 (-6006), so
	   it DOES reject. Right observation, wrong conclusion, and it justified
	   leaving a real behavioural gap in place. The half that WAS right is the
	   part that mattered: its condition is about the MDIO data rate, not a
	   blanket refusal, and ours was a blanket refusal.
	   #FAITHFUL-PORT(473 capability gate order) — 999zzzzzzzzz882, V2 §3 / W583: THE GATE IS THE STORED
	   MODE, AND IT REJECTS. The `lw $8,-0x1dc' @0x44570 above is the wire copy's +0x10 = `mode' (written
	   by lan_port_cfg_set's 0x34-byte store; ours keeps it verbatim in lan_port_cfg[].mode), and its
	   `beqz' goes to 0x447bc = -6012 (LAN_STATUS_NOT_INITIALIZED), not past the checks. 7.5.1 never reads
	   uni_port_en (cfg+4) in this function; the "enable gate" reading was wrong. Once mode != 0 the
	   speed/duplex checks run unconditionally. */
	if (ctrl->lan_port_cfg[param->index].mode == LAN_MODE_OFF)
		return LAN_STATUS_NOT_INITIALIZED;	/*@ @0x44574 -> @0x447bc */
	{
		const struct lan_port_cfg *pcfg =
			&ctrl->lan_port_cfg[param->index];
		bool ok = true;

		switch (pcfg->speed_mode) {
		case LAN_MODE_SPEED_10:
			ok = (param->mbit_10 != 0);
			break;
		case LAN_MODE_SPEED_100:
			ok = (param->mbit_100 != 0);
			break;
		case LAN_MODE_SPEED_1000:
			ok = (param->mbit_1000 != 0);
			break;
		default:
			break;		/* AUTO/200/2500: no capability bit, no check */
		}
		if (!ok) {
			ONU_DEBUG_ERR("Speed Mode mismatch against config");
			return LAN_STATUS_CONFIG_CONFLICT;
		}

		switch (pcfg->duplex_mode) {
		case LAN_PHY_MODE_DUPLEX_FULL:
			ok = (param->full_duplex != 0);
			break;
		case LAN_PHY_MODE_DUPLEX_HALF:
			ok = (param->half_duplex != 0);
			break;
		default:
			break;		/* AUTO: no check */
		}
		if (!ok) {
			ONU_DEBUG_ERR("Duplex Mode mismatch against config");
			return LAN_STATUS_CONFIG_CONFLICT;
		}
	}

	/*@ 🔴 #FAITHFUL-999zzzzhg: WE REFUSED EEE OUTRIGHT; 7.5.1 ALLOWS IT AT THE RIGHT MDIO
	   CLOCK RATE AND ONLY REFUSES AT THE WRONG ONE. Ours was also SILENT about it.
	   Oracle lan_port_capability_cfg_set @0x44428, decoded instruction by instruction:
	     44658  lwl/lwr $2,0x20($16)      param->eee  (index + 7 flags = +0x20, and our
	                                      struct agrees field-for-field)
	     44660  beqz $2, 0x446a0          eee == 0 -> skip the whole arm
	     44668  jal eim_mdio_clock_rate_get
	     44670  addiu $3,$zero,0x1
	     44674  bne $2,$3, 0x44688        rate != 1 -> print and reject
	     4468c  jal onu_debug_print       level 2, $LC31
	     44694  j 0x447c4                 the epilogue
	   and the epilogue @0x447c4 is `move $2,$18` with $18 = -0x1776 loaded back at
	   @0x44654, so the REJECT CODE IS -6006 = LAN_STATUS_NO_SUPPORT — the same code we
	   already returned. Only the CONDITION and the MESSAGE were wrong.
	   ⇒ At rate 1 the oracle FALLS THROUGH and EEE proceeds to the advertise path, which
	   we already implement (lan_phy_capability_cfg_apply sets the MMD_EEE_AN_ADV_* bits
	   from param->eee). Our blanket refusal made that code unreachable.
	   🔴 AND THE PRIOR NOTE IN THIS FUNCTION WAS WRONG ABOUT THE ORACLE — corrected below
	   where it stands. It read: "it prints and jumps into the epilogue WITHOUT setting
	   -6015, i.e. it WARNS rather than rejecting". The first half is right and the
	   conclusion does not follow: the epilogue returns $18, which was ALREADY -6006, so
	   the arm rejects. A deviation note that explains what the oracle does is a claim
	   about the oracle and needs the same evidence as any other. */
	/*@ #FAITHFUL-PORT(473 capability gate order): no PHY is -6006, silently, and it is tested BEFORE eee —
	   `lb $19,-0x1e1' @0x44648, `beq $19,-1' @0x44650 with `addiu $18,$zero,-0x1776' in its delay slot. Ours
	   returned 0 ("nothing to advertise") after the eee test. */
	phy_addr = phy_addr_get(ctrl, param->index);
	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return LAN_STATUS_NO_SUPPORT;

	if (param->eee && eim_mdio_clock_rate_get() != MDIO_MODE_SPEED_M976) {
		ONU_DEBUG_ERR("can't enable EEE, wrong MDIO data rate");
		return LAN_STATUS_NO_SUPPORT;
	}

	if (memcmp(&ctrl->lan_port_capability_cfg[param->index],
		   param, sizeof(*param)) == 0)
		return ONU_STATUS_OK;

	/*@ #FAITHFUL-PORT(473 capability gate order): the PHY settings are applied only while the port is
	   enabled (`lbu -0x210' @0x446e4 = lan_port_en_status[]); a helper failure returns its rc with nothing
	   stored (@0x44700). The store and the autoneg restart below run either way. */
	if (ctrl->lan_port_en_status[param->index]) {
		ret = lan_phy_capability_cfg_apply(ctrl, phy_addr, param);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	memcpy(&ctrl->lan_port_capability_cfg[param->index],
	       param, sizeof(struct lan_port_capability_cfg));

	/* restart auto-negotiation */
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
			      0, MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART, NULL);

	return ret;
}

enum onu_errorcode lan_port_capability_cfg_get(struct onu_device *p_dev,
					       const struct lan_port_index *in,
					       struct
					       lan_port_capability_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t index;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_get", 2742, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	index = in->index;

	memcpy(out, &ctrl->lan_port_capability_cfg[in->index],
	       sizeof(struct lan_port_capability_cfg));

	out->index = index;

	return ONU_STATUS_OK;
}

/*@ (lan_gphy_led_init, a 4.5.0 helper with no 7.5.1 counterpart — no such symbol in the oracle — is deleted by
   #FAITHFUL-999zzzzw4 now that lan_cfg_set, its only caller, no longer calls it; W391 §5) */

/*@ (lan_phy_status_get, lan_phy_status_get_a1x and lan_phy_status_get_a2x -- 4.5.0 helpers whose only callers were the
   4.5.0 gphy/rxmii status callbacks -- are deleted by #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894: every PHY type now polls
   through lan_phy_poll, 7.5.1's anon@0x47408.) */

enum onu_errorcode lan_phy_interrupt_enable_set(struct onu_control *ctrl,
						const uint8_t port_num,
						const uint16_t clear,
						const uint16_t set)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	int8_t phy_addr = phy_addr_get(ctrl, port_num & 0x3);

	/* read IMASK register*/
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_IMASK, clear, set, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	return ret;
}

STATIC enum onu_errorcode lan_phy_loop_enable_set(struct onu_control *ctrl,
		const int8_t phy_addr, const bool fe, const bool ne)
{
	enum onu_errorcode ret;

	uint16_t set = 0;
	
	if (ne == true && fe == true)
		return LAN_STATUS_NO_SUPPORT;
	if (fe == true)
		set = MDIO_PHY_CTL1_TLOOP_FETL;
	if (ne == true)
#ifdef STD_PHY_NE_LOOP
		return lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
					MDIO_PHY_MODE_CTRL_LOOPBACK,
					MDIO_PHY_MODE_CTRL_LOOPBACK,
					NULL);
	else
		return  lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
					MDIO_PHY_MODE_CTRL_LOOPBACK, 0, NULL);
#else
		set = MDIO_PHY_CTL1_TLOOP_NETL;
#endif
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_CTL1,
		MDIO_PHY_CTL1_TLOOP_MASK, set, NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) PHYCTL1 register modify failed!",
				phy_addr);
	}

	return ret;
}

STATIC enum onu_errorcode lan_phy_mode_control_set(struct onu_control *ctrl,
						   const int8_t phy_addr,
						   const enum lan_mode_speed
						   speed,
						   const enum lan_mode_duplex
						   duplex)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t clear = 0, set = 0;

	if (speed == LAN_MODE_SPEED_AUTO && duplex == LAN_PHY_MODE_DUPLEX_AUTO) {
		/* enable auto-negotiation */
		set |= MDIO_PHY_MODE_CONTROL_AUTONEG_ENABLE;
	} else {
		/* disable auto-negotiation */
		clear |= MDIO_PHY_MODE_CONTROL_AUTONEG_ENABLE;
		/* clear speed settings */
		clear |= MDIO_PHY_MODE_CONTROL_SPEED;
		switch (speed) {
		case LAN_MODE_SPEED_10:
			/* |= 0x0*/
			break;
		case LAN_MODE_SPEED_100:
			set |= MDIO_PHY_MODE_CONTROL_SPEED_100MBPS;
			break;
		case LAN_MODE_SPEED_1000:
			set |= MDIO_PHY_MODE_CONTROL_SPEED_1000MBPS;
			break;
		default:
			return ONU_STATUS_ERR;
		}
		/* clear duplex mode settings */
		clear |= MDIO_PHY_MODE_CONTROL_DUPLEX;
		switch (duplex) {
		case LAN_PHY_MODE_DUPLEX_FULL:
			set |= MDIO_PHY_MODE_CONTROL_DUPLEX_FULL;
			break;
		case LAN_PHY_MODE_DUPLEX_HALF:
			/* |= 0x0*/
			break;
		default:
			return ONU_STATUS_ERR;
		}
	}
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
				clear, set, NULL);
	if (ret != 0) {
		ONU_DEBUG_ERR("MDIO(%d) mode control register modify failed!",
			      phy_addr);
		return ret;
	}

	/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 5: 7.5.1's phy_mode_control_set @0x42354 writes reg 0
	   only and returns (`move $2,$zero' @0x423e8). The GCTRL multiport / CTL2 PSCL errata that followed here are
	   phy_lantiq_cfg_set below, which the en_fct's PHY-init gates on phy_is_lantiq and on cap.mbit_1000. */
	return ret;
}

/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 4: 7.5.1's phy_lantiq_cfg_set @0x42420 (192 B), called
   only by the PHY-init (lan_phy_init) when phy_is_lantiq returned 0, rc IGNORED by the caller (@0x4898c). Re-read
   2026-09-27: GCTRL (reg 9) clr 0 set (mbit_1000 ? 0x400 : 0) (`andi $6,0xff' + `beqz' @0x42424/0x42438, reg 9
   @0x42458), rc -> return it (@0x42464) -- with mbit_1000 == 0 that is clr = set = 0 and no out pointer, which
   lan_mdio_access, like phy_mdio_access, refuses with -1 and no bus cycle, so nothing else happens; FW version read
   into a stack word (@0x42474), rc NOT tested; major (`ext 24,7' @0x42480) < 4, or major == 4 (`andi 0x7f00 == 0x400'
   @0x42494) and minor (`lbu sp+0x19' @0x424a0) < 0x35 -> CTL2 (reg 0x14) clr 4 set 0 (@0x424c4) and return its rc; else
   return the FW-read rc.
   #FAITHFUL-FIX(phy fw word) (DEVIATIONS §C): 7.5.1 never writes the stack word itself -- phy_mdio_access stores the
   value only after a successful read (`sh' @0x41b50) -- so after a FAILED read the word is whatever the stack held. That
   slot is the one phy_is_lantiq filled with the Lantiq OUI 0x00969aac just before (same en_fct frame offset, V3 §5),
   whose top byte gives major 0 => 7.5.1 in practice PERFORMS the CTL2 write. Pre-zeroing (major 0) takes exactly that
   branch on a failed read and changes nothing on a successful one. NOT 0xffff (major 0x7f: the write would be skipped,
   the opposite of 7.5.1), and not "honour the rc" (also skips). */
STATIC enum onu_errorcode phy_lantiq_cfg_set(struct onu_control *ctrl, const int8_t phy_addr, const bool mbit_1000)
{
	struct gphy_fw_version fw;
	enum onu_errorcode ret;

	memset(&fw, 0, sizeof(fw));					/*@ #FAITHFUL-FIX(phy fw word) */
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_GCTRL, 0, mbit_1000 ? 0x400 : 0, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;
	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw);			/*@ rc not tested (@0x4247c) */
	if (fw.major < 4 || (fw.major == 4 && fw.minor < 0x35))
		return lan_mdio_access(ctrl, phy_addr, MDIO_PHY_CTL2, 0x04, 0x0, NULL);
	return ret;
}

STATIC enum onu_errorcode lan_phy_fw_ver_get(struct onu_control *ctrl,
					     const int8_t phy_addr,
					     struct gphy_fw_version *fw_ver)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	ret = lan_mdio_access(ctrl, phy_addr, MDIO_FWV, 0, 0,
			      (uint16_t *)fw_ver);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) FW version register get failed!",
			      phy_addr);
		return ret;
	}

	return ret;
}

STATIC enum onu_errorcode lan_phy_wol_cfg_apply(struct onu_control *ctrl,
						const uint8_t port_num)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	int8_t phy_addr = phy_addr_get(ctrl, port_num & 0x3);
	uint8_t i, check;
	struct wol_cfg *wol_cfg;
	uint16_t wol_ctrl;

	if((port_num & 0x3) >= ONU_GPE_MAX_ETH_UNI)
		return ONU_STATUS_ERR;

	wol_cfg = &ctrl->lan_wol_cfg[port_num & 0x3];

	check = 0;
	for (i = 0; i < ARRAY_SIZE(wol_cfg->wol_addr); i++) {
		check |= wol_cfg->wol_addr[i];
	}
	/* if not configured, exit! */
	if (check == 0)
		return ret;

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return ret;

	/* configure MAC address*/
	for (i = 0; i < ARRAY_SIZE(wol_cfg->wol_addr); i++ ) {
		ret = lan_mmd_access(ctrl, phy_addr,
				     MMD_WOL_SEL, MMD_ADDR_WOLAD0 + i,
				     0xFFFF, (uint16_t)wol_cfg->wol_addr[i],
				     NULL);
		if (ret != ONU_STATUS_OK)
			return ret;
	}
	/* configure WOL password*/
	for (i = 0; i < ARRAY_SIZE(wol_cfg->wol_password); i++ ) {
		ret = lan_mmd_access(ctrl, phy_addr,
				     MMD_WOL_SEL, MMD_WOLPW0 + i,
				     0xFFFF,
				     wol_cfg->wol_password_en ?
					(uint16_t)wol_cfg->wol_password[i] : 0,
				     NULL);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	/* configure WOL interrupt*/
	ret = lan_phy_interrupt_enable_set(
			ctrl, port_num,
			wol_cfg->wol_interrupt_en ? 0x0 : MDIO_IMASK_WOL,
			wol_cfg->wol_interrupt_en ? MDIO_IMASK_WOL : 0x0);
	if (ret != ONU_STATUS_OK)
		return ret;

	/* set WOL control register*/
	wol_ctrl  = MMD_WOLCTRL_EN;
	wol_ctrl |= wol_cfg->wol_password_en ? MMD_WOLCTRL_SPWD_EN : 0;

	ret = lan_mmd_access(ctrl, phy_addr,
			     MMD_WOL_SEL, MMD_ADDR_WOLCTRL,
			     0xFFFF, wol_ctrl,
			     NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	return ret;
}

/*@ #FAITHFUL-PORT(475 phy-type residual) — 999zzzzzzzzz8894, V3 item 3: the PHY-init arm of 7.5.1's en_fct anon@0x48720
   (@0x4888c-0x48b10), run by lan_port_en on enable when the port has an MDIO address (mdio != -1, `beq $19,-1'
   @0x48884) -- for EVERY interface type, whatever the hw-enable leaf returned. Returns ONU_STATUS_ERR on the first
   failure; the caller prints "LAN(%u) updating phy settings failed" and returns -1 (@0x48af8-0x48b10). Re-read
   2026-09-27, in order:
     1. onu_udelay(1500) @0x4889c; reg 0 read @0x488bc; up to 300 x { udelay(20) @0x48904; != 0xffff -> ready; re-read
        @0x488e0 } then "PHY not ready" (level 2 @0x488f4) and carry on -- 301 reads / 300 delays, as the loop below.
     2. phy_mode_control_set(mdio, cfg.speed, cfg.duplex) @0x4893c -> fail.
     3. phy_is_lantiq @0x4896c == 0 -> phy_lantiq_cfg_set(mdio, !!cap.mbit_1000 (P+0x9d+0x14)) @0x4898c, rc ignored.
     4. phy_lpi_rxckst_enable(mdio, !!cfg.lpi) @0x489a8 -> fail.   5. WoL anon@0x43d1c(ctrl, port) @0x489bc -> fail.
     6. phy_led_c_set(mdio, the common LED record's words 1..5 = P+0xc5..0xd5) @0x48a20 -> fail.
     7. for i = 0..2: phy_led_i_set(mdio, i, individual record i's words 2..5 = P+0xe1+24i..0xed+24i) @0x48a78 -> fail.
     8. cfg.speed == 0 && cfg.duplex == 0: the AN-advertisement wrapper anon@0x44398(mdio, cap) @0x48abc -> fail; reg 0
        clr 0 set 0x200 (autoneg restart) @0x48ae4 -> fail.
   The LED records are lan_common_led_cfg[] / lan_individual_led_cfg[] (drv_onu_gpe.c, oracle ctrl+0xFEB1 / 0xFEC9 +
   lport*292, i.e. P+0xc1 / P+0xd9) -- steps 3, 6 and 7 are what the 4.5.0 lan_phy_settings_update this replaces lacked
   (it ran the Lantiq errata unconditionally inside the mode-control write and aborted on them). */
/*@ the per-port LED records (drv_onu_gpe.c; oracle ctrl+0xFEB1 / 0xFEC9 + lport*292, 24 B each). External linkage for this
   one reader, typed exactly as the two definitions -- the onu_lport2pport pattern (an accessor would add an ours-only callee
   to the en_fct). */
extern uint32_t lan_common_led_cfg[4][6];
extern uint32_t lan_individual_led_cfg[4][3][6];

STATIC enum onu_errorcode lan_phy_init(struct onu_control *ctrl, const uint8_t port, const int8_t mdio)
{
	const struct lan_port_cfg *cfg = &ctrl->lan_port_cfg[port];
	const struct lan_port_capability_cfg *cap = &ctrl->lan_port_capability_cfg[port];
	const uint32_t *led_c = lan_common_led_cfg[port];
	uint16_t data, cnt = 300;
	uint32_t i;

	/* let the PHY boot up */
	onu_udelay(1500);
	do {
		lan_mdio_access(ctrl, mdio, MDIO_PHY_MODE_CTRL, 0, 0, &data);
		if (cnt-- == 0) {
			ONU_DEBUG_ERR("PHY not ready");
			break;
		}
		onu_udelay(20);
	} while (data == 0xffff);

	if (lan_phy_mode_control_set(ctrl, mdio, cfg->speed_mode, cfg->duplex_mode) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	if (phy_is_lantiq(ctrl, mdio) == ONU_STATUS_OK)
		(void)phy_lantiq_cfg_set(ctrl, mdio, cap->mbit_1000 != 0);
	if (phy_lpi_rxckst_enable(ctrl, mdio, cfg->lpi_enable != 0) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	if (lan_phy_wol_cfg_apply(ctrl, port) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	if (lan_phy_led_c_set(ctrl, mdio, led_c[1], led_c[2], led_c[3], led_c[4], led_c[5]) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	for (i = 0; i < 3; i++) {
		const uint32_t *led_i = lan_individual_led_cfg[port][i];

		if (lan_phy_led_i_set(ctrl, mdio, i, led_i[2], led_i[3], led_i[4], led_i[5]) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;
	}
	if (cfg->speed_mode == LAN_MODE_SPEED_AUTO && cfg->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO) {
		if (lan_phy_capability_cfg_apply(ctrl, mdio, cap) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;
		/* restart auto-negotiation */
		if (lan_mdio_access(ctrl, mdio, MDIO_PHY_MODE_CTRL, 0, MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART,
				    NULL) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;
	}
	return ONU_STATUS_OK;
}

/*@ #FAITHFUL-DEVIATION(lan watchdog orderly reboot) (W448, user decision 2026-09-24).
   ORACLE (lan_traffic_watchdog @0x4a0bc, called ONLY from onu_timer_exec_STUCK_WD @0x20f40, which re-arms
   timer 5 at 1000 ms; timer 5 is started once, by the first onu_line_enable_set(1) @0x1f164, and no
   onu_timer_stop site passes 5): the "LAN upstream traffic stuck" arm has NO enable flag -- it is live on
   every unit from line enable on. On a registered, link-up port it fires when the ICTRLL packet counter
   snapshot taken on the tick where BOTH EIM MAC error latches (toolong && ig_ovfl) were set is non-zero and
   unchanged one tick (1000 ms) later; it prints $LC68 at level 2 (@0x4a168) and spins (`j .` @0x4a170, nop
   slot) in the timer/onu-5 kthread until a hardware watchdog someone else armed resets the SoC.
   OURS: detection is the oracle's, unchanged (the gates, the snapshot/clear stores, the 1000 ms period, the
   string and its level). ONLY the spin is replaced, and whether a detection reboots is the user's choice:
     lan_traffic_wd_reboot = 1: print once, orderly_reboot() once (one-shot latch lan_traffic_wd_fired);
     lan_traffic_wd_reboot = 0 (DEFAULT): print, at most once a minute, and carry on.
   Either way the arm then falls through to the oracle's own not-stuck path (eim_mac_err_status_get, which
   clears the snapshot because it is non-zero), and the GPHY SSDERR monitor below keeps running.
   The switch is a module parameter (/sys/module/mod_onu/parameters/lan_traffic_wd_reboot, root-only 0644),
   not an ioctl: the oracle has no ioctl slot for it and slots must stay contiguous with 7.5.1's. It is set
   from UCI gpon.onu.lan_watchdog by /etc/init.d/onu.sh lan_watchdog (boot + LuCI Save & Apply).
   The three includes sit HERE, not at the top of the file, so no function above this point moves by a line
   (several print __LINE__ as an immediate; imm_diff pins immediates). */
#include <linux/moduleparam.h>
#include <linux/reboot.h>	/* orderly_reboot() */
#include <linux/jiffies.h>	/* the OFF-mode report interval */
static bool lan_traffic_wd_reboot;
module_param(lan_traffic_wd_reboot, bool, 0644);
MODULE_PARM_DESC(lan_traffic_wd_reboot,
	"LAN upstream traffic stuck: 1 = reboot cleanly (once), 0 = log only, at most once a minute (default)");
static bool lan_traffic_wd_fired;		/*@ OURS: one-shot latch, #FAITHFUL-DEVIATION(lan watchdog orderly reboot) */
static bool lan_traffic_wd_reported;		/* OURS: OFF-mode report rate limit */
static unsigned long lan_traffic_wd_report_at;	/* OURS: jiffies of the last OFF-mode report */

/** Watchdog polls the PHYs and OCTRLLs in the background in order to detect a
    downstream stuck. Upon expiry, the watchdog must produce a printout and 
    then reboot the chip.

    \remarks
	The following conditions persist for more than 1s:

    - The PHY link is up AND
    - The OCTRLL indicates "SyncFifo full" (OCTRLLx.STATE.TXFIFOFULL=1) AND
    - the OCTRLL indicates that there are packets to send (OCTRLLx.STATE.EPFILLED=1)AND
    - The OCTRLL Tx Packet counter does not increase (OCTRLLx.TXPCNT).
*/
enum onu_errorcode lan_traffic_watchdog (struct onu_control *ctrl)
{
	int i;
	uint32_t val;
	uint16_t gphy_err;
#if 0	
	static uint32_t last_tx_pcnt[ONU_GPE_MAX_ETH_UNI] = { 0 };
	static uint32_t err_cnt[ONU_GPE_MAX_ETH_UNI] = { 0 };
	uint32_t txpcnt;
#endif	
	static uint32_t last_rx_pcnt[ONU_GPE_MAX_ETH_UNI] = { 0 };
	static uint32_t last_mac_err[ONU_GPE_MAX_ETH_UNI] = { 0 };
	static uint32_t gphy_err_cnt [ONU_GPE_MAX_ETH_UNI] = { 0 };

	/*@ #FAITHFUL-PORT (999zzzzb2). ORACLE lan_traffic_watchdog @0x4a0bc polls **ALL FOUR**
	   LAN ports, not one: `$17` is zeroed @0x4a114 and the loop tail @0x4a298 compares it
	   against a literal 4 (`addiu $2,$zero,0x4` / `0x4a2ac bne $17,$2`), stepping the three
	   `.bss` state arrays +4 and the per-port struct pointer +0x124 each turn (@0x4a2a0-
	   0x4a2b0). Ours iterated ONCE, which GCC then unrolled away entirely -- our built
	   `lan_traffic_watchdog` has NO loop at all and both leaf calls carry a constant-folded
	   `addiu $4,$zero,0x3` (0x4199c / 0x419b4), i.e. we polled lane 3 and nothing else.
	   The three per-port gates below are what stock relies on to skip an unconfigured port,
	   so widening the bound restores the oracle's shape without adding hardware traffic on
	   this unit: ports 1..3 register no `lan_port_sts_fct` here and exit at the first gate.
	   ARRAY WIDTH CHECKED, not assumed: `ONU_GPE_MAX_ETH_UNI` is 4 on this build, read off
	   the emitted offsets rather than the `#if`-guarded headers -- `lan_port_sts_fct[0]` is
	   at ctrl+0x17264 (0x4195c) and `lan_port_cfg[0].phy_addr` at ctrl+0x17274 (0x419e0),
	   a 16-byte gap = 4 function pointers. All three statics below are sized by the same
	   macro, so no index added here can run past one.
	   â  This widens the surface of the stuck arm below. The oracle's recovery action there is a
	   deliberate hang (@0x4a170 `j 0x4a170`, provably inescapable -- 0x4a174 is
	   not a branch target anywhere in the function) and arming it still needs BOTH EIM MAC
	   error latches plus a frozen packet counter across two 1000 ms ticks on a port that is
	   registered and link-up. Faithfulness here is not a new risk on this hardware; it is a
	   removed ours-only difference. (Ours no longer hangs there: #FAITHFUL-DEVIATION(lan watchdog orderly reboot),
	   see the block above the function.)
	   #FAITHFUL-PORT(473 watchdog eee gate) — 999zzzzzzzzz88995 (RV3 §0x4a0bc): THE ORACLE'S THIRD PER-PORT GATE.
	   @0x4a134 `lwl $2,0xbd($16)` + @0x4a138 `lwr $2,0xc0($16)` read an unaligned u32 at ctrl + 0xFEAD + 0x124*i and
	   skip the port when it is non-zero (@0x4a13c `bnez` -> 0x4a290, the loop tail). That word is the stored
	   lan_port_capability_cfg[i].eee: lan_port_capability_cfg_set copies its 0x24-byte parameter to ctrl + 0xFE8D +
	   0x124*index (@0x446b0-0x447a0; `.eee` is parameter +0x20, the field its own EEE test reads @0x44658). So 7.5.1
	   runs neither the stuck-traffic detection nor the GPHY SSDERR monitor on a port whose capability advertises EEE.
	   This comment used to call the gate writer-less and leave it unported: the displacement search saw only
	   0xbd/0xc0, and the writer uses +0x20 from the sub-struct base 0xFE88+5 — the residual the old note itself named. */
	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		/*@ #FAITHFUL-PORT(473 watchdog macerr lane) — 999zzzzzzzzz882, V2 §5 / W585: the hardware lane $19
		   (3 counting down) is loop-wide, not a2x-only — it is also ictrll_macerr_get's argument below
		   (`move $4,$19' @0x4a208). Hoisted out of the a2x block so the GPHY arm can use it. */
		const uint8_t plane = (uint8_t)(3 - i);

		if (!ctrl->lan_port_sts_fct[i])
			continue;
		if (ctrl->lan_link_status[i].up == false) {
			continue;
		}
		if (ctrl->lan_port_capability_cfg[i].eee)	/*@ @0x4a134-0x4a13c, see above */
			continue;
		if (is_falcon_chip_a2x()) {
			bool toolong, ig_ovfl;
			/*@ #FAITHFUL task #66 (A1): these leaves take the PHYSICAL lane, not the
			   logical port. Two independent lines of evidence, neither of which needed
			   a bench measurement:
			   (1) ORACLE REGISTER BOOKKEEPING, lan_traffic_watchdog@0x4a0bc: the loop
			       counter $17 runs 0..3 (`bne $17,$2(=4)` @0x4a2ac) and the array
			       pointers $18/$20/$21 step FORWARD +4 each (@0x4a2a0-0x4a2a8), while the
			       index actually handed to the leaves — $19 — is initialised to 3
			       (@0x4a110) and DECREMENTS (@0x4a290). $19 is what reaches
			       ictrll_pcnt_get (a0 @0x4a14c), eim_mac_err_status_get (@0x4a17c) and
			       ictrll_macerr_get (@0x4a20c). Forward arrays + backward hardware index
			       ⇒ array[k] corresponds to lane 3-k.
			   (2) OUR OWN ESTABLISHED CONVENTION: `3 - port` is already used for exactly
			       this translation at eim_duplex_mode_set/eim_speed_mode_set (:1447/:1449),
			       sys_eth_hw_activate (:1453) and octrll_port_get (:514) — all part of the
			       hardware-validated carrier bring-up. This function was the outlier.
			   ⚠ Reading the WRONG lane was not the safe direction. The stuck arm below
			   fires on `prev != 0 && prev == cur`; an IDLE lane's counter cannot change, so
			   prev==cur holds and the wrong index made the hang MORE likely once armed, not
			   less. Arming is gated on the EIM MAC error latch (toolong && ig_ovfl), which
			   the index never controlled. `plane' is declared at the top of the loop body (473). */

			/* check for upstream stuck, if counter is not 0 and
			   the same from before */
			if (last_rx_pcnt[i] != 0 &&
				last_rx_pcnt[i] == ictrll_pcnt_get (plane)) {
				/*@ #FAITHFUL-DEVIATION(lan watchdog orderly reboot): the oracle prints (@0x4a168, level 2) and
				   spins (@0x4a170 `j .`), relying on a hardware watchdog someone else
				   armed. Ours prints and, only if the user enabled it, asks for ONE clean
				   reboot; then falls through to the oracle's not-stuck path below. */
				bool report = false, reboot = false;

				if (READ_ONCE(lan_traffic_wd_reboot)) {
					if (!lan_traffic_wd_fired) {
						lan_traffic_wd_fired = true;
						report = reboot = true;
					}
				} else if (!lan_traffic_wd_reported ||
					   time_after_eq(jiffies, lan_traffic_wd_report_at + 60 * HZ)) {
					lan_traffic_wd_reported = true;
					lan_traffic_wd_report_at = jiffies;
					report = true;
				}
				if (report)
					ONU_DEBUG_ERR ("LAN upstream traffic stuck!");
				if (reboot)
					orderly_reboot();
			}
			eim_mac_err_status_get (plane, &toolong, &ig_ovfl);
			/* if both set, remember counter and fire next time
			   when counters haven't changed */
			if (toolong && ig_ovfl && last_rx_pcnt[i] == 0) {
				last_rx_pcnt[i] = ictrll_pcnt_get (plane);
				/* clear bits is done in status call */
			}
			else
				/* do not check for the counter */
				last_rx_pcnt[i] = 0;
		}
#if 0
		/* monitoring for downstream stuck disabled */
		octrll_state_get (i, &val, &txpcnt);
		if ((val & OCTRLL_STATE_TXFIFOFULL) == 0 || 
			(val & OCTRLL_STATE_EPFILLED) == 0) {
			err_cnt[i] = 0;
		} else {
			/* check for first update or equal to last value */
			if (last_tx_pcnt [i] != 0 && last_tx_pcnt [i] == txpcnt) {
				err_cnt [i] ++;
				if (err_cnt[i] >= 2)
					/* we are polling every 1000 ms, 
					so traffic stucked for 2 seconds */
					ONU_DEBUG_ERR ("LAN downstream traffic stuck!");
					return LAN_STATUS_TRAFFIC_STUCK;
			}
			else
				err_cnt[i] = 0;
		}
		last_tx_pcnt[i] = txpcnt;
#endif		
		/* check for GPHY stuck.
		   upon 5 consecutive readouts, we need to see consistently at least 
		   one additional Macerror or at least more than 127 SSD errors each time.
		   Only in this case we restart the link */
		/*@ #FAITHFUL-PORT (999zzzzb2 -- this comment REPLACES the #INTERIM-480 note, which had
		   gone stale in the direction that matters: it said the gate below was a bench
		   workaround "queued for the oracle-RE #2 trace" and told the next reader to replace
		   it with the faithful one. It IS the faithful one, and has been since before the note
		   was written.) ORACLE @0x4a1b8-0x4a1e4 gates the GPHY SSDERR monitor on FOUR tests and
		   ours emits all four, verified against our own built module rather than the source:
		     `lb $5,0x2f($16)` / `beq $5,-1` -> 0x4a290       == phy_addr_get(ctrl,i) != -1
		                                                          (ours 0x419e0 `lb $5,0x7274($3)`)
		     `andi $2,$17,0xff` / `sltiu $2,$2,0x2` / `beqz`  == i < 2
		     `lw 0x40($16)` / `bnez`                          == speed_mode  == 0 (SPEED_AUTO)
		                                                          (ours 0x419ec `lw $2,0x7290($3)`)
		     `lw 0x38($16)` / `bnez`                          == duplex_mode == 0 (DUPLEX_AUTO)
		                                                          (ours 0x419f8 `lw $2,0x7288($3)`)
		   The two `bnez` arms are what makes the AUTO comparison faithful: the oracle tests the
		   fields against ZERO, and `LAN_MODE_SPEED_AUTO`/`LAN_PHY_MODE_DUPLEX_AUTO` are 0 in our
		   enums -- which is why ours emits the same `bnez` and not a compare against a literal.
		   â  The `i < 2` test was invisible in our build until now because the loop above ran
		   once and GCC folded `i` to 0. It becomes live with the four-port bound. */
		if (i < 2 && phy_addr_get(ctrl, i) != -1 &&
			ctrl->lan_port_cfg[i].speed_mode ==
			LAN_MODE_SPEED_AUTO &&
			ctrl->lan_port_cfg[i].duplex_mode ==
			LAN_PHY_MODE_DUPLEX_AUTO) {
			lan_mdio_access(ctrl, phy_addr_get(ctrl, i), MDIO_PHY_ERRCNT,
				0, 0x300, &gphy_err);
			ictrll_macerr_get (plane, &val);	/*@ @0x4a20c, a0 = $19 (473 watchdog macerr lane) */
			if ((last_mac_err[i] != val) || 
				((gphy_err & 0xff) > 127)) {
				gphy_err_cnt[i]++;
				if (gphy_err_cnt[i] > 2) {
					ONU_DEBUG_ERR ("GPHY#%d MAC errors (SSDERR=%d)!", i, gphy_err & 0xff);
					/*@ #FAITHFUL-490: the 4.5.0 `if (mux==UNDEFINED ||
					   en_fct==NULL) en_fct(...)` block was an INVERTED
					   NULL check (guaranteed NULL-deref when it fired)
					   and is NOT in the oracle: RE2_LINK_COMMIT_TRACE.md
					   S3 (lan_traffic_watchdog @0x4a0bc) shows the only
					   action after the print is the MDIO BMCR
					   restart-autoneg write (data 0x200). DELETED. */
						lan_mdio_access(ctrl,
							phy_addr_get(ctrl, i), 
							MDIO_PHY_MODE_CTRL, 0, 
							MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART,
							NULL);
					gphy_err_cnt[i] = 0;
				}
			}
			else {
				gphy_err_cnt[i] = 0;
			}
			last_mac_err[i] = val;
		}
	}
	
	return ONU_STATUS_OK;
}

int net_pdu_info_get(const uint8_t cpu_egress_port, struct onu_pdu_info *info)
{
	uint8_t vuni_epn[ONU_GPE_MAX_VUNI] = {	ONU_GPE_EPN_VUNI0,
						ONU_GPE_EPN_VUNI1,
						ONU_GPE_EPN_VUNI2,
						ONU_GPE_EPN_VUNI3};
	if (cpu_egress_port >= ONU_GPE_MAX_EGRESS_CPU_PORT)
		return -1;

	if (!onu_is_initialized())
		return -1;

	return ssb_egress_info_read(vuni_epn[cpu_egress_port], info);
}

/*@ #FAITHFUL D-wave8b: PSM event bit 0, the traffic-activity / keep-awake signal.
   ORACLE value 1, passed as a1 at net_pdu_write+0x2e4 (@0x67ebc). Named here
   rather than in a shared header to match how the other PSM_EVENT_* constants in
   this tree are declared -- each at its own use site (drv_onu_ploam.c 0x20/0x40,
   drv_onu_common.c 0x800/0x1000). */
#define PSM_EVENT_EGRESS_TRAFFIC            0x1

/*@ #FAITHFUL-999zzzzp5 (#372): THE WHOLE 8-ROW PORT-DESCRIPTOR TABLE, replacing the two
   single-column arrays 999zzzzo2 carried. ORACLE `.rodata+0x1E2A4`, stride 0x20, eight
   rows, ZERO relocations in [0x1E2A4,0x1E3A4) -- 256 bytes of pure data, re-dumped here
   from the oracle's FILE BYTES (.rodata file offset 0x6c8a0 + 0x1E2A4 = 0x8AB44),
   big-endian u32. SEVEN functions index it, all with `sll <port>,<port>,0x5`:
     net_rx_enable @0x678e8 . net_lan_promisc_mode_enable @0x67a34 . net_is_port_up
     @0x67b8c . net_pdu_write @0x67c48 . net_mac_set @0x67f4c . net_uni_get @0x68150,
   plus onu_net_status_ani @0x68034 / _uni @0x680d0, which WALK it (from `&tbl[0].f04`
   = .rodata+0x1E2A8 to `&tbl[8].f04` = .rodata+0x1E3A8, step 0x20) -- and that walk is
   the independent proof that the row count is exactly EIGHT.

   Every field is named from its READER, never from its value:
     +0x00 cpu_egress_idx  net_rx_enable @0x678f8 `lw $16,0x0($2)`; `bgez $16` rejects a
                           negative; used BOTH as onu_control+(f00+0x3f6e)*4+4 (the RX
                           enable mask word) and as the TMU bit shift `sllv $4,0x100,$16`
                           @0x67990. Ours calls it net_egress_cpu_port_get().
     +0x04 type            2 = ANI/PON side (host, dbc) . 1 = UNI/LAN (lct0..3) . 0 =
                           internal (exc, dbg). Read by net_uni_get @0x6815c, net_is_port_up
                           @0x67b98, net_lan_promisc_mode_enable @0x67a3c, net_mac_set
                           @0x67f58 and net_pdu_write @0x67d20 -- every one comparing == 1.
                           onu_net_status_ani selects rows == 2, _uni rows == 1.
     +0x08 uni             the LAN index 0..3, read as a SIGNED BYTE at +0x0b
                           (`lb $2,0xb($19)` @0x67d30, `lb $20,0xb($16)` @0x67f64), with
                           -1 meaning "no UNI". Returned by net_uni_get @0x68170.
     +0x0c kind            net_pdu_write's TX shape: 1 = direct (host, dbc), 2 = LCT
                           (sets cmd bit 4, `ori $11,$5,0x10` @0x67cc4), 3 = the
                           EXCEPTION-HEADER ports (`beq $7,$2(=3)` @0x67d94).
     +0x10 qid             a0 to ssb_{i,e}queue_write, low 16 bits only
                           (`andi $8,$4,0xffff` @0x67c70, `andi $4,$4,0xffff` @0x67da0).
                           4 or 8 ALSO selects the INGRESS queue writer (`beq $8,$2(=8)`
                           @0x67ccc / `bne $8,$2(=4)` @0x67cd4 -> set bit31 of the
                           direction word, tested `andi $2,$2,0x80` @0x67e6c).
     +0x14 pix_byte        a1 when the kind/direction bits AGREE (`beq $3,$2` @0x67e58 ->
                           `lbu $5,0x32($sp)`, fed by `lbu $4,0x14($2)` @0x67c50).
     +0x15 pix_nibble      a1 otherwise, LOW 4 BITS ONLY (`lbu $7,0x15($2)` @0x67c54 ->
                           `ins $5,$7,0x0,0x4` @0x67c6c -> `andi $5,$5,0xf` @0x67e64).
                           These two are two u8 fields of the +0x14 word, so the word is
                           spelled as bytes here rather than as a u32.
     +0x18 flags           bit0 -> tag = f1c (`beqz $10` @0x67c80 / `lw $9,0x1c($2)`
                           @0x67c88, the `move $9,$zero` @0x67c84 being the DELAY SLOT and
                           therefore the unconditional default) . bit1 -> cmd bit30
                           (`ins $2,$5,0x1e,0x1` @0x67cfc) . bit2 -> cmd bit29
                           (`ins $2,$3,0x1d,0x1` @0x67d14) . bit3 -> prepend a 2-byte
                           header built from f1c[31:16] (@0x67c98-0x67cb4). NO SHIPPED ROW
                           SETS bit1, bit2 or bit3, so only bit0 is live.
     +0x1c tag             the constant 802.1Q tag, only row 7.
   ⚠ The table is `const` and the oracle bounds NO reader (`net_uni_get` @0x68154 does
     `sll $4,$4,0x5` on a u8 with no `sltiu` in its 48-byte span). Our readers keep the
     ARRAY_SIZE bound they already had: every caller passes a netdev port 0..7, so the
     bound cannot fire, and it is not a #FAITHFUL-DEVIATION for that reason -- it is the
     shape our switch statements already had. */
struct net_port_desc {
	uint32_t cpu_egress_idx;	/* +0x00 */
	uint32_t type;			/* +0x04: 2 = ANI, 1 = UNI, 0 = internal */
	int32_t  uni;			/* +0x08, read as (int8_t) at +0x0b */
	uint32_t kind;			/* +0x0c: 1 = direct, 2 = LCT, 3 = exc header */
	uint32_t qid;			/* +0x10, low 16 bits = a0 */
	uint8_t  pix_byte;		/* +0x14 */
	uint8_t  pix_nibble;		/* +0x15, low 4 bits */
	uint8_t  pad16, pad17;		/* +0x16/+0x17, zero in all 8 rows, no reader */
	uint32_t flags;			/* +0x18 */
	uint32_t tag;			/* +0x1c */
};

static const struct net_port_desc net_port_desc_tbl[8] = {
	/*                    f00 f04 f08 f0c    f10   b14   b15  pad     f18         f1c */
	/* 0 host */	{ 0,  2,  0,  1, 0x0004, 0x00, 0x04, 0, 0, 0x00000000U, 0x00000000U },
	/* 1 lct0 */	{ 2,  1,  0,  2, 0x0080, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 2 lct1 */	{ 2,  1,  1,  2, 0x0088, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 3 lct2 */	{ 2,  1,  2,  2, 0x0090, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 4 lct3 */	{ 2,  1,  3,  2, 0x0098, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 5 exc  */	{ 2,  0,  0,  3, 0x0000, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 6 dbg  */	{ 2,  0,  0,  3, 0x0000, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 7 dbc  */	{ 2,  2,  0,  1, 0x00fa, 0xfe, 0x00, 0, 0, 0x00000001U, 0x81000000U },
};

/*@ #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: 7.5.1's net_is_port_up @0x67b44, EXPORTED (its mod_onu_netdev imports
   it: open @0x74c passes the result to link_set). Moved below the descriptor table it reads. Its dispatch, instruction by
   instruction:
     `slti $2,$4,0x5` @0x67b48 — port < 5:
        `bgtz $4` @0x67b54 -> 0x67b88: desc = tbl[port] (`sll 0x5`), `lw $5,0x4` type != 1 -> 0 (`move $2,$zero` in the
            delay slot @0x67ba0); `lw $4,0x8` uni, `seb` == -1 -> 0; else onu_mac_link_status_get(uni & 0xff) != 0 @0x67bb8;
        port == 0 (`beqz $4` @0x67b5c) -> onu_gpon_link_status_get() != 0 @0x67b78;
        port < 0 -> 1 (`j 0x67bcc` with `addiu $2,$zero,1` in the delay slot @0x67b64/0x67b68);
     port >= 5: 7 (`bne $4,$2(=7)` @0x67b70) -> the GPON link; every other port (exc 5, dbg 6, >= 8) -> 1 @0x67bc8.
   The old STATIC bool switch (999zzzzp5 had restored the 5/6/7 arms) gave the same answers for 0..7 but took a u8, did not
   read the descriptor's type/uni and was not exported. */
int net_is_port_up(const int netdev_port)
{
	if (netdev_port < 5) {
		if (netdev_port > 0) {
			const struct net_port_desc *d = &net_port_desc_tbl[netdev_port];

			if (d->type != 1)
				return 0;
			if ((int8_t)d->uni == -1)
				return 0;
			return onu_mac_link_status_get((uint8_t)d->uni) != 0;
		}
		if (netdev_port == 0)
			return onu_gpon_link_status_get() != 0;
		return 1;
	}
	if (netdev_port == ONU_NET_NETDEV_FE_PORT)
		return onu_gpon_link_status_get() != 0;
	return 1;
}

int net_pdu_write(const uint8_t netdev_port, const uint32_t plen,
		  const uint8_t *data)
{
	int ret = 0;
	ssb_write_t ssb_write;
	uint8_t qid, pix = 0xFF;
	union u_onu_exception_pkt_hdr *hdr;
	/*@ aligned landing pad for the exception header — see the #FAITHFUL-FIX below */
	union u_onu_exception_pkt_hdr hdr_aligned;
	const uint8_t *pkt = data;
	uint32_t len = plen, hdr_len;
	/*@ #FAITHFUL-999zzzzo2 (#365): the ORACLE's ARG6/ARG7 to ssb_{i,e}queue_write.
	   `ssb_hdr` stands for descriptor A/B at sp+0x2c / sp+0x20: A's word0 is written
	   exactly once, `sw $zero,0x2c($sp)` @0x67bf4, and B's becomes 2 only when
	   desc.f18 & 8 — which NO shipped row sets — so hdr[0] is 0 on every reachable
	   path and the prepend is a no-op (ssb_seg_write_hdr_tag re-tests it at the
	   oracle's own 0x5e8a4). It is passed NON-NULL because the oracle passes a
	   pointer, and the two are behaviourally identical only because word0 is 0. */
	uint32_t ssb_hdr = 0;
	uint32_t tag = 0;			/*@ oracle $9, 0x67c84 move $9,$zero */

	if(data == NULL || plen == 0)
		return -1;

	if (!onu_is_initialized())
		return -1;

	/*@ #FAITHFUL-999zzzzo2, retargeted by 999zzzzp5 onto the full descriptor table: tag
	   source 1 — the per-port constant. Evaluated BEFORE the port switch because the
	   oracle evaluates it first (0x67c80) and lets the f04 == 1 block below OVERRIDE it
	   (0x67d28..0x67d90). No shipped row sets both. */
	if (netdev_port < ARRAY_SIZE(net_port_desc_tbl) &&
	    (net_port_desc_tbl[netdev_port].flags & 1))
		tag = net_port_desc_tbl[netdev_port].tag;

	switch (netdev_port) {
	case ONU_NET_NETDEV_WAN_PORT:
		/* assuming that the IP Host was connected by pseudo LAN 4*/
		pix = 4;
		qid = ONU_GPE_INGRESS_QUEUE_CPU_US;
		ssb_write = ssb_iqueue_write;
		break;

	case ONU_NET_NETDEV_LAN0_PORT:
	case ONU_NET_NETDEV_LAN1_PORT:
	case ONU_NET_NETDEV_LAN2_PORT:
	case ONU_NET_NETDEV_LAN3_PORT:
		qid = net_uni_get(netdev_port) * 8 + 0x80;
		/*@ 🔴 #FAITHFUL-999zzzzp5 (#372): a1 IS 0 ON THIS ARM AND WE SEND 0xFF.
		   `pix` is initialised 0xFF at the top of this function and this arm never
		   assigns it, so every lct0..3 egress command carries RVAL(0xFF, GPIX) =
		   0x00FF0000 in cmd[3] where 7.5.1 carries 0.
		   ORACLE, from the descriptor: a1 = (kind-bit4 == direction-bit31)
		   ? desc.b14 : (desc.b15 & 0xF) -- `beq $3,$2` @0x67e58 with `lbu $5,0x32($sp)`
		   in the DELAY SLOT and `lw $5,0x30($sp)` / `andi $5,$5,0xf` @0x67e60-0x67e64 on
		   the fall-through. For rows 1..4 kind == 2 sets bit4 (`ori $11,$5,0x10`
		   @0x67cc4) while f10 == 0x80|0x88|0x90|0x98 is neither 4 nor 8 so the direction
		   bit stays 0 -- the two DISAGREE, the nibble is taken, and desc.b15 is 0x00 in
		   all four rows. W146 3.4 already tabulated `1 lct0 | ssb_equeue_write | 0x80 |
		   0 |` in 2026-08 and the value never reached the code.
		   ⚠ 999zzzzp5 deliberately did NOT fix it — it is the only WIRE-VISIBLE change in
		     that set and it lands on lct0, this bench's management path, so it was split
		     into this patch, which can be reverted alone without giving up the table. */
		/*@ #FAITHFUL-999zzzzp9 (#372): THE FIX. `desc.b15 & 0xF` is what the oracle
		   selects here, and it is 0 in all four LCT rows, so this assigns 0 — but it is
		   written as the DESCRIPTOR READ rather than as a literal `pix = 0`, because the
		   0 is a property of the table, not of the arm: change the table and this follows.
		   THE SITE THAT CONSUMES IT, decoded so the wire effect is not inferred:
		     `ssb_equeue_write` @0x5fca8 builds cmd[3] as
		       0x25000000 | ((a1 << 16) & 0x00ff0000) | (total & 0xffff)
		     — `lui $6,0x2500` @0x5fd64 + `or $6,$9,$6` @0x5fd78 (the constant part),
		       `sll $19,$19,0x10` @0x5fd54 + `lui $3,0xff` @0x5fd48 + `and $19,$19,$3`
		       @0x5fd60 + `or $19,$6,$19` @0x5fd90 (GPIX from a1, and a1 is the ONLY
		       source of that field — there is no constant GPIX anywhere in the function),
		       `andi $16,$16,0xffff` @0x5fd94 + `or $16,$19,$16` @0x5fda4 (PLEN).
		     Our own constant part already matches to the bit: COL_MASK 0x03000000 <<24
		     with col 1, CMD_MASK 0x0C000000 <<26 with cmd 1, REQ_C 1<<29 — 0x01000000 |
		     0x04000000 | 0x20000000 = 0x25000000, the oracle's `lui $6,0x2500`.
		   ⇒ WIRE EFFECT: every lct0..3 egress ENQUEUE_REQUEST currently programs
		     GPIX = 0xFF (255) in cmd[3]{23:16}; stock programs 0. GPIX is the GEM-port
		     index the PE resolves the egress GEM header from, so on a provisioned link
		     lct management traffic has been requesting an unconfigured port 255 rather
		     than the descriptor's 0. It has never been exercised on fibre (the whole PON
		     side is unrun), and on the fibre-less bench lct0 traffic terminates in the
		     GPE without a GEM header, which is why it has been invisible.
		   ⚠ The other three GPIX sites are ALREADY oracle-exact and are NOT touched:
		     `ssb_iqueue_write` takes a1 the same way (`sll $17,$17,0x10` @0x5ffcc +
		     `lui $3,0xff` @0x5ffd0 + `and $3,$17,$3` @0x5ffd4, no constant), and
		     `ssb_cmd_write` uses the LITERAL 0xFF (`lui $3,0xff` @0x600f8 +
		     `or $4,$4,$3` @0x600fc), which our `RVAL(0xFF, GPIX)` reproduces. Do not
		     "harmonise" ssb_cmd_write to 0. */
		pix = net_port_desc_tbl[netdev_port].pix_nibble & 0x0F;
		ssb_write = ssb_equeue_write;
		/*@ #FAITHFUL-999zzzzo2 (#365): tag sources 2 and 3, the ORACLE's f04 == 1
		   arm — entered only for descriptor rows 1..4, i.e. lct0..3, i.e. exactly
		   these four cases (0x67d28 bne $3,$2(=1) -> skip). `uni` is
		   (int8_t)desc.f08 (0x67d30 lb, SIGNED) = 0..3 = net_uni_get(netdev_port).
		     · LCT VLAN:  if (u8 @ctrl+0xFF11+uni*292)
		                      tag = 0x81000000 | (u16 @ctrl+0xFF12+uni*292)
		       0x67d5c lbu $8,-0xef($6) / 0x67d60 beqz / 0x67d68 lhu $9,-0xee($6) /
		       0x67d6c lui $2,0x8100 / 0x67d74 or $9,$9,$2 (delay slot of the j).
		       The base is `onu_control + 0x10000 + uni*292` (HI16/LO16 onu_control
		       with addend 0 @0x67d34/0x67d38; lui $5,0x1 @0x67d54 supplies the
		       0x10000; the stride is ((uni<<6)+(uni<<3)+uni)<<2 = 292). Ours holds
		       the same two fields in lan_lct_vlan_cfg[] (lan_port_lct_vlan_cfg_set).
		       ⚠ The FULL 16 bits go on the wire as the TCI — the 0xFFF mask in
		         onu_gpe_egress_cpu_port_handle is the RX comparison, not this.
		     · else VINAX: if (u8 @ctrl+0x12FA8+uni) tag = u32 @ctrl+0x12FAC
		       0x67d7c lbu $2,0x2fa8($2) / 0x67d80 beqz / 0x67d8c lw $9,0x2fac($3).
		       Ours: gpe_vinax_tag_shadow[] and gpe_vinax_tag_word (999zzzzo1). The
		       word is NOT indexed by uni — one global, default 0x8100000a.
		   ⚠ The index asymmetry is the oracle's: TX indexes the LCT-VLAN array by
		     the descriptor's own uni, RX (onu_gpe_egress_cpu_port_handle @0x68468)
		     maps through lport2pport first. Do not "harmonise" them. */
		{
			const uint8_t uni = (uint8_t)net_uni_get(netdev_port);

			if (uni < ARRAY_SIZE(lan_lct_vlan_cfg) &&
			    lan_lct_vlan_cfg[uni].enable)
				tag = 0x81000000U | lan_lct_vlan_cfg[uni].vlan;
			else if (uni < ARRAY_SIZE(gpe_vinax_tag_shadow) &&
				 gpe_vinax_tag_shadow[uni])
				tag = gpe_vinax_tag_word;
		}
		break;

	/*@ #FAITHFUL-999zzzzp5 (#372): `dbg` (row 6) IS AN EXCEPTION-HEADER PORT, not an
	   unhandled index. Its descriptor row is byte-for-byte row 5's -- f00 2, f04 0,
	   f08 0, f0c 3, f10 0, f14 0, f18 0, f1c 0 -- so every decision net_pdu_write makes
	   for `exc` it makes identically for `dbg`; the two differ only in their netdev
	   NAME (mod_onu_netdev .rodata+0x174 -> .rodata.str1.4+0x2c4 "exc" / +0x2c8 "dbg")
	   and in their callback slot. Our `default: ret = -1` silently dropped it. */
	case ONU_NET_NETDEV_TAP_PORT:
	case ONU_NET_NETDEV_EXC_PORT:
		if (plen <= sizeof(union u_onu_exception_pkt_hdr)) {
			ret = -1;
			break;
		}

		/*@ 🔴 #FAITHFUL-FIX(exc hdr unaligned, 2026-09-03): READ THE HEADER THROUGH AN
		   ALIGNED COPY. The old code cast `pkt` (a const uint8_t* straight from
		   skb->data) to this union and read BITFIELDS from it — and a bitfield read
		   compiles to a 32-bit `lw`, which on MIPS requires 4-byte alignment.
		   An Ethernet skb->data sits at 2 mod 4, so this FAULTED.
		   MEASURED on the first boot from flash: 7 identical kernel oopses,
		     epc net_pdu_write+0xf0/0x194 [mod_onu]
		     Cause 00800010 = ExcCode 04 (AdEL, address error on LOAD)
		     BadVA 828ea002 / 81c9c002 — every one 2 mod 4
		     faulting insn <8e250000> = lw $5,0($17), $17 = 0x828ea002
		   Triggered by IPv6 stack transmits on the exc netdev (addrconf_dad_work,
		   mld_ifc_work, mld_dad_work) right after `exc: entered promiscuous mode`.
		   ⚠ NO RAM BOOT EVER SHOWED IT — the exc netdev only comes up on this path.

		   ⭐ THE ORACLE NEVER ASSUMES ALIGNMENT, established by decode (W182):
		     · net_pdu_write @0x67bd8 dereferences `data` EXACTLY FOUR TIMES and every
		       one is an `lbu` at offset 0..3 — 0x67dc0 lbu +3, 0x67dec lbu +0,
		       0x67e3c lbu +1, 0x67e4c lbu +2. It NEVER uses `lw` on `data` at all.
		     · Downstream, anon@0x5e844 (reached via ssb_{i,e}queue_write ->
		       ssb_data_write) reads the frame with the UNALIGNED pair:
		       5e8fc lwl $5,0x0($19) / 5e908 lwr $5,0x3($19), and so on for +4 and +8.
		     · The CALLER passes skb->data UNMODIFIED — mod_onu_netdev 0x250
		       `lw $6,0xa8($16)` in the jal's delay slot: no +2, no &~3.
		   ⛔ SO DO NOT "FIX" THIS BY REALIGNING THE SKB IN THE CALLER. The oracle's
		     skb_copy_expand(skb,2,pad) is gated on `len < 64` (1ac sltiu $3,$2,0x40 /
		     1b0 beqz $3,0x220) — it is RUNT PADDING, not an alignment step, and for
		     every frame >= 64 B the oracle hands over a 2-mod-4 pointer and copes.
		     That prescription was written and withdrawn the same hour; see TASKS.md B1.

		   WHY A COPY RATHER THAN FOUR BYTE READS: our byte mapping already matches the
		   oracle's (`egress_qid`=byte 0, `ingress_info`=byte 1 with LAN-port-index in
		   bits 7:6 exactly as the oracle's `ext $5,$5,0x6,0x2` reads it, `gpix`=byte 2,
		   the ext/dir/side flags in byte 3), so the FIELD SEMANTICS are already right
		   and only the ACCESS was wrong. memcpy into a stack union is alignment-safe on
		   the source, 4-byte aligned on the destination, and leaves every field
		   expression below byte-for-byte identical — whereas re-deriving four hand-rolled
		   byte extractions would risk a mapping error for no behavioural gain.
		   ⚠ IN-BOUNDS BY THE EXISTING GUARD: the `plen <= sizeof(...)` early-out above
		     (the oracle's own `sltiu $2,$18,0x9` @0x67db4 = plen <= 8 -> -1) guarantees
		     plen > sizeof(hdr_aligned) before we copy sizeof(hdr_aligned) bytes. */
		memcpy(&hdr_aligned, pkt, sizeof(hdr_aligned));
		hdr = &hdr_aligned;

		hdr_len = hdr->ext.ext_bytes ?
				sizeof(*hdr) :
				sizeof(*hdr) - sizeof(hdr->raw.e);

		pkt += hdr_len;
		len -= hdr_len;

		if (hdr->ext.ex_dir == 0) {
			pix = hdr->byte.gpix;
			qid  = hdr->byte.egress_qid;
			ssb_write = ssb_equeue_write;
		} else {
			if (hdr->ext.ex_side == 1) {
				/* LAN side*/
				pix = hdr->ext.lan_port_idx;
				qid  = ONU_GPE_INGRESS_QUEUE_CPU_US;
			} else {
				/* WAN side*/
				pix = hdr->byte.gpix;
				qid  = ONU_GPE_INGRESS_QUEUE_CPU_DS;
			}

			ssb_write = ssb_iqueue_write;
		}
		break;

	/*@ #FAITHFUL-999zzzzp5 (#372): `dbc` (row 7), the GPON DEBUG CHANNEL. Kind 1 =
	   direct, so net_pdu_write takes the same shape it takes for `host`: no exception
	   header, no length adjustment, the descriptor supplies both queue arguments.
	     a0 = f10 & 0xffff = 0xFA (`andi $4,$4,0xffff` @0x67da0 on the kind != 3 path)
	     a1 = desc.b14 = 0xFE   -- here the kind bit4 is CLEAR (f0c == 1, so
	          `ori $11,$5,0x10` @0x67cc4 does not run) and the direction bit31 is also
	          clear (f10 low 16 is 0xFA, neither 4 nor 8), so `beq $3,$2` @0x67e58 IS
	          taken and the BYTE at +0x14 is used rather than the nibble.
	     writer = ssb_equeue_write (direction bit31 clear, `beqz $2,0x67e94` @0x67e70)
	     tag = 0x81000000, from f18 bit0 -> f1c, applied above.
	   ⭐ This port is USERLAND-EXERCISED, which is why it is not "carried data": our
	     own files/etc/init.d/dbc.sh (START=66, byte-identical to the spare's
	     unpacked/device_gpon_stack/etc/init.d/dbc.sh) runs `ifconfig dbc 192.168.2.2`,
	     sets a MAC derived from the GPON serial, adds a static ARP entry for the OLT at
	     192.168.2.1 / 06:00:00:00:00:80, and can move dropbear onto it. It is gated on
	     `falcon_olt_type_get` returning 1 or 2 (files/lib/falcon.sh:174 -- U-Boot
	     `olt_type` or `uci gpon.default.olt_type`, default 0), so on this bench it is
	     inert today; the netdev must exist for that path to work at all. */
	case ONU_NET_NETDEV_FE_PORT:
		qid = (uint8_t)(net_port_desc_tbl[netdev_port].qid & 0xFFFFU);
		pix = net_port_desc_tbl[netdev_port].pix_byte;
		ssb_write = ssb_equeue_write;
		break;

	default:
		ret = -1;
		break;
	}

	if (ret == 0 && net_is_port_up(netdev_port)) {
		/*@ #FAITHFUL-999zzzzo2 (#365): the ORACLE's own ARG6/ARG7 — net_pdu_write
		   @0x67e80 `sw $9,0x18($sp)` (tag) and @0x67e7c/0x67e98 `sw $2,0x14($sp)`
		   (&descriptor A on the ingress arm, &descriptor B on the egress arm).
		   ⚠ REPRODUCED ORACLE BUG (999zzzzo0's header, DEVIATIONS §D style): with a
		     1..11-byte payload and a non-zero tag, ssb_data_write still adds 4 to the
		     length it programs (0x5facc) while the segment writer skips the insertion
		     (sltiu $3,$18,0xc @0x5e8e0). Reachable here — the only length reject above
		     is plen == 0. Not guarded, deliberately. */
		ret = ssb_write(qid, pix, GPE_PDU_TYPE_ETH, len, pkt,
				&ssb_hdr, tag);

		/*@ #FAITHFUL D-wave8b: oracle @0x67eb8 makes psm_event_set the LAST
		   call in net_pdu_write, and it is tightly conditioned:
		     - EGRESS ONLY. The ingress arm jumps over it (j @0x67e8c), and
		       none of the five early-out paths reach it.
		     - Only when ssb_equeue_write returned EXACTLY 0 (bnez $2,0x67ec0
		       @0x67ea8).
		     - a1 = 1 (addiu $5,$zero,0x1 in the jal's DELAY SLOT @0x67ebc),
		       i.e. PSM event BIT 0.
		   a0 is onu_control+0x13534 (HI16/LO16 @0x67eb0/0x67eb4); our
		   psm_event_set() takes the mask ALONE by the patch-750 convention,
		   because our PSM pending state is one file-static rather than a
		   per-context object -- do NOT invent a context pointer here.
		   W146 5.2 reads the whole 17-site event bitmap off the oracle; bit 0
		   is raised by exactly three functions -- this one, gpe_omci_send
		   (@0x24a14) and the hwirq-92 thread_fn @0x4a6f4 (objdump labels it
		   onu_mod_close+0x58; @0x4a730 is its delay slot). All three are
		   ported: gpe_omci_send (999zzzzc2, drv_onu_gpe.c) and onu_isr_sce
		   (999zzzzhm, drv_onu_linux.c).
		   psm_event_set writes NO hardware register (#122), but the PSM FSM is
		   live since r319, so this event can wake an ONU in PSM state >= 3;
		   below state 3 psm_event_set drops bit 0, as the oracle does. */
		if (ret == 0 && ssb_write == ssb_equeue_write)
			(void)psm_event_set(PSM_EVENT_EGRESS_TRAFFIC);
	}

	return ret;
}

int net_pdu_read(const struct onu_pdu_info *info, uint8_t *data)
{
	return ssb_egress_data_read(info, data);
}

/*@ #FAITHFUL-999zzzzp5 (#372): this is the descriptor's +0x00 column and nothing else, so
   it is now READ from the table instead of restated as a switch. 350-faithful (B1) got
   the two live values right -- 7.5.1 maps host to cpu-egress idx 0 and LAN0-3 + EXC to
   idx 2 (EPFC2, 0x100<<2 = 0x400; the 4.5.0 tree mapped LAN to 1, armed the wrong TMU bit
   and the punt IRQ never fired) -- but it had no row for `dbg`/`dbc`, whose f00 is also 2.
   The ORACLE has no such helper: net_rx_enable @0x678f8 loads the column inline with
   `lw $16,0x0($2)` and rejects only a NEGATIVE value (`bgez $16` @0x67910), which no
   shipped row is. Our -1 arm therefore survives only as the out-of-range guard. */
static int net_egress_cpu_port_get(const uint8_t netdev_port)
{
	if (netdev_port >= ARRAY_SIZE(net_port_desc_tbl))
		return -1;

	return (int)net_port_desc_tbl[netdev_port].cpu_egress_idx;
}

int net_port_get(const uint8_t uni)
{
	int port = 0;

	if (uni >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	switch (uni) {
	case 0:
		port = ONU_NET_NETDEV_LAN0_PORT;
		break;
	case 1:
		port = ONU_NET_NETDEV_LAN1_PORT;
		break;
	case 2:
		port = ONU_NET_NETDEV_LAN2_PORT;
		break;
	case 3:
		port = ONU_NET_NETDEV_LAN3_PORT;
		break;
	}

	return port;
}

/*@ #FAITHFUL-999zzzzp5 (#372): the ORACLE's net_uni_get @0x6814c is FOUR instructions of
   table read -- `sll $4,$4,0x5` @0x68154, `lw $3,0x4($4)` @0x6815c (type), `bne $3,$2(=1)`
   @0x68164 and `lw $2,0x8($4)` @0x68170 (uni) in the `jr $ra` delay slot, else -1 at
   0x68178. Ours restated the same mapping as a switch, which was behaviourally identical
   and is now redundant: the descriptor is the single source. */
int net_uni_get(const uint8_t netdev_port)
{
	if (netdev_port >= ARRAY_SIZE(net_port_desc_tbl))
		return -1;

	if (net_port_desc_tbl[netdev_port].type != 1)
		return -1;

	return (int)net_port_desc_tbl[netdev_port].uni;
}

/*@ #FAITHFUL-999zzzzu9 (W356 §2, W358 E1): ORACLE onu_net_status_ani -- for every row of the 8-row netdev descriptor table
   whose type (+0x04) is 2 (ANI: row 0 `host`, row 7 `dbc`), call the status callback that mod_onu_netdev
   registered for that row (`*(ops+4)(net_dev, status)`, ops/net_dev from net_cb_list_register at
   ctrl+0xFD7C+8i); returns literal 0. Called from onu_ploam_state_change's two O5 arms with 1 and 0. The type-2
   filter keeps the lct rows (type 1) out: PON state never drives LAN carrier.
   #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994 (W597 §21): through the ops TABLE, ops NULL-tested (`beqz` @0x68054)
   then ops[1] (`beqz` @0x68060), and the status passed as the u8 the caller gave (a1 = status & 0xff, `move $5,$20` in the
   delay slot @0x68058) — ours had a flattened WAN slot and passed `status != 0` (the callers pass 1/0, so equal values). */
_Static_assert(ARRAY_SIZE(net_port_desc_tbl) == ONU_NET_MAX_CB_SLOT,
	       "the descriptor table and net_cb_list[] must have the same row count");
int onu_net_status_ani(const uint8_t status)
{
	struct onu_control *ctrl = &onu_control[0];
	uint8_t i;

	for (i = 0; i < ARRAY_SIZE(net_port_desc_tbl); i++) {
		const struct net_cb_ops *ops;

		if (net_port_desc_tbl[i].type != 2)
			continue;
		ops = ctrl->net_cb_list[i].ops;			/*@ @0x68050 */
		if (ops != NULL && ops->status != NULL)		/*@ @0x68054, @0x68060 */
			ops->status(ctrl->net_cb_list[i].net_dev, status);	/*@ @0x68068 */
	}
	return 0;
}

/*@ #FAITHFUL-999zzzzv8 (W379 item 2): THE ORACLE'S onu_net_status_uni @0x6809c (176 B), the sibling of the walk above
   (0x68008) and laid out right after it in 7.5.1 too. For every row whose type (+0x04) is 1 (UNI) AND whose
   uni (+0x08) is `port' (`bne $2,$18(=1)' @0x680e4, `bne $2,$20' @0x680f0) it calls the status callback
   mod_onu_netdev registered for that row (`jalr $2' @0x68110, a1 = status & 0xff) and returns literal 0
   (@0x68140). Called by onu_lan_status_update (drv_onu_common.c) when the link word changes.
   #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994 (W597 §22): the SAME ops[1] the ANI walk calls, with TWO arguments
   (net_dev, status & 0xff: `move $5,$21` @0x68100, $21 = a1 & 0xff @0x680cc). Ours called a separate 3-argument LAN slot
   (net_dev, port, status != 0); the caller passes `sltu` 0/1 on both sides. */
int onu_net_status_uni(const uint8_t port, const uint8_t status)
{
	struct onu_control *ctrl = &onu_control[0];
	uint8_t i;

	for (i = 0; i < ARRAY_SIZE(net_port_desc_tbl); i++) {
		const struct net_cb_ops *ops;

		if (net_port_desc_tbl[i].type != 1 || net_port_desc_tbl[i].uni != (int32_t)port)
			continue;
		ops = ctrl->net_cb_list[i].ops;			/*@ @0x680f8 */
		if (ops != NULL && ops->status != NULL)		/*@ @0x680fc, @0x68108 */
			ops->status(ctrl->net_cb_list[i].net_dev, status);	/*@ @0x68110 */
	}
	return 0;
}

/*@ 350-faithful (B1): aggregate per-cpu-egress-idx RX-enable refcount, private
 * to net_rx_enable (oracle keeps it at onu_control+(idx+0x3f6e)*4+4). Arm the
 * EPFC IRQ while ANY netdev on the idx is enabled; disarm on last-down. idx∈{0,2}. */
static uint32_t net_rx_enable_mask[3];

int net_rx_enable(const uint8_t netdev_port, const bool enable)
{
	int idx;

	/* oracle: idx = descriptor[netdev_port]; if <0 return -1 before guards */
	idx = net_egress_cpu_port_get(netdev_port);
	if (idx < 0)
		return -1;

	/* update the aggregate mask FIRST/unconditionally (bit = 1<<netdev_port) */
	if (enable)
		net_rx_enable_mask[idx] |= (1u << netdev_port);
	else
		net_rx_enable_mask[idx] &= ~(1u << netdev_port);

	/* #53 instrumentation (onu onurg is broken, errorcode=-4): net_rx_enable is the sole
	   IRNEN=0x400 arm; surface idx + both gate results + the arm bit for the first few calls
	   (lct0 + exc). The arm at the tail runs iff init && tmu_act && mask!=0.
	   task #53 is CLOSED (the arm was confirmed a NON-defect), so this no longer
	   belongs at unconditional KERN_ERR. Kept — including the 6-shot limiter, which is
	   what makes it usable at all — but downgraded to the gated ONU_DEBUG_MSG. */ /*@ #130 */
	/*@ #FAITHFUL-999zzzzhc: removed with its rate-limiter. The oracle's net_rx_enable
	   resolves NO .rodata string reference in its span, and this literal occurs zero times
	   in the module -- it was bring-up instrumentation that outlived the bring-up. */

	if (!onu_is_initialized())
		return -1;

	if (!sys_gpe_hw_is_activated(SYS_GPE_ACT_TMU_SET))
		return -1;

	/* arm if any port on this idx still enabled, else disarm. bit = EPFC0<<idx */
	if (net_rx_enable_mask[idx])
		tmu_interrupt_enable_set(0, TMU_IRNEN_EPFC0 << idx);
	else
		tmu_interrupt_enable_set(TMU_IRNEN_EPFC0 << idx, 0);

	return 0;
}

int net_cb_list_register(const uint8_t netdev_port, struct net_cb *list)
{
	/*@ 999zz: ORACLE @0x679c8 `slti $2,$4,0x8` -> -1. Slots 6/7 are the tap and the
	   class-2 sink; they are registerable but are NOT netdevs.
	   #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: the entry is 7.5.1's two words {net_dev, ops*} (@0x679d4-0x679f8). */
	if (netdev_port >= ONU_NET_MAX_CB_SLOT)
		return -1;
	memcpy(	&(onu_control[0].net_cb_list[netdev_port]),
		list, sizeof(struct net_cb));
	return 0;
}

/*@ #FAITHFUL-PORT(473 netdev api) — 999zzzzzzzzz88994: the oracle's EXPORTED name (__ksymtab_strings "net_buf_ops_register",
   imported by its mod_onu_netdev @.init.text+0x4c / cleanup_module @0x08); ours was exported as net_dev_register. */
int net_buf_ops_register(struct net_dev *dev)
{
	/*@ #FAITHFUL-PORT (#219): the oracle's net_buf_ops_register @0x67b04 opens with
	   `beqz $4, 0x67b2c` — a NULL argument means "net_dev is being DEREGISTERED", and the
	   NULL arm ZEROES both words of the field (@0x67b34 `sw $zero,-0x234($2)` and @0x67b38
	   `sw $zero,0x4($3)`) rather than copying through the pointer.
	   Field is onu_control + 0xFDCC, an 8-byte / 2-word struct — confirmed by
	   `./ctx_access.py --ctrl 0xFDCC`, which finds exactly 4 accesses: these two stores plus
	   two READS in onu_gpe_egress_cpu_port_handle, the consumer.

	   🔴 WITHOUT THIS ARM THE FUNCTION DID NOT MERELY "FAIL TO DEREGISTER" — it would
	   memcpy FROM A NULL POINTER and take the kernel down. That is strictly worse than the
	   dangling-pointer symptom this was filed as, and it is on an EXPORTED symbol, so the
	   caller is another module. */
	if (dev == NULL) {
		memset(&(onu_control[0].net_dev), 0x00, sizeof(struct net_dev));
		return 0;
	}

	memcpy(	&(onu_control[0].net_dev), dev, sizeof(struct net_dev));
	return 0;
}

uint8_t net_lan_max_port_get(void)
{
	struct gpe_capability cap;

	if (gpe_device_capability_get(&cap) != ONU_STATUS_OK)
		return 0;
	else
		return cap.max_eth_uni;
}

/*! @} */

/*! @} */
