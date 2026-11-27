#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Extract TR-069 ACS URL (Option 43) and management DNS servers from DHCP
# on the management interface without polluting global /etc/resolv.conf.

[ "$1" = "bound" ] || [ "$1" = "renew" ] || exit 0

tr_if=$(uci -q get tr069.main.ifname || echo "pon_mgmt")
[ "$interface" = "$tr_if" ] || exit 0

mkdir -p /var/run/omci-ng
if [ -n "$dns" ]; then
	printf '%s\n' "$dns" > /var/run/omci-ng/tr069_dns
fi

[ -n "$opt43" ] || exit 0

# Decode hex TLV (sub-option 0x01 = ACS URL) or raw hex/ASCII URL
parse_opt43() {
	local hex="$1"
	# If already plain http(s)://
	case "$hex" in
		http://*|https://*) printf '%s' "$hex"; return 0 ;;
	esac
	# Strip colons/spaces
	hex=$(printf '%s' "$hex" | tr -d ': ')
	# Convert hex bytes to ASCII and extract first http(s):// URL
	local out="" i=0 len=${#hex}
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
	printf '%s\n' "$out" | grep -oE 'https?://[^[:space:]]+' | head -n 1
}

url=$(parse_opt43 "$opt43")
if [ -n "$url" ]; then
	mkdir -p /var/run/omci-ng
	printf '%s\n' "$url" > /var/run/omci-ng/tr069_opt43_url
	killall -USR1 tr069d 2>/dev/null || true
fi
