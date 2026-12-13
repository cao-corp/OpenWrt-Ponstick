/* SPDX-License-Identifier: GPL-2.0-only */
/*@ co_knobs.h — the DRIVER-KNOB phase of a Save & Apply, and the same code at boot (TASKS #621 Step 4, W798;
 * DESIGN_NATIVE_CONFIG §2.1 phase 2, §3.2 groups G and I). ONE owner per knob (F9): every writer of these driver settings in
 * the image is a call into this file — config_onu's reload (all of them, in the fixed order of co_knobs_apply), its init
 * (the LOS pin, as before), and the boot — since TASKS #657 step B `config_onu boot` (boot/cb_steps.c), whose steps call these
 * functions at the places the replaced boot scripts called the verbs (the verbs stay for a person and the tools):
 *
 *   knob                         reader of                          boot step (the script it replaced)          verb
 *   GPIO 3, mod_optic RX_LOS     gpon.onu.disable_rx_los_status     H (lan_link_mode, S30)                      pins host
 *   the TX-disable pin           sfp_pins tx_disable                P (pin_cfg.sh, S27)                         pins tx
 *   GPIO 5, mod_onu's LOS pin    disable_rx_los_status + sfp_pins   I (config_onu init) and P (pin_cfg.sh)      pins los
 *   the stuck-in-O1 watchdog     gpon.onu.o1_watchdog               N (onu.sh, after gpei)                      knobs
 *   the LAN traffic watchdog     gpon.onu.lan_watchdog              N (onu.sh)                                  knobs
 *   the LAN exception policer    gpon.onu.lan_policer[_cir|_cbs]    N (onu.sh, after gpei)                      knobs
 *   discovery power stepping     gpon.onu.sn_power_cycling          N (onu.sh, after gpei; TASKS #605, new)     knobs
 *   the host path limit          gpon.onu.host_shaper[_rate|_burst] N (after gpei; W1154, new)                  knobs
 *   the whole-fibre sweep        gpon.onu.pon_load_sweep            N (after gpei; W1436, new)                  knobs
 *   the upstream start offset    gpon.onu.start_offset              N (after gpei; W1437 part SO, new)          knobs
 *   ignore PLOAM rx-loss         gpon.onu.ignore_rx_loss            N (onu.sh's `config_onu ignore`)            ignore
 *   the LCT unicast MAC filter   network.lct.* + the MAC resolver   C (lct.sh's own lan_port_mac_cfg_set)       — (F5: live here)
 *   the LCT VLAN                 network.lct.vlan / vlan_id         C (lct.sh, F6: new)                         lct_vlan
 *
 * Each function keeps the exact driver calls, sysfs writes, read-backs and log lines (tags included: "[onu]",
 * "[lan_link_mode]", "[pin_cfg]") of the shell function it replaced — port_scoping/scripts/vendor_init_equiv.py --native and
 * pin_chain_equiv.py compare them RUN, against the reference scripts, with the config_onu.vie build in the box.
 * The deliberate differences (each a DEVIATIONS §G row "one Save & Apply transaction"): the LOS pin is the C copy's
 * (stock2 config_onu's disable_rx_los_status: the driver's pin read back, the sysfs export released before the pin is
 * claimed again, a non-numeric or missing pin refused) — read BY NAME like pin_cfg.sh (F9: it read @pin[2] positionally);
 * the LCT MAC filter is re-programmed when it differs from the resolved MAC (F5); the LCT VLAN is applied at boot (F6). */
#ifndef CO_KNOBS_H
#define CO_KNOBS_H

#include "co_sys.h"
#include "base/base.h"

enum { CO_PINS_HOST = 1u, CO_PINS_TX = 2u, CO_PINS_LOS = 4u, CO_PINS_ALL = 7u };

/*@ rx_los, both halves, and the two sfp_pins lines, in the order TX -> LOS -> host — the boot's (S27 pin_cfg.sh: TX, then
 * LOS; S30 lan_link_mode: GPIO 3), and the order whose last word the replaced Save & Apply had: there config_onu's own LOS pass
 * ran first and lan_link_mode's GPIO 3 read the key after it. (Until W812 the LOS half's "resync" DELETED
 * disable_rx_los_status after a failed disable and GPIO 3 then followed the fibre too; since W812 a failure is logged and the
 * key kept, so GPIO 3 applies the user's setting whatever the LOS line did.) `what` is a CO_PINS_* mask. log_tag: the LOS lines' tag
 * ("[pin_cfg]" from the pin verbs and the reload, NULL = config_onu's own "[config_onu]" lines, as `init` / `disable` wrote
 * them). */
