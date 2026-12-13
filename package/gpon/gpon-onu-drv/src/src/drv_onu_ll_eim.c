/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "ifxos_time.h"		/*@ #FAITHFUL D-wave8d: IFXOS_MSecSleep */
#include "drv_onu_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_register.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_ll_eim.h"

/* time to wait for disabling phy auto-polling */
/*@ #FAITHFUL D-wave8d: MILLISECONDS, and they are SLEEPS, not busy-waits.
   ORACLE eim_phy_autopoll_force_current calls IFXOS_MSecSleep(0x14) = 20 ms;
   eim_phy_autopoll_restore_settings sets $4 = 0x28 at 0x5173c and TAIL-JUMPS to
   IFXOS_MSecSleep = 40 ms. IFXOS_MSecSleep is set_current_state(TASK_INTERRUPTIBLE)
   + schedule_timeout. Ours had onu_udelay(20) = 20 MICROseconds -- 1000x short --
   and no restore settle at all, because ctrl->mdio_lock used to be an IRQ-disabling
   spinlock. Both it and lan_lock[] are semaphores now, matching the oracle. */
#define AUTOPOLL_DISABLE_TIME 20
#define AUTOPOLL_RESTORE_TIME 40

/* The eim_mdio_data_read function provides read access to an external or
   internal Ethernet PHY.
*/
/** Hardware Programming Details
   Parameter list:
   - addr_dev: selected device address
   - addr_reg: selected register address
   - data      : read data

   Trigger a read access by writing to the MDIO control register (MAC_HEADER):
   MAC_HEADER.TA = 00
   MAC_HEADER.REGADR   = addr_dev
   MAC_HEADER.PHYAD    = addr_reg
   MAC_HEADER.OP       = 10           - this is a read access
   MAC_HEADER.ST       = 01           - always the same
   MAC_HEADER.RW       =  1           - this is a read access
   MAC_HEADER.START_TX =  1           - start the access

   Wait until the data word is available:
   while(ISTAT.INT_MAC == 0) {};

   Read the received 16-bit data word:
   data = MAC_DATA.DATA[15:0]
*/
/*@ #FAITHFUL-PORT (#175, patch 999zt) — the A2x MDIO busy-wait bound.
   ORACLE: eim_mdio_data_read @0x510f8 and @0x51190, eim_mdio_data_write @0x511f4 and
   @0x512a4 all load `addiu $16, $zero, 0x9c4` = 2500, and every one of those loops
   delays `addiu $4, $zero, 0xa` = onu_udelay(10). Four oracle sites, four A2x sites
   here, 1:1. We used 100 => a 1 ms ceiling against stock's 25 ms, i.e. 25x short: an
   MDIO transaction that stock waits out, we abandon.
   ⚠ MATCHED ON OPERAND POSITION, not a bare hex grep — llvm-objdump annotates the
   immediate as `<.text+0x9c4>`, which is the documented companion trap; a grep for
   `0x9c4` would also hit label suffixes.
   ⚠ The three eim_a1x_* sites are deliberately NOT changed: the oracle has no A1x code
   at all (#175, proven by a full relocation census of both spans), so that dispatch is
   dead in our tree and giving it stock's timeout would only make dead code look live. */
#define ONU_EIM_MDIO_BUSY_RETRIES	2500

int eim_mdio_data_read(const uint8_t addr_dev, const uint8_t addr_reg,
		       uint16_t *data)
{
	uint32_t cnt;
	if (is_falcon_chip_a1x()) {

		uint32_t cfg = EIM_MAC_HEADER_RW_READ | EIM_MAC_HEADER_START_TX;
		uint32_t val;

		set_val(cfg, 1, EIM_MAC_HEADER_ST_MASK, EIM_MAC_HEADER_ST_OFFSET);
		set_val(cfg, 2, EIM_MAC_HEADER_OP_MASK, EIM_MAC_HEADER_OP_OFFSET);
		set_val(cfg, addr_dev, EIM_MAC_HEADER_PHYAD_MASK,
			EIM_MAC_HEADER_PHYAD_OFFSET);
		set_val(cfg, addr_reg, EIM_MAC_HEADER_REGAD_MASK,
			EIM_MAC_HEADER_REGAD_OFFSET);

		cnt = 100;
		eim_a1x_w32(EIM_ISTAT_INT_MAC, mdio_mac_pdi.istat);
		while (cnt
		       && ((eim_a1x_r32(mdio_mac_pdi.istat) & EIM_ISTAT_INT_MAC) ==
			   EIM_ISTAT_INT_MAC)) {
			cnt--;
			onu_udelay(10);
		}
		if (cnt == 0)
			return -1;

		cnt = 100;
		eim_a1x_w32(cfg, mdio_mac_pdi.mac_header);
		while (cnt && ((eim_a1x_r32(mdio_mac_pdi.istat) &
				EIM_ISTAT_INT_MAC) == 0)) {
			cnt--;
			onu_udelay(10);
		}
		if (cnt == 0)
			return -2;

		/* *data = (eim_a1x_r32(mdio_mac_pdi.mac_data) & EIM_MAC_DATA_DATA_MASK); */
		val = eim_a1x_r32(mdio_mac_pdi.startup);
		if ((addr_dev != get_val(val, EIM_STARTUP_PRTAD_MASK,
						EIM_STARTUP_PRTAD_OFFSET)) ||
			(addr_reg != get_val(val, EIM_STARTUP_DEVAD_MASK,
						EIM_STARTUP_DEVAD_OFFSET)) ) {
			ONU_DEBUG_ERR("MDIO Bus Error: sent %X/%X, read %X/%X",
				addr_dev, addr_reg,
				get_val(val, EIM_STARTUP_PRTAD_MASK,
					EIM_STARTUP_PRTAD_OFFSET),
				get_val(val, EIM_STARTUP_DEVAD_MASK,
					EIM_STARTUP_DEVAD_OFFSET) );
		}
		*data = get_val(val, EIM_STARTUP_DATA_MASK, EIM_STARTUP_DATA_OFFSET);
	} else if (is_falcon_chip_a2x()) {
		cnt = ONU_EIM_MDIO_BUSY_RETRIES;
		while (cnt && eim_a2x_r32(mdio_pdi.mdio_ctrl) & EIM_MDIO_CTRL_MBUSY) {
			cnt--;
			onu_udelay(10);
		}
		if (cnt == 0)
			return -1;
		eim_a2x_w32(EIM_MDIO_CTRL_OP_RD | EIM_MDIO_CTRL_MBUSY_BUSY |
			((addr_dev << EIM_MDIO_CTRL_PHYAD_OFFSET) & EIM_MDIO_CTRL_PHYAD_MASK) |
			((addr_reg << EIM_MDIO_CTRL_REGAD_OFFSET) & EIM_MDIO_CTRL_REGAD_MASK),
			mdio_pdi.mdio_ctrl);
		cnt = ONU_EIM_MDIO_BUSY_RETRIES;
		while (cnt && eim_a2x_r32(mdio_pdi.mdio_ctrl) & EIM_MDIO_CTRL_MBUSY) {
			cnt--;
    			onu_udelay(10);
		}
		if (cnt == 0)
			return -1;

		*data = eim_a2x_r32(mdio_pdi.mdio_read) & EIM_MDIO_READ_RDATA_MASK;
	} else
		return -1;
	return 0;
}

