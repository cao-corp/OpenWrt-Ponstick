# SPDX-License-Identifier: GPL-2.0-only
# /lib/functions/omng_say.sh — THE way a shell script of ours writes a line to the system log (W1025). Sourced, never run:
#   . /lib/functions/omng_say.sh
#   omng_say TAG TEXT [SEVERITY]        SEVERITY: info | notice (the default, busybox logger's) | warn | err
# One line on EVERY path. The uci-defaults run from /etc/init.d/boot (START=10), before logd starts (/etc/init.d/log,
# START=12): with no /dev/log socket busybox logger's line is lost — musl's syslog reports nothing (W1023, W1020 O2: an
# upgrade's "Settings renamed …" never reached logread). So when /dev/log is not a socket the line goes to the kernel log as
# "<PRI>TAG: TEXT" (facility user), which logd imports at its start, and logread shows it; once it is one, `logger` as
# before. The rule of our C programs' syslog client, omci-utils-ng lib/slog (TASKS #591, W767), in shell.
# The kernel log is APPENDED to (>>, W1457 UC): on the unit /dev/kmsg is a character device (O_TRUNC means nothing there), but in
# a test box it is a plain file, and `>` erased every line the boot had written before (gpon_boot_xdiff's file axis, r701's
# bless: the retired-option report at config_onu's start wiped the earlier steps' kernel lines).
# Callers: gpon_config_migrate (uci-defaults 96 and `omng unit_env restore`), uci-defaults 95_uboot_sf_fast. omci-utils-ng src/common/test/say_test.py holds the rule (and its mutants) and fails a
# shell script of ours that runs before logd and logs any other way.
# $IPKG_INSTROOT (empty on the unit) prefixes the two device paths only, as the uci-defaults' own paths: the tests' seam.
omng_say() {
	local pri=13 sev=notice
	case "$3" in
	info) pri=14 sev=info ;;
	warn) pri=12 sev=warn ;;
	err) pri=11 sev=err ;;
	esac
	if [ -S "$IPKG_INSTROOT/dev/log" ]; then
		logger -t "$1" -p "user.$sev" "$2"
	else
		printf '<%d>%s: %s\n' "$pri" "$1" "$2" >> "$IPKG_INSTROOT/dev/kmsg" 2>/dev/null
	fi
}