void co_pins(unsigned what, const char *log_tag);
/*@ `pins [host] [tx] [los]` (none = all three; rc 0) — the SANDBOX build's test entry point (W908: pin_cfg.sh / lan_link_mode,
 * its callers, are retired; the boot's steps P and H call co_pins) */
int co_pins_verb(int argc, char **argv);

void co_knob_ignore_rx_loss(void);     /* stock2 config_onu's `ignore` (text, uci delete), unchanged */
void co_knob_o1_watchdog(void);        /* onu.sh o1_watchdog */
void co_knob_lan_watchdog(void);       /* onu.sh lan_watchdog */
void co_knob_lan_policer(void);        /* onu.sh lan_policer */
void co_knob_sn_power_cycling(void);   /* mod_onu's sn_power_cycling (no shell predecessor) */ /*@ TASKS #605 (W872) */
void co_knob_host_shaper(void);        /* mod_onu's host_shaper, the host netdev's path limit (no shell predecessor) */ /*@ W1154 */
void co_knob_pon_load_sweep(void);     /* mod_onu's pon_load_sweep; never re-arms a sweep its safety check latched off */ /*@ W1436 */
void co_knob_start_offset(void);       /*@ W1437 SO: mod_onu's start_offset_mode from gpon.onu.start_offset (default: its .def) */
/*@ onu.sh start()'s three, in its order, then TASKS #605's, W1154's, W1436's and W1437's (the boot path's `config_onu knobs`,
 * after gpei) */
void co_knobs_onu_boot(void);
/* the LCT VLAN (network.lct.vlan / vlan_id) against the driver's own `lanplvcg 0`: written only when it differs */
void co_knob_lct_vlan(void);
/*@ F5 + W908 F-J: the LAN_PORT unicast MAC filter of the LCT port and the LCT netdev's MAC against the ONE usable MAC — ONE
 * implementation for boot step C and every Save & Apply (co_knobs.c). target: the netdev, the port (1-2 digits) and the MAC
 * (false: no usable port — at_boot logs lct.sh's line and the resolution's note); apply: `lanpmcg` read back, `lan_port_mac_cfg_set`
 * only when it differs, the netdev's MAC when it differs (false: a write failed, logged). co_knob_lct_mac = both, the Save &
 * Apply's (the write announced). */
/* the LCT interface's device as netifd uses it (netifd's answer; without one, netifd's rule over the configuration:
 * device, else ifname's first word); "" = none. at_boot: wait up to 10 s for netifd's object first */ /*@ W1036 (R2 #3) */
void co_lct_device(char *dev, size_t cap, bool at_boot);
struct co_lct_mac_target { char dev[64], port[64], raw[18]; u8 mac[6]; };
bool co_lct_mac_target(struct co_lct_mac_target *t, bool at_boot);
bool co_lct_mac_apply(const struct co_lct_mac_target *t, bool announce);
void co_knob_lct_mac(void);

/*@ the whole phase, in its fixed order (TASKS #621 Step 4): ignore_rx_loss -> O1 watchdog -> LAN watchdog -> LAN policer ->
 * discovery power stepping (TASKS #605) ->
 * pins (host, TX, LOS) -> LCT MAC filter -> LCT VLAN — the relative order the replaced paths had (config_onu's own
 * ignore_rx_loss first, then lan_link_mode's reload: the three onu.sh functions, GPIO 3, pin_cfg.sh), the two LCT steps
 * last. Every step reconciles: it reads the driver back, or re-applies a value that is a pure store (the shell's own
 * idempotent writes: gtc_watchdog_set, the module parameters, onutms), never a copy of the configuration. */
void co_knobs_apply(void);

/* the LCT netdev and its ONE usable MAC (`config_onu lct_mac`'s resolution, src/common/omng_mac_home.h omng_mac_pick): dev =
 * arg, else the LCT's device as netifd uses it (co_lct_device), else lct0; the note line is logged when a set candidate was
 * refused (log_note) */
void co_lct_mac_pick(const char *arg, char *dev, size_t devcap, u8 mac[6], bool log_note);
/* THE pick (omng_mac_home.h) for interface iface over config_onu's own configuration reader, with this boot's ethaddr (the
 * kernel command line); netdev NULL = the interface's netdev by netifd's rule over the configuration (dev, devcap: the netdev
 * used). The note line is logged when a set candidate was refused (log_note). N3: the LCT step and the host MAC's env writer. */
struct omng_mac_pick;
void co_mac_pick(const char *iface, unsigned offset, const char *netdev, char *dev, size_t devcap, struct omng_mac_pick *r,
		 bool log_note);
/* omng_cfg_get over co_uci_get (trimmed, as every reader of the MAC options read them) */
long co_cfg_get(void *u, const char *path, char *out, unsigned cap);

#endif
