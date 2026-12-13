/******************************************************************************

   Copyright (c) 2013 Lantiq Deutschland GmbH

   For licensing information, see the file 'LICENSE' in the root folder of
   this software module.

******************************************************************************/

/**
   \file drv_onu_cli_751.h
   7.5.1 CLI-verb parity: new enums + param structs for the in-kernel CLI
   handlers that mirror the stock 7.5.1 `onu` verb argument forms
   (task #35). These types are referenced ONLY by drv_onu_cli.c; they do
   not alter any ioctl ABI struct (those live in the *_interface.h headers
   and are handled by the task #29 ABI-parity layer). Kept in a dedicated
   header so the 4.5.0 interface headers stay untouched and no
   redefinition clashes with the 300/310 patch layers are possible.
*/
#ifndef _DRV_ONU_CLI_751_H
#define _DRV_ONU_CLI_751_H

#include "drv_onu_std_defs.h"

/** LAN GPHY firmware mode (new leading arg of the 7.5.1 lan_cfg_set /
    lancs form; replaces the dropped 4.5.0 mux_mode + mdio_dev_addr[4]). */
enum lan_phy_firmware_mode {
	LAN_PHY_FIRMWARE_MODE_NONE = 0,
	LAN_PHY_FIRMWARE_MODE_22F = 1,
	LAN_PHY_FIRMWARE_MODE_11G = 2
};

/** LAN GMUX selection (new arg pos 4 of the 7.5.1 lan_port_cfg_set /
    lanpcs form; carries what 4.5.0 put in lan_cfg.mux_mode). SGMII == 4. */
enum lan_mode_gmux {
	LAN_MODE_GMUX_GPHY0_GMII = 0,
	LAN_MODE_GMUX_GPHY0_MII2 = 1,
	LAN_MODE_GMUX_GPHY1_GMII = 2,
	LAN_MODE_GMUX_GPHY1_MII2 = 3,
	LAN_MODE_GMUX_SGMII = 4,
	LAN_MODE_GMUX_XMII0 = 5,
	LAN_MODE_GMUX_XMII1 = 6
};

/** OLT type (new trailing arg of the 7.5.1 gpe_init / gpei form). */
enum onu_olt_type {
	ONU_OLT_TYPE_NA = 0,
	ONU_OLT_TYPE_ALU_FTTU = 1,
	ONU_OLT_TYPE_ALU_ISAM = 2
};

/** Power-save mode (7.5.1 psm_cfg_set / psmcs). */
enum psm {
	PSM_OFF = 0,
	PSM_DOZE = 1,
	PSM_CYCLIC_SLEEP = 2,
	PSM_WATCHFUL_SLEEP = 4
};

/** Synchronous Ethernet mode (7.5.1 lan_synce_cfg_set / lanscs). */
enum synce_modes {
	SYNCE_MODE_DISABLED = 0,
	SYNCE_MODE_ENABLED = 1,
	SYNCE_MODE_TEST = 2
};

/** NMEA sentence selection (7.5.1 gpe_tod_nmea_cfg_set / gpetncs). */
enum nmea_sentences {
	NMEA_GPZDA = 0,
	NMEA_GPZDG = 1
};

/** 7.5.1 psm_cfg_set / psmcs parameter set (10 tokens). */
struct psm_cfg_751 {
	enum psm mode;
	uint32_t max_sleep_interval;
	uint32_t max_rx_off_interval;
	uint32_t min_aware_interval;
	uint32_t min_active_held_interval;
	uint32_t max_sleep_interval_doze_ext;
	uint32_t max_sleep_interval_cyclic_sleep_ext;
	uint32_t enable_ack;
	uint32_t enable_sleep_indication;
	uint32_t enable_early_wakeup;
};

/** 7.5.1 lan_synce_cfg_set / lanscs parameter set (2 tokens). */
struct lan_synce_cfg_751 {
	enum synce_modes synce_mode;
	uint32_t sgmii_squelch_enable;
};