/**
   Write MDIO register.
*/
int eim_mdio_data_write(const uint8_t addr_dev, const uint8_t addr_reg,
			const uint16_t data)
{
	uint32_t cnt;
	if (is_falcon_chip_a1x()) {
		uint32_t cfg = EIM_MAC_HEADER_START_TX;
		uint32_t val;

		set_val(cfg, 1, EIM_MAC_HEADER_ST_MASK, EIM_MAC_HEADER_ST_OFFSET);
		set_val(cfg, 1, EIM_MAC_HEADER_OP_MASK, EIM_MAC_HEADER_OP_OFFSET);
		set_val(cfg, addr_dev, EIM_MAC_HEADER_PHYAD_MASK,
			EIM_MAC_HEADER_PHYAD_OFFSET);
		set_val(cfg, addr_reg, EIM_MAC_HEADER_REGAD_MASK,
			EIM_MAC_HEADER_REGAD_OFFSET);

		eim_a1x_w32(data, mdio_mac_pdi.mac_data);
		/*eim_a1x_w32(data, mdio_mac_pdi.startup); */

		cnt = 100;
		eim_a1x_w32(EIM_ISTAT_INT_MAC, mdio_mac_pdi.istat);
		while (cnt
		       && ((eim_a1x_r32(mdio_mac_pdi.istat) & EIM_ISTAT_INT_MAC) ==
			   EIM_ISTAT_INT_MAC)) {
			cnt--;
			onu_udelay(10);
		}
		if (cnt == 0)
			return -1;

		eim_a1x_w32(cfg, mdio_mac_pdi.mac_header);
		while (cnt && ((eim_a1x_r32(mdio_mac_pdi.istat) &
				EIM_ISTAT_INT_MAC) == 0)) {
			cnt--;
			onu_udelay(10);
		}
		if (cnt == 0)
			return -2;

		val = eim_a1x_r32(mdio_mac_pdi.startup);
		if ((addr_dev != get_val(val, EIM_STARTUP_PRTAD_MASK,
						EIM_STARTUP_PRTAD_OFFSET)) ||
			(addr_reg != get_val(val, EIM_STARTUP_DEVAD_MASK,
						EIM_STARTUP_DEVAD_OFFSET)) ) {
			ONU_DEBUG_ERR("MDIO Bus Error: sent %X/%X, read %X/%X",
				addr_dev, addr_reg,
				get_val(val, EIM_STARTUP_PRTAD_MASK,
					EIM_STARTUP_PRTAD_OFFSET),
				get_val(val, EIM_STARTUP_DEVAD_MASK,
					EIM_STARTUP_DEVAD_OFFSET) );
		}
	} else if (is_falcon_chip_a2x()) {
		cnt = ONU_EIM_MDIO_BUSY_RETRIES;
		while (cnt && eim_a2x_r32(mdio_pdi.mdio_ctrl) & EIM_MDIO_CTRL_MBUSY) {
			cnt--;
			onu_udelay(10);
		}
		if (cnt == 0)
			return -1;
		eim_a2x_w32(data & EIM_MDIO_WRITE_WDATA_MASK, mdio_pdi.mdio_write);
		eim_a2x_w32(EIM_MDIO_CTRL_OP_WR | EIM_MDIO_CTRL_MBUSY_BUSY |
			((addr_dev << EIM_MDIO_CTRL_PHYAD_OFFSET) & EIM_MDIO_CTRL_PHYAD_MASK) |
			((addr_reg << EIM_MDIO_CTRL_REGAD_OFFSET) & EIM_MDIO_CTRL_REGAD_MASK),
			mdio_pdi.mdio_ctrl);
		cnt = ONU_EIM_MDIO_BUSY_RETRIES;
		while (cnt && eim_a2x_r32(mdio_pdi.mdio_ctrl) & EIM_MDIO_CTRL_MBUSY) {
			cnt--;
    			onu_udelay(10);
		}
		if (cnt == 0)
			return -1;
	} else
		return -1;

	return 0;
}

/* the phy_id is matching the first 4 gmac_mux_mode values! */
void eim_gphy_cfg_addr_set(const uint8_t phy_id, const uint8_t phy_addr)
{
	static const uint32_t mask[] = {EIM_GPHY_CFG_ADDR_PHYADR1_MASK,
					EIM_GPHY_CFG_ADDR_PHYADR2_MASK,
					EIM_GPHY_CFG_ADDR_PHYADR1_MASK,
					EIM_GPHY_CFG_ADDR_PHYADR2_MASK};
	static const uint8_t offset[] = {EIM_GPHY_CFG_ADDR_PHYADR1_OFFSET,
					EIM_GPHY_CFG_ADDR_PHYADR2_OFFSET,
					EIM_GPHY_CFG_ADDR_PHYADR1_OFFSET,
					EIM_GPHY_CFG_ADDR_PHYADR2_OFFSET};

	if (phy_id >= 4)
		return;
	eim_w32_mask (mask[phy_id],
			phy_addr << offset[phy_id],
			top_pdi.gphy_cfg_addr[phy_id >> 1]);
}

uint8_t eim_gphy_cfg_addr_get(const uint8_t phy_id)
{
	static const uint8_t offset[] = {EIM_GPHY_CFG_ADDR_PHYADR1_OFFSET,
					EIM_GPHY_CFG_ADDR_PHYADR2_OFFSET,
					EIM_GPHY_CFG_ADDR_PHYADR1_OFFSET,
					EIM_GPHY_CFG_ADDR_PHYADR2_OFFSET};
	if (phy_id >= 4)
		return (uint8_t)ONU_LAN_MDIO_ADDR_NULL;

	return (uint8_t)((eim_r32(top_pdi.gphy_cfg_addr[phy_id >> 1]) >>
			offset[phy_id]) & EIM_GPHY_CFG_ADDR_PHYADR1_MASK);
}

void eim_phy_addr_set(const uint8_t uni_port_id, const uint8_t phy_addr)
{
#ifdef CONFIG_WITH_FALCON_A2X
	if (is_falcon_chip_a2x()) {
		eim_a2x_w32_mask(EIM_PHY_ADDR_ADDR_MASK, phy_addr,
			mdio_pdi.phy_addr[uni_port_id]);
	}
#endif
}

