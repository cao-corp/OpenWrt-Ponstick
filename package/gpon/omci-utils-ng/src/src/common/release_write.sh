#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# release_write.sh OUT KEY... — THE writer of /etc/peterpon_release (W1337): the omci-utils-ng package's install step runs it
# (package/gpon/omci-utils-ng/Makefile, `release_write.sh $(1)/etc/peterpon_release $(PETERPON_RELEASE_KEYS)`, each KEY exported
# by that Makefile). One line per KEY, in the order given, its value taken from the ENVIRONMENT (never through a quoted command
# line, so no character of a value is lost to make's or the shell's quoting) and written in os-release(5) syntax, the one syntax
# src/common/omng_release.c reads: KEY="VALUE", always double-quoted; inside, ", \, $ and ` are escaped with a backslash (the
# shell-style escapes os-release(5) prescribes). A value holding a line break is REFUSED (rc 2, nothing written): a release file
# is one assignment per line. An unset KEY is written as "". Bad KEY name: rc 2. The file is replaced whole (a temporary, then mv).
# Proof: port_scoping/scripts/release_syntax_check.py runs this script with the Makefile's own key list and reads every key back
# through omng_release.c.
out=$1
[ -n "$out" ] || { echo "release_write: usage: release_write.sh OUT KEY..." >&2; exit 2; }
shift
tmp="$out.tmp.$$"
: > "$tmp" || exit 1
nl='
'
for k in "$@"; do
	case $k in
	''|[!A-Za-z_]*|*[!A-Za-z0-9_]*) echo "release_write: not a key name: '$k'" >&2; rm -f "$tmp"; exit 2 ;;
	esac
	eval "v=\${$k-}"
	case $v in
	*"$nl"*) echo "release_write: the value of $k holds a line break" >&2; rm -f "$tmp"; exit 2 ;;
	esac
	e=$(printf '%s' "$v" | sed 's/[\\"$`]/\\&/g') || { rm -f "$tmp"; exit 1; }
	printf '%s="%s"\n' "$k" "$e" >> "$tmp" || { rm -f "$tmp"; exit 1; }
done
mv -f "$tmp" "$out"
