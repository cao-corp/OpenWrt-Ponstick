#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Extract TR-069 ACS URL (Option 43 sub-option 1), ProvisioningCode (sub-option 2),
# and management DNS servers from DHCP on the management interface without
# polluting global /etc/resolv.conf.

[ "$1" = "bound" ] || [ "$1" = "renew" ] || exit 0

tr_if=$(uci -q get tr069.main.ifname || echo "pon_mgmt")
[ "$interface" = "$tr_if" ] || exit 0

mkdir -p /var/run/omci-ng
if [ -n "$dns" ]; then
	printf '%s\n' "$dns" > /var/run/omci-ng/tr069_dns
fi

if [ -z "$opt43" ]; then
	# Always wake tr069d on DHCP bound/renew so it refreshes its live IP & ConnectionRequestURL
	killall -USR1 tr069d 2>/dev/null || true
	exit 0
fi

hex_to_ascii() {
	local hex="$1" out="" i=0 len=${#hex}
	while [ $((i + 2)) -le "$len" ]; do
		local b=$(printf '%s' "$hex" | cut -c $((i + 1))-$((i + 2)))
		local d=$((0x$b))
		if [ "$d" -ge 32 ] && [ "$d" -le 126 ]; then
			out="${out}$(printf "\\$(printf '%03o' "$d")")"
		else
			out="${out} "
		fi
		i=$((i + 2))
	done
	printf '%s' "$out"
}

# Parse RFC/TR-069 binary TLV Option 43 (sub-option 1 = ACS URL, sub-option 2 = ProvisioningCode)
OPT43_URL=""
OPT43_PROV=""
parse_opt43() {
	local raw="$1"
	case "$raw" in
		http://*|https://*)
			OPT43_URL="$raw"
			return 0
			;;
	esac
	local hex=$(printf '%s' "$raw" | tr -d ': ')
	local i=0 len=${#hex}
	while [ $((i + 4)) -le "$len" ]; do
		local t_hex=$(printf '%s' "$hex" | cut -c $((i + 1))-$((i + 2)))
		local l_hex=$(printf '%s' "$hex" | cut -c $((i + 3))-$((i + 4)))
		local t=$((0x$t_hex)) l=$((0x$l_hex))
		local v_end=$((i + 4 + l * 2))
		[ "$l" -gt 0 ] && [ "$v_end" -le "$len" ] || break
		local v_hex=$(printf '%s' "$hex" | cut -c $((i + 5))-$v_end)
		case "$t" in
			1) OPT43_URL=$(hex_to_ascii "$v_hex" | tr -d ' ') ;;
			2) OPT43_PROV=$(hex_to_ascii "$v_hex") ;;
		esac
		i=$v_end
	done
	# Fallback: scan decoded ASCII for first http(s):// URL if non-TLV format
	if [ -z "$OPT43_URL" ]; then
		OPT43_URL=$(hex_to_ascii "$hex" | grep -oE 'https?://[^[:space:]]+' | head -n 1)
	fi
}

parse_opt43 "$opt43"

changed=0
if [ -n "$OPT43_URL" ]; then
	printf '%s\n' "$OPT43_URL" > /var/run/omci-ng/tr069_opt43_url
	cur_url=$(uci -q get tr069.main.acs_url)
	if [ -z "$cur_url" ]; then
		uci set tr069.main.acs_url="$OPT43_URL"
		uci commit tr069
	fi
	changed=1
fi

if [ -n "$OPT43_PROV" ]; then
	printf '%s\n' "$OPT43_PROV" > /var/run/omci-ng/tr069_opt43_provcode
	changed=1
fi

# Always wake tr069d on DHCP bound/renew so it refreshes IP, DNS, and Option 43
killall -USR1 tr069d 2>/dev/null || true