int eim_phy_autopoll_enable_set(const uint8_t uni_port_id, const bool enable)
{
#ifdef CONFIG_WITH_FALCON_A2X
	uint32_t cfg;

	if (uni_port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	if (is_falcon_chip_a2x()) {
		cfg = EIM_MDC_CFG_0_PEN_0 << uni_port_id;
		eim_a2x_w32_mask(cfg, enable ? cfg : 0, mdio_pdi.mdc_cfg_0);
	}
#endif
	return 0;
}

int eim_phy_autopoll_enable_get(const uint8_t uni_port_id, bool *enable)
{
#ifdef CONFIG_WITH_FALCON_A2X
	if (uni_port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	if (is_falcon_chip_a2x()) {
		*enable = eim_a2x_r32(mdio_pdi.mdc_cfg_0) &
			(EIM_MDC_CFG_0_PEN_0<< uni_port_id) ? true : false;
		return 0;
	} else
		return -1;
#else
	return -1;
#endif
}

#ifdef CONFIG_WITH_FALCON_A2X
int eim_phy_autopoll_force_current(const uint8_t phy_addr, uint8_t *port_id,
							   uint32_t *restore)
{
	uint8_t id;
	uint32_t mdio_stat_reg, phy_addr_reg;

	if (!is_falcon_chip_a2x() || !port_id || !restore)
		return -1;

	for (id=0; id < ONU_GPE_MAX_ETH_UNI; id++) {
		/* check if polling is active */
		if (!(eim_a2x_r32(mdio_pdi.mdc_cfg_0) & (EIM_MDC_CFG_0_PEN_0 << id)))
			continue;
		phy_addr_reg = eim_a2x_r32(mdio_pdi.phy_addr[id]);
		/* check for address to be polled */
		if ((phy_addr_reg & EIM_PHY_ADDR_ADDR_MASK) != phy_addr)
			continue;
		*port_id = id;
		*restore = phy_addr_reg;
		mdio_stat_reg = eim_a2x_r32(mdio_pdi.mdio_stat[id]);
		/* PHY active Status */
		if ( (mdio_stat_reg & EIM_MDIO_STAT_PACT) ==
				      EIM_MDIO_STAT_PACT_ACTIVE) {
			unsigned temp=0;
			/* Link Status */
			if ( (mdio_stat_reg & EIM_MDIO_STAT_LSTAT) ==
					      EIM_MDIO_STAT_LSTAT_UP) {
				phy_addr_reg &= EIM_PHY_ADDR_ADDR_MASK;
				phy_addr_reg |= EIM_PHY_ADDR_LNKST_UP;
				temp = ( (mdio_stat_reg & EIM_MDIO_STAT_SPEED_MASK) 
						>> EIM_MDIO_STAT_SPEED_OFFSET);
				phy_addr_reg |= (temp << EIM_PHY_ADDR_SPEED_OFFSET)
						& EIM_PHY_ADDR_SPEED_MASK;
				if ((mdio_stat_reg & EIM_MDIO_STAT_FDUP) ==
						     EIM_MDIO_STAT_FDUP_FULL)
					phy_addr_reg |= EIM_PHY_ADDR_FDUP_EN;
				else 
					phy_addr_reg |= EIM_PHY_ADDR_FDUP_DIS;
				if ((mdio_stat_reg & EIM_MDIO_STAT_RXPAUEN) ==
						     EIM_MDIO_STAT_RXPAUEN_EN)
					phy_addr_reg |= EIM_PHY_ADDR_FCONRX_EN;
				else
					phy_addr_reg |= EIM_PHY_ADDR_FCONRX_DIS;
				if ((mdio_stat_reg & EIM_MDIO_STAT_TXPAUEN) ==
						     EIM_MDIO_STAT_TXPAUEN_EN)
					phy_addr_reg |= EIM_PHY_ADDR_FCONTX_EN;
				else
					phy_addr_reg |= EIM_PHY_ADDR_FCONTX_DIS;
				eim_a2x_w32(phy_addr_reg, mdio_pdi.phy_addr[id]);
			}
		}
		/* disable auto-polling */
		eim_a2x_w32_mask(EIM_MDC_CFG_0_PEN_0 << id, 0, mdio_pdi.mdc_cfg_0);
		IFXOS_MSecSleep(AUTOPOLL_DISABLE_TIME);
		return 0;
	}
	return -1;
}

void eim_phy_autopoll_restore_settings(uint8_t port_id, uint32_t restore)
{
	if (is_falcon_chip_a2x()) {
		/* enable auto-polling */
		eim_a2x_w32_mask(0, EIM_MDC_CFG_0_PEN_0 << port_id,
			mdio_pdi.mdc_cfg_0);
		eim_a2x_w32(restore, mdio_pdi.phy_addr[port_id]);
		/*@ #FAITHFUL D-wave8d: the oracle TAIL-JUMPS to IFXOS_MSecSleep(0x28)
		   here ($4 set at 0x5173c) -- a 40 ms settle we omitted entirely. */
		IFXOS_MSecSleep(AUTOPOLL_RESTORE_TIME);
	}
}

int eim_phy_autopoll_status_get(uint8_t port_id, uint32_t *mdio_stat)
{
	if (port_id >= ONU_GPE_MAX_ETH_UNI || !mdio_stat)
		return -1;

	*mdio_stat = eim_a2x_r32(mdio_pdi.mdio_stat[port_id]);
	return 0;
}
#endif /* CONFIG_WITH_FALCON_A2X */

int eim_short_preamble_enable_set(const uint8_t uni_port_id, const bool enable)
{
	if (uni_port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	/*@ #FAITHFUL-FIX(short preamble bit) — DEVIATIONS §C (W403 LL-09, TASKS #421 D9, W423).
	   The oracle (@0x517f4-0x517fc: `addiu $3,$zero,-0x101' = ~0x100, `and', `or $5,$2,$17' with
	   $17 = enable & 0xff) clears SHORTPRE (bit 8) and ORs `enable' into bit 0 — the LSB of the
	   IPG field (EIM_MAC_CTRL_1_IPG_MASK 0xF): "enable" grew the inter-packet gap by one byte
	   and never shortened the preamble, and eim_short_preamble_enable_get (which tests
	   SHORTPRE) never read back what was set. SHORTPRE now follows `enable' and IPG is left
	   alone. enable == false (the only value stock's `onu lancs … 0 1' passes) is the
	   oracle's write exactly: clear bit 8, OR 0. */
	eim_w32_mask(EIM_MAC_CTRL_1_SHORTPRE,
		     enable ? EIM_MAC_CTRL_1_SHORTPRE_EN : 0,
		     mac_pdi[uni_port_id].ctrl_1);
	return 0;
}

int eim_short_preamble_enable_get(const uint8_t uni_port_id, bool *enable)
{
	if (uni_port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	*enable = eim_r32(mac_pdi[uni_port_id].ctrl_1) &
			  EIM_MAC_CTRL_1_SHORTPRE ? true : false;

	return 0;
}

int eim_flow_ctrl_set(const uint8_t port_id,
		      const enum lan_mode_flow_control mode)
{
	uint32_t cfg;

	if (port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	if (is_falcon_chip_a1x()) {
		switch (mode) {
		case LAN_FLOW_CONTROL_MODE_AUTO:
			cfg = EIM_MAC_CTRL_0_FCON_AUTO;
			break;
		case LAN_FLOW_CONTROL_MODE_RX:
			cfg = EIM_MAC_CTRL_0_FCON_RX;
			break;
		case LAN_FLOW_CONTROL_MODE_TX:
			cfg = EIM_MAC_CTRL_0_FCON_TX;
			break;
		case LAN_FLOW_CONTROL_MODE_RXTX:
			cfg = EIM_MAC_CTRL_0_FCON_RXTX;
			break;
		case LAN_FLOW_CONTROL_MODE_NONE:
			cfg = EIM_MAC_CTRL_0_FCON_NONE;
			break;
		default:
			return -1;
		}

		eim_w32_mask(EIM_MAC_CTRL_0_FCON_MASK, cfg, mac_pdi[port_id].ctrl_0);
	}

	if (is_falcon_chip_a2x()) {
		switch (mode) {
		case LAN_FLOW_CONTROL_MODE_AUTO:
			cfg = EIM_PHY_ADDR_FCONTX_AUTO | EIM_PHY_ADDR_FCONRX_AUTO;
			break;
		case LAN_FLOW_CONTROL_MODE_RX:
			cfg = EIM_PHY_ADDR_FCONTX_DIS | EIM_PHY_ADDR_FCONRX_EN;
			break;
		case LAN_FLOW_CONTROL_MODE_TX:
			cfg = EIM_PHY_ADDR_FCONTX_EN | EIM_PHY_ADDR_FCONRX_DIS;
			break;
		case LAN_FLOW_CONTROL_MODE_RXTX:
			cfg = EIM_PHY_ADDR_FCONTX_EN | EIM_PHY_ADDR_FCONRX_EN;
			break;
		case LAN_FLOW_CONTROL_MODE_NONE:
			cfg = EIM_PHY_ADDR_FCONTX_DIS | EIM_PHY_ADDR_FCONRX_DIS;
			break;
		default:
			return -1;
		}
		eim_a2x_w32_mask(EIM_PHY_ADDR_FCONTX_MASK |
				 EIM_PHY_ADDR_FCONRX_MASK,
				 cfg,
				 mdio_pdi.phy_addr[port_id]);
	}

	return 0;
}

int eim_duplex_mode_set(const uint8_t port_id, const enum lan_mode_duplex mode)
{
	uint32_t cfg;

	if (port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	if (is_falcon_chip_a1x()) {
		switch (mode) {
		case LAN_PHY_MODE_DUPLEX_AUTO:
			cfg = EIM_MAC_CTRL_0_FDUP_AUTO;
			break;
		case LAN_PHY_MODE_DUPLEX_FULL:
			cfg = EIM_MAC_CTRL_0_FDUP_EN;
			break;
		case LAN_PHY_MODE_DUPLEX_HALF:
			cfg = EIM_MAC_CTRL_0_FDUP_DIS;
			break;
		default:
			return -1;
		}
		eim_w32_mask(EIM_MAC_CTRL_0_FDUP_MASK, cfg, mac_pdi[port_id].ctrl_0);
	}

	if (is_falcon_chip_a2x()) {
		switch (mode) {
		case LAN_PHY_MODE_DUPLEX_AUTO:
			cfg = EIM_PHY_ADDR_FDUP_AUTO;
			break;
		case LAN_PHY_MODE_DUPLEX_FULL:
			cfg = EIM_PHY_ADDR_FDUP_EN;
			break;
		case LAN_PHY_MODE_DUPLEX_HALF:
			cfg = EIM_PHY_ADDR_FDUP_DIS;
			break;
		default:
			return -1;
		}
		eim_a2x_w32_mask(EIM_PHY_ADDR_FDUP_MASK, cfg,
				mdio_pdi.phy_addr[port_id]);
	}
	return 0;
}

void eim_duplex_mode_get(const uint8_t port_id, enum lan_mode_duplex *mode)
{
	uint32_t reg;

	reg = eim_r32(mac_pdi[port_id & 0x3].pstat);

	*mode = reg & EIM_MAC_PSTAT_FDUP_FULL ? LAN_PHY_MODE_DUPLEX_FULL:
						LAN_PHY_MODE_DUPLEX_HALF;
}

int eim_speed_mode_set(const uint8_t port_id, const enum lan_mode_speed mode)
{
	uint32_t cfg;

	if (port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	if (is_falcon_chip_a2x()) {
		switch (mode) {
		case LAN_MODE_SPEED_AUTO:
			cfg  = EIM_PHY_ADDR_SPEED_AUTO;
			break;
		case LAN_MODE_SPEED_10:
			cfg = EIM_PHY_ADDR_SPEED_M10;
			break;
		case LAN_MODE_SPEED_100:
			cfg = EIM_PHY_ADDR_SPEED_M100;
			break;
		case LAN_MODE_SPEED_1000:
			cfg = EIM_PHY_ADDR_SPEED_G1;
			break;
		case LAN_MODE_SPEED_200:
		case LAN_MODE_SPEED_2500:
			/* ignore without non-error */
			return 0;
		default:
			return -1;
		}
		eim_a2x_w32_mask(EIM_PHY_ADDR_SPEED_MASK, cfg,
				mdio_pdi.phy_addr[port_id]);
	}
	return 0;
}


int eim_fcs_enable(const uint8_t port_id, const bool enable)
{
	if (port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	eim_w32_mask(EIM_MAC_CTRL_0_FCS,
		     enable ? EIM_MAC_CTRL_0_FCS_EN : 0,
		     mac_pdi[port_id].ctrl_0);
	return 0;
}

/*@* #FAITHFUL-PORT(999zzzzs5) eim_mac_jumbo_enable — oracle @0x523a4, 104 B.
 *
 * `GMAC[idx]+0x3c = (rd & ~8) | (enable ? 8 : 0)` — bit 3 is EIM_MAC_CTRL_2_MLEN_JUMBO.
 * Address arithmetic verified against the oracle: `andi $4,$4,3` @0x523ac then
 * `sll $2,$4,3` + `sll $4,$4,5` + `addu` @0x523b8-0x523c0 == idx*0x28, `addiu $16,$16,0x3c`
 * @0x523c8 — i.e. `mac_pdi[idx].ctrl_2` in our register map.
 *
 * ⛔ NO RANGE CHECK, AND THAT IS DELIBERATE. The oracle MASKS the index (`idx & 3`) instead of
 *   rejecting it, exactly as eim_mac_lpi_status_get does. Masking is memory-safe here — mac_pdi[]
 *   has four elements, so `& 3` cannot leave the array — so this is NOT a §A bounds site and must
 *   not grow a `>= ONU_GPE_MAX_ETH_UNI` guard "for consistency" with its neighbours above.
 *
 * ⛔ AND IT RETURNS void, NOT `int 0`. The oracle ENDS IN A TAIL CALL — `j onu_register_write`
 *   @0x52404 — so it never materialises a return value of its own, and the caller ignores it.
 *   An `int` returning 0 here is a return code 7.5.1 cannot produce: gate 6u-c (ret_set) caught
 *   exactly that on the first attempt at this patch, WEAK 0 -> 1.
 *
 * ⭐ WHY IT EXISTS NOW (#386 follow-up): the jumbo bit was previously set by a raw
 *   `reg_w32(reg_r32(0xBD8000B4) | 0xd, ...)` buried in sgmii_serdes_init — the wrong value, the
 *   wrong mechanism and the wrong place. The oracle sets it from lan_port_cfg_set, once, through
 *   this helper. Measured on stock: the three unconfigured lanes read 0x5 at +0x3c and the
 *   configured lane reads 0xd, i.e. bit 3 is the only bit anything sets.
 */
void eim_mac_jumbo_enable(const uint8_t port_id, const bool enable)
{
	eim_w32_mask(EIM_MAC_CTRL_2_MLEN_JUMBO,
		     enable ? EIM_MAC_CTRL_2_MLEN_JUMBO : 0,
		     mac_pdi[port_id & 0x3].ctrl_2);
}

int eim_gmii_mode_set(const uint8_t port_id, const enum eim_gmii_mode mode)
{
	uint32_t val = 0;

	if (port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	set_val(val, (uint32_t)mode,
		EIM_MAC_CTRL_0_GMII_MASK, EIM_MAC_CTRL_0_GMII_OFFSET);

	eim_w32_mask(EIM_MAC_CTRL_0_GMII_MASK, val, mac_pdi[port_id].ctrl_0);

	return 0;
}

int eim_gmii_mode_get(const uint8_t port_id, enum eim_gmii_mode *mode)
{
	uint32_t val = 0;

	if (port_id >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	val = eim_r32(mac_pdi[port_id].ctrl_0);
	val = ((val >> EIM_MAC_CTRL_0_GMII_OFFSET) & EIM_MAC_CTRL_0_GMII_MASK);

	*mode = (enum eim_gmii_mode)val;

	return 0;
}

/*@* #FAITHFUL-PORT eim_mac_lpi_status_get — oracle @0x52480-region, 132 B (W107 §3).
 *
 * `void f(uint8_t idx, uint8_t out[4])` — two reads, four 1-bit extractions, no return value.
 * ⛔ NO RANGE CHECK AND NO ERROR RETURN. An out-of-range idx is MASKED to `idx & 3`. Do not add a
 *   check: the caller ignores the return, so a rejection would be invisible and would silently
 *   skip two output fields instead.
 * ⚠ THE `+1` IN THE ORACLE'S `eim + 0x28*((idx&3)+1)` IS REAL, and in our register map it is
 *   already accounted for: `struct eim_mac_pdi_a2x mac_pdi[4]` starts at eim+0x28, so
 *   `mac_pdi[idx & 3]` IS that address. Writing `mac_pdi[(idx & 3) + 1]` would be off by one block.
 * ⛔ THE CALLER MUST PASS `(3 - pport) & 0xff`, NOT `pport` — the logical LAN port is INVERTED to
 *   reach the EIM MAC index. That inversion lives at the call site (W110 §11.2), not here.
 */
void eim_mac_lpi_status_get(const uint8_t idx, uint8_t *out)
{
	uint32_t a, b;

	a = eim_r32(mac_pdi[idx & 3].pstat);		/* blk + 0x00 */
	out[0] = (uint8_t)(a & 1);			/* -> `rx`  */
	out[1] = (uint8_t)((a >> 1) & 1);		/* -> `tx`  */

	b = eim_r32(mac_pdi[idx & 3].pisr);		/* blk + 0x04 */
	out[2] = (uint8_t)((b >> 7) & 1);		/* -> `on`  */
	out[3] = (uint8_t)((b >> 8) & 1);		/* -> `off` */
}

void eim_xmii_enable(const uint8_t xmii_idx, const bool enable)
{
	eim_w32_mask(EIM_MII_CFG_EN, enable ? EIM_MII_CFG_EN : 0,
		     mii_pdi[xmii_idx & 0x1].mii_cfg);
}

void eim_xmii_reset(const uint8_t xmii_idx, const bool on)
{
	eim_w32_mask(EIM_MII_CFG_RES, on ? EIM_MII_CFG_RES_ON : 0,
		     mii_pdi[xmii_idx & 0x1].mii_cfg);
}

void eim_xmii_mode_set(const uint8_t xmii_idx, const enum eim_xmii_mode mode)
{
	eim_w32_mask(EIM_MII_CFG_MIIMODE_MASK, (uint32_t)mode,
		     mii_pdi[xmii_idx & 0x1].mii_cfg);
}

void eim_xmii_jitter_buf_enable(const uint8_t xmii_idx, const bool rxb,
				const bool txb)
{
	eim_w32_mask(EIM_BUFF_RXB_EN, rxb ? EIM_BUFF_RXB_EN : 0,
		     mii_pdi[xmii_idx & 0x1].buff);
	eim_w32_mask(EIM_BUFF_TXB_EN, txb ? EIM_BUFF_TXB_EN : 0,
		     mii_pdi[xmii_idx & 0x1].buff);
}

void eim_xmii_clk_rate_set(const uint8_t xmii_idx,
			   const enum eim_xmii_clk_rate val)
{
	eim_w32_mask(EIM_MII_CFG_MIIRATE_MASK,
		     (uint32_t)(val << EIM_MII_CFG_MIIRATE_OFFSET),
		     mii_pdi[xmii_idx & 0x1].mii_cfg);
}

void eim_xmii_clk_dly_set(const uint8_t xmii_idx, const uint8_t tx_dly,
			  const uint8_t rx_dly)
{
	eim_w32_mask(EIM_PCDU_TXDLY_MASK,
		     (tx_dly << EIM_PCDU_TXDLY_OFFSET) & EIM_PCDU_TXDLY_MASK,
		     mii_pdi[xmii_idx & 0x1].pcdu);
	eim_w32_mask(EIM_PCDU_RXDLY_MASK,
		     (rx_dly << EIM_PCDU_RXDLY_OFFSET) & EIM_PCDU_RXDLY_MASK,
		     mii_pdi[xmii_idx & 0x1].pcdu);
}

void eim_mac_loop_enable(const uint8_t port_id, const bool en)
{
	eim_w32_mask(EIM_MAC_TESTEN_LOOP, en ? EIM_MAC_TESTEN_LOOP_EN : 0,
		     mac_pdi[port_id & 0x3].testen);
}

void eim_mii_loop_enable(const uint8_t xmii_idx, const bool en)
{
	eim_w32_mask(EIM_MII_CFG_LPBK, en ? EIM_MII_CFG_LPBK_EN: 0,
		     mii_pdi[xmii_idx & 0x1].mii_cfg);
}

/*@* Enable or disable SGMII carrier extension.

    #FAITHFUL-PORT of the oracle's `eim_sgmii_carrier_ext_set` @0x52ac4 (180 B), decoded
    personally 2026-08-27. Two read-modify-writes on the TBI PDI block, both set-or-clear:

        52adc  andi  $18, $4, 0xff         <- the argument is truncated to 8 bits FIRST
        52af0  addiu $5, $zero, -0x11      <- ~0x10
        52af4  bnez  $18, 0x52b4c            (the enable arm)
        52af8    and $5, $2, $5              DELAY SLOT: tbictl &= ~0x10 on BOTH arms
        52b4c  ori   $5, $5, 0x10          <- enable arm only
        ...    tbictlt &= ~1  on both arms (52b3c/52b68)
        52b48  move  $3, $zero             <- disable arm: bit := 0   (a delay slot)
        52b74  addiu $3, $zero, 0x1        <- enable  arm: bit := 1   (a delay slot)
        52b18  or    $5, $5, $3            <- converge, then TAIL j onu_register_write

    ⇒ `tbictl` (+0x14) bit 4 and `tbictlt` (+0x18) bit 0 both become `(en & 0xff) != 0`.
    ⚠ THE MASK IS APPLIED ON BOTH ARMS and only the OR differs — the two `and`s sit in delay slots,
    so a port that clears the bit only in the disable arm leaves it set forever once enabled.
    ⚠ The `& 0xff` is the oracle's, not a tidy-up: a caller passing 0x100 disables. */
void eim_sgmii_carrier_ext_set(const uint32_t en)
{
	const uint32_t e = (en & 0xff) ? 1u : 0u;

	sxgmii_w32_mask(0x10, e ? 0x10 : 0, tbi_pdi_tbictl);	/* +0x14 bit 4 */
	sxgmii_w32_mask(0x01, e, tbi_pdi_tbictlt);		/* +0x18 bit 0 */
}

/*@* Program the SGMII auto-negotiation advertisement and control.

    #FAITHFUL-PORT of the oracle's `eim_sgmii_autonegotiation_setup` @0x52b78 (144 B), decoded
    personally; a4_specs/W120 §C and W107 §Q2 agree instruction-for-instruction.

    ⚠⚠ ORDER MATTERS AND IT IS NOT THE OBVIOUS ONE: the carrier-extension teardown runs FIRST
    (`jal` @0x52b98, before every register write), even though it is the least conspicuous part of
    the function. It is always called with 0.

    ⚠ THE `mode` DISPATCH HAS THREE OUTCOMES, and the third is the one a port loses:
      mode == 1 -> txanegh := 0x00000000, txanegl := 1     (`move $5,$zero` @0x52bb8, a delay slot)
      mode == 2 -> txanegh := 0x00000098, txanegl := 1     (`addiu $5,$zero,0x98` @0x52bc8)
      anything else -> NEITHER advertisement write happens  (`bne $16,$2,0x52be4` @0x52bbc jumps
                       straight past both)
    The two `txanegh` values are mutually exclusive arms of one branch, NOT a two-pass sequence.

    ⚠ `anegctl` (+0x10) := 0x35 on ALL modes, including the ones that skip the advertisement.
    ⚠ There is NO write-1-to-clear acknowledge anywhere here — this function performs ZERO register
    reads of its own (W120 §C.3, probe positive-controlled against 8 real W1C sites elsewhere). The
    SGMII block's ack lives in `eim_sgmii_rxaneg_get` on `sxgmii+0x2c`, landed separately in r273.
    ⚠ Returns literal 0 (`move $2,$zero` @0x52bfc); no error path exists. */
int eim_sgmii_autonegotiation_setup(const uint32_t mode)
{
	/*@ 🔴 #FAITHFUL-999zzzzgr — BOTH HALVES OF THE LINE THIS REPLACES WERE WRONG, and the
	   comment is what made it look decoded. It read "@0x52b90, level 1 = ONU_DBG_MSG",
	   citing an oracle address for an OURS-ONLY string and calling level 1 by the name of
	   level 0. W237 measured the site: the literal is `SGMII: enable ANEG' (symidx 2200,
	   .rodata.str1.4+0x15000, zero addend), it takes NO argument, and the LEVEL is set in
	   the jal's DELAY SLOT @0x52b94 to 1 = ONU_DBG_WRN.
	   ⚠ It is UNGUARDED — the first call in the function, 20 bytes before the first branch,
	   so no caller-side gating can suppress it. Emitted for every mode, including the ones
	   that write no advertisement.
	   ⚠ Still SILENT on stock: onu_debug_print needs level >= onu_debug_lvl, and onu_init
	   seeds that to 2. This is parity, not observability. */
	ONU_DEBUG_WRN("SGMII: enable ANEG");

	eim_sgmii_carrier_ext_set(0);				/*@ @0x52b98 — FIRST */

	if (mode == 1) {
		sxgmii_w32(0x00000000, tbi_pdi_txanegh);	/*@ @0x52bb8 */
		sxgmii_w32(0x00000001, tbi_pdi_txanegl);	/*@ @0x52bd8 */
	} else if (mode == 2) {
		sxgmii_w32(0x00000098, tbi_pdi_txanegh);	/*@ @0x52bc8 */
		sxgmii_w32(0x00000001, tbi_pdi_txanegl);
	}
	/* modes 0 and >= 3 write NEITHER advertisement — the oracle's own third arm. */

	sxgmii_w32(0x00000035, tbi_pdi_anegctl);		/*@ @0x52be8 — ALL modes */
	return 0;
}

/*@ #FAITHFUL-999zzzzzzzzz7 (#475, W558 §2.1-§2.3, §2.6): the four SGMII/SERDES leaves the oracle keeps as NAMED
   functions and our port had inlined into the LAN poll — called from the 7.5.1 autoneg dispatch and poll callbacks in
   drv_onu_lan.c exactly where the oracle calls them. */

/*@* oracle eim_sgmii_tbisync_get @0x5251c (48 B): `r = R(sxgmii+0x24)`, `return -(((r ^ 8) >> 3) & 1)` (@0x52538-
    0x52540) — 0 when TBISTAT bit 3 (sync) is SET, -1 when it is clear. */
int eim_sgmii_tbisync_get(void)
{
	return (sxgmii_r32(tbi_pdi_tbistat) & 0x8) ? 0 : -1;
}

/*@* #FAITHFUL-DEVIATION(host lane rx errors) — DEVIATIONS §B B63, W1437 part SG: the TBI's 8b/10b receive-error counter.
    7.5.1 never touches TBITEST (+0x1C) or RXERR (+0x20) — its complete sxgmii set is +0x00..0x18, 0x24, 0x2C, 0x34,
    0x3C, 0x48 (ORA2 Q3, hand-traced) — so the counter is off on stock and nothing else in the driver writes TBITEST.
    MEASURED on the bench spare (r687): RXERR stays 0 with TBITEST = 0; with RXEREN (bit 2) set it stays 0 on a clean
    lane, reads 0xFF (saturated) after a garbled stretch and CLEARS ON READ; the lane stayed in sync while the bit was
    switched on and off. Enable: called by sgmii_bringup after eim_sgmii_init (every fresh bring-up and every re-kick,
    whose deactivate may reset the block); RMW, JITE (bits 1:0, the transmit test pattern) kept as found. */
void eim_sgmii_rxerr_count_enable(void)
{
	sxgmii_w32_mask(0, TBITEST_RXEREN, tbi_pdi_tbitest);
}

/** ... and its ONE reader, the host lane's regular poll (sgmii_lane_sync, drv_onu_lan.c): the errors since the last read. */
uint32_t eim_sgmii_rxerr_get(void)
{
	return sxgmii_r32(tbi_pdi_rxerr) & RXERR_RXERRC_MASK;
}

/*@* oracle eim_sgmii_autoneg_restart @0x52460 (104 B): ANEGCTL |= 8 (@0x52488), onu_udelay(1) (@0x52490),
    ANEGCTL &= ~8 (tail @0x524c0). Its ONLY caller is the TBI mode swap's tail (@0x433c8). */
void eim_sgmii_autoneg_restart(void)
{
	sxgmii_w32(sxgmii_r32(tbi_pdi_anegctl) | 0x8, tbi_pdi_anegctl);
	onu_udelay(1);
	sxgmii_w32(sxgmii_r32(tbi_pdi_anegctl) & ~0x8u, tbi_pdi_anegctl);
}

/*@* oracle eim_sgmii_autoneg_enable @0x524c8 (84 B): ANEGCTL = (R & ~4) | ((en & 0xff) ? 4 : 0) (`li -5` @0x524f0,
    `movz` @0x524fc, tail @0x52514). */
void eim_sgmii_autoneg_enable(const uint32_t en)
{
	sxgmii_w32((sxgmii_r32(tbi_pdi_anegctl) & ~0x4u) | ((en & 0xff) ? 0x4 : 0), tbi_pdi_anegctl);
}

/*@* oracle eim_serdes_autonegotiation_setup(duplex, flow) @0x52c08 (204 B) — the 1000BASE-X (autoneg_mode 3)
    advertisement, built from the CONFIGURED duplex and flow control (W550 D3: ours hard-coded 0x1E0):
        duplex 1 -> 0x20 · 2 -> 0x40 · other -> 0x60                         (@0x52c40-0x52c58)
        flow   0,1 -> |0x180 · 2 -> |0x100 · 3 -> |0x080 · >=4 -> nothing    (@0x52c60-0x52c84)
    carrier_ext_set(1) FIRST (@0x52c34), then TXANEGH = w>>8, TXANEGL = w&0xff, ANEGCTL = 0x37. Returns 0. */
int eim_serdes_autonegotiation_setup(const uint32_t duplex, const uint32_t flow)
{
	uint32_t w;

	ONU_DEBUG_WRN("SERDES: enable ANEG");			/*@ level 1, @0x52c2c */
	eim_sgmii_carrier_ext_set(1);				/*@ @0x52c34 */

	w = (duplex == 1) ? 0x20 : (duplex == 2) ? 0x40 : 0x60;
	if (flow == 2)
		w |= 0x100;
	else if (flow < 2)
		w |= 0x180;
	else if (flow == 3)
		w |= 0x080;

	sxgmii_w32(w >> 8, tbi_pdi_txanegh);			/*@ @0x52c90 */
	sxgmii_w32(w & 0xff, tbi_pdi_txanegl);			/*@ @0x52ca0 */
	sxgmii_w32(0x37, tbi_pdi_anegctl);			/*@ @0x52cb0 */
	return 0;
}

void eim_sgmii_loop_enable(const bool en)
{
	sxgmii_w32_mask(CFG_LPB, en ? CFG_LPB_LOOP : 0, s_sgmii_pcs_pdi_cfg);
}

void eim_central_interrupt_enable_set(const uint32_t clear, const uint32_t set)
{
	eim_w32_mask(clear, set, top_pdi.eim_ier);
}

uint32_t eim_central_interrupt_enable_get(void)
{
	return eim_r32(top_pdi.eim_ier);
}

void eim_mac_cnt_get(const uint8_t idx, struct mac_counter *cnt)
{
	const uint8_t port = idx;

	memset(cnt, 0x0, sizeof(struct mac_counter));
	/*@ #FAITHFUL-PORT(473 eim mac cnt bound) — 999zzzzzzzzz879, V2 §7a / W587: 7.5.1 returns the zeroed struct
	   with NO register read for idx >= 4 (`sltiu $2,$17,4' / `beqz' @0x52094/0x52098 -> epilogue); ours used
	   to read lane idx & 3. Reachable only through a userland portmap byte > 3 (lan_cnt_update). */
	if (port >= 4)
		return;

	cnt->rx_fcs_err = (uint64_t)eim_r32(top_pdi.eim_mib_fcser[port]);
	cnt->tx_jabber_frames = (uint64_t)eim_r32(top_pdi.eim_mib_ovsz[port]);
	cnt->algn_err = (uint64_t)eim_r32(top_pdi.eim_mib_algn[port]);
	cnt->late_col = (uint64_t)eim_r32(top_pdi.eim_mib_late_col[port]);
	cnt->exc_col = (uint64_t)eim_r32(top_pdi.eim_mib_exc_col[port]);
	cnt->sgl_col = (uint64_t)eim_r32(top_pdi.eim_mib_sgl_col[port]);
	cnt->mul_col = (uint64_t)eim_r32(top_pdi.eim_mib_mul_col[port]);
	cnt->def_trans = (uint64_t)eim_r32(top_pdi.eim_mib_def_trans[port]);
}

/*@ #FAITHFUL-PORT (#178, patch 999zw) — the two LPI TIMER fields of MAC_CTRL_4.

   ORACLE `eim_mac_lpi_enable` @0x521bc, 296 B, void(uint8_t port, uint8_t enable).
   It performs THREE SEPARATE read-modify-writes on ONE register — MAC_CTRL_4 at
   `*eim + (port & 3) * 40 + 0x44` (= our `mac_pdi[port].ctrl_4`, offset 0x44 in
   `struct eim_mac_pdi_a2x`, so the address was already right) — in this order:

     1. bits [6:0]   WAIT   <- 0x14 (=20) when enabling, 0 when disabling
     2. bits [14:8]  GWAIT  <- 0x32 (=50) when enabling, 0 when disabling
     3. bit  7       LPIEN  <- 0x80      when enabling, 0 when disabling

   Ours did only step 3, so the LPI wait timers stayed at whatever reset left them:
   the feature was switched on without ever being configured. That is the whole of
   the 96 B-vs-296 B size gap #178 recorded, and #178 was RIGHT — worth saying,
   because the task register's documented habit is to OVERSTATE. Measured, not
   assumed: our body is one eim_w32_mask, the oracle's is three RMWs.

   ⚠ THE ORDER IS LOAD-BEARING AND MUST NOT BE "TIDIED". Bit 7 sits BETWEEN the two
   fields it arms, and the oracle deliberately programs both timers BEFORE flipping
   the enable. Writing LPIEN first would arm the MAC with unconfigured timers for the
   duration of two more register writes. Nothing in C or in the build stops a later
   edit from reordering these three calls, and no size check would notice.

   ⚠ THREE SEPARATE RMWs, not one. The oracle issues a fresh onu_register_read before
   each write (3 reads + 3 writes to the same address). Merging them into a single
   masked write would be smaller, faster, and NOT what stock does.

   VERIFIED IMMEDIATES, matched on OPERAND POSITION per the companion trap (a bare
   hex grep also matches llvm-objdump's `<.text+0xNNN>` branch-target annotations):
     `ori   $5, $5, 0x14`     @0x52244  (WAIT  set, enable arm)
     `ori   $5, $2, 0x3200`   @0x52264  (GWAIT set, enable arm; 0x32 << 8)
     `addiu $5, $zero, -0x80` @0x52204  (~0x7F clear mask, both arms)
     `addiu $3, $zero, 0x80`  @0x52290  (LPIEN set, in the DELAY SLOT of `j 0x52218`)
     `move  $3, $zero`        @0x522e0  (LPIEN clear, delay slot of the disable arm)
   The two arms share one exit block that sits PHYSICALLY BETWEEN them, so the order
   above is read off the branch graph (BB0->BB3->BB2 / BB0->BB1->BB4->BB2), NOT off
   address order — address order is not execution order.

   Field NAMES come from our own register header (drv_onu_reg_eim.h: WAIT_MASK 0x7F,
   GWAIT_MASK 0x7F00), not from the oracle binary, which names neither. The oracle's
   `lpic*`/`lpit*` strings are a RED HERRING — they belong to the TMU register-name
   list at 0xBD404000, not to EIM.

   NOT CHANGED, deliberately: the oracle masks `enable & 0xff` before testing it and
   does not range-check `port` (it silently wraps via `andi $4,$4,0x3`). Ours takes a
   `bool` and already masks the port identically, so both already match. */
#define ONU_EIM_LPI_WAIT	0x14
#define ONU_EIM_LPI_GWAIT	0x32

void eim_mac_lpi_enable(const uint8_t port_id, const bool en)
{
	const uint8_t port = port_id & 0x3;

	eim_w32_mask(EIM_MAC_CTRL_4_WAIT_MASK,
		     en ? (ONU_EIM_LPI_WAIT << EIM_MAC_CTRL_4_WAIT_OFFSET) : 0,
		     mac_pdi[port].ctrl_4);
	eim_w32_mask(EIM_MAC_CTRL_4_GWAIT_MASK,
		     en ? (ONU_EIM_LPI_GWAIT << EIM_MAC_CTRL_4_GWAIT_OFFSET) : 0,
		     mac_pdi[port].ctrl_4);
	eim_w32_mask(EIM_MAC_CTRL_4_LPIEN, en ? EIM_MAC_CTRL_4_LPIEN : 0,
		     mac_pdi[port].ctrl_4);
}

void eim_mac_frame_length_set(const uint16_t val)
{
	eim_w32(val & EIM_MAC_FLEN_LEN_MASK, macs_top_pdi.mac_flen);
}

uint16_t eim_mac_frame_length_get(void)
{
	return eim_r32(macs_top_pdi.mac_flen) & EIM_MAC_FLEN_LEN_MASK;
}

/*@ #FAITHFUL-AUDIT C-pause: byte-exact transplant of oracle eim_pfsa_set@0x52f48 +
   eim_pfsa_mode_set@0x53038 (llvm-objdump -d -r verified). The Pause-frame Source
   Address is a single GLOBAL value in the EIM MAC-top PDI (the oracle takes no port
   arg): mac_pfsa[2]=(mac0<<8)|mac1, [1]=(mac2<<8)|mac3, [0]=(mac4<<8)|mac5 (0x10/0x0c
   /0x08); mac_pfad_cfg (0x04) bit0 = individual-SA enable. Replaces the ABI stub that
   ACK'd the ioctl and wrote nothing. */
void eim_pfsa_set(const uint8_t *mac)
{
	eim_w32(((uint32_t)mac[0] << 8) | mac[1], macs_top_pdi.mac_pfsa[2]);
	eim_w32(((uint32_t)mac[2] << 8) | mac[3], macs_top_pdi.mac_pfsa[1]);
	eim_w32(((uint32_t)mac[4] << 8) | mac[5], macs_top_pdi.mac_pfsa[0]);
}

void eim_pfsa_mode_set(const uint8_t enable)
{
	eim_w32(enable & 0x1, macs_top_pdi.mac_pfad_cfg);
}

/*@ #FAITHFUL-PORT (task #70): eim_pfsa_get@0x52fc4 + eim_pfsa_mode_get@0x5304c — the read-back
   mirror of eim_pfsa_set/eim_pfsa_mode_set (llvm-objdump -d -r verified). Reads the same 3 EIM
   MAC-top PDI registers (mac_pfsa[2]=0x10, [1]=0x0c, [0]=0x08), each holding two MAC bytes as
   [15:8]|[7:0], MSB-first; mac_pfad_cfg (0x04) bit0 = individual-SA enable. */
void eim_pfsa_get(uint8_t *mac)
{
	uint32_t r;

	r = eim_r32(macs_top_pdi.mac_pfsa[2]);
	mac[0] = (r >> 8) & 0xff;
	mac[1] = r & 0xff;
	r = eim_r32(macs_top_pdi.mac_pfsa[1]);
	mac[2] = (r >> 8) & 0xff;
	mac[3] = r & 0xff;
	r = eim_r32(macs_top_pdi.mac_pfsa[0]);
	mac[4] = (r >> 8) & 0xff;
	mac[5] = r & 0xff;
}

uint8_t eim_pfsa_mode_get(void)
{
	return eim_r32(macs_top_pdi.mac_pfad_cfg) & 0x1;
}

void eim_mac_err_status_get(const uint8_t port_id, bool *toolong, bool *ig_ovfl)
{
	*toolong = (eim_r32(mac_pdi[port_id].pisr) & EIM_MAC_PISR_TOOLONG) == 0 ? false : true;
	if (is_falcon_chip_a1x())
		*ig_ovfl = (eim_r32(top_pdi.eim_isr) &
			(EIM_EIM_IER_A1X_LAN_IG_OVFL_0 << port_id)) == 0 ?
			false : true;
	else
		*ig_ovfl = (eim_r32(top_pdi.eim_isr) &
			(EIM_EIM_IER_A2X_LAN_IG_OVFL_0 << port_id)) == 0 ?
			false : true;
	eim_w32_mask (EIM_MAC_PISR_TOOLONG, 0, mac_pdi[port_id].pisr);
	eim_w32_mask ((EIM_EIM_IER_A2X_LAN_IG_OVFL_0 << port_id), 0, top_pdi.eim_isr);
}

#if defined(INCLUDE_DUMP)

const char *vsc8201_mdio_reg_name[32] = {
/* 00 */	"Mode Control",
/* 01 */	"Mode Status",
/* 02 */	"Ident 1",
/* 03 */	"Ident 2",
/* 04 */	"Autonegotiation Advertisement",
/* 05 */	"Autonegotiation Link Partner Availibility",
/* 06 */	"Autonegotiation Expansion",
/* 07 */	"Autonegotiation Next-Page Transmit",
/* 08 */	"Autonegotiation Link Partner Next Page",
/* 09 */	"1000BASE-T Control",
/* 0A */	"1000BASE-T Status",
/* 0B */	"",
/* 0C */	"",
/* 0D */	"MMD Access Control Register",
/* 0E */	"MMD Access Data Register",
/* 0F */	"1000BASE-T Status Extension #1",
/* 10 */	"Physical Layer Performance Status",
/* 11 */	"Physical Layer Status 1",
/* 12 */	"Physical Layer Status 2",
/* 13 */	"Physical Layer Control 1",
/* 14 */	"Physical Layer Control 2",
/* 15 */	"Error Counter",
/* 16 */	"EEPROM Control Register",
/* 17 */	"Media-Independent Interface Control",
/* 18 */	"Media-Independent Interface Status",
/* 19 */	"Interrupt Mask",
/* 1A */	"Interrupt Status",
/* 1B */	"Parallel LED Control",
/* 1C */	"Test-Packet Generator Control",
/* 1D */	"Test-Packet Generator Data",
/* 1E */	"Firmware Version Register",
/* 1F */	""
};

void eim_dump(struct seq_file *s)
{
	uint32_t i, m;
	uint16_t data;

	seq_printf(s, "     ier,     isr\n");
	seq_printf(s, "%08x,", eim_r32(top_pdi.eim_ier));
	seq_printf(s, "%08x\n", eim_r32(top_pdi.eim_isr));
	seq_printf(s, "     mac,   pstat,    pisr,   ctrl0,   ctrl1"
			      ",   ctrl2,   ctrl3,   ctrl4,   ctrl5%s\n",
		   is_falcon_chip_a1x()?",   ctrl6":"");
	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		seq_printf(s, "%08x,", i);
		/*@ #FAITHFUL-999zzzzw4 (W390 §eim_dump): the pstat / pisr VALUES, as 7.5.1 reads them (eim+0x28+0x28i and
		   +0x2c, @0x53138/0x5315c); ours printed the registers' addresses. */
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].pstat));
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].pisr));
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].ctrl_0));
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].ctrl_1));
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].ctrl_2));
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].ctrl_3));
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].ctrl_4));
		seq_printf(s, "%08x,", eim_r32(mac_pdi[i].ctrl_5));
		if (is_falcon_chip_a1x())
			seq_printf(s, "%08x", eim_a1x_r32(mac_pdi[i].ctrl_6));
		seq_printf(s, "\n");
	}

	/*@ #FAITHFUL-999zzzzgd: 7.5.1's eim_dump @0x53074 prints FOUR tables; ours
	   printed two and then jumped straight to the MDIO device scan.  The two
	   restored below are the "mdio_pdi" section, verified against the oracle's
	   own literals -- $LC8 'mdio_pdi\n' @0x53264, $LC9 'mdc_cfg_0, mdc_cfg_1\n'
	   @0x53274, $LC12 '    port, phy_addr, mdio_stat, aneg_eee\n'.
	   Registers, all already present in our drv_onu_reg_eim.h at the oracle's
	   own offsets: mdc_cfg_0 eim+0x190 (@0x5328c), mdc_cfg_1 eim+0x194
	   (@0x532b0), phy_addr[p] eim+0x198+4p (@0x532fc), mdio_stat[p]
	   eim+0x1A8+4p (@0x53324), aneg_eee[p] eim+0x1B8+4p (@0x5334c).
	   Column formats are the oracle's: '%08x,' ' %08x,' '  %08x,' ' %08x\n'.
	   ⭐ AND THE PORT-4 COINCIDENCE IS NOW THE ORACLE'S REASON, NOT LUCK: the
	   MDIO probe below reads register `i`, and 7.5.1 gets its 4 from THIS
	   loop's exit value ($19 == 4 at 0x5339c).  Ours previously inherited 4
	   from the mac_pdi loop, which happens to be ONU_GPE_MAX_ETH_UNI.  Reusing
	   `i` here keeps the probe reading register 4 for the same reason stock
	   does.  ⚠ Do not give this loop its own counter without also pinning the
	   probe register.
	   mdio_pdi lives only under the a2x arm of our eim union, so these use
	   eim_a2x_r32 exactly as every other mdio_pdi access in this file does. */
	seq_printf(s, "mdio_pdi\n");
	seq_printf(s, "mdc_cfg_0, mdc_cfg_1\n");
	seq_printf(s, "  %08x,", eim_a2x_r32(mdio_pdi.mdc_cfg_0));
	seq_printf(s, "  %08x\n", eim_a2x_r32(mdio_pdi.mdc_cfg_1));
	seq_printf(s, "    port, phy_addr, mdio_stat, aneg_eee\n");
	for (i = 0; i < 4; i++) {
		seq_printf(s, "%08x,", i);
		seq_printf(s, " %08x,", eim_a2x_r32(mdio_pdi.phy_addr[i]));
		seq_printf(s, "  %08x,", eim_a2x_r32(mdio_pdi.mdio_stat[i]));
		seq_printf(s, " %08x\n", eim_a2x_r32(mdio_pdi.aneg_eee[i]));
	}

	for (m = 0; m <= 31; m++) {
		if (eim_mdio_data_read(m, i, &data) != 0)
			continue;
		if (data == 0xffff)
			continue;
		seq_printf(s, "MDIO device %d\n", m);
		for (i = 0; i <= 31; i++) {
			if (vsc8201_mdio_reg_name[i][0] == 0)
				continue;
			if (eim_mdio_data_read(m, i, &data) != 0)
				continue;
			seq_printf(s, "%02X: %04x - %s\n", i, data,
				vsc8201_mdio_reg_name[i]);
		}
	}
}


