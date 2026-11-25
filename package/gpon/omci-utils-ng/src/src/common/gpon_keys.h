/* SPDX-License-Identifier: GPL-2.0-only */
/* gpon_keys.h — THE key table: every configuration option that affects the GPON stack, with its owner, what a change of
 * it costs, and the program that reads it (DESIGN_NATIVE_CONFIG.md §3.4, TASKS #621 Step 4, W798).
 *
 * WHY ONE TABLE. A setting that nothing reads is a silent no-op (DESIGN_NATIVE_CONFIG F3, F12; the dead omcid.sh flag that
 * hid the identity for months). Every option LuCI can write has a row here, every row names a reader whose source carries
 * the option, and every key a reader reads has a row — port_scoping/scripts/gpon_keys_check.py (the gate) proves all three
 * over the image's sources. config_onu's old RULES table IS this table's GK_DECL subset: `config_onu apply_rules` prints
 * exactly those rows, in this order, in the line format luci.gpon's parse_apply_rules reads (TASKS #465, #620) — the LuCI
 * contract did not change. `config_onu keys` prints the whole table (TSV) for the gate and for a human.
 *
 * COLUMNS
 *   key      "<config>.<section>.<option>" — the UCI path (sfp_pins: "sfp_pins.<pin name>.pin", the pin section whose
 *            `option name` is <pin name>: the sections are anonymous and read BY NAME, F9)
 *   trigger  change | off (off = a "1" becomes anything else; the on-direction is another row's or the same reader's)
 *   effect   what a change costs (§3.1): reregister (omcid's in-process re-registration) · live (its reader applies it at
 *            once) · next_boot (read at boot only) · uboot (read by U-Boot: next boot by nature) · action (the option is an
 *            action: Reboot Once) · ui (a LuCI page's own state; no backend reader)
 *   owner    the program that applies a change: omcid · config_onu (the Save & Apply transaction: persist + driver knobs) ·
 *            omci_ngd · monitor · sfp_i2c (the EEPROM
 *            daemon, HUP) · netifd · boot (an init script, at boot only) · luci · pon_watch · fwguard (omcid's PATH guard)
 *   reader   the source that reads it, relative to the outer repo (owrt: = openwrt-build/openwrt/); the gate requires the
 *            option name in it
 *   flags    GK_DECL printed by `apply_rules` (LuCI's declaration) · GK_SECRET a
 *            credential (never in a log, a reply or a status document: D12, R7) · GK_LUCI written by a LuCI page ·
 *            GK_OLT part of what the OLT sees (W1189 §1.3, TASKS #734): the home of exactly one row of PROFILE_FIELDS
 *            (src/common/profile_fields.h) of class label / model / family / change — the owner's value over the device in
 *            force; never a delivery option, a credential or the hardware's (port_scoping/scripts/profile_fields_check.py K)
 *
 * ⚠ Adding an option: a row here (gpon_keys_check.py fails otherwise), its reader, and — when LuCI shows it — the page's
 *   ONU_MODE row. A GK_DECL row changes what the ONU Configuration page says about the option (luci_apply_check.py T1-T8).
 */
#ifndef GPON_KEYS_H
#define GPON_KEYS_H

#include <stddef.h>
#include <stdbool.h>

#define GK_DECL   1u
#define GK_SECRET 2u
#define GK_LUCI   4u
#define GK_OLT    8u

struct gpon_key {
	const char *key, *trigger, *effect, *owner, *reader;
	unsigned flags;
};

#define GK_CO   "omci-utils-ng/src/config_onu/config_onu.c"
#define GK_KN   "omci-utils-ng/src/config_onu/co_knobs.c"
#define GK_OMC  "omci-utils-ng/src/omcid/omcid_config.c"
#define GK_MON  "omci-utils-ng/src/monitor/mon_core.c"
#define GK_SFP  "omci-utils-ng/src/sfp_i2c/sfp_daemon.c"
#define GK_SFPIMG "omci-utils-ng/src/sfp_i2c/sfp_img.c"
#define GK_SFPI2C "omci-utils-ng/src/sfp_i2c/sfp_i2c.c"
/* TASKS #657 step B (W884 §4.3, W888): the boot-only options' ONE reader — `config_onu boot` (until the switch-over the init
 * scripts it replaced read them: onu.sh, lan.sh, lib/falcon.sh, sfp_eeprom_early, sfp_eeprom.sh — gone since the switch-over) */
#define GK_BOOT  "omci-utils-ng/src/config_onu/boot/cb_steps.c"
#define GK_LUCI_RPC "owrt:package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon"

