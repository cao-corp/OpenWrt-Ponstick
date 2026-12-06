#!/bin/sh

gpio_export() {
	gpio_num $1 || return 1; local pin=$gpio_n

	test -e /sys/class/gpio/gpio${pin} || {
		echo ${pin} > /sys/class/gpio/export
		test -e /sys/class/gpio/gpio${pin}
	}
}

gpio_direction() {
	gpio_num $1 || return 1; local pin=$gpio_n
	local dir=$2

	echo ${dir} > /sys/class/gpio/gpio${pin}/direction
}

gpio_edge() {
	gpio_num $1 || return 1; local pin=$gpio_n
	local edge=$2

	echo ${edge} > /sys/class/gpio/gpio${pin}/edge
}

gpio_set_value() {
	gpio_num $1 || return 1; local pin=$gpio_n
	local value=$2

	echo ${value} > /sys/class/gpio/gpio${pin}/value
}

gpio_setup() {
	gpio_export $1 && {
		if [ $# -gt 1 ]; then
			gpio_direction $1 $2 || return

			if [ $# -gt 2 ]; then
				gpio_edge $1 $3
			fi
		fi
	}
}

# #CLONE-DELTA(gpio export checked) (W1433; DEVIATIONS §G "donor bin/ scripts"): stock2's gpio_export ended in `test -z $ret`
# on the output of an echo whose output went to the export file — always empty, so always true: a failed export (a line a
# driver holds: EBUSY) went on to the direction write as if it had worked. It now succeeds only when the gpio<N> directory
# exists after the export, so gpio_setup stops there and its "failed!" line names the call (one line fewer than stock2's: the
# vendor functions below gpio_export print line numbers one lower than stock2's).
# The same for the direction (W1433 AU10): stock2's gpio_setup ended in the inner `if [ $# -gt 2 ]`, which returns 0 with no edge, so a
# failed direction write returned 0; it now returns the write's result (same line count: the line numbers below are unchanged).
# #CLONE-DELTA(gpio base) (TASKS #550, 2026-10-09; DEVIATIONS §G "SoC pin -> sysfs number"): stock2's script with ONE more change —
# every function above still takes the SoC pin number (bank * 32 + offset: what every caller and stored config passes, the
# numbering of the stock kernel's fixed GPIO bases) and works on this kernel's sysfs number, the bank chip's base + offset
# (kernel patch 916: the falcon banks register at dynamic bases). gpio_num does it; a pin no bank holds fails the call. On a
# kernel with the fixed bases the number is the pin itself, as before; with no falcon gpiochip listed at all the pin is taken
# as is; a value that is not a pin number is passed through as the vendor passed it (the kernel refuses it). Kept BELOW the
# vendor's functions so their line numbers — which the shell's error messages print — are stock2's. Shipped by
# gpon-stack-config (stock2_payload.py OURS_SCRIPT). No program of the image runs it: config_onu's rx_los disable, its last
# program user, does it in process since W908 (the sandbox builds still run this file); it is a person's command at the shell.

# the sysfs number of SoC pin $1 into $gpio_n (builtins only: no subshell): rc 0, or rc 1 when no falcon bank holds it (the
# bank chip is the gpiochip whose label is "gpio<bank>", gpio-falcon.c)
gpio_num() {
	local c lb b n falcon=
	gpio_n=$1
	case "$1" in ''|*[!0-9]*) return 0 ;; esac
	gpio_n=
	for c in /sys/class/gpio/gpiochip*; do
		[ -r "$c/label" ] || continue
		read -r lb < "$c/label"
		case "$lb" in gpio[0-9]|gpio[0-9][0-9]) falcon=1 ;; *) continue ;; esac
		[ "$lb" = "gpio$(($1 / 32))" ] || continue
		read -r b < "$c/base" && read -r n < "$c/ngpio" || return 1
		[ $(($1 % 32)) -lt "$n" ] || return 1
		gpio_n=$((b + $1 % 32))
		return 0
	done
	[ -n "$falcon" ] && return 1
	gpio_n=$1
}

################################################
## "main"
################################################

if [ `basename $0` = "gpio_setup.sh" ]; then
	if [ $# -gt 0 ]; then
		echo "Called with $# params: $*"
		gpio_setup $*
		if [ $? -ne 0 ]; then
			echo "'gpio_setup $*' failed!"
		fi
	else
		echo "missing parameters!"
	fi
fi