/*@* MDIO master clocking rate — the A2x EIM implementation.

    #FAITHFUL-PORT (#178, patch 999zv). Until now our tree had ONLY the A1x reader
    (sys_eth_mdio_clock_rate_get, guarded by `if (is_falcon_chip_a1x())`), so on this A21 part
    it returned MDIO_MODE_SPEED_UNDEFINED unconditionally. That is exactly the
    `mdio_data_rate=4294967295` r118 reported in-band from `onu lan_cfg_get`.

    ORACLE: eim_mdio_clock_rate_get @0x52e04 and eim_mdio_clock_rate_set @0x52d70 both address
    `*eim + 0x194`, which is `mdio_pdi.mdc_cfg_1` in our register map ("MDC Clock Configuration
    Register 1 ... configure clocking rate for the MDIO master interfaces", drv_onu_reg_eim.h).
    Only the low 8 bits carry the divider; the setter is a read-modify-write preserving the rest
    (@0x52dd0 `addiu $3,$zero,-0x100` then and/or).

    The two tables, taken from the binary rather than inferred:
      SET  (jump table at .rodata+0x1d9ec, read out entry by entry)
        DEFAULT(0) -> 0xff   M976(1) -> 0xff   2M5(2) -> 0x09   5M(3) -> 0x04   10M(4) -> 0x02
        val >= 5   -> return -1 WITHOUT touching the register  (`sltiu $2,$4,5` @0x52d70)
      GET  (@0x52e1c..@0x52e64)
        0xff -> M976(1)   0x09 -> 2M5(2)   0x04 -> 5M(3)   0x02 -> 10M(4)   else -> UNDEFINED

    ⚠ THREE ORACLE ASYMMETRIES REPRODUCED DELIBERATELY — none is a transcription slip:
    (a) DEFAULT and M976 BOTH write 0xff, so get(set(DEFAULT)) == M976, not DEFAULT;
    (b) get() can never return DEFAULT(0) or 20M(5);
    (c) 20M(5) is REJECTED here (-1) even though lan_cfg_set's own range check accepts it
        (`sltiu $2,$2,0x6` @0x42b50). Stock ships that inconsistency. Do not "fix" it. */