static const struct gpon_key GPON_KEYS[] = {
	/* ==== the LuCI declaration (GK_DECL, the order `apply_rules` has printed since TASKS #620) ==== */
	/* the MIB template and its transforms, the OMCI options omcid reads (TASKS #619: omcid itself; #620: re-read at reload) */
	{ "gpon.onu.uni_type", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	/* W1010: the Expert-mode MIB file selector writes it (luci.gpon mib_templates lists the files); "auto.ini" or empty = the
	 * automatic choice (omcid_config.c Phase 1). W1189 (§2 G5): the U-Boot variable mib_file is no longer read — this option is
	 * the template's one home (the U-Boot page names a variable still set as unused: co_uboot.c unused_variable) */
	{ "gpon.onu.mib_file", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.omcc_version", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.omci_iop_mask", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.pon_slot", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.cp_hw_ver_sync", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.veip_layout", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },   /* TASKS #517 */
	/* W866 (TASKS #633 MT1): the IP host config data (ME 134) instances in omcid's MIB — the added ones change the MIB upload */
	{ "gpon.onu.ip_hosts", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	/* TASKS #622 (D36): what omcid does with an OLT-pushed software image; applied inside the re-registration */
	{ "gpon.onu.olt_fw_download", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	/* identity (D17): omcid reads each from the config ITSELF and sets the attribute (TASKS #621 Step 3, W797: omcid_config.c
	 * ident_resolve; no EEPROM hand-over, no answer rule); a change re-registers only when what omcid presents moves
	 * (omcid_reload.c ident_plan). config_onu still writes vendor / equipment id into the EEPROM: the #559 anchor + the host's view */
	{ "gpon.onu.vendor_id", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.equipment_id", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.ont_version", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	/* (W1189 §2 G4: the switch of the two software versions is retired — a version typed applies; THE
	 *  migration table deletes the switch, and a version stored while it was off, from a kept configuration) */
	{ "gpon.onu.omcid_version", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.omcid_version2", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.tm_option", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.ident_pad", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	/* W1153 (the user, 2026-11-07: the persona "must always be visible and overridable in Expert mode"): the stock ONT the module
	 * answers the OLT as — empty / auto = the identity's device (else the serial maker's stack), generic = no device, a device
	 * name of the installed persona library (shipped, or a local profile x_…) = that device. omcid reads it at every load; a
	 * change re-registers when the device in force moves (omcid_reload.c, by effect), like the identity options it stands beside */
	{ "gpon.onu.persona", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	/* W1189 (TASKS #734; port_scoping/a4_specs/W1189_identity_build_spec.md §1.3): the owner's CHANGES over the device in force —
	 * the stack, the answer policy, Dying Gasp, and five row lists (one item per row; THE grammar is src/common/omng_prof_rows.h,
	 * which gk_check calls per item). omcid's resolver (omcid_profile.h) reads them at every load; the effect is what the
	 * resolved profile moves (an answer row and Dying Gasp at once, the rest re-registers) */
	{ "gpon.onu.persona_stack", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.persona_accept", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.persona_dying_gasp", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.persona_quirk", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.persona_answer", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.persona_attr", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.persona_class", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	{ "gpon.onu.persona_fact", "change", "reregister", "omcid", GK_OMC, GK_DECL | GK_LUCI | GK_OLT },
	/* (TASKS #672, W975 — W970 §1.5: the compatibility engine's switches gpon.onu.engine / engine_auto are retired with its
	 *  automatic tier, D11; THE migration table's RETIRED rows delete them from a kept configuration — W1133) */
	/* LOID: config_onu persists (EEPROM + env: the #559 anchor, the host's A2 view); omcid reads the option FIRST (DECISIONS D37,
	 * W804: omcid_config.c cred_field — an absent one reads the env, a host-written LOID) and its re-registration plan for the
	 * pair is the daemon's (omcid_main.c plan_loid, what the build presented), so the reader named here stays config_onu (K4
	 * reads omcid_reload.c's plan) */
	{ "gpon.onu.omci_loid", "change", "reregister", "omcid", GK_CO, GK_DECL | GK_LUCI | GK_SECRET },
	{ "gpon.onu.omci_lpwd", "change", "reregister", "omcid", GK_CO, GK_DECL | GK_LUCI | GK_SECRET },
	/* (TASKS #672, W975: gpon.onu.iopmask, the VLAN recipes' switch — "VLAN Rules (Interoperability Mode)" on the page, NOT the
	 *  old name of omci_iop_mask — is retired with the recipe executor; a RETIRED row of THE migration table since W1133) */
	/* omcid applies these at once (#620: omcid_dbg_level_set = the pipe's `dls`, 0..4; the log target reopened) */
	{ "gpon.onu.omci_log_level", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	{ "gpon.onu.omci_log_to_console", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	/* the boot's recovery window: omcid.sh sleeps it before the boot's FIRST omcid only */
	{ "gpon.onu.failsafe_delay", "change", "next_boot", "boot", "owrt:package/gpon/gpon-stack-config/files/etc/init.d/omcid.sh",
	  GK_DECL | GK_LUCI },
	/* the OMCI recording (TASKS #486 P1/P6): omci_ngd re-reads it on SIGHUP */
	/* TASKS #632 N2.6: OUR omcid's own log follows it (TASKS #672, W975: read at omcid's start and at every reload — the policy
	 * stage's 2-s look at /etc/config/gpon went with the rules; omci_ngd only shows it) */
	{ "gpon.onu.omci_record", "change", "live", "omcid", "omci-utils-ng/src/omcid/omcid_main.c", GK_DECL | GK_LUCI },
	/* (TASKS #672, W975: gpon.onu.olt_vendor — the OLT maker the rules saw before the OLT named itself — is retired with the
	 *  rules engine) */
	/* TASKS #604 (W779): config_onu reconciles network.mgmt on every apply + at boot; netifd applies it */
	{ "gpon.onu.mgmt_vlan", "change", "live", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	{ "gpon.onu.mgmt_mac", "change", "live", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	{ "gpon.onu.host_vlans", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	/* LCT VLAN management (extra: 802.1Q lct.<vid> on lct0 in lan zone; replace: hardware tagged-only on lct0) */
	{ "gpon.onu.lct_vlan", "change", "live", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	{ "gpon.onu.lct_vlan_mode", "change", "live", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	{ "gpon.onu.lct_vlan_proto", "change", "live", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	{ "gpon.onu.lct_vlan_ipaddr", "change", "live", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	{ "gpon.onu.lct_vlan_gateway", "change", "live", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	/* the EEPROM monitor (a module of omci_ngd since TASKS #657 C6, W933) re-reads these on an sfp_eeprom commit: omci_ngd's
	 * procd trigger runs `/etc/init.d/omci_ngd sfp_reload` (its old SIGHUP; /etc/init.d/gpon's reload until C6, sfp_eeprom.sh's
	 * until TASKS #657 step B) */
	{ "sfp_eeprom.default.allow_host_boot_env", "change", "live", "sfp_i2c", GK_SFP, GK_DECL | GK_LUCI },
	/* IO4 (W680): the SFF-8472 A0h vendor fields the HOST reads (the host reads A0h when the module is plugged in) */
	{ "sfp_eeprom.default.a0_vendor_name", "change", "live", "sfp_i2c", GK_SFPIMG, GK_DECL | GK_LUCI },
	{ "sfp_eeprom.default.a0_vendor_oui", "change", "live", "sfp_i2c", GK_SFPIMG, GK_DECL | GK_LUCI },
	{ "sfp_eeprom.default.a0_vendor_pn", "change", "live", "sfp_i2c", GK_SFPIMG, GK_DECL | GK_LUCI },
	{ "sfp_eeprom.default.a0_vendor_rev", "change", "live", "sfp_i2c", GK_SFPIMG, GK_DECL | GK_LUCI },
	{ "sfp_eeprom.default.a0_vendor_sn", "change", "live", "sfp_i2c", GK_SFPIMG, GK_DECL | GK_LUCI },
	{ "sfp_eeprom.default.a0_date_code", "change", "live", "sfp_i2c", GK_SFPIMG, GK_DECL | GK_LUCI },
	/* TASKS #623 (SFP-BR-LANE): A0h byte 12 — the same SIGHUP re-derives it */
	{ "sfp_eeprom.default.a0_br_nominal", "change", "live", "sfp_i2c", GK_SFPI2C, GK_DECL | GK_LUCI },
	/* TASKS #624 (SFP-WP): the SDK's EEPROM write protection, put into (or lifted from) the driver at the same SIGHUP */
	{ "sfp_eeprom.default.write_protect", "change", "live", "sfp_i2c", GK_SFPI2C, GK_DECL | GK_LUCI },
	/* W1244 (SFP-A0-SRC): who answers the router at A0h — the EEPROM check (auto), the module's own chip, or the emulation; read by
	 * the boot's `sfp_i2c -d yes` and, at once, by the same SIGHUP (sfp_i2c.c sfp_a0_source_live: the A0h address moved on the
	 * running module, an A0h never loaded loaded first) */
	{ "sfp_eeprom.default.a0_source", "change", "live", "sfp_i2c", GK_SFPI2C, GK_DECL | GK_LUCI },
	/* the LCT port omcid's LCT ME sits on (-gN from network.lct.device, else .ifname; DESIGN_NATIVE_CONFIG F12) */
	{ "network.lct.device", "change", "reregister", "omcid", GK_OMC, GK_DECL },

	/* ==== everything else (not in LuCI's declaration: the page's texts for these are its own) ==== */
	/* A · PLOAM credentials (W922, TASKS #657 D2: /etc/config/gpon is their ONE canonical store): config_onu persists them — the
	 *     EEPROM image and the U-Boot env anchors nSerial / nPassword (anchors_persist), read back only into a blank configuration;
	 *     the boot hands the CONFIGURED values to the driver (config_onu boot's onu step, co_pure.h co_sn_config / co_pw_config);
	 *     a change is applied LIVE by omcid inside its re-registration (`credentials`, TASKS #465 Phase 2 / #620, the same rule:
	 *     omcid_reload.c omcid_cred_plan — when the configured value differs from the driver's, outside O7).
	 *     W1010: declared (GK_DECL), so the ONU Configuration page's pre-save notice lists them like every other re-registering
	 *     option (the #465 Q3 "after you reboot" texts are wrong since the live credential set) */
	{ "gpon.onu.nSerial", "change", "reregister", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	{ "gpon.onu.ploam_password", "change", "reregister", "config_onu", GK_CO, GK_DECL | GK_LUCI | GK_SECRET },
	{ "gpon.onu.ploam_password_fmt", "change", "reregister", "config_onu", GK_CO, GK_DECL | GK_LUCI },
	/* network.lct.ifname, the legacy name of network.lct.device (90-gpon-network no longer writes it — W911; a restored stock2 /
	 * vendor archive still names lct by it): W1036 (R2 #3) — the LCT MAC filter's port is the device netifd uses, and with no
	 * netifd answering, netifd's own rule (device, else ifname's first word: gk_lct_device). omcid's -g LCT port reads it the
	 * same way (W1035: omcid_config.c Phase 4). */
	{ "network.lct.ifname", "change", "live", "config_onu", GK_KN, 0 },
	/* (TASKS #672, W975 — W970 §1.5: E · the rules (gpon.onu.mock_mibs, omci_rules.main.*) and F · the VLAN recipes' options
	 *  (iopmask, mtvlan, forceuvlan, forceme309, forcemerule, igmp_version, ds_split, lan_mode) are retired
	 *  with the rules engine and the recipe executor; THE migration table (config_onu files/gpon_config_migrate, its RETIRED
	 *  rows and row 7 for /etc/config/omci_rules and /etc/omci-ng/rules.d) deletes them from a kept or restored configuration,
	 *  one log line each — W1133; gpon_keys_check.py K9: a RETIRED row never names a row of this table) */
	/* F · the local VLAN intent (TASKS #672, W970 §1.1 R7, §1.3 (2)): omcid reads it at every load and recompiles the overlay at
	 * once — config_onu's reload is the apply path (`ubus call omcid reload`), no re-registration; declared (GK_DECL), so the ONU
	 * Configuration page says so ("Applied at once on Save & Apply.") */
	{ "gpon.onu.uvlan", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	{ "gpon.onu.tvlan", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	/* the multicast VLAN the router gets (user 2026-11-11: the 19.07 firmware's mvlan / mvlansource — the migration table's row 8
	 * folds them into it): omcid sets the multicast ext-VLAN of every subscriber port again at once (omcid_me_mcast.c) */
	/* TASKS #740 (W1160): the TV's delivery at the router's port — omcid's TV arm of R7 (omcid_place.h), live like uvlan / tvlan */
	{ "gpon.onu.mc_vlan", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	{ "gpon.onu.mcast_vlan", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	{ "gpon.onu.igmp_version", "change", "live", "omcid", GK_OMC, GK_DECL | GK_LUCI },
	/* config_onu's own debug lines (stock2's [config_onu cmd] syslogs) and the monitor's (its reader: mon_core.c) */
	{ "gpon.onu.vlandebug", "change", "live", "config_onu", GK_CO, GK_LUCI },
	/* G · the driver knobs: config_onu's driver-knob phase, ONE owner (F9), at boot and at every Save & Apply (co_knobs.c) */
	{ "gpon.onu.disable_rx_los_status", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.ignore_rx_loss", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.o1_watchdog", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.lan_watchdog", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.lan_policer", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.lan_policer_cir", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.lan_policer_cbs", "change", "live", "config_onu", GK_KN, GK_LUCI },
	/* TASKS #605 (W872): mod_onu's sn_power_cycling (discovery power stepping, DEVIATIONS B51); the assistant offers it */
	{ "gpon.onu.sn_power_cycling", "change", "live", "config_onu", GK_KN, GK_LUCI },
	/* W1154: mod_onu's host_shaper (the host netdev's path limit, DEVIATIONS B54); unset = no limit */
	{ "gpon.onu.host_shaper", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.host_shaper_rate", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "gpon.onu.host_shaper_burst", "change", "live", "config_onu", GK_KN, GK_LUCI },
	{ "sfp_pins.los.pin", "change", "live", "config_onu", GK_KN, 0 },
	{ "sfp_pins.tx_disable.pin", "change", "live", "config_onu", GK_KN, 0 },
	/* (W908: sfp_pins.tx_fault / mod_def — read by nothing since stock2 — left the shipped config with W911, and their rows;
	 *  THE migration table's row 7 deletes the two sections from a kept sfp_pins — W1133) */
	/* H · boot-only driver initialisation (config_onu boot's onu step; no live path: a hardware re-init, REBOOT_ON_CONFIG_REPORT §2).
	 *     #CLONE-DELTA(7.5.1 option names) W927 (TASKS #657 D3): each named after the 7.5.1 parameter it becomes (mod_onu's CLI
	 *     help: gtc_cfg_set, gtc_init, psm_cfg_set's mode, gpe_init — uni_port_enable0..3 feed its ictrll[i] AND octrll[i] —,
	 *     gpe_tod_nmea_cfg_set, lan_synce_cfg_set); stock2's names (nT01, bDlosEnable, nPeNumber, nSyncE_Mode, …) are renamed in a
	 *     kept or restored configuration by THE migration table, config_onu files/gpon_config_migrate (its RENAMES block) — the
	 *     ONE place an old name may appear: gpon_keys_check.py K6 fails a reader that names one */
	{ "gpon.ploam.ploam_timeout_1", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ploam.ploam_timeout_2", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ploam.rogue_msg_id_upstream_reset", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ploam.rogue_msg_repeat_upstream_reset", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ploam.rogue_msg_id_device_reset", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ploam.rogue_msg_repeat_device_reset", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ploam.rogue_msg_enable", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.dlos_enable", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.dlos_inversion", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.dlos_window_size", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.dlos_trigger_threshold", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.psm_mode", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.laser_gap", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.laser_offset", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.laser_en_end_ext", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gtc.laser_en_start_ext", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ethernet.uni_port_enable0", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ethernet.uni_port_enable1", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ethernet.uni_port_enable2", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.ethernet.uni_port_enable3", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "gpon.gpe.num_pe", "change", "next_boot", "boot", GK_BOOT, 0 },
	/* /etc/config/nmea, not gpon (W883 F-H, 2026-10-24: onu.sh read them after `config_load nmea`; cb_steps.c nmea_config) */
	{ "nmea.message.format", "change", "next_boot", "boot", GK_BOOT, 0 },         /* gpe_tod_nmea_cfg_set */
	{ "nmea.message.time_offset", "change", "next_boot", "boot", GK_BOOT, 0 },
	/* /etc/config/synce + synce_pins: the boot's lan step (lan.sh's synce_config), at boot only (lan_synce_pin_cfg_set / lan_synce_cfg_set after lani;
	 * W884 K2 — these had no row). synce_pins: the `pin` sections read BY NAME, as sfp_pins (their names are VALUES of
	 * `option name` — stock2's nGPIO_ExtPLL_LD / _CF, not renamed: W927) */
	{ "synce.ethernet.synce_mode", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "synce.ethernet.sgmii_squelch_enable", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "synce_pins.nGPIO_ExtPLL_LD.pin", "change", "next_boot", "boot", GK_BOOT, 0 },
	{ "synce_pins.nGPIO_ExtPLL_CF.pin", "change", "next_boot", "boot", GK_BOOT, 0 },
	/* (gpon.onu.mib_customized, the drop-in library's switch, has no reader (a RETIRED row of THE migration table, W1133): config_onu's pre-D17 migration went in W908 and
	 * omcid's old-format test in W906 — #658 D2, a file is applied as it is; omci_ngd's gpon parse clears it at once
	 * (ngd_cfg_identity_clear: ngd.json's cfg.mib_customized is always false), and no shipped rule tests it since W907) */
	{ "gpon.default.olt_type", "change", "next_boot", "boot", GK_BOOT, 0 },          /* falcon_olt_type_get's last resort */
	{ "sfp_eeprom.default.eeprom", "change", "next_boot", "boot", GK_BOOT, 0 },
	/* I · network <-> the U-Boot env, and the LCT port's two GPE settings (config_onu at every Save & Apply) */
	{ "network.lct.ipaddr", "change", "live", "config_onu", GK_CO, 0 },
	{ "network.lct.netmask", "change", "live", "config_onu", GK_CO, 0 },
	{ "network.lct.gateway", "change", "live", "config_onu", GK_CO, 0 },
	{ "network.host.macaddr", "change", "live", "config_onu", GK_CO, 0 },
	{ "network.lct.macaddr", "change", "live", "config_onu", GK_CO, 0 },            /* F5: the LAN_PORT filter, live */
	{ "network.lct.vlan", "change", "live", "config_onu", GK_KN, 0 },              /* F6: applied at boot too (the lct step) */
	{ "network.lct.vlan_id", "change", "live", "config_onu", GK_KN, 0 },
	/* netifd applies it; the boot's lct step reads it (lct.sh's F7 line: a log line and a commit when it is not static) */
	{ "network.lct.proto", "change", "live", "netifd", GK_BOOT, 0 },
	/* K · U-Boot / actions / calibration */
	{ "gpon.onu.asc", "change", "uboot", "config_onu", GK_CO, GK_LUCI },
	{ "gpon.onu.rebootdirect", "change", "action", "config_onu", GK_CO, GK_LUCI },
	{ "gpon.onu.rebootwait", "change", "action", "config_onu", GK_CO, GK_LUCI },
	{ "gpon.goi.overwrite", "change", "uboot", "config_onu", GK_CO, GK_LUCI },
	{ "gpon.goi.goivalue", "change", "uboot", "config_onu", GK_CO, GK_LUCI },
	/* L · maintenance: the monitor re-reads them at its HUP (its own procd trigger) */
	{ "gpon.onu.tryreboot", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.totalrebootwait", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.totalreboottry", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.lct_restart_try", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.total_lct_try", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.total_lct_wait", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.trackip1", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.trackip2", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.disable_sigstatus", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.los_restore", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.los_restore_window", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.cop_reboot", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.fifo_overflow_action", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.enable_txstatus", "change", "live", "monitor", GK_MON, GK_LUCI },
	{ "gpon.onu.rebootlog", "change", "live", "monitor", GK_MON, GK_LUCI },
	/* the OLT firmware guard (#485, D36): read per call by omcid's PATH wrappers */
	{ "gpon.onu.olt_fw_guard", "change", "live", "fwguard", "omci-utils-ng/src/fwguard/files/common.sh", GK_LUCI },
	/* M · LuCI's own state and the logger */
	{ "gpon.ui.expert", "change", "ui", "luci", GK_LUCI_RPC, GK_LUCI },
	{ "pon_watch.main.enabled", "change", "live", "pon_watch", "owrt:package/gpon/gpon-pon-watch/files/pon_watch.init",
	  GK_LUCI },
	{ "pon_watch.main.collect_personal", "change", "live", "pon_watch", "owrt:package/gpon/gpon-pon-watch/src/pon_watch.c",
	  GK_LUCI },
	/* N · the agent API (TASKS #669, W947): its switch (read at every call; switching it off reverts an open trial —
	 * src/agent/files/omci_agent.init) and the trials' default / longest time. The PON Logger page writes the switch and the
	 * monitoring key's (D39: form fields; GK_LUCI — gpon_keys_check.py K10, W1231); the agent itself never writes either */
	{ "omci_agent.main.enabled", "change", "live", "agent", "omci-utils-ng/src/agent/agent.c", GK_LUCI },
	{ "omci_agent.main.revert_after", "change", "live", "agent", "omci-utils-ng/src/agent/agent.uc", 0 },
	{ "omci_agent.main.max_revert_after", "change", "live", "agent", "omci-utils-ng/src/agent/agent.uc", 0 },
	/* W1007: the switch-off after this many seconds with no agent call (the idle instance re-reads it every tick) and the
	 * issue page `omng agent issue` points the owner to (read at each call) */
	{ "omci_agent.main.idle_off", "change", "live", "agent", "omci-utils-ng/src/agent/ag_auth.c", 0 },
	{ "omci_agent.main.issue_url", "change", "live", "agent", "omci-utils-ng/src/agent/ag_issue.c", 0 },
	/* TASKS #739 item 7: the read-only monitoring key's switch — the login omci-monitor made / removed by `omng agent auth` at the
	 * service's reload (the reload trigger on omci_agent) and by the owner's `omng agent monitor_key` */
	{ "omci_agent.main.monitor", "change", "live", "agent", "omci-utils-ng/src/agent/ag_auth.c", GK_LUCI },
};
#define GPON_KEYS_N (sizeof GPON_KEYS / sizeof GPON_KEYS[0])

/* WHAT A CHANGE ALSO CHANGES: the side effects an option's owner applies elsewhere when it changes — what the agent API's
 * `try --dry-run` shows beside the change (TASKS #669; `omng agent get key:` carries them as `also`), so an agent can judge a
 * change's reach (a new host-side interface may cut it off: --heartbeat) before making it. Each text names the source that does
 * it; every key here has a row above (gpon_keys_check.py K7). Not every side effect of every option is listed: only the declared
 * ones, each read in its owner's apply path. */
struct gpon_key_also { const char *key, *also; };
static const struct gpon_key_also GPON_KEY_ALSO[] = {
	/* config_onu.c apply_mgmt_vlan (TASKS #604): network.mgmt is a projection of gpon.onu.mgmt_vlan, reconciled at every apply */
	{ "gpon.onu.mgmt_vlan", "config_onu creates the network interface mgmt (device @host, a DHCP client, firewall zone wan); "
	  "clearing the option removes it" },
	/* config_onu.c apply_lct_net (TASKS #418): the LCT address reaches U-Boot's environment */
	{ "network.lct.ipaddr", "config_onu copies it into the boot loader's environment (ipaddr)" },
	{ "network.lct.netmask", "config_onu copies it into the boot loader's environment (netmask)" },
	{ "network.lct.gateway", "config_onu copies it into the boot loader's environment (gatewayip)" },
};
#define GPON_KEY_ALSO_N (sizeof GPON_KEY_ALSO / sizeof GPON_KEY_ALSO[0])


/* WHAT EACH OPTION MEANS AND WHICH VALUES IT TAKES (W1023): one row per row of GPON_KEYS[] — `make test-config_onu-keys`
 * (src/config_onu/test/keys_test.c, check R) proves the two tables name the same keys. THE validator is gk_check() (gpon_keys.c).
 * Who runs it: config_onu's bring-up before it hands a value to a driver (cb_steps.c cb_opt), omcid's own option readers
 * (omcid_config.c: the OMCC version, the IOP mask, the PON slot — W1036), and the writers that are not C through `config_onu
 * key_check` (the agent API, the Connection Assistant: src/assist/fixes.uc key_check). LuCI's fields run the same rules in the
 * browser (gpon.js KEYS-PURE, on the forms rpcd luci.gpon key_forms serves from `config_onu keys`); rpcd itself checks nothing
 * — a page stores through rpcd's uci object. The format text the reference shows is gk_format_text(). Where a reader has its
 * own grammar the validator CALLS it (the identity grammar omng_ident.h, the local intent omng_intent.c, the PLOAM password /
 * serial co_pure.c, the EEPROM fields sfp_img.c, the number grammar gk_num below), so a writer refuses exactly what the reader
 * would refuse. An empty value is always accepted: it means the option's default (the option removed).
 * BLANKS (W1036, R2 #8 — ONE rule): a blank (space, tab, CR, LF) at either end is never part of a value, for every option but
 * the PLOAM password (gpon.onu.ploam_password: in its text notation a space is a character, so it is read and checked RAW).
 * gk_check REFUSES such a value — a writer stores exactly what it means — and every reader DROPS the blanks before it parses
 * (config_onu co_pure.c co_trim: co_uci_get, the bring-up's cb_cfg, the knob phase, omcid's option reader, the monitor), so
 * a hand edit or an older configuration (' 3') is read as stock2's shell read it ('3'), and a reader that validates calls
 * gk_check on the trimmed text.
 * Kinds: GKF_UINT a decimal number lo..hi · GKF_NUM a number lo..hi, decimal or hex after 0x (gk_num: no sign, no blank; a
 * leading 0 is decimal, never octal) · GKF_ENUM one of arg ("a|b") · GKF_WORD one word, no blank (the boot splits a driver
 * argument on blanks) · GKF_TEXT printable text up to hi bytes · GKF_SAFE letters, digits and . _ @ : + = % , / ^ - up to hi ·
 * GKF_FILE a file name up to hi (no '/') · GKF_IDENT the identity grammar into hi bytes · GKF_SERIAL the GPON serial ·
 * GKF_PLOAM the PLOAM password (per gpon.onu.ploam_password_fmt) · GKF_OMCC an OMCC version omcid knows · GKF_UVLAN / GKF_TVLAN /
 * GKF_MGMT the local intent's three options · GKF_IPV4 an IPv4 address (lo 1: a /prefix allowed) · GKF_MAC six hex pairs ·
 * GKF_A0 the SFP A0h field lo (sfp_img.h SFP_A0V_*) · GKF_BR the A0h bit rate · GKF_PERSONA auto, generic or a device name of the
 * INSTALLED persona library (the list the program set: gk_persona_devices_set below) · GKF_MCVLAN the TV's delivery (TASKS #740:
 * omng_intent.c omcid_svc_intent_parse_mc, uvlan's grammar — its form for a program is uvlan's, so LuCI's validator needs no kind) ·
 * GKF_PSTACK (W1189) a stack name of the INSTALLED persona library (gk_persona_stacks_set below) · GKF_PROW (W1189) a LIST of
 * the owner's rows, arg the row kind ("quirk" "answer" "attr" "class" "fact": src/common/omng_prof_rows.h, THE grammar — gk_check
 * calls omng_prow_parse per item), hi the most items. A list reaches a C reader as its items joined by one space (no item holds a
 * blank), so a value here is one item or several separated by ONE space; `config_onu key_check` takes one KEY=ITEM line per
 * item and counts the items of all its lines for that key.
 * ⚠ A range here that is narrower than the reader's own is a decision with its reason in the meaning (the rogue repeat counts:
 *   7.5.1's gtc_cfg_set refuses anything but 1..3 with -5 and then stores nothing — DATA, its range check at +0x10..0x38,
 *   port_scoping/archive/2026-07_replan/CFG_SET_VALIDATION_SWEEP.md D37 and our drv_onu_gtc.c #FAITHFUL D61; the message ids
 *   land in 8-bit fields of GTC_RST_ROGUE, drv_onu_ll_gtc.c gtc_rogue_set). */
enum gk_kind { GKF_UINT, GKF_NUM, GKF_ENUM, GKF_WORD, GKF_TEXT, GKF_SAFE, GKF_FILE, GKF_IDENT, GKF_SERIAL, GKF_PLOAM, GKF_OMCC, GKF_UVLAN,
	       GKF_TVLAN, GKF_MGMT, GKF_MCAST, GKF_IPV4, GKF_MAC, GKF_A0, GKF_BR, GKF_PERSONA, GKF_MCVLAN, GKF_PSTACK, GKF_PROW };
struct gpon_key_form {
	const char *key;
	enum gk_kind kind;
	unsigned lo, hi;            /* GKF_UINT / GKF_NUM: the range · GKF_TEXT / SAFE / FILE / IDENT: hi = the most bytes · GKF_A0: lo = the field
				     * · GKF_PROW: hi = the most items */
	const char *arg;            /* GKF_ENUM: the values, '|' separated · GKF_PROW: the row kind */
	const char *meaning;        /* plain words: what the option does, its unit, what empty means */
	const char *def;            /* the bring-up's value when the option is empty or refused (a driver argument: the shipped
				     * configuration's value — keys_test.c D holds them equal); NULL = none */
};
static const struct gpon_key_form GPON_KEY_FORM[] = {
	{ "gpon.onu.uni_type", GKF_ENUM, 0u, 0u, "pptp|veip",
	  "How the Ethernet port is presented to the OLT: pptp (a PPTP Ethernet UNI) or veip (a virtual Ethernet interface); empty = the presented ONT model's, else pptp", NULL },
	{ "gpon.onu.mib_file", GKF_FILE, 0u, 64u, NULL,
	  "The OMCI MIB template omcid loads from /etc/mibs (a file name); empty or auto.ini = the presented ONT model's template, else the module's for the UNI type", NULL },
	{ "gpon.onu.omcc_version", GKF_OMCC, 0u, 0u, NULL,
	  "The OMCI channel version omcid reports to the OLT (ONU2-G attribute 2); empty = what the presented ONT model or the serial's maker sends (a Huawei serial: 133, 0x85), else 160 (0xA0)", NULL },
	{ "gpon.onu.omci_iop_mask", GKF_NUM, 0u, 4294967295u, NULL,
	  "omcid's interoperability switches for particular OLTs, one bit each (0x01 multicast joins, 0x04, 0x08 …), decimal or hex after 0x; 0 = all off; empty = the presented ONT model's, else 0", NULL },
	{ "gpon.onu.pon_slot", GKF_NUM, 0u, 255u, NULL,
	  "The slot number of the Ethernet port in the MIB the OLT reads; empty = the template's (slot 1)", NULL },
	{ "gpon.onu.cp_hw_ver_sync", GKF_ENUM, 0u, 0u, "0|1|all",
	  "What every card in the MIB reports (OMCI ME 6, circuit pack: the PON card, the Ethernet card and any other): 0 = as in the MIB file, 1 = their version is the ONT version, all = version, vendor and equipment id are the ONT's; empty = the presented ONT model's, else 0", NULL },
	{ "gpon.onu.veip_layout", GKF_ENUM, 0u, 0u, "stock|prx126",
	  "With uni_type veip and no mib_file: stock (VEIP 0x0101) or prx126 (the 8311 / PRX126 shape, slot 14)", NULL },
	{ "gpon.onu.ip_hosts", GKF_UINT, 1u, 10u, NULL,
	  "How many IP host instances (ME 134) the module offers the OLT; empty = 1", NULL },
	{ "gpon.onu.olt_fw_download", GKF_ENUM, 0u, 0u, "pretend|refuse",
	  "What omcid does with a firmware image the OLT pushes: pretend (keep it in RAM, never install it, report it running) or refuse", NULL },
	{ "gpon.onu.vendor_id", GKF_IDENT, 0u, 4u, NULL,
	  "The vendor id the OLT reads (ONU-G, 4 bytes); \\0 = a zero byte, \\xHH = any byte; empty = the module's own", NULL },
	{ "gpon.onu.equipment_id", GKF_IDENT, 0u, 20u, NULL,
	  "The equipment id the OLT reads (ONU2-G, 20 bytes), in the identity grammar (\\0, \\xHH)", NULL },
	{ "gpon.onu.ont_version", GKF_IDENT, 0u, 14u, NULL,
	  "The hardware version the OLT reads (ONU-G version, 14 bytes), in the identity grammar (\\0, \\xHH)", NULL },
	{ "gpon.onu.omcid_version", GKF_IDENT, 0u, 14u, NULL,
	  "The software version the OLT reads for image 0 (ME 7, 14 bytes), and for image 1 when omcid_version2 is empty; empty = the presented ONT model's, else omcid's own", NULL },
	{ "gpon.onu.omcid_version2", GKF_IDENT, 0u, 14u, NULL,
	  "The software version the OLT reads for image 1 (ME 7, 14 bytes); empty = omcid_version, else the presented ONT model's", NULL },
	{ "gpon.onu.tm_option", GKF_ENUM, 0u, 0u, "0|1|2",
	  "The traffic management option the OLT reads (ONU-G): 0 by priority, 1 by rate, 2 by priority and rate; empty = the MIB file's", NULL },
	{ "gpon.onu.ident_pad", GKF_ENUM, 0u, 0u, "nul|space",
	  "What fills an identity text shorter than its field: nul (zero bytes, the default) or space", NULL },
	{ "gpon.onu.persona", GKF_PERSONA, 0u, 0u, NULL,
	  "The stock ONT the module answers the OLT as: empty or auto = the device the vendor id and equipment id name (none named: the answers of the serial's maker), generic = no device (the serial maker's answers only), or a device of the persona library (a shipped one, or an imported profile named x_…)", NULL },
	{ "gpon.onu.persona_stack", GKF_PSTACK, 0u, 0u, NULL,
	  "The OMCI software family the module answers as (a stack of the persona library: huawei, zte, broadcom, cig, … as shipped); empty = the device's own, else the one the serial's maker code names", NULL },
	{ "gpon.onu.persona_accept", GKF_ENUM, 0u, 0u, "default|strict|promiscuous",
	  "How the module answers a request it cannot carry out: default (the answer facts of the device and the family), strict (refused, nothing stored) or promiscuous (answered done, nothing stored); empty = the device's", NULL },
	{ "gpon.onu.persona_dying_gasp", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = a reboot of the module is announced to the OLT with a Dying Gasp first, 0 = never; empty = the device's (1 when it states nothing)", NULL },
	{ "gpon.onu.persona_quirk", GKF_PROW, 0u, 16u, "quirk",
	  "Answer rules added to the device's (+WORD) or set aside (-WORD), one per item", NULL },
	{ "gpon.onu.persona_answer", GKF_PROW, 0u, 32u, "answer",
	  "Fixed answers, one per item: CLASS.ACTION[.INSTANCE][/MASK]=RESULT answers the OLT's matching request (/MASK: that attribute mask only) with RESULT before anything else, nothing carried out (0 = done)", NULL },
	{ "gpon.onu.persona_attr", GKF_PROW, 0u, 32u, "attr",
	  "The access of one attribute as the device has it, one per item: CLASS.N=r, rw, absent or present", NULL },
	{ "gpon.onu.persona_class", GKF_PROW, 0u, 32u, "class",
	  "Whether the device has a class, one per item: CLASS=absent or CLASS=present", NULL },
	{ "gpon.onu.persona_fact", GKF_PROW, 0u, 16u, "fact",
	  "Answer facts switched, one per item: +SCOPE.FACT applies a provisional fact of the device or the family, -SCOPE.FACT sets one aside", NULL },
	{ "gpon.onu.omci_loid", GKF_SAFE, 0u, 24u, NULL,
	  "The LOID (logical ONU id) for an OLT that authenticates by LOID: up to 24 letters, digits or . _ @ : + = % , / ^ -", NULL },
	{ "gpon.onu.omci_lpwd", GKF_SAFE, 0u, 12u, NULL,
	  "The LOID password: up to 12 letters, digits or . _ @ : + = % , / ^ -", NULL },
	{ "gpon.onu.omci_log_level", GKF_UINT, 0u, 4u, NULL,
	  "omcid's log level: 0 everything, 1 details, 2 warnings and errors, 3 errors only (the default), 4 off", NULL },
	{ "gpon.onu.omci_log_to_console", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = omcid's log also goes to the serial console", NULL },
	{ "gpon.onu.failsafe_delay", GKF_UINT, 0u, 3600u, NULL,
	  "Seconds the boot waits before it starts omcid the first time (a recovery window)", NULL },
	{ "gpon.onu.omci_record", GKF_ENUM, 0u, 0u, "0|1|no|yes|off|on|false|true|disabled|enabled",
	  "Keep the recent OMCI messages in memory (on by default); 0, no, off, false or disabled = off", NULL },
	{ "gpon.onu.mgmt_vlan", GKF_MGMT, 0u, 0u, NULL,
	  "The management VLAN the module terminates itself (1-4094, an interface with a DHCP client); empty = none", NULL },
	{ "gpon.onu.mgmt_mac", GKF_MAC, 0u, 0u, NULL,
	  "Custom MAC address for the module's PON-side host/mgmt interface (six hex pairs) without altering U-Boot ethaddr; empty = keep default host MAC", NULL },
	{ "gpon.onu.host_vlans", GKF_TEXT, 0u, 64u, NULL,
	  "Comma-separated PON VLAN IDs (1-4094, up to 8, e.g. 41,45) exposed as 802.1Q virtual NICs host.<vid> on the module for local PPPoE/DHCP/TR-069; empty = none", NULL },
	{ "gpon.onu.lct_vlan", GKF_MGMT, 0u, 0u, NULL,
	  "Local management (LCT) VLAN ID on the router-side SFP port (1-4094); empty = untagged only", NULL },
	{ "gpon.onu.lct_vlan_mode", GKF_ENUM, 0u, 0u, "extra|replace",
	  "How LCT VLAN is attached: extra = add a separate lct_vlan interface on lct.<vid> and keep untagged lct0; replace = enforce tagged-only VLAN on lct0", NULL },
	{ "gpon.onu.lct_vlan_proto", GKF_ENUM, 0u, 0u, "dhcp|static",
	  "Addressing protocol for the additional lct_vlan interface: dhcp (default) or static", NULL },
	{ "gpon.onu.lct_vlan_ipaddr", GKF_IPV4, 1u, 0u, NULL,
	  "Static IPv4 address (with optional /prefix, e.g. 192.168.100.2/24) for the additional lct_vlan interface", NULL },
	{ "gpon.onu.lct_vlan_gateway", GKF_IPV4, 0u, 0u, NULL,
	  "Optional IPv4 gateway address for the additional static lct_vlan interface", NULL },
	{ "sfp_eeprom.default.allow_host_boot_env", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the router may change the module's boot settings through the EEPROM", NULL },
	{ "sfp_eeprom.default.a0_vendor_name", GKF_A0, 0u, 0u, NULL,
	  "The SFP vendor name the router reads (EEPROM A0h, up to 16 printable characters, not starting with a space); empty = keep the module's", NULL },
	{ "sfp_eeprom.default.a0_vendor_oui", GKF_A0, 1u, 0u, NULL,
	  "The vendor's IEEE company id the router reads (three hex bytes, e.g. 00:E0:4C); empty = keep the module's", NULL },
	{ "sfp_eeprom.default.a0_vendor_pn", GKF_A0, 2u, 0u, NULL,
	  "The part number the router reads (up to 16 printable characters); empty = keep the module's", NULL },
	{ "sfp_eeprom.default.a0_vendor_rev", GKF_A0, 3u, 0u, NULL,
	  "The part revision the router reads (up to 4 printable characters); empty = keep the module's", NULL },
	{ "sfp_eeprom.default.a0_vendor_sn", GKF_A0, 4u, 0u, NULL,
	  "The module serial number the router reads (up to 16 printable characters); empty = keep the module's", NULL },
	{ "sfp_eeprom.default.a0_date_code", GKF_A0, 5u, 0u, NULL,
	  "The manufacturing date code the router reads: YYMMDD and an optional 1-2 character lot code; empty = keep the module's", NULL },
	{ "sfp_eeprom.default.a0_br_nominal", GKF_BR, 0u, 0u, NULL,
	  "The bit rate the module tells the router (A0h byte 12, units of 100 Mbit/s): 1-255, factory (the stored value) or empty (follow the host lane)", NULL },
	{ "sfp_eeprom.default.write_protect", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the router cannot change what the module tells it (EEPROM write protection)", NULL },
	{ "sfp_eeprom.default.a0_source", GKF_ENUM, 0u, 0u, "auto|chip|emulated",
	  "Who answers the router at EEPROM page A0h (the module's identity): auto (or empty) = the module's own check at start decides, chip = the module's own EEPROM chip (the emulated A0h off; ignored on a module known to have no chip), emulated = the emulated A0h (ignored on a module known to have its own chip); applied at once", NULL },
	{ "network.lct.device", GKF_ENUM, 0u, 0u, "lct0|lct1|lct2|lct3|lct8",
	  "The LAN port of the local management interface (LCT); omcid puts the LCT ME on it", NULL },
	{ "network.lct.ifname", GKF_TEXT, 0u, 64u, NULL,
	  "The older name of network.lct.device (a configuration from another firmware): read only when device is absent, its first word", NULL },
	{ "gpon.onu.nSerial", GKF_SERIAL, 0u, 0u, NULL,
	  "The GPON serial number the module registers with: 4 letters and 8 hex digits (HWTC1234ABCD) or 16 hex digits", NULL },
	{ "gpon.onu.ploam_password", GKF_PLOAM, 0u, 0u, NULL,
	  "The PLOAM password the module registers with (10 bytes): as text (up to 10 printable characters) or as hex (20 hex digits), per ploam_password_fmt", NULL },
	{ "gpon.onu.ploam_password_fmt", GKF_ENUM, 0u, 0u, "text|hex",
	  "How ploam_password is written: text (or empty) or hex", NULL },
	{ "gpon.onu.uvlan", GKF_UVLAN, 0u, 0u, NULL,
	  "The VLAN the router's untagged frames are sent on to the operator (0-4094), or u (they pass untagged): the service on that VLAN reaches the router untagged, the owner's choice; empty = as the OLT set up the router's port (the module never picks one)", NULL },
	{ "gpon.onu.tvlan", GKF_TVLAN, 0u, 0u, NULL,
	  "VLAN translation pairs router:operator, comma separated, e.g. 2:41,3:43,4:u,5:44@5 (VLAN 0-4094, operator side also u, @0-8 a priority; at most 16 pairs); a pair R:V is the owner's choice for the service on operator VLAN V: the router gets it on VLAN R (V:V = tagged as the operator sends it)", NULL },
	{ "gpon.onu.mc_vlan", GKF_MCVLAN, 0u, 0u, NULL,
	  "How the router gets the TV (multicast): u = untagged, 0-4094 = on that VLAN (its channel requests go back to the OLT as it expects them); empty = as the OLT set it up", NULL },
	{ "gpon.onu.mcast_vlan", GKF_MCAST, 0u, 0u, NULL,
	  "The VLAN the router gets the operator's multicast (TV) on: A[@P] = every multicast VLAN as VLAN A (optional 802.1p priority P 0-7), A[@P]:M = the same, and the operator's multicast VLAN M admitted (multicast access list row 0, as 19.07's mvlansource) (router side first, as tvlan; VLAN 1-4094); empty = as the OLT set it up", NULL },
	{ "gpon.onu.igmp_version", GKF_ENUM, 0u, 0u, "1|2|3",
	  "Force IGMP protocol version for multicast (IPTV): 1, 2 or 3; empty = follow the OLT's multicast operations profile", NULL },
	{ "gpon.onu.vlandebug", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = config_onu and the monitor log the commands they run", NULL },
	{ "gpon.onu.disable_rx_los_status", GKF_ENUM, 0u, 0u, "1",
	  "1 = the LAN link stays up whatever the fibre does (the shipped default); remove the option to report loss of signal to the router (never 0)", NULL },
	{ "gpon.onu.ignore_rx_loss", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the driver ignores short PLOAM receive losses", NULL },
	{ "gpon.onu.o1_watchdog", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = reboot when light is present but the ONU stays in O1 for about 2 minutes", NULL },
	{ "gpon.onu.lan_watchdog", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = reboot when the driver finds the LAN upstream path stuck; 0 = only log it", NULL },
	{ "gpon.onu.lan_policer", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = police what the LAN sends to the module itself at lan_policer_cir / lan_policer_cbs", NULL },
	{ "gpon.onu.lan_policer_cir", GKF_UINT, 3u, 312500000u, NULL,
	  "The LAN policer's committed rate in the meter's units; empty = 8000000", NULL },
	{ "gpon.onu.lan_policer_cbs", GKF_UINT, 1u, 1048575u, NULL,
	  "The LAN policer's burst size in the meter's units; empty = 240000", NULL },
	{ "gpon.onu.sn_power_cycling", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = until the OLT assigns an ONU-ID, step the launch power full, -3 dB, -6 dB (discovery power stepping)", NULL },
	{ "gpon.onu.host_shaper", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = limit what the OLT sends the module's own IP host (its management VLAN, DHCP, TR-069) to host_shaper_rate / host_shaper_burst; empty or 0 = no limit", NULL },
	{ "gpon.onu.host_shaper_rate", GKF_UINT, 20u, 2500000u, NULL,
	  "The host path limit's rate in kbit/s; empty = 512", NULL },
	{ "gpon.onu.host_shaper_burst", GKF_UINT, 1u, 16777215u, NULL,
	  "The host path limit's burst size in bytes; empty = 2048", NULL },
	{ "sfp_pins.los.pin", GKF_UINT, 0u, 999999999u, NULL,
	  "The SoC GPIO that carries RX_LOS to the router (bank x 32 + offset); 255 = none", NULL },
	{ "sfp_pins.tx_disable.pin", GKF_UINT, 0u, 999999999u, NULL,
	  "The SoC GPIO the router's TX_DISABLE arrives on (bank x 32 + offset); 255 = none", NULL },
	{ "gpon.ploam.ploam_timeout_1", GKF_UINT, 0u, 4294967295u, NULL,
	  "The PLOAM ranging timer TO1 in milliseconds (gtc_cfg_set ploam_timeout_1)", "11000" },
	{ "gpon.ploam.ploam_timeout_2", GKF_UINT, 0u, 4294967295u, NULL,
	  "The PLOAM POPUP timer TO2 in milliseconds (gtc_cfg_set ploam_timeout_2)", "100" },
	{ "gpon.ploam.rogue_msg_id_upstream_reset", GKF_UINT, 0u, 255u, NULL,
	  "The PLOAM message id that resets the upstream of a rogue ONU (an 8-bit register field)", "255" },
	{ "gpon.ploam.rogue_msg_repeat_upstream_reset", GKF_UINT, 1u, 3u, NULL,
	  "How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included)", "3" },
	{ "gpon.ploam.rogue_msg_id_device_reset", GKF_UINT, 0u, 255u, NULL,
	  "The PLOAM message id that resets a rogue ONU (an 8-bit register field)", "255" },
	{ "gpon.ploam.rogue_msg_repeat_device_reset", GKF_UINT, 1u, 3u, NULL,
	  "How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included)", "3" },
	{ "gpon.ploam.rogue_msg_enable", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the rogue-ONU reset messages are acted on", "0" },
	{ "gpon.gtc.dlos_enable", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the downstream loss-of-signal detector is on (gtc_init dlos_enable)", "0" },
	{ "gpon.gtc.dlos_inversion", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the downstream loss-of-signal input is inverted (gtc_init dlos_inversion)", "0" },
	{ "gpon.gtc.dlos_window_size", GKF_UINT, 0u, 4294967295u, NULL,
	  "The downstream loss-of-signal window (gtc_init dlos_window_size)", "0" },
	{ "gpon.gtc.dlos_trigger_threshold", GKF_UINT, 0u, 4294967295u, NULL,
	  "The downstream loss-of-signal trigger threshold (gtc_init dlos_trigger_threshold)", "0" },
	{ "gpon.gtc.psm_mode", GKF_UINT, 0u, 4294967295u, NULL,
	  "The power saving mode handed to psm_cfg_set (0 = off)", "0" },
	{ "gpon.gtc.laser_gap", GKF_UINT, 0u, 4294967295u, NULL,
	  "The laser gap (gtc_init laser_gap)", "0" },
	{ "gpon.gtc.laser_offset", GKF_UINT, 0u, 4294967295u, NULL,
	  "The laser offset (gtc_init laser_offset)", "0" },
	{ "gpon.gtc.laser_en_end_ext", GKF_UINT, 0u, 4294967295u, NULL,
	  "The laser enable end extension (gtc_init laser_en_end_ext)", "0" },
	{ "gpon.gtc.laser_en_start_ext", GKF_UINT, 0u, 4294967295u, NULL,
	  "The laser enable start extension (gtc_init laser_en_start_ext)", "0" },
	{ "gpon.ethernet.uni_port_enable0", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = LAN port 0 is enabled at boot (gpe_init)", "1" },
	{ "gpon.ethernet.uni_port_enable1", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = LAN port 1 is enabled at boot (gpe_init)", "1" },
	{ "gpon.ethernet.uni_port_enable2", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = LAN port 2 is enabled at boot (gpe_init)", "1" },
	{ "gpon.ethernet.uni_port_enable3", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = LAN port 3 is enabled at boot (gpe_init)", "1" },
	{ "gpon.gpe.num_pe", GKF_UINT, 1u, 6u, NULL,
	  "How many of the GPE's packet engines run (gpe_init num_pe, 1-6; 6 shipped)", "6" },
	{ "nmea.message.format", GKF_ENUM, 0u, 0u, "0|1",
	  "The NMEA time message (gpe_tod_nmea_cfg_set format): 0 GPZDA, 1 GPZDG", "1" },
	{ "nmea.message.time_offset", GKF_WORD, 0u, 0u, NULL,
	  "The NMEA time offset (gpe_tod_nmea_cfg_set time_offset)", "19" },
	{ "synce.ethernet.synce_mode", GKF_WORD, 0u, 0u, NULL,
	  "The SyncE mode (lan_synce_cfg_set synce_mode; 255 = the default)", NULL },
	{ "synce.ethernet.sgmii_squelch_enable", GKF_WORD, 0u, 0u, NULL,
	  "The SyncE SGMII squelch switch (lan_synce_cfg_set sgmii_squelch_enable)", NULL },
	{ "synce_pins.nGPIO_ExtPLL_LD.pin", GKF_WORD, 0u, 0u, NULL,
	  "The SoC GPIO of the external PLL's lock-detect line (lan_synce_pin_cfg_set); -1 = none", NULL },
	{ "synce_pins.nGPIO_ExtPLL_CF.pin", GKF_WORD, 0u, 0u, NULL,
	  "The SoC GPIO of the external PLL's control line (lan_synce_pin_cfg_set); -1 = none", NULL },
	{ "gpon.default.olt_type", GKF_WORD, 0u, 0u, NULL,
	  "The OLT type the boot uses when the U-Boot environment names none", NULL },
	{ "sfp_eeprom.default.eeprom", GKF_WORD, 0u, 0u, NULL,
	  "The EEPROM emulation's start mode at boot (1 = the shipped default)", NULL },
	{ "network.lct.ipaddr", GKF_IPV4, 1u, 0u, NULL,
	  "The LCT (local management) address, an IPv4 address, optionally with /prefix", NULL },
	{ "network.lct.netmask", GKF_IPV4, 0u, 0u, NULL,
	  "The LCT's netmask (IPv4)", NULL },
	{ "network.lct.gateway", GKF_IPV4, 0u, 0u, NULL,
	  "The LCT's gateway (IPv4)", NULL },
	{ "network.host.macaddr", GKF_MAC, 0u, 0u, NULL,
	  "The MAC address of the interface toward the router (six hex pairs)", NULL },
	{ "network.lct.macaddr", GKF_MAC, 0u, 0u, NULL,
	  "The LCT's MAC address (six hex pairs); the LAN port's MAC filter follows it", NULL },
	{ "network.lct.vlan", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the LCT is reached on VLAN vlan_id", NULL },
	{ "network.lct.vlan_id", GKF_UINT, 1u, 4094u, NULL,
	  "The LCT's VLAN id (1-4094), used when vlan is 1", NULL },
	{ "network.lct.proto", GKF_WORD, 0u, 0u, NULL,
	  "netifd's protocol of the LCT (static by default)", NULL },
	{ "gpon.onu.asc", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the serial console (ASC0) is on at the next boot (U-Boot)", NULL },
	{ "gpon.onu.rebootdirect", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = Save & Apply reboots the module once, after rebootwait seconds", NULL },
	{ "gpon.onu.rebootwait", GKF_UINT, 1u, 86400u, NULL,
	  "Seconds before the one-time reboot of rebootdirect", NULL },
	{ "gpon.goi.overwrite", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the next boot writes goivalue over the module's optic calibration (U-Boot goi_config)", NULL },
	{ "gpon.goi.goivalue", GKF_TEXT, 0u, 65535u, NULL,
	  "The optic calibration text written when overwrite is 1", NULL },
	{ "gpon.onu.tryreboot", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = reboot when the ONU stays out of O5 after the fibre is connected", NULL },
	{ "gpon.onu.totalrebootwait", GKF_UINT, 1u, 1000u, NULL,
	  "Checks before such a reboot", NULL },
	{ "gpon.onu.totalreboottry", GKF_UINT, 1u, 1000u, NULL,
	  "Reboot attempts before the monitor gives up", NULL },
	{ "gpon.onu.lct_restart_try", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = restart the LCT port when both track IPs stop answering", NULL },
	{ "gpon.onu.total_lct_try", GKF_UINT, 1u, 1000u, NULL,
	  "LCT restart attempts", NULL },
	{ "gpon.onu.total_lct_wait", GKF_UINT, 1u, 1000u, NULL,
	  "Checks before an LCT restart", NULL },
	{ "gpon.onu.trackip1", GKF_IPV4, 0u, 0u, NULL,
	  "An always-reachable LAN address the monitor pings (the router)", NULL },
	{ "gpon.onu.trackip2", GKF_IPV4, 0u, 0u, NULL,
	  "A second always-reachable LAN address", NULL },
	{ "gpon.onu.disable_sigstatus", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the loss-of-signal check and the reset it can trigger are off", NULL },
	{ "gpon.onu.los_restore", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = restore the default settings and reboot after 5 fibre losses within los_restore_window", NULL },
	{ "gpon.onu.los_restore_window", GKF_UINT, 10u, 86400u, NULL,
	  "Seconds of the loss-of-signal window (default 600)", NULL },
	{ "gpon.onu.cop_reboot", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = reboot when the packet engine's COP check reports an error", NULL },
	{ "gpon.onu.fifo_overflow_action", GKF_ENUM, 0u, 0u, "restart|reboot|log",
	  "What the monitor does when omcid stops reading the ONU driver's event queue: restart omcid (the default), reboot, or only log it", NULL },
	{ "gpon.onu.enable_txstatus", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the monitor switches the laser back on when it finds it off", NULL },
	{ "gpon.onu.rebootlog", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = keep a debug log in /root across automatic reboots", NULL },
	{ "gpon.onu.olt_fw_guard", GKF_ENUM, 0u, 0u, "0|1",
	  "1 (the default) = omcid's firmware guard is on: no flash write or env write from an OLT download; 0 = off", NULL },
	{ "gpon.ui.expert", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = LuCI shows the Expert pages and fields", NULL },
	{ "pon_watch.main.enabled", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the logger runs", NULL },
	{ "pon_watch.main.collect_personal", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the logger's reports keep personal data (never the cloning credentials)", NULL },
	{ "omci_agent.main.enabled", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the agent API is on", NULL },
	{ "omci_agent.main.revert_after", GKF_UINT, 1u, 4294967295u, NULL,
	  "Seconds after which an agent's change is reverted unless confirmed (the default trial time)", NULL },
	{ "omci_agent.main.max_revert_after", GKF_UINT, 1u, 4294967295u, NULL,
	  "The longest trial time an agent may ask for, in seconds", NULL },
	{ "omci_agent.main.idle_off", GKF_UINT, 0u, 4294967295u, NULL,
	  "Seconds with no agent call after which the agent API switches itself off; 0 = never", NULL },
	{ "omci_agent.main.issue_url", GKF_TEXT, 0u, 512u, NULL,
	  "The https:// address of the issue page omng agent issue points the owner to; empty = none", NULL },
	{ "omci_agent.main.monitor", GKF_ENUM, 0u, 0u, "0|1",
	  "1 = the read-only monitoring key is on: an HTTP login that can read the telemetry snapshot and nothing else", NULL },
};
#define GPON_KEY_FORM_N (sizeof GPON_KEY_FORM / sizeof GPON_KEY_FORM[0])

/* THE VALIDATOR (gpon_keys.c). get(u, key) answers a related option's value as the caller sees it (the staged one where a
 * change is being made; NULL = absent); get may be NULL (every related option absent). Returns GK_OK, GK_REFUSED (why = the
 * plain reason, without the value when the option is a credential) or GK_UNKNOWN (no row: why says so). */
#define GK_OK 0
#define GK_REFUSED 1
#define GK_UNKNOWN 2
typedef const char *(*gk_get_fn)(void *u, const char *key);
const struct gpon_key_form *gk_form(const char *key);
int gk_check(const char *key, const char *value, gk_get_fn get, void *u, char *why, size_t cap);
/* the format as plain words ("a number from 1 to 3", "one of: pptp, veip", …), for the reference and the key table */
void gk_format_text(const struct gpon_key_form *f, char *out, size_t cap);
/* THE number grammar of GKF_NUM (W1036, R2 #2): "0x"/"0X" and 1-8 hex digits, or decimal digits (a leading 0 is decimal); no
 * sign, no blank; at most 4294967295. omcid reads gpon.onu.omci_iop_mask and gpon.onu.pon_slot with it — the validator and the
 * reader are this one function. true + *out (may be NULL) = a number. */
bool gk_num(const char *s, unsigned *out);
/* THE LCT device rule (W1036 R2 #3, W1035: config_onu's LAN_PORT filter and omcid's -g LCT port read the same): the interface's
 * device as netifd uses it — netifd's own answer (`network.interface.lct status` "device") when it gave one, else netifd's
 * precedence over the configuration (interface.c: a `device` option, even an empty one, beats `ifname`): network.lct.device
 * when the option exists, else the first word of the legacy network.lct.ifname (a restored stock2 / 19.07 / vendor archive names
 * lct by ifname only). netifd_dev NULL or "" = no answer; device / ifname NULL = the option does not exist. out "" = no device.
 * How a program asks netifd is its own (config_onu: the ubus CLI, co_knobs.c co_lct_device; omcid: its libubus glue) */
void gk_lct_device(char *out, size_t cap, const char *netifd_dev, const char *device, const char *ifname);
/* the format for a program (W1025: `config_onu keys`' form column, which rpcd luci.gpon key_forms hands to LuCI's validators,
 * gpon.js KEYS-PURE): KIND[:ARG…], every bound the C validator applies — uint:LO:HI · num:LO:HI · enum:A|B · word · text:N · safe:N ·
 * file:N · ident:N (bytes) · serial · ploam:N (bytes) · omcc:V,V,… · uvlan:VLO:VHI · tvlan:VLO:VHI:PMAX:PAIRS · mgmt:VLO:VHI · mcast:VLO:VHI ·
 * ipv4 · ipv4:prefix · mac · a0:text:N | a0:oui:N | a0:date:N (the field's bytes) · br:LO:HI. "" without a row. */
void gk_form_spec(const struct gpon_key_form *f, char *out, size_t cap);
/* the most items of a row list (GKF_PROW: hi), 0 for an option that is no list */
unsigned gk_list_max(const struct gpon_key_form *f);
/* the items a value of a row list holds (blank-separated words; "" = 0) */
unsigned gk_list_items(const char *value);
/* GKF_PERSONA (W1153) / GKF_PSTACK (W1189): the device / stack names of the INSTALLED persona library, '|' separated
 * ("fgw6|ma5671a_own|…"), as the program learned them — omcid from the library it loaded (omcid_library.h), config_onu by asking
 * omcid (`omcid --library-names`: THE loader, the shipped library + the local profiles; gk_library_names_set below). NULL = none
 * known: gk_check then takes only auto and generic for gpon.onu.persona (the form "enum:auto|generic") and only an empty
 * gpon.onu.persona_stack (the form "pstack:") — a writer never accepts a name the reader would not find. Each copy is kept in a
 * static buffer (the library's own caps: 192 devices + the local profiles, 64 stacks, a name of at most 24 characters); false =
 * it did not fit or a name is not a library name (a-z first, then a-z 0-9 _, at most 24; never auto or generic): nothing is kept */
#define GK_PERSONA_LIST_MAX 4992u      /* 192 x 26 */
#define GK_PSTACK_LIST_MAX 1664u       /* 64 x 26 */
bool gk_persona_devices_set(const char *list);
const char *gk_persona_devices(void);   /* the list kept (NULL = none known) */
bool gk_persona_stacks_set(const char *list);
const char *gk_persona_stacks(void);    /* the list kept (NULL = none known) */
bool gk_persona_name_ok(const char *s);  /* a device or stack name by the library's rule (omcid_library.c name_ok) */
/* the answer of `omcid --library-names` (one line per name: "d DEVICE" / "s STACK", in any order) -> both lists above. NULL, or a
 * line of another shape, or a name the rule refuses, or a list that does not fit: both lists set to NULL (none known), false */
#define GK_LIBRARY_NAMES_MAX 8192u     /* the most bytes that answer holds: (2 + 24 + 1) x (196 devices + 64 stacks) = 7020 */
bool gk_library_names_set(const char *text);

#endif