/*@* 7.5.1 lan_synce_pin_cfg_set / lanspcs parameter set (2 tokens).
    ⚠ FIELD ORDER IS LOAD-BEARING AND SILENT IF WRONG: the handler reads synce_pin_store[0] as the
    LD pin (onu_irq_fx700_lol_set / onu_gpio_fx700_ld_cfg) and synce_pin_store[4] as the TS pin
    (onu_gpio_fx700_ts_cfg / onu_gpio_dir_input_set). LD FIRST. Confirmed three ways: the oracle's
    own CLI help lists `int32_t gpio_fx700_ld` then `int32_t gpio_fx700_ts` in wire order; stock
    lan.sh passes `$nGPIO_ExtPLL_LD $nGPIO_ExtPLL_CF` in that order; and four oracle call sites
    agree (patch 940's banner in drv_onu_gpe.c). */
struct lan_synce_pin_cfg_751 {
	int32_t gpio_fx700_ld;
	int32_t gpio_fx700_ts;
};

/** Synchronous Ethernet lock status (7.5.1 lan_synce_status_get / lanssg).
    Values lifted VERBATIM from the oracle's own `usage[]` help text
    (`strings -n 3 mod_onu.ko | grep -A6 'Long Form: lan_synce_status_get'`). */
enum synce_status {
	SYNCE_NOT_SYNCHRONIZED = 0,
	SYNCE_SYNCHRONIZING = 1,
	SYNCE_SYNCHRONIZED = 2
};

/*@* 7.5.1 lan_synce_status_get / lanssg parameter set (output only, 4 B).
    The handler is `*(uint32_t *)buf = synce_status_word` (oracle @0x42ab4), and
    FIO_LAN_SYNCE_STATUS_GET declares size_out = 4, so this struct must stay 4 bytes. */
struct lan_synce_status_751 {
	enum synce_status synce_lock_status;
};

/** 7.5.1 lan_pause_mac_cfg_set parameter set (7 tokens). */
struct lan_pause_mac_cfg_751 {
	uint8_t individual_macsa_enable;
	uint8_t mac[6];
};

/** 7.5.1 lan_netdev_init_cfg_set / lannics parameter set (3 tokens). */
struct lan_netdev_init_cfg_751 {
	uint32_t pport;
	int32_t mdio_dev_addr;
	int32_t gpio;
};

/** 7.5.1 gpe_tod_nmea_cfg_set / gpetncs parameter set (2 tokens). */
struct gpe_tod_nmea_cfg_751 {
	enum nmea_sentences format;
	int32_t time_offset;
};

/** 7.5.1 gpe_vinax_tag_cfg_set / gpevtcs parameter set (2 tokens). */
struct gpe_vinax_tag_cfg_751 {
	uint32_t lport;
	uint32_t vinax_tag_enable;
};

/** 7.5.1 lan_port_mac_cfg_set / lanpmcs parameter set (7 tokens). */
struct lan_port_mac_cfg_751 {
	uint32_t pport;
	uint8_t mac_addr[6];
};

/** 7.5.1 gtc_watchdog_set / gtcws parameter set (1 token). */
struct gtc_watchdog_751 {
	uint32_t enable;
};

/*@ #FAITHFUL-570: prototypes for the 7.5.1 `void *buf` ioctl handlers that the CLI
   wrappers in drv_onu_cli.c must invoke. Five of those wrappers used to parse their
   arguments and then DISCARD them (`(void)param; (void)p_dev;`) while printing
   errorcode=0 — silent no-ops. lct.sh drives lan_port_mac_cfg_set and onu.sh drives
   gtc_watchdog_set / gpe_tod_nmea_cfg_set / psm_cfg_set at boot, so that config never
   reached the driver: LAN_PORT row-0 mac_address stayed 0, the punt unicast filter never
   matched, and lct0 RX was dead with ICTRLL3 rxpcnt already counting frames. */
extern enum onu_errorcode gpe_tod_nmea_cfg_set(struct onu_device *p_dev, void *buf);
extern enum onu_errorcode gtc_watchdog_set(struct onu_device *p_dev, void *buf);
extern enum onu_errorcode lan_pause_mac_cfg_set(struct onu_device *p_dev, void *buf);
extern enum onu_errorcode lan_port_mac_cfg_set(struct onu_device *p_dev, void *buf);
extern enum onu_errorcode psm_cfg_set(struct onu_device *p_dev, void *buf);

#endif /* _DRV_ONU_CLI_751_H */