enum mdio_mode_speed eim_mdio_clock_rate_get(void)
{
	uint32_t div = eim_a2x_r32(mdio_pdi.mdc_cfg_1) & 0xff;	/*@ @0x52e1c andi 0xff */

	switch (div) {
	case 0xff:	return MDIO_MODE_SPEED_M976;	/*@ @0x52e58 */
	case 0x09:	return MDIO_MODE_SPEED_2M5;	/*@ @0x52e4c */
	case 0x04:	return MDIO_MODE_SPEED_5M;	/*@ @0x52e64 */
	case 0x02:	return MDIO_MODE_SPEED_10M;	/*@ @0x52e3c */
	}
	return MDIO_MODE_SPEED_UNDEFINED;		/*@ @0x52e44 / @0x52e60 */
}

int eim_mdio_clock_rate_set(const enum mdio_mode_speed val)
{
	uint32_t div;

	switch (val) {
	case MDIO_MODE_SPEED_DEFAULT:
	case MDIO_MODE_SPEED_M976:	div = 0xff; break;	/*@ @0x52da4 */
	case MDIO_MODE_SPEED_2M5:	div = 0x09; break;	/*@ @0x52db8 */
	case MDIO_MODE_SPEED_5M:	div = 0x04; break;	/*@ @0x52dac */
	case MDIO_MODE_SPEED_10M:	div = 0x02; break;	/*@ @0x52db4 */
	default:
		/*@ @0x52d70 `sltiu $2,$4,5` + @0x52dfc `jr $ra` / `addiu $2,$zero,-1`:
		   anything >= 5 (incl. 20M) returns -1 and the register is NOT touched. */
		return -1;
	}

	/*@ read-modify-write, low byte only (@0x52dc8..@0x52ddc) */
	eim_a2x_w32((eim_a2x_r32(mdio_pdi.mdc_cfg_1) & ~0xffu) | div,
		    mdio_pdi.mdc_cfg_1);
	return 0;						/*@ @0x52de4 move $2,$zero */
}

#endif
