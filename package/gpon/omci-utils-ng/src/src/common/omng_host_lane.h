/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_host_lane.h — THE host lane: the LAN-port configuration of the port that carries the module's link to the router (the
 * physical port of logical LAN 0), ONE home for the two programs that write it (TASKS #868, W1441 part LP):
 *   omcid       pptp_config on the host link's port (omcid_api_uni.c, OMCID-FIX(host lane own)): at every ME 11 update, whatever
 *               the OLT's Auto detection configuration — stock2's template-0x00 lane (DATA: stock2 @0x43ef56-0x43ef76);
 *   config_onu  the boot's lan step for LAN port 0 when U-Boot's sgmii_mode is auto (unset, 0 or a text falcon_sgmii_mode does
 *               not know): cb_pure.c cb_lanpcs_host, #CLONE-DELTA(native bring-up) D-34.
 * Why one home: mod_onu's lan_port_cfg_set (7.5.1 @0x44850 memcmp @0x44df0, ours drv_onu_lan.c) re-programs the port — the
 * interface set-up DISABLES it first (the SGMII lane deactivated, eim_sgmii_init again) — unless the new 52-byte record equals
 * the stored one outside max_frame_size; so omcid's CFG_SET at its start is skipped only when the boot programmed these very
 * values. Every other field omcid reads back (FIO_LAN_PORT_CFG_GET) and sends unchanged: mdio_dev_addr -1 (the boot's literal),
 * the clock delays, lpi_enable, invtx / invrx. omcid_test_uni.c t_uni_boot_lane proves the two byte-equal.
 * The values (DATA: the driver's enums, drv_onu_types.h): gmux 4 = the SGMII macro; mode 15 = LAN_MODE_TBI_PHY (TBI auto-detect);
 * duplex 1 = FULL; flow 4 = LAN_FLOW_CONTROL_MODE_NONE; speed 5 = 2500 (the 4 <-> 5 rate hunt runs only at 2500, mode 15,
 * autoneg 3 — sgmii_bringup); autoneg 3 = SGMII_SERDES_ANEG.
 * The values are plain integer literals (no suffix): the _WORDS forms below are the same macros turned into `onu lanpcs` text. */
#ifndef OMNG_HOST_LANE_H
#define OMNG_HOST_LANE_H

#define OMNG_HOST_LANE_GMUX   4
#define OMNG_HOST_LANE_MODE   15
#define OMNG_HOST_LANE_DUPLEX 1
#define OMNG_HOST_LANE_FLOW   4
#define OMNG_HOST_LANE_SPEED  5
#define OMNG_HOST_LANE_ANEG   3

/* the same values as `onu lanpcs` words (lan.sh's groups): $port_mux = "gmux mode", $port_mode = "duplex flow speed", $aneg */
#define OMNG_HOST_LANE_STR_(x) #x
#define OMNG_HOST_LANE_STR(x)  OMNG_HOST_LANE_STR_(x)
#define OMNG_HOST_LANE_MUX_WORDS  OMNG_HOST_LANE_STR(OMNG_HOST_LANE_GMUX) " " OMNG_HOST_LANE_STR(OMNG_HOST_LANE_MODE)
#define OMNG_HOST_LANE_MODE_WORDS OMNG_HOST_LANE_STR(OMNG_HOST_LANE_DUPLEX) " " OMNG_HOST_LANE_STR(OMNG_HOST_LANE_FLOW) " " \
				  OMNG_HOST_LANE_STR(OMNG_HOST_LANE_SPEED)
#define OMNG_HOST_LANE_ANEG_WORDS OMNG_HOST_LANE_STR(OMNG_HOST_LANE_ANEG)

#endif
