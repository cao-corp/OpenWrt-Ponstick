/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifndef _drv_onu_ll_eim_h
#define _drv_onu_ll_eim_h

/** \addtogroup ONU_LL_REFERENCE GPON Low-level Functions
   @{
*/

/** \addtogroup ONU_LL_EIM Ethernet Interface Module Low-level Functions

   Low-level functions to access the Ethernet interface hardware module (EIM).
   @{
*/

#define EIM_RGMII_CLK_DELAY_MAX				(7)

#define EIM_GMII_XMII_IDX				(0)

enum eim_gmii_mode {
	/**
	mode detected by autonegotiation */
	EIM_GMII_MODE_AUTO = 0,
	/**
	MII/RMII interface mode at 10, 100, or 200 Mbit/s*/
	EIM_GMII_MODE_MII  = 1,
	/**
	GMII/RGMII interface mode at 1000 Mbit/s*/
	EIM_GMII_MODE_GMII = 2,
	/*@*
	#FAITHFUL-520: 2.5G lane mode. Undocumented in 4.5.0, but oracle
	sub_48D64 @0x48f50 writes eim_gmii_mode_set(3-pport, 3) whenever the
	configured speed_mode is 2500 (and 0 otherwise); the register field is
	bits[1:0] of eim + lane*0x28 + 0x34 (eim_gmii_mode_set @0x51b64). */
	EIM_GMII_MODE_GMII_2500 = 3
};

enum eim_xmii_mode {
	/**
	(G)MII PHY mode, connected to external MAC*/
	EIM_XMII_MODE_MIIP  = 0,
	/**
	(G)MII MAC mode, connected to external PHY*/
	EIM_XMII_MODE_MIIM  = 1,
	/**
	RMII PHY mode, connected to external MAC*/
	EIM_XMII_MODE_RMIIP = 2,
	/**
	RMII MAC mode, connected to external PHY*/
	EIM_XMII_MODE_RMIIM = 3,
	/**
	RGMII MAC mode, connected to external PHY*/
	EIM_XMII_MODE_RGMII = 4
};

/**
   Selects the data and clock rate for the xMII interface.
   This setting is used for MII, TMII PHY, and for RGMII tx_clk.
   IN RMII mode, 50 MHz must always be selected.
   Autopolling should not be selected for XMII TMII Phy Mode.*/
enum eim_xmii_clk_rate {
	/**
	2.5 MHz*/
	EIM_XMII_CLK_RATE_2P5MHZ = 0,
	/**
	25 MHz*/
	EIM_XMII_CLK_RATE_25MHZ  = 1,
	/**
	125 MHz*/
	EIM_XMII_CLK_RATE_125MHZ = 2,
	/**
	50 MHz*/
	EIM_XMII_CLK_RATE_50MHZ  = 3,
	/**
	Speed used from Autopolling*/
	EIM_XMII_CLK_RATE_AUTO   = 4
};

/**
   Read MDIO register.
*/
int eim_mdio_data_read(const uint8_t addr_dev, const uint8_t addr_reg,
		       uint16_t *data);

/**
   Write MDIO register.
*/
int eim_mdio_data_write(const uint8_t addr_dev, const uint8_t addr_reg,
			const uint16_t data);

/**
   Set address for internal PHY
*/
/*@* Read the MDIO master clocking rate (A2x EIM block).
    #FAITHFUL-PORT (#178, patch 999zv): oracle eim_mdio_clock_rate_get @0x52e04, 112 B. */
enum mdio_mode_speed eim_mdio_clock_rate_get(void);

/*@* Set the MDIO master clocking rate (A2x EIM block). Returns 0, or -1 if out of range.
    #FAITHFUL-PORT (#178, patch 999zv): oracle eim_mdio_clock_rate_set @0x52d70, 148 B. */
int eim_mdio_clock_rate_set(const enum mdio_mode_speed val);

void eim_gphy_cfg_addr_set(const uint8_t phy_id, const uint8_t phy_addr);

/**
   Get address for internal PHY
*/
uint8_t eim_gphy_cfg_addr_get(const uint8_t phy_id);

