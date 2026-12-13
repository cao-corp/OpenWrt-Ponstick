/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_lct.h — the LCT address every reset to defaults writes into the U-Boot env (W861).
 *
 * The user's decision (Q2 of the reset tools, port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md §11, 2026-10-21):
 * after a reset the unit answers on OpenWrt's 192.168.1.1/24, and the env carries NO gateway (`gatewayip` deleted). ONE copy,
 * read by the three writers of a reset: `omng unit_env reset` (src/unit_env/ue.h UE_LCT_DEFAULT_*), `config_onu factoryreset`
 * and the monitor's LOS restore (gpon.onu.los_restore). Stock2's two vendor writers put 192.168.1.10 / 255.255.255.0 /
 * 192.168.2.0 there — Huawei's factory default, whose "gateway" is the NETWORK address of another subnet: `addip` handed it to
 * every boot as `ip=…:192.168.2.0:…`, lct.sh copied it into network.lct.gateway, and netifd announced a default route via it
 * that the kernel never installed (DEVIATIONS §G "LCT gateway", W861). */
#ifndef OMNG_LCT_H
#define OMNG_LCT_H

#define OMNG_LCT_DEFAULT_ADDR "192.168.1.1"
#define OMNG_LCT_DEFAULT_MASK "255.255.255.0"

#endif
