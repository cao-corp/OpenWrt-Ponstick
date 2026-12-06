#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# diffrun.sh — the config_onu drop-in proof: every scenario runs twice in W467's sandbox (stock2's rootfs copy under
# qemu-mips, `unshare -r -n chroot`, file-backed synthetic env at /dev/mtd1, REAL stock2 uci + fw_printenv/fw_setenv
# behind logging wrappers, argv-recording stubs for onu/optic/sfp_i2c/gpio_setup.sh/reboot/...): once with stock2's
# /opt/lantiq/bin/config_onu, once with OUR build (the .sbx flavour: the FIO_ONU_CLI ioctl is recorded into the same
# stub log). compare.py diffs the artefacts by category; each scenario's EXPECTED set of differing categories is
# pre-registered below with the fix it comes from (IMPL_CONFIG_ONU.md §3). An optional 5th field is a CHECK on our
# result: bash, evaluated with D = our artefact dir (files.txt, gpio_unexport, …) and SRC; it must exit 0. It pins a
# property a category cannot express (W495: the F-04 stamp, the F3 backup bytes, the F-05 unexport bytes). PASS iff
# actual == expected everywhere and every check holds.
#
# usage: diffrun.sh <ours.sbx (abs)> <base workdir (abs, ends in /config_onu_sandbox)> <src/config_onu (abs)> <vectors>
# env:   CO_SBX_LANES parallel sandboxes (default: tools/test_slots.py's pool size; 4 inside a case that already holds a
#        slot, OMNG_TEST_NESTED=1); CO_SBX_ONLY="name ..." runs a subset; CO_SBX_VERBOSE=1 prints
#        every diff; CO_SBX_KEEP=1 keeps the lane rootfs copies (deleted at the end otherwise; cmp/ always stays).
# TASKS #512: each lane holds one slot of tools/test_slots.py's machine-wide pool while it runs (flock on
#        $OMNG_TEST_SLOTDIR/<i>, the same files the python drivers lock), and the lanes take the next scenario from a
#        shared counter (the longest scenarios no longer pile up on one lane). A scenario's stock and ours runs stay
#        back to back in one lane; the verdicts are computed afterwards in table order, as before.
# SAFETY (BRIEF_OMCI_UTILS.md, W467 incident): every rm is anchored to "${BASE:?}/lane<N>" under a path that must end
# in /config_onu_sandbox; W467's own scripts keep their ${W:?}/${R:?} guards; nothing opens a real device.
set -u
export PYTHONDONTWRITEBYTECODE=1
OURS=${1:?ours}; BASE=${2:?base}; SRC=${3:?src}; VEC=${4:?vectors}
case "$BASE" in /*/config_onu_sandbox) ;; *) echo "diffrun: refusing base '$BASE'"; exit 2 ;; esac
[ -f "$OURS" ] && [ -d "$SRC/sandbox" ] && [ -f "$VEC/goi/base.txt" ] || { echo "diffrun: missing input"; exit 2; }
W467=$(cd "$SRC/../../../port_scoping/omci_utils/sandbox_w467" && pwd) || exit 2
# ONE run per base dir: two runs on the same lanes cross-wire their results (measured 2026-09-25, W495: a concurrent
# `make test` turned 71 PASS into 68 FAIL with swapped artefacts). A second run WAITS (up to 30 min), then refuses.
mkdir -p "$(dirname "$BASE")" || exit 2
exec 9>"$BASE.lock"
if ! flock -n 9; then
	echo "diffrun: another run holds $BASE.lock; waiting (max 30 min)"
	flock -w 1800 9 || { echo "diffrun: BROKEN PROBE: $BASE is still in use by another run"; exit 2; }
fi
TOOLS=$(cd "$SRC/../../tools" && pwd) || exit 2
NESTED=${OMNG_TEST_NESTED:-0}
POOL=$(python3 "$TOOLS/test_slots.py") || exit 2           # the pool size (OMNG_TEST_SLOTS, else cores / RAM)
SLOTDIR=${OMNG_TEST_SLOTDIR:-$TOOLS/../build/scratch/.slots}
if [ -n "${CO_SBX_LANES:-}" ]; then LANES=$CO_SBX_LANES; elif [ "$NESTED" = 1 ]; then LANES=4; else LANES=$POOL; fi
[ "$LANES" -ge 1 ] 2>/dev/null || { echo "diffrun: bad lane count '$LANES'"; exit 2; }
C="${BASE:?}/cmp"

# ------------------------------------------------------------------------------------------------ scenarios
# name | argv | setup (host bash; helpers from ng_helpers.sh) | expected differing categories (with the FIX tag)
#      [| check on ours]
# Besides the F<n> fixes, the image's own rules differ from stock by design (TASKS #492 2a: the image is the only product):
#   D17   the identity rules (DECISIONS.md D17): stock2's default identity values are migrated to what omcid presents
#         (W908, #658 D2: no longer — the migration is gone: this sandbox's base file, stock2's old-format one, is APPLIED AS
#         IT IS: its HWTC / MA5671A-G1 are the configured identity, written where stock's mib_customized 0 writes nothing —
#         spawns:D17 in the init scenarios — and the file is not rewritten: no uci_gpon:D17 in the reload ones), the SN no
#         longer overwrites vendor_id / equipment_id, the EEPROM fields are written only when omcid would present something
#         else. Pinned end to end by test/ident_test.py.
#   I465  a Save & Apply (TASKS #465): a reload that changed the LOID refreshes the env copies (`sfp_i2c -g`) and
#         reports the omcid restart decision (test/ident_test.py).
#   W762  a reload that wrote the GPON serial / PLOAM password asks the driver for its serial (FIO_GTC_SERIAL_NUMBER_GET, recorded
#         as `onu [ioctl] [0x40080314] [8]`) to apply them live (TASKS #465 Phase 2); this sandbox has no driver model, so
#         nothing follows (test/ident_test.py `live_*` and test/cred_test.py `live_*` pin the rest).
#   L418  the LCT address follows LuCI into the env (TASKS #418, config_onu.c apply_lct_net): the address in LuCI's CIDR form
#         is written as ipaddr + netmask, a changed netmask is written, a removed gateway is removed from the env, and a value
#         lct.sh would refuse is never written (stock2 wrote the raw option, and never the netmask or a removal); the address
#         and the gateway go into ONE env write (env_writes: stock2 wrote each with its own fw_setenv).
#   (P5, stock2's omcid program patch on a reload with gpon.onu.mod_omcid 1: gone with the switch — W1189 §2 G4, the migration
#         table deletes it from a kept configuration, so this firmware never reads a configuration that holds it)
#   W1178 the board fact (src/common/omng_board.h): the G-010S-A is named by its U-Boot release, never a bare "2015.04"
#         (disable_bare2015, switchasc_off_bare2015: stock2 took any 2015.04 as Nokia); the LOS half runs on every board
#         (disable_nokia: stock2 skipped it there; Nokia's and stock2's pin_cfg.sh did not); `pins` (our sandbox verb, stock2
#         has none) pins the A's pad state, TX_FAULT 2 and module-present, the console-on line, and the MA5671A's unchanged
#         stream (the CHECKs).
#   UART  (W1410 UART; DEVIATIONS §G "serial console switch") ONE console rule per board, its U-Boot's (omng_board_console_on):
#         the G-010S-A's runs the console while asc0's bit 0 is clear, an UNSET asc0 included — stock2 read only "0" as on, so
#         its page showed off and its switch could not turn that console off (initasc_unset_g010sa: the option set;
#         switchasc_unset_g010sa: asc0 3 written). A Save & Apply switches only when the owner changed gpon.onu.asc (the intent
#         record): a stale "on" beside a hand-made asc0 3 is left at an unrelated Save (reload_asc_stale_g010sa), a real change
#         is written (reload_asc_off_g010sa). The MA5671A's rows are unchanged (on only for "0").
#   SBX   (W908) the stock verbs ignore / disable / switchasc / initasc / rebootcause / rebootnum / reboot and lct_mac / lct_gw
#         are no longer in the shipped program (init, reload and the boot run them in process): THIS sandbox build keeps them
#         as test entry points (config_onu.c co_sbx_verb), so each scenario below still compares one function with stock's verb
#   A559  the identity anchor (TASKS #559, config_onu.c id_anchor / id_sync_ver_env): a reload that CHANGES ont_version /
#         omcid_version mirrors the new value into the U-Boot env (nOntVersion / nOmcidVersion) in ONE write, so the
#         value survives a fresh flash (stock has no such env var and never writes it). Pinned by test/cred_test.py
#         (ver_anchor_write) and test/ident_test.py (anchor_* cases).
#   G550  the falcon GPIO banks at dynamic bases (TASKS #550, kernel patch 916): ours names the LOS line by its gpiolib number in
#         /sys/class/gpio (omng_gpio.h); stock2's uses the SoC number. On kernel 6.12's debugfs (gpiolib numbers) stock2's count
#         found no line there and "disabled" a status that was already off; on 6.18's (r645 onward: numbered per chip) bank 0's
#         per-chip number IS the SoC pin, so no scenario differs by G550 any more (disable_lo_dyn: identical) — see W812 —
#         except in the vlandebug lines, which print the unexport's number (debug_unexport_fails: `echo 517`, stock2 `echo 5`).
#   W812  the LOS line's state from SYSFS (co_knobs.c gpio_driven_low; DEVIATIONS §G "LOS pin state from sysfs"): exported,
#         direction out, physically low — where stock2 counted debugfs lines holding "gpio-<pin> " and "lo". A failed disable
#         logs the line's state and KEEPS disable_rx_los_status (stock2 deleted it: disable_on); another bank's line 5 reading
#         lo no longer counts (disable_dyn_bank1), nor does mod_onu's own claim labelled "los" (follow_los_label).
#   B493  a big /etc/config/gpon (TASKS #493, W722): with a 71 KB file the identity migration's commit (gone with W908) used
#         to fail SILENTLY (the commit arena held ~4x the largest value: co_sys.c). The UCI buffers grow now, so the big file
#         is READ: init_biggpon differs from stock exactly as init_default does (D17), and its CHECK pins the configured
#         identity applied from it (`sfp_i2c -i7 HWTC`). A commit or read that still fails refuses the identity (logged,
#         rc 1): test/ident_test.py big_read_applies / anchor_commit_fails / unreadable_gpon.
#   D39   the Optical Calibration page's import is an ordinary Save & Apply (DECISIONS D39, W816): `reload` writes a committed
#         import (gpon.goi.overwrite '1' + goivalue) to the env through cmd_update_goi — what stock2's `update` does only at the
#         init script's stop (and what the page's own pre-save dialog did at once until D39): env_vars/env_writes/files (the
#         backup) and the two options deleted (uci_gpon) after a write that read back identical; a refused value is logged and
#         kept (reload_goi_bad); overwrite '0' writes nothing (reload_goi_off).
#   T621  ONE Save & Apply transaction (TASKS #621 Step 4, W798; DEVIATIONS §G "ONE Save & Apply transaction"): `reload` no
#         longer diffs against /tmp/config.orig — it RECONCILES every step with its target and runs the driver-knob phase
#         (co_knobs.c: ignore_rx_loss, the O1 / LAN watchdogs, the policer, the pins, the LCT MAC filter, the LCT VLAN —
#         stock2 ran ignore_rx_loss / rx_los / the LCT VLAN only on a change and the rest lived in other scripts), then probes
#         the driver for the live credentials on every Save (spawns: the knob verbs and `onu [ioctl] [0x40080314] [8]`;
#         syslog: their lines). What has no target — a credential clear, Reboot Once, the version anchors, the LCT address /
#         host MAC — follows a user change recorded in the intent record: `orig` writes the record the last init / reload would
#         have left (ng_helpers.sh intent_anchors), so a reload with no record (reload_noorig) writes none of them.
#   L861  THE LCT GATEWAY RULE (W861, co_pure.h co_lct_gw; DEVIATIONS §G "LCT gateway"): a gateway goes into the env only when it
#         is a usable host of the LCT subnet; a configured one that is not (another subnet, its network or broadcast address,
#         the unit itself) REMOVES the env's, and a changed address that leaves the env's gateway outside its subnet removes
#         that one (stock2 wrote any dotted quad). `factoryreset` writes the reset defaults (src/common/omng_lct.h, the user's
#         Q2): 192.168.1.1 and NO gateway — stock2 wrote 192.168.1.10 and Huawei's 192.168.2.0.
#   W855  (debug_reload_novlan) with gpon.onu.vlandebug=1 an option that is not set, an unset U-Boot variable and a delete of
#         an absent option are normal answers, not "[config_onu fail]" warnings (stock2 logged every one; r659 showed
#         `cmd='/sbin/uci -q get network.lct.vlan_id'` on every Save & Apply); a read that FAILED still logs. Nor is the LOS
#         line's unexport answered EINVAL — not exported, nothing to release (co_unexport_done; Wacke's r660, 2026-10-23); a real
#         failure still logs (debug_unexport_fails, which also reads the pins by name — F9).
#   W855  the command line (W855): no command is the usage on stderr and rc 2 (stock2: rc 1, silent); an unknown command
#         names itself, prints the usage on stderr and exits 2 (stock2: rc 0, silent — a typo read as success).
#   W922  one store per identity value (TASKS #657 D2 step 2; DEVIATIONS §G "one store per identity value"; config_onu.c
#         anchors_persist): config_onu itself writes the credentials' env anchors (nSerial, nPassword, omci_loid, omci_lpwd)
#         from /etc/config/gpon, in ONE write of what differs, at `init` and `reload` (stock2 left them to `sfp_i2c -g`'s
#         mirror of the EEPROM image — a stub here, so stock2's side never writes them): env_vars / env_writes, with a CHECK
#         pinning the anchors; a reload no longer spawns `sfp_i2c -g`; `factoryreset` reads the factory serial with
#         `sfp_i2c -g` (spawns) and writes the anchors as -g's mirror of the cleared image left them (nPassword ten 0x00, the
#         LOID pair deleted; nSerial the printed serial — this stub prints none).
#   W1036 R2 #4 / #5 and R5 #1 (DEVIATIONS §G "LCT address in the env", "one store per identity value"): `reload` keeps the
#         env's LCT address EQUAL to network.lct whatever changed (stock2 wrote it only on a change of the option: reload_lct_sync
#         starts from stock's .10 / 192.168.2.0 with no change — ours writes .254 / .1, stock2 nothing; no network.lct.ipaddr =
#         the env untouched, reload_lct_noaddr); `factoryreset` also resets the CANONICAL stores — the identity options of
#         /etc/config/gpon deleted and network.lct's address set to the reset defaults (uci_gpon, uci_network) — and deletes
#         nPassword (the one form of "no PLOAM password") and the version anchors nOntVersion / nOmcidVersion (env_vars). The
#         lanes' env holds the lane's network.lct address (.254 / gateway .1, stock2's file): the steady state.
#   W1036 R2 #3: the LCT port is the device NETIFD uses (co_knobs.c co_lct_device: `ubus call network.interface.lct status`,
#         else netifd's rule over the configuration — device, else ifname): one more spawn (ubus) wherever the LCT MAC is
#         resolved; lct_mac_netifd's ubus answer names lct3 (its device section's MAC printed); stock2's own network file
#         names lct by `ifname` only, and reload_lct_ifname pins that its LAN_PORT filter is now set (until W1036: "not set").
#   W950  the single-slot layout (W950, TASKS #671; DEVIATIONS §G "The flash layout is the user's to change"): a /proc/mtd naming
#         no image* partition is that layout (both slot definitions name the one "linux"), and `switch` says so in syslog —
#         "this module has one flash slot …; nothing changed" — where stock2's `grep image | cut -c 31` found nothing and was
#         silent; neither writes the env (switch_none: env_writes identical, the CHECK pins the line).
SCEN=(
"noargs||:|rc:W855 out:W855|grep -qx 2 \"\$D/rc.txt\" && grep -q '^usage: config_onu' \"\$D/stderr.txt\" && ! [ -s \"\$D/stdout.txt\" ]"
"unknown_restore|restore|:|rc:W855 out:W855|grep -qx 2 \"\$D/rc.txt\" && grep -q \"unknown command 'restore'\" \"\$D/stderr.txt\" && ! [ -s \"\$D/stdout.txt\" ]"
"unknown_setlct|set_lct_vlan|:|rc:W855 out:W855|grep -qx 2 \"\$D/rc.txt\" && grep -q \"unknown command 'set_lct_vlan'\" \"\$D/stderr.txt\""
"init_default|init|:|syslog:D17 uci_gpon:D17 spawns:D17"
"init_prov|init|uset gpon.onu.nSerial=48575443ABCDEF01 gpon.onu.omci_loid=myloid gpon.onu.omci_lpwd=mylpwd gpon.onu.ploam_password=1234567890 gpon.onu.mib_customized=1; envset asc0=0|uci_gpon:F2,D17 syslog:D17,W922 spawns:D17 env_vars:W922 env_writes:W922|env_is nSerial HWTCABCDEF01 && env_is nPassword '0x31 0x32 0x33 0x34 0x35 0x36 0x37 0x38 0x39 0x30' && env_is omci_loid myloid && env_is omci_lpwd mylpwd"
"init_mibempty|init|udel gpon.onu.mib_customized|uci_gpon:F2,D17 syslog:D17 spawns:D17"
"init_cause0|init|envset rebootcause=0|env_writes:F5 syslog:D17 uci_gpon:D17 spawns:D17"
"load_tokens|load|:|uci_gpon:F6"
"load_pairs|load|envset nPassword=31323334353637383930|uci_gpon:D17"
"load_space|load|envset 'omci_loid=my loid'|uci_gpon:F1"
"load_quote|load|envset \"omci_loid=it's; \\\$(x)\"|out:F1 uci_gpon:F1"
"factoryreset|factoryreset|uset gpon.onu.nSerial=48575443ABCDEF01 gpon.onu.ploam_password=1234567890 gpon.onu.omci_loid=myloid gpon.onu.omcid_version=V5R1 gpon.onu.persona=fgw6; envset nPassword=31323334353637383930 nOntVersion=X1 nOmcidVersion=V5R1|env_vars:F13+L861+W922+W1036 env_writes:F4 syslog:F13 spawns:W922 uci_gpon:W1036 uci_network:W1036|env_is ipaddr 192.168.1.1 && env_is netmask 255.255.255.0 && env_is gatewayip - && env_is nPassword - && env_is omci_loid - && env_is omci_lpwd - && env_is nOntVersion - && env_is nOmcidVersion - && fr_uci_clean"
"factoryreset_noeth|factoryreset|envset ethaddr=|env_vars:L861+W922 env_writes:F4 spawns:W922 uci_gpon:W1036 uci_network:W1036|env_is ipaddr 192.168.1.1 && env_is gatewayip - && env_is ethaddr ac:9a:96:00:00:00 && fr_uci_clean"
"factoryreset_badeth|factoryreset|envset ethaddr=not-a-mac|env_vars:L861+W922 env_writes:F4 spawns:W922 uci_gpon:W1036 uci_network:W1036|env_is ipaddr 192.168.1.1 && env_is gatewayip - && fr_uci_clean"
"switch|switch|:|env_order:F4 env_writes:F4"
"switchasc_on|switchasc|uset gpon.onu.asc=1|"
"switchasc_off|switchasc|envset asc0=0|"
"initasc_on|initasc|envset asc0=0|"
"initasc_off|initasc|uset gpon.onu.asc=1|"
"ignore1|ignore|uset gpon.onu.ignore_rx_loss=1|"
"ignore0|ignore|:|"
"disable_on|disable|uset gpon.onu.disable_rx_los_status=1|syslog:W812 uci_gpon:W812|grep -qx \"[[:space:]]*option disable_rx_los_status '1'\" \"\$D/gpon\""
"disable_off|disable|canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'|out:SBX"
"disable_nokia|disable|envset 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'; uset gpon.onu.disable_rx_los_status=1|spawns:W1178 syslog:W1178|grep -qF 'Disabling rx_los status' \"\$D/syslog.log\""
"disable_bare2015|disable|envset 'ver=U-Boot 2015.04'; uset gpon.onu.disable_rx_los_status=1|spawns:W1178 syslog:W1178|grep -qF 'Disabling rx_los status' \"\$D/syslog.log\""
"switchasc_off_g010sa|switchasc|envset asc0=0 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'|"
"switchasc_off_bare2015|switchasc|envset asc0=0 'ver=U-Boot 2015.04'|env_vars:W1178"
"pins_g010sa_off|pins|envset asc0=3 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'|spawns:W1178 syslog:W1178|grep -qF 'onu [onu_asc0_pin_cfg_set] [4]' \"\$D/stub.log\" && grep -qF 'optic [optic_pin_cfg_set] [255] [2]' \"\$D/stub.log\" && grep -qF 'gpio_setup.sh [32] [low]' \"\$D/stub.log\" && [ \"\$(grep -n -e onu_asc0_pin_cfg_set -e optic_pin_cfg_set -e 'gpio_setup.sh .32' \"\$D/stub.log\" | cut -d: -f1 | tr '\\n' ' ')\" = \"\$(grep -n -e onu_asc0_pin_cfg_set -e optic_pin_cfg_set -e 'gpio_setup.sh .32' \"\$D/stub.log\" | cut -d: -f1 | sort -n | tr '\\n' ' ')\" ]"
"pins_g010sa_console|pins|envset asc0=0 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'|spawns:W1178 syslog:W1178|grep -qF 'onu [onu_asc0_pin_cfg_set] [1]' \"\$D/stub.log\" && grep -qF 'optic [optic_pin_cfg_set] [255] [2]' \"\$D/stub.log\" && ! grep -qF 'gpio_setup.sh [32]' \"\$D/stub.log\" && grep -qF 'The serial console is on' \"\$D/syslog.log\""
"switchasc_unset_g010sa|switchasc|envset asc0= 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'|env_vars:UART env_writes:UART syslog:UART|env_is asc0 3"
"initasc_unset_g010sa|initasc|envset asc0= 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'|uci_gpon:UART syslog:UART|grep -qF \"option asc '1'\" \"\$D/gpon\""
"reload_asc_stale_g010sa|reload|uset gpon.onu.asc=1; envset asc0=3 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'; orig; uset network.lct.vlan=1 network.lct.vlan_id=100|syslog:D17,T621 spawns:T621,W1178|env_is asc0 3"
"reload_asc_off_g010sa|reload|uset gpon.onu.asc=1; envset asc0=0 'ver=U-Boot 2015.04-lantiq-gpon-1.3.6.1 (Feb 07 2018 - 17:12:06)'; orig; udel gpon.onu.asc|syslog:D17,T621 spawns:T621,W1178|env_is asc0 3"
"pins_ma5671a|pins|envset asc0=1 'ver=U-Boot 2011.12-lantiq-gpon-1.2.24 (Nov 03 2014 - 22:46:28)'|spawns:W1178 syslog:W1178|! grep -qF onu_asc0_pin_cfg_set \"\$D/stub.log\" && grep -qF 'optic [optic_pin_cfg_set] [255] [255]' \"\$D/stub.log\" && ! grep -qF 'gpio_setup.sh [32]' \"\$D/stub.log\" && ! grep -qF 'serial console' \"\$D/syslog.log\""
"reboot|reboot|uset gpon.onu.rebootdirect=1 gpon.onu.rebootwait=5|spawns:F15|reboot_seq_ok"
"init_k15_cause|init|envset rebootcause=2; echo 0 > \$R/tmp/rebootcause|env_vars:F16 env_writes:F16 tmp:F16 syslog:D17 uci_gpon:D17 spawns:D17|file_is \"\$D/tmp/rebootcause\" '0\\n'"
"reboot_inject|reboot|uset gpon.onu.rebootdirect=1 'gpon.onu.rebootwait=5; touch /cfg/PWNED'|spawns:F1 files:F1 syslog:F1"
"rebootcause|rebootcause|:|"
"rebootnum|rebootnum|envset reboottry= |"
"reload_nochange|reload|orig|syslog:D17,T621 spawns:T621"
"reload_ip|reload|orig; uset network.lct.ipaddr=192.168.1.77 gpon.onu.omci_loid=newloid|env_vars:W922 env_writes:W922 syslog:D17+I465,T621,W922 spawns:I465,T621,W922|env_is ipaddr 192.168.1.77 && env_is gatewayip 192.168.1.1 && env_is omci_loid newloid"
"reload_gw_inject|reload|orig; uset \"network.lct.gateway=1';touch /cfg/PW_gw;'\"|env_vars:F1+L418 env_writes:L418 files:F1 syslog:D17,T621 spawns:T621|env_is gatewayip 192.168.1.1"
"reload_gw|reload|orig; uset network.lct.gateway=192.168.1.253|syslog:D17,T621 spawns:T621|env_is gatewayip 192.168.1.253"
"reload_gw_self|reload|orig; uset network.lct.gateway=192.168.1.254|env_vars:L861 syslog:L861,D17,T621 spawns:T621|env_is gatewayip -"
"reload_ip_cidr|reload|orig; uset network.lct.ipaddr=192.168.1.77/16|env_vars:L418 syslog:L418,D17,T621 spawns:T621|env_is ipaddr 192.168.1.77 && env_is netmask 255.255.0.0"
"reload_netmask|reload|orig; uset network.lct.netmask=255.255.0.0|env_vars:L418 env_writes:L418 syslog:L418,D17,T621 spawns:T621|env_is netmask 255.255.0.0"
"reload_ip_bad|reload|orig; uset network.lct.ipaddr=192.168.1.300|env_vars:L418 env_writes:L418 syslog:L418,D17,T621 spawns:T621|env_is ipaddr 192.168.1.254"
"reload_gw_removed|reload|uset network.lct.gateway=192.168.1.254; orig; udel network.lct.gateway|env_vars:L418 env_writes:L418 syslog:L418,D17,T621 spawns:T621|env_is gatewayip -"
"reload_gw_outside|reload|orig; uset network.lct.gateway=192.168.2.0|env_vars:L861 syslog:L861,D17,T621 spawns:T621|env_is gatewayip -"
"reload_gw_network|reload|orig; uset network.lct.gateway=192.168.1.0|env_vars:L861 syslog:L861,D17,T621 spawns:T621|env_is gatewayip -"
"reload_gw_usable|reload|orig; uset network.lct.gateway=192.168.1.2|syslog:D17,T621 spawns:T621|env_is gatewayip 192.168.1.2"
"reload_addr_gw_outside|reload|orig; uset network.lct.ipaddr=10.0.0.5 network.lct.netmask=255.0.0.0|env_vars:L418+L861 syslog:L418,L861,D17,T621 spawns:T621|env_is ipaddr 10.0.0.5 && env_is netmask 255.0.0.0 && env_is gatewayip -"
"reload_mac|reload|orig; uset network.host.macaddr=02:11:22:aa:bb:cc|syslog:D17,T621 spawns:T621"
"reload_mac_zero|reload|orig; uset network.host.macaddr=00:00:00:00:00:00|env_vars:F17 env_writes:F17 syslog:F17,D17,T621 spawns:T621|env_is ethaddr e8:68:19:00:00:01"
"reload_mac_mcast|reload|orig; uset network.host.macaddr=11:22:33:44:55:66|env_vars:F17 env_writes:F17 syslog:F17,D17,T621 spawns:T621|env_is ethaddr e8:68:19:00:00:01"
"reload_mac_bcast|reload|orig; uset network.host.macaddr=ff:ff:ff:ff:ff:ff|env_vars:F17 env_writes:F17 syslog:F17,D17,T621 spawns:T621|env_is ethaddr e8:68:19:00:00:01"
"reload_mac_dash|reload|orig; uset network.host.macaddr=02-11-22-aa-bb-cc|env_vars:F17 env_writes:F17 syslog:F17,D17,T621 spawns:T621|env_is ethaddr e8:68:19:00:00:01"
"lct_mac_device|lct_mac|udevice lct0 02:aa:bb:cc:dd:01; cmdline 'root=x ethaddr=02:11:22:33:44:55 machtype=SFP'|out:F17 spawns:W1036|file_is \"\$D/stdout.txt\" '02:aa:bb:cc:dd:01\\n'"
"lct_mac_iface|lct_mac|cmdline 'ethaddr=02:11:22:33:44:55'|out:F17 spawns:W1036|file_is \"\$D/stdout.txt\" 'ac:9a:96:00:04:00\\n'"
"lct_mac_bad|lct_mac|udevice lct0 00:00:00:00:00:00; uset network.lct.macaddr=ff:ff:ff:ff:ff:ff; cmdline 'root=x ethaddr=02:11:22:33:44:55 machtype=SFP'|out:F17 syslog:F17 spawns:W1036|file_is \"\$D/stdout.txt\" '02:11:22:33:46:55\\n'"
"lct_mac_none|lct_mac|udel network.lct.macaddr|out:F17 spawns:W1036|file_is \"\$D/stdout.txt\" 'ac:9a:96:00:02:00\\n'"
"lct_mac_netifd|lct_mac|udevice lct3 02:aa:bb:cc:dd:03; canned ubus.-t.out '{\\n\\t\"up\": true,\\n\\t\"l3_device\": \"lct3\",\\n\\t\"device\": \"lct3\"\\n}\\n'|out:F17 spawns:W1036|file_is \"\$D/stdout.txt\" '02:aa:bb:cc:dd:03\\n'"
"lct_gw_stock|lct_gw 192.168.1.10 255.255.255.0 192.168.2.0|:|rc:L861 syslog:L861|grep -qx 1 \"\$D/rc.txt\" && ! [ -s \"\$D/stdout.txt\" ]"
"lct_gw_usable|lct_gw 192.168.1.10 255.255.255.0 192.168.001.2|:|out:L861|grep -qx 0 \"\$D/rc.txt\" && file_is \"\$D/stdout.txt\" '192.168.1.2\\n'"
"reload_vlan|reload|orig; uset network.lct.vlan=1 network.lct.vlan_id=100|syslog:D17,T621 spawns:T621"
"reload_sn|reload|orig; uset gpon.onu.nSerial=HWTC87654321|uci_gpon:F2,D17 spawns:D17,W762,T621 syslog:D17,T621,W922 env_vars:W922 env_writes:W922|env_is nSerial HWTC87654321"
"reload_ploam_same|reload|orig; uset gpon.onu.ploam_password=ABCDEFGHIJ|spawns:F6,T621 syslog:D17,T621"
"reload_ploam_new|reload|orig; uset gpon.onu.ploam_password=NEWPASS123|syslog:D17,T621,W922 spawns:W762,T621 env_vars:W922 env_writes:W922|env_is nPassword '0x4e 0x45 0x57 0x50 0x41 0x53 0x53 0x31 0x32 0x33'"
"reload_asc|reload|orig; uset gpon.onu.asc=1|syslog:D17,T621 spawns:T621"
"update_ok|update|stamp; goival $VEC/goi/recal.txt|files:F8 syslog:F8"
"update_same|update|stamp; goival $VEC/goi/base.txt|env_order:F8 env_writes:F8 syslog:F8"
"update_short|update|stamp; goival $VEC/goi/short_marked.txt|env_vars:F8 env_writes:F8 uci_gpon:F8 files:F8 syslog:F8"
"update_trunc|update|stamp; goival $VEC/goi/trunc.txt|env_vars:F8 env_writes:F8 uci_gpon:F8 files:F8 syslog:F8"
"update_cut|update|stamp; goival $VEC/goi/short.txt|syslog:F8"
"update_novalue|update|stamp; uset gpon.goi.overwrite=1|syslog:F8"
"update_missingkey|update|stamp; goival $VEC/goi/dropopt.txt|env_vars:F8 env_writes:F8 uci_gpon:F8 files:F8 syslog:F8"
"update_bad|update|stamp; goival $VEC/goi/nosuffix.txt|syslog:F8"
"update_import|update|stamp; envset goi_config=; goival $VEC/goi/base.txt|syslog:F8"
"init_ascii_sn|init|uset gpon.onu.nSerial=ZYXW00000001|syslog:D17,W922 spawns:D17 env_vars:W922 env_writes:W922|env_is nSerial ZYXW00000001"
"init_nocause|init|envset rebootcause=|syslog:D17 uci_gpon:D17 spawns:D17"
"load_nosn|load|envset nSerial= omci_lpwd=|uci_gpon:F6"
"switch_none|switch|procmtd 'dev:    size   erasesize  name\\nmtd2: 00740000 00010000 \"linux\"\\n'|syslog:W950|grep -q 'switch: this module has one flash slot (the single-slot layout); nothing changed\\.' \"\$D/syslog.log\""
"switch_1|switch|procmtd 'mtd2: 00740000 00010000 \"linux\"\\nmtd5: 00800000 00010000 \"image1\"\\n'|env_order:F4 env_writes:F4"
"disable_already|disable|uset gpon.onu.disable_rx_los_status=1; canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'; gpio ' gpio-5   (RX_LOS    ) out lo\\n'; losline 5 out 0|"
"disable_lo_ok|disable|uset gpon.onu.disable_rx_los_status=1; gpio ' gpio-5   (RX_LOS    ) out lo\\n'; losline 5 out 0|"
"reload_vlan_same|reload|orig; uset network.lct.vlan=1 network.lct.vlan_id=100; canned onu.lanplvcg.out 'errorcode=0 pport=0 enable=1 vlan=100 \\n'|syslog:D17,T621 spawns:T621"
"reload_vlan_err|reload|orig; uset network.lct.vlan=1 network.lct.vlan_id=100; canned onu.lanplvcg.out 'errorcode=-1 \\n'; canned onu.lanplvcg.rc 1|syslog:D17,T621 spawns:T621"
"reload_vlan_off|reload|uset network.lct.vlan=1; orig; udel network.lct.vlan; canned onu.lanplvcg.out 'errorcode=0 pport=0 enable=1 vlan=7 \\n'|syslog:D17,T621 spawns:T621"
"reload_loid_clear|reload|uset gpon.onu.omci_loid=x; orig; udel gpon.onu.omci_loid|spawns:I465,T621,W922 syslog:D17+I465,T621,W922 env_vars:W922 env_writes:W922|env_is omci_loid -"
"reload_omcid_version|reload|orig; uset gpon.onu.omcid_version=V2|syslog:D17,T621 env_vars:A559 env_writes:A559 spawns:T621"
"reload_reboot_inject|reload|orig; uset gpon.onu.rebootdirect=1 'gpon.onu.rebootwait=5; touch /cfg/PWNED'|spawns:F1,T621 files:F1 syslog:F1,D17,T621"
"reload_noorig|reload|:|env_vars:L418 env_writes:L418 syslog:D17,T621 spawns:T621|env_is ipaddr 192.168.1.254 && env_is gatewayip 192.168.1.1"
"reload_lct_ifname|reload|orig|syslog:D17,T621 spawns:T621|grep -q '^[0-9]* onu \\[lan_port_mac_cfg_set\\] \\[0\\] \\[0xac\\] \\[0x9a\\] \\[0x96\\] \\[0x00\\] \\[0x04\\] \\[0x00\\]' \"\$D/stub.log\""
"reload_lct_sync|reload|orig; envset ipaddr=192.168.1.10 gatewayip=192.168.2.0|env_vars:W1036 env_writes:W1036 syslog:W1036,D17,T621 spawns:T621|env_is ipaddr 192.168.1.254 && env_is netmask 255.255.255.0 && env_is gatewayip 192.168.1.1"
"reload_lct_noaddr|reload|udel network.lct.ipaddr; orig; envset ipaddr=192.168.1.10|syslog:D17,T621 spawns:T621|env_is ipaddr 192.168.1.10 && env_is gatewayip 192.168.1.1"
"update_huge|update|stamp; uset gpon.goi.overwrite=1 \"gpon.goi.goivalue=\$(bigval 20000)\"|syslog:F8"
"init_biggpon|init|uset \"gpon.goi.goivalue=\$(bigval 70000)\"|syslog:D17,B493 uci_gpon:D17,B493 spawns:D17,B493|grep -q 'sfp_i2c \\[-i7\\] \\[-s\\] \\[HWTC\\]' \"\$D/stub.log\""
"debug_init_prov|init|uset gpon.onu.vlandebug=1 gpon.onu.nSerial=48575443ABCDEF01 gpon.onu.omci_loid=myloid gpon.onu.omci_lpwd=mylpwd gpon.onu.ploam_password=1234567890 gpon.onu.mib_customized=1; envset asc0=0|uci_gpon:F2,D17 syslog:D17,W922 spawns:D17 env_vars:W922 env_writes:W922|env_is nSerial HWTCABCDEF01 && env_is omci_loid myloid"
"debug_reload_vlan|reload|orig; uset gpon.onu.vlandebug=1 network.lct.vlan=1 network.lct.vlan_id=100|syslog:D17,T621 spawns:T621"
"debug_reload_novlan|reload|orig; uset gpon.onu.vlandebug=1|syslog:D17,T621,W855 spawns:T621|grep -q 'config_onu' \"\$D/syslog.log\" && ! grep -qF \"cmd='/sbin/uci -q get network.lct.vlan_id\" \"\$D/syslog.log\""
# W495 regressions (each CHECK failed on the pre-fix binary: W489's / W487's reproducers)
"update_overflow|update|envset free=40; stamp; goival $VEC/goi/big_ok.txt|env_vars:F3 env_writes:F3 files:F8 syslog:F8 uci_gpon:F8|grep -q '^optic/.goi_recovered ' \"\$D/files.txt\""
"update_bigcur|update|envset \"goi_config=\$(bigcur 19998)\"; stamp; goival $VEC/goi/recal.txt|files:F8 syslog:F8|has_md5 optic/goi_config.env.prev \"\$(bigcur_md5 19998)\" && has_md5 optic/goi_config.env.orig \"\$(bigcur_md5 19998)\""
"reload_goi|reload|orig; stamp; goival $VEC/goi/recal.txt|env_vars:D39 env_writes:D39 files:D39 syslog:D17,T621,D39 uci_gpon:D17,D39 spawns:T621|env_is goi_config \"\$(cat \"\$VEC/goi/recal.txt\")\" && ! grep -q -e goivalue -e overwrite \"\$D/gpon\" && grep -q 'goi_config written to the U-Boot environment' \"\$D/syslog.log\""
"reload_goi_off|reload|orig; stamp; goival $VEC/goi/recal.txt; uset gpon.goi.overwrite=0|syslog:D17,T621 spawns:T621|env_is goi_config \"\$(cat \"\$VEC/goi/base.txt\")\" && grep -q goivalue \"\$D/gpon\" && ! grep -q goi_config \"\$D/syslog.log\""
"reload_goi_bad|reload|orig; stamp; goival $VEC/goi/nosuffix.txt|syslog:D17,T621,D39 spawns:T621|env_is goi_config \"\$(cat \"\$VEC/goi/base.txt\")\" && grep -q goivalue \"\$D/gpon\" && grep -q 'goi_config not updated: ' \"\$D/syslog.log\""
"disable_longpin|disable|uset 'sfp_pins.@pin[2].pin=1234567890123456789012345678901234567890'; canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'; mkdir -p \$R/sys/class/gpio; : > \$R/sys/class/gpio/unexport|spawns:F1 syslog:F1|[ -f \"\$D/gpio_unexport\" ] && [ ! -s \"\$D/gpio_unexport\" ]"
"disable_pin_ctl|disable|canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'; mkdir -p \$R/sys/class/gpio; : > \$R/sys/class/gpio/unexport||file_is \"\$D/gpio_unexport\" '5\\n'"
# TASKS #550 (G550): the falcon banks at DYNAMIC bases (gpiodyn): ours unexports / counts the line by its gpiolib number (517 = SoC
# pin 5 in bank 0 at base 512); stock2's config_onu still uses the SoC number, which no line answers to there
"disable_pin_dyn|disable|canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'; gpiodyn; : > \$R/sys/class/gpio/unexport||file_is \"\$D/gpio_unexport\" '517\\n'"
# 2026-10-23 (Wacke's r660 logs): with vlandebug=1 the enable path's unexport of a line nobody exported (the kernel: EINVAL, measured
# on the spare) is no "[config_onu fail]" warning any more (co_unexport_done, co_test test_unexport — this chroot has no gpiolib to
# answer EINVAL); a real failure still logs: the unexport path a directory, the open fails, stock2 and ours both log it
"debug_unexport_fails|disable|uset gpon.onu.vlandebug=1; canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'; gpiodyn; mkdir -p \$R/sys/class/gpio/unexport|out:SBX syslog:F9,W855,G550|grep -qF \"fail] ret=1 cmd='echo 517 > /sys/class/gpio/unexport\" \"\$D/syslog.log\""
# W812: kernel 6.18's debugfs (r645 onward) numbers each line WITHIN its chip — the layout and labels measured on the spare's
# r658 (bank 1, the I2C pair, holds a line 5 too). Ours reads the LOS line's state from sysfs (losline: the line exported low at
# its gpiolib number 517); stock2's untranslated count meets bank 0's per-chip "gpio-5 " — the SoC pin — so both see the
# released, low line and do nothing ...
"disable_lo_dyn|disable|uset gpon.onu.disable_rx_los_status=1; canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'; gpiodyn; gpio 'gpiochip0: 15 GPIOs, parent: platform/1d810000.gpio, gpio0:\\n gpio-5   (                    \\0174sysfs               ) out lo \\n\\ngpiochip2: 14 GPIOs, parent: platform/1e800100.gpio, gpio1:\\n gpio-5   (                    \\0174sda                 ) out hi \\n'; losline 517 out 0||! grep -q gpio_setup \"\$D/stub.log\""
# ... until bank 1's line 5 reads low too (the I2C data line): stock2 counts 2, "fails" the disable and deletes the key; ours,
# on sysfs, sees one line, low (W812)
"disable_dyn_bank1|disable|uset gpon.onu.disable_rx_los_status=1; canned onu.onu_los_pin_cfg_get.out 'errorcode=0 pin=-1 \\n'; gpiodyn; gpio 'gpiochip0: 15 GPIOs, parent: platform/1d810000.gpio, gpio0:\\n gpio-5   (                    \\0174sysfs               ) out lo \\n\\ngpiochip2: 14 GPIOs, parent: platform/1e800100.gpio, gpio1:\\n gpio-5   (                    \\0174sda                 ) out lo \\n'; losline 517 out 0|spawns:W812 syslog:W812 uci_gpon:W812|! grep -q gpio_setup \"\$D/stub.log\""
# W812: the LOS line HELD by mod_onu (label "los", an input reading lo) and LAN following the fibre: stock2's count takes the
# label "los" for the level "lo" and re-runs the enable path (re-claims the pin it holds, deletes the absent key); ours reads
# sysfs (no gpio5 directory: the line is not exported) and leaves the driver's claim alone
"follow_los_label|disable|gpio 'gpiochip0: 15 GPIOs, parent: platform/1d810000.gpio, gpio0:\\n gpio-5   (                    \\0174los                 ) in  lo \\n'|out:SBX spawns:W812 syslog:W812|! grep -q 'onu_los_pin_cfg_set' \"\$D/stub.log\""
)

# helpers for the CHECK field (a check may not contain '|': the scenario table is '|'-separated)
bigcur_md5() { python3 "$SRC/sandbox/mkenv_ng.py" --bigcur "$1" | md5sum | cut -c1-32; }
has_md5() { grep -qx "$1 $2" "$D/files.txt"; }               # files.txt: "optic/<name> <md5>"
file_is() { cmp -s "$1" <(printf '%b' "$2"); }
# env_is NAME VALUE: our run's ACTIVE env copy holds NAME=VALUE ("-" = NAME is absent); compare.py's own reader
# W1036: factoryreset left no identity option in /etc/config/gpon and the reset LCT address in /etc/config/network
fr_uci_clean() { ! grep -qE "^gpon\.onu\.(nSerial|ploam_password|ploam_password_fmt|omci_loid|omci_lpwd|vendor_id|equipment_id|ont_version|omcid_version|omcid_version2|persona)=" "$D/show_gpon.txt" &&
	grep -qx "network.lct.ipaddr='192.168.1.1'" "$D/show_network.txt" && grep -qx "network.lct.netmask='255.255.255.0'" "$D/show_network.txt" &&
	! grep -q "^network.lct.gateway=" "$D/show_network.txt"; }
env_is() { python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import compare; n, v, f = compare.env_active(sys.argv[2]); sys.exit(0 if v is not None and v.get(sys.argv[3], "-") == sys.argv[4] else 1)' "$SRC/sandbox" "$D/mtd1.bin" "$1" "$2"; }
# F15 + TASKS #543 (W637): "Reboot Once" = the shared reboot (src/common/omng_reboot.h) in a detached process: after the
# 5-s wait, procd's watchdog feeding stopped FIRST, then ONE clean `reboot` (never -f), both logged by the stubs ~5 s after
# the run. (Its syslog lines come after the scenario's listener stopped, and its sysrq-b 20 s later is past the 15-s settle
# wait: `make test-reboot` pins both.)
# TASKS #661 (W937): and BEFORE them, ONE kernel-log line naming the requester (the lane's dev/kmsg is a regular file; slog's
# own lines land there too once the scenario's syslog listener is gone — its fallback — so the requester line is matched alone).
reboot_seq_ok() {
	local seq
	seq=$(sed -n -e 's/^[0-9]* \(ubus .*\)$/\1/p' -e 's/^[0-9]* \(reboot\)$/\1/p' -e 's/^[0-9]* \(reboot .*\)$/\1/p' "$D/stub.log")
	[ "$seq" = "$(printf '%s\n%s' 'ubus [-t] [5] [call] [system] [watchdog] [{"stop":true}]' 'reboot')" ] &&
		[ "$(grep -c 'reboot requested by' "$D/kmsg")" = 1 ] &&
		grep -qxF '<5>omci-ng: reboot requested by config_onu: Reboot Once (gpon.onu.rebootdirect)' "$D/kmsg"
}

# ------------------------------------------------------------------------------------------------ lanes
make_lane() {   # $1 = lane index
	local L="${BASE:?}/lane$1"
	rm -rf "${L:?}"
	mkdir -p "$L" || return 1
	bash "$W467/setup.sh" "$L" >/dev/null || return 1
	local R="${L:?}/sbx/root"
	[ -d "$R/cfg" ] && [ -d "$R/realbin" ] || { echo "diffrun: broken lane $L"; return 1; }
	# TASKS #657 D1: OUR config_onu calls the GPON programs at their paths in OpenWrt's layout (omng_paths.h: /usr/sbin/<name>,
	# /usr/libexec/omci-ng/debug); this lane is stock2's rootfs, whose stubs sit at the vendor path stock2's config_onu calls.
	# Each stub is reachable at both (a link; the stub logs its basename, so the two sides' stub lines stay comparable).
	mkdir -p "$R/usr/sbin" "$R/usr/libexec/omci-ng" || return 1
	local n
	for n in onu optic omci_pipe sfp_i2c gpio_setup.sh; do ln -sfn "../../opt/lantiq/bin/$n" "$R/usr/sbin/$n" || return 1; done
	ln -sfn ../../../opt/lantiq/bin/debug "$R/usr/libexec/omci-ng/debug" || return 1
	# structurally valid fake goi; W1036: the env's LCT address = the lane's network.lct (stock2's file: .254, gateway .1) — the
	# steady state of a unit since the env follows network.lct at every apply (reload_lct_sync starts from stock's .10 instead)
	python3 "$SRC/sandbox/mkenv_ng.py" "$L/env_initial.bin" ipaddr=192.168.1.254 gatewayip=192.168.1.1
	mkdir -p "$R/cfg/ng" "$L/pristine"
	cp "$OURS" "$R/cfg/ng/config_onu"; chmod +x "$R/cfg/ng/config_onu"           # same basename = same __progname
	cp -a "$R/opt/lantiq/bin/omcid" "$L/pristine/omcid"
	cp -a "$R/etc/optic" "$L/pristine/optic"
	cp "$R/proc/mtd" "$L/pristine/mtd"; cp "$R/sys/kernel/debug/gpio" "$L/pristine/gpio"
	[ ! -e "$R/sys/class" ] || { echo "diffrun: lane $L already has /sys/class"; return 1; }
	sed -e "s|@W@|$L|" -e "s|@HERE@|$SRC/sandbox|" "$SRC/sandbox/ng_helpers.sh.in" > "$L/ng_helpers.sh"
	write_run_sh "$L"
}

# TASKS #512: the lane's run.sh = W467's run.sh.in (every scenario step, stock's and ours alike, goes through it) with ONE
# change: instead of a fixed `sleep 0.3` for the syslog listener to come up, the stale /dev/log is removed and the run
# starts as soon as the listener has BOUND it (a datagram sent after the bind is queued even before the first recv), or
# after 10 s (the listener never came up: the run goes ahead as W467's would, and the scenario shows the missing lines).
# ~0.25 s saved on each of ~500 runs, and a loaded machine can no longer lose a scenario's first log line to a slow start.
write_run_sh() {
	local L=$1
	{
		printf '#!/bin/bash\n# usage: run.sh <timeout_s> <cmd...> (diffrun.sh lane copy of W467 run.sh.in; see write_run_sh)\nset -u\n'
		printf 'W=%q\n' "$L"
		cat <<'RUNSH'
R="${W:?}/sbx/root"; [ -d "$R/cfg" ] || { echo "BROKEN SANDBOX: $R/cfg missing"; exit 3; }
t=$1; shift
rm -f "${R:?}/dev/log"
python3 "$W/syslogd.py" "$R/dev/log" "$R/cfg/syslog.log" & SL=$!
for _ in $(seq 200); do [ -S "$R/dev/log" ] && break; sleep 0.05; done
timeout -s KILL "$t" unshare -r -n chroot "$R" /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root QEMU_CPU="${QEMU_CPU:-34Kf}" "$@"
rc=$?
kill $SL 2>/dev/null; wait $SL 2>/dev/null
echo "RC=$rc"
RUNSH
	} > "$L/run.sh.new" && chmod +x "$L/run.sh.new" && mv -f "$L/run.sh.new" "$L/run.sh"
}

run_one() {     # lane impl name argv setup
	local L="${BASE:?}/lane$1" impl=$2 name=$3 argv=$4 setup=$5
	local R="${L:?}/sbx/root" D="${C:?}/$impl/$name" bin
	[ "$impl" = stock ] && bin=/opt/lantiq/bin/config_onu || bin=/cfg/ng/config_onu
	cp -a "$L/pristine/omcid" "${R:?}/opt/lantiq/bin/omcid"
	rm -rf "${R:?}/etc/optic"; cp -a "$L/pristine/optic" "${R:?}/etc/optic"
	cp "$L/pristine/mtd" "${R:?}/proc/mtd"; cp "$L/pristine/gpio" "${R:?}/sys/kernel/debug/gpio"
	rm -rf "${R:?}/sys/class"                                 # a scenario may create it; the pristine lane has none
	rm -f "${R:?}/proc/cmdline"                               # F17: a scenario may write one (the pristine lane has none)
	# #621 Step 4: config_onu's runtime state (the intent record /var/run/omci-ng/config_onu.intent = $R/tmp/run/…, the env-safety
	# flag, …) — scen.sh clears only /tmp's top-level files, so a record a previous scenario's init/reload wrote in this lane leaked
	# into the next (2026-10-18: reload_noorig failed or passed depending on which scenario ran before it in its lane)
	rm -rf "${R:?}/tmp/run/omci-ng"
	: > "${R:?}/dev/kmsg"                                     # TASKS #661: the reboot's kernel-log line lands here (a regular file)
	# shellcheck disable=SC2086
	"$L/scen.sh" "${impl}_$name" 60 ". $L/ng_helpers.sh; $setup" -- $bin $argv > "$L/out/${impl}_$name.scen" 2>&1
	# a backgrounded child (reboot -d …&) logs late: wait until no process runs in this lane's chroot (<= 15 s). A fixed
	# "sleep 1" lost the child's line under load (make test -j2, 2026-09-28: scenario reboot failed twice, passed alone).
	local rr i; rr=$(realpath "$R")
	sleep 0.2
	for i in $(seq 60); do
		[ -z "$(find /proc -maxdepth 2 -name root -lname "$rr" 2>/dev/null | head -n 1)" ] && break
		sleep 0.25
	done
	# TASKS #543: a detached reboot process (config_onu's "Reboot Once") lives ~25 s past its wait, on purpose; whatever is
	# still in THIS lane's chroot now is killed, so it cannot log into the next scenario's syslog (root == this lane only)
	for i in $(find /proc -maxdepth 2 -name root -lname "$rr" 2>/dev/null | cut -d/ -f3); do kill -9 "$i" 2>/dev/null; done
	rm -rf "${D:?}"; mkdir -p "$D/tmp" "$D/uci_delta"
	tail -n 1 "$L/out/${impl}_$name.stdout" | sed 's/^RC=//' > "$D/rc.txt"
	head -n -1 "$L/out/${impl}_$name.stdout" > "$D/stdout.txt"
	grep -v '^qemu: ' "$L/out/${impl}_$name.stderr" > "$D/stderr.txt"
	cp "$R/cfg/stub.log" "$D/stub.log" 2>/dev/null || : > "$D/stub.log"
	cp "$R/cfg/syslog.log" "$D/syslog.log" 2>/dev/null || : > "$D/syslog.log"
	cp "$R/dev/mtd1" "$D/mtd1.bin"
	cp "$R/dev/kmsg" "$D/kmsg"
	[ -f "$R/sys/class/gpio/unexport" ] && cp "$R/sys/class/gpio/unexport" "$D/gpio_unexport"
	for f in gpon network sfp_pins; do cp "$R/etc/config/$f" "$D/$f"; done
	find "${R:?}/tmp" -maxdepth 1 -type f -exec cp {} "$D/tmp/" \;
	[ -d "$R/tmp/.uci" ] && cp -a "$R/tmp/.uci/." "$D/uci_delta/"
	# stock2's own libuci must parse what was written (it is the reader omcid and LuCI use there)
	for f in gpon network; do
		"$L/run.sh" 30 /realbin/uci -q show "$f" > "$D/show_$f.txt" 2>&1
		echo "$(tail -n 1 "$D/show_$f.txt")" > "$D/show_$f.rc"
	done
	{ (cd "$R/etc/optic" && for f in $(ls -A); do echo "optic/$f $(md5sum < "$f" | cut -c1-32)"; done)
	  echo "omcid $(md5sum < "$R/opt/lantiq/bin/omcid" | cut -c1-32)"
	  (cd "$R/cfg" && ls -A | grep -vE '^(stub\.sh|wrap\.sh|uciset\.sh|stub\.log|syslog\.log|ng)$|\.(out|rc|seq)$' | sed 's/^/cfg-marker /')
	} > "$D/files.txt"
}

take_slot() {   # hold one slot of the shared pool for the rest of this (sub)shell: fd 8; no slot when nested
	[ "$NESTED" = 1 ] && return 0
	mkdir -p "$SLOTDIR" || return 1
	local i
	while :; do
		for ((i = 0; i < POOL; i++)); do
			exec 8>>"$SLOTDIR/$i" || return 1
			flock -n 8 && return 0
			exec 8>&-
		done
		sleep 0.2
	done
}

next_scen() {   # the next unclaimed index into SCEN (shared by every lane), or nothing when all are claimed
	local n
	exec 7>>"$BASE/queue.lock"
	flock 7
	n=$(cat "$BASE/queue" 2>/dev/null || echo 0)
	if [ "$n" -lt "${#SCEN[@]}" ]; then echo $((n + 1)) > "$BASE/queue"; echo "$n"; fi
	exec 7>&-
}

lane_worker() { # lane index; takes scenarios from the shared counter until none is left
	local lane=$1 s name argv setup k
	take_slot || { echo "diffrun: lane $lane cannot take a slot"; return 1; }
	# 8>&-: the slot's fd is not handed to the sandbox's programs (bash keeps its own copy close-on-exec meanwhile), so
	# a straggler in the chroot can never keep a slot taken after its lane ended
	make_lane "$lane" 8>&- || { echo "diffrun: lane $lane setup failed"; return 1; }
	while k=$(next_scen) && [ -n "$k" ]; do
		s=${SCEN[$k]}
		IFS='|' read -r name argv setup _ _ <<< "$s"
		if [ -n "${CO_SBX_ONLY:-}" ] && ! [[ " $CO_SBX_ONLY " == *" $name "* ]]; then continue; fi
		run_one "$lane" stock "$name" "$argv" "$setup" 8>&-
		run_one "$lane" ours "$name" "$argv" "$setup" 8>&-
	done
}

mkdir -p "$BASE" "$C"
echo 0 > "$BASE/queue"
T0=$(date +%s)
pids=()
for ((l = 0; l < LANES; l++)); do lane_worker "$l" & pids+=($!); done
rc=0
for p in "${pids[@]}"; do wait "$p" || rc=1; done
[ $rc -eq 0 ] || { echo "diffrun: a lane failed"; exit 1; }

# ------------------------------------------------------------------------------------------------ verdicts
fail=0; n=0
printf '%-20s %-7s %-40s %s\n' scenario verdict "differing categories (expected)" "env writes"
for s in "${SCEN[@]}"; do
	IFS='|' read -r name argv setup exp chk <<< "$s"
	if [ -n "${CO_SBX_ONLY:-}" ] && ! [[ " $CO_SBX_ONLY " == *" $name "* ]]; then continue; fi
	n=$((n + 1))
	chkres=""
	if [ -n "$chk" ]; then
		# shellcheck disable=SC2034
		if ( D="$C/ours/$name"; eval "$chk" ); then chkres=" check=ok"; else chkres=" CHECK FAILED: $chk"; fi
	fi
	out=$(python3 "$SRC/sandbox/compare.py" "$C/stock/$name" "$C/ours/$name")
	got=$(printf '%s\n' "$out" | awk -F'\t' '$1!="info"{print $1}' | sort | tr '\n' ' ' | sed 's/ $//')
	want=$(printf '%s\n' $exp | sed 's/:.*//' | sort | tr '\n' ' ' | sed 's/ $//')
	info=$(printf '%s\n' "$out" | awk -F'\t' '$1=="info"{print $2}' | sed 's/env writes: //; s/ (incremental.*//')
	if [ "$got" = "$want" ] && [[ "$chkres" != *FAILED* ]]; then v=PASS; else v=FAIL; fail=$((fail + 1)); fi
	printf '%-20s %-7s %-40s %s%s\n' "$name" "$v" "${got:-identical}${exp:+ ($exp)}" "$info" "$chkres"
	if [ "$v" = FAIL ] || [ -n "${CO_SBX_VERBOSE:-}" ]; then
		printf '%s\n' "$out" | grep -v '^info' | sed 's/^/        /' | cut -c1-400
	fi
done
echo "diffrun: $n scenarios, $fail FAIL, $(( $(date +%s) - T0 )) s"
# the lanes are full stock2 rootfs copies: remove them (they are rebuilt on every run; doc_ptr_check and every
# whole-tree grep would otherwise see 5 more copies of each stock2 script). CO_SBX_KEEP=1 keeps them for debugging.
if [ -z "${CO_SBX_KEEP:-}" ]; then
	for ((l = 0; l < LANES; l++)); do rm -rf "${BASE:?}/lane$l"; done
fi
[ $fail -eq 0 ]