/**
   Set address for automatic PHY status polling
*/
void eim_phy_addr_set(const uint8_t uni_port_id, const uint8_t phy_addr);

/**
   Set automatic PHY status polling

   \param uni_port_id port number
   \param enable enable/disable
*/
int eim_phy_autopoll_enable_set(const uint8_t uni_port_id, const bool enable);

/**
   Get automatic PHY status polling

   \param uni_port_id port number
   \param enable enable/disable
*/
int eim_phy_autopoll_enable_get(const uint8_t uni_port_id, bool *enable);

#ifdef CONFIG_WITH_FALCON_A2X
/**
   Force settings for temporary disabling of auto-polling

   \param phy_addr phy address for which
   \param port_id  pointer to return port number for later restore
   \param restore  pointer to return register value for later restore
   \return 0 for all cases, where settings must be restored,
           !0 for all other cases
*/
int eim_phy_autopoll_force_current(const uint8_t phy_addr, uint8_t *port_id,
				   uint32_t *restore);

/**
   Restore settings for auto-polling

   \param port_id port number
   \param restore register value to restore
*/
void eim_phy_autopoll_restore_settings(uint8_t port_id, uint32_t restore);

/**
   Get status register from auto-polling
*/
int eim_phy_autopoll_status_get(uint8_t port_id, uint32_t *mdio_stat);
#endif

/**
   Set short preamble mode

   \param uni_port_id port number
   \param enable enable/disable
*/
int eim_short_preamble_enable_set(const uint8_t uni_port_id, const bool enable);

/**
   Get short preamble mode

   \param uni_port_id port number
   \param enable enable/disable
*/
int eim_short_preamble_enable_get(const uint8_t uni_port_id, bool *enable);

/**
   Set flow control mode

   \param port_id port number
   \param mode flow control mode
*/
int eim_flow_ctrl_set(const uint8_t port_id,
		      const enum lan_mode_flow_control mode);

/**
   Set duplex mode

   \param port_id port number
   \param mode duplex mode
*/
int eim_duplex_mode_set(const uint8_t port_id, const enum lan_mode_duplex mode);

/**
   Get duplex mode

   \param port_id port number
   \param mode duplex mode
*/
void eim_duplex_mode_get(const uint8_t port_id, enum lan_mode_duplex *mode);


/**
   Set speed mode mode

   \param port_id port number
   \param mode speed mode
*/
int eim_speed_mode_set(const uint8_t port_id, const enum lan_mode_speed mode);

/**
   Enable/disable Frame checksum generation

   \param port_id port number
   \param enable enable/disable
*/
int eim_fcs_enable(const uint8_t port_id, const bool enable);
void eim_mac_jumbo_enable(const uint8_t port_id, const bool enable);

/**
   Set GMII mode

   \param port_id port number
   \param mode GMII mode
*/
int eim_gmii_mode_set(const uint8_t port_id, const enum eim_gmii_mode mode);

/**
   Get GMII mode

   \param port_id port number
   \param mode GMII mode
*/
int eim_gmii_mode_get(const uint8_t port_id, enum eim_gmii_mode *mode);

/**
   Set the (global) Pause-frame Source Address in the EIM MAC-top PDI.
   \param mac 6-byte source MAC address (mac[0] is the MSB written to mac_pfsa[2])
*/
void eim_pfsa_set(const uint8_t *mac);

/**
   Enable/disable individual Pause-frame Source Address mode (mac_pfad_cfg bit0).
   \param enable non-zero to enable
*/
void eim_pfsa_mode_set(const uint8_t enable);

/**
   Read back the (global) Pause-frame Source Address from the EIM MAC-top PDI.
   \param mac 6-byte output buffer (mac[0] is the MSB from mac_pfsa[2])
*/
void eim_pfsa_get(uint8_t *mac);

/**
   Get the individual Pause-frame Source Address mode (mac_pfad_cfg bit0).
   \return non-zero if enabled
*/
uint8_t eim_pfsa_mode_get(void);

/**
   Enable xMII interface

   \param xmii_idx xMII index (0 or 1)
   \param enable enable/disable
*/
/*@ #FAITHFUL-PORT eim_mac_lpi_status_get (W107 §3). out[4] = {rx, tx, on, off} as 1-bit values.
   ⛔ The caller passes (3 - pport), not pport. No range check by design; idx is masked to & 3. */
void eim_mac_lpi_status_get(const uint8_t idx, uint8_t *out);

void eim_xmii_enable(const uint8_t xmii_idx, const bool enable);

/**
   Reset xMII interface

   \param xmii_idx xMII index (0 or 1)
   \param on       enable/disable
*/
void eim_xmii_reset(const uint8_t xmii_idx, const bool on);

/**
   Set xMII mode

   \param xmii_idx xMII index (0 or 1)
   \param mode xMII mode
*/
void eim_xmii_mode_set(const uint8_t xmii_idx, const enum eim_xmii_mode mode);

/**
   Enable xMII jitter buffers

   \param xmii_idx xMII index (0 or 1)
   \param rxb RX buffer enable/disable
   \param txb RX buffer enable/disable
*/
void eim_xmii_jitter_buf_enable(const uint8_t xmii_idx, const bool rxb,
				const bool txb);

/**
   Set xMII clock rate

   \param xmii_idx xMII index (0 or 1)
   \param val xMII clock rate value
*/
void eim_xmii_clk_rate_set(const uint8_t xmii_idx,
			   const enum eim_xmii_clk_rate val);

/**
   Set xMII clock delays

   \param xmii_idx xMII index (0 or 1)
   \param tx_dly TX clock delay
   \param rx_dly RX clock delay
*/
void eim_xmii_clk_dly_set(const uint8_t xmii_idx, const uint8_t tx_dly,
			  const uint8_t rx_dly);

/**
   Enable MAC Loop

   \param port_id port number
   \param en enable/disable
*/
void eim_mac_loop_enable(const uint8_t port_id, const bool en);

/**
   Enable xMII Loop

   \param xmii_idx xMII index (0 or 1)
   \param en enable/disable
*/
void eim_mii_loop_enable(const uint8_t xmii_idx, const bool en);

/**
   Enable SGMII Loop

   \param en enable/disable
*/
void eim_sgmii_loop_enable(const bool en);

/**
   Central EIM Interrupt Enable Set

   \param clear interrupt mask to clear
   \param set   interrupt mask to set
*/
void eim_central_interrupt_enable_set(const uint32_t clear, const uint32_t set);

/**
   Central EIM Interrupt Enable Get
*/
uint32_t eim_central_interrupt_enable_get(void);

/**
   EIM counters get

   \param idx   port number
   \param cnt   counters
*/
void eim_mac_cnt_get(const uint8_t idx, struct mac_counter *cnt);

/**
   Enable/disable MAC LPI mode

   \param port_id  port number
   \param en	   enable/disable
*/
void eim_mac_lpi_enable(const uint8_t port_id, const bool en);

/**
   Set MAC Frame Length

   \param val  MAC Frame Length, bits 0..13 valid
*/
void eim_mac_frame_length_set(const uint16_t val);

/**
   Get MAC Frame Length

   \return
   MAC Frame Length, bits 0..13 valid
*/
uint16_t eim_mac_frame_length_get(void);

void eim_mac_err_status_get(const uint8_t port_id, bool *toolong, bool *ig_ovfl);

#if defined(INCLUDE_DUMP)

/**
   Dump the OCTRLG register block.
*/
void eim_dump(struct seq_file *s);

#endif

/*@ ===== #FAITHFUL-PORT (task #68, patch 930): SGMII TX-amplitude / SyncE squelch =====
   All three live in drv_onu_lan.c because they need its glp_r32/glp_w32 accessors on
   ONU_GLP_SERDES (= the oracle's `sgmii` base). Full decode:
   port_scoping/SYNCE_CFG_SET_ORACLE_SPEC.md §3-§5. */

/*@* Read the SGMII TX amplitude enable state.

    #FAITHFUL-PORT: oracle eim_sgmii_tx_amplitude_get@0x52d40 (48 B).
    Returns 1 iff (reg(sgmii+0x74) & 0x7ff0) == 0x700, else 0 (andi/xori/sltiu @0x52d5c-0x52d64).
    ⚠ TAKES NO ARGUMENT — the oracle overwrites a0 with the `sgmii` base at 0x52d40 before using
    it, so any value a caller passes is discarded. lan_sgmii_intf_squelch_force does pass one; it
    is dead there too, and that is reproduced rather than tidied away. */
uint32_t eim_sgmii_tx_amplitude_get(void);

/*@* Set the SGMII TX amplitude enable state.

    #FAITHFUL-PORT: oracle eim_sgmii_tx_amplitude_set@0x52cd4 (108 B). Read-modify-write on
    sgmii+0x74 with mask 0xFFFF800F, ORing 0x700 only when enabling (@0x52d00-0x52d14 vs
    @0x52d1c-0x52d38).
    ⭐ The enable-path RMW is independently corroborated: drv_onu_lan.c already contained
    `glp_w32((glp_r32(0x74) & 0xffff800f) | 0x700, 0x74)` inline in sgmii_serdes_init, landed by the
    Area-A GLP transplant long before this function was decoded. */
void eim_sgmii_tx_amplitude_set(const uint8_t enable);

/*@* Force the SGMII interface out of (or into) squelch.

    #FAITHFUL-PORT: oracle lan_sgmii_intf_squelch_force@0x4a2e8 (76 B).
    POSTCONDITION: tx_amplitude == !squelch. Implemented as read-compare-conditional-write, so no
    register write happens at all when the amplitude already differs from the argument
    (bne @0x4a2fc -> the bare return at 0x4a328).
    ⚠ Every call site in lan_synce_cfg_set passes 0 (= un-squelch). The oracle never calls it with
    1 from there — do not invent a squelch path. */
/*@* SGMII carrier extension: TBICTL bit 4 and TBICTLT bit 0 := (en & 0xff) != 0
    (oracle eim_sgmii_carrier_ext_set @0x52ac4). */
void eim_sgmii_carrier_ext_set(const uint32_t en);

/*@* SGMII auto-negotiation advertisement + control (oracle @0x52b78).
    ⚠ mode 1 and 2 advertise differently; ANY OTHER mode advertises nothing at all. */
int eim_sgmii_autonegotiation_setup(const uint32_t mode);

/*@* #FAITHFUL-999zzzzzzzzz7 (#475, W558 §2): oracle eim_sgmii_tbisync_get @0x5251c (0 = TBI sync, -1 = none),
    eim_sgmii_autoneg_restart @0x52460, eim_sgmii_autoneg_enable @0x524c8, eim_serdes_autonegotiation_setup @0x52c08. */
int eim_sgmii_tbisync_get(void);
/*@* #FAITHFUL-DEVIATION(host lane rx errors) — B63: the 8b/10b receive-error counter, switched on, and read (clears on read) */
void eim_sgmii_rxerr_count_enable(void);
uint32_t eim_sgmii_rxerr_get(void);
void eim_sgmii_autoneg_restart(void);
void eim_sgmii_autoneg_enable(const uint32_t en);
int eim_serdes_autonegotiation_setup(const uint32_t duplex, const uint32_t flow);

void lan_sgmii_intf_squelch_force(const uint8_t squelch);

/*@* The SyncE-gated squelch (oracle lan_sgmii_intf_squelch @0x4a4b0). ⛔ NOT the same
    function as _force above — the oracle's squelch CALLS _force. */
void lan_sgmii_intf_squelch(struct onu_control *ctrl, const uint8_t squelch);

/*@* One SyncE tick, called from onu_timer_exec's ONU_TIMER_COUNTER arm.
    #FAITHFUL-PORT of onu_timer_exec_COUNTER's 0x21b8c..0x21d98 slice (W114). */
void lan_synce_timer_tick(struct onu_control *ctrl);

/*@* #FAITHFUL-999zzzzv6: the "GTC stuck in O1" watchdog, the tail of onu_timer_exec_COUNTER (oracle
    0x21e18..0x21ee0, W373 D6). Called last in the ONU_TIMER_COUNTER arm, right before the re-arm. May not
    return (the oracle's `j .` at 0x21ec0), by design. */
void gtc_o1_watchdog_tick(struct onu_control *ctrl);

/*! @} */

/*! @} */

#endif
