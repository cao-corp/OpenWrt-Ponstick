#!/bin/sh
# gpon-builtin.sh compile|image TOPDIR LINUX_DIR KERNEL_BUILD_DIR DL_DIR — the GPON drivers' sources for the kernel build.
#
# WHY (the owner, 2026-12-06, TASKS #876; W1455 part BI2): the six GPON driver modules — drv_ifxos, mod_sfp_i2c, mod_optic,
# mod_onu, mod_onu_led_trigger, mod_onu_netdev — are linked INTO the kernel (CONFIG_FALCON_GPON_BUILTIN, kernel patch 931:
# drivers/gpon/). Their source stays ONE copy, where it is: package/gpon/gpon-{onu,optic,sfp-i2c}-drv/src (ours, in git) and
# ltq-ifxos's tarball + package/kernel/lantiq/ltq-ifxos/patches (as OpenWrt prepares that package). The same packages still
# build the .ko files beside (not installed) for the oracle gates.
#
# HOW: target/linux/lantiq/Makefile runs this before EVERY kernel make (Kernel/CompileModules and Kernel/CompileImage), so a
# `make clean`, a fresh kernel prepare or a driver edit needs nothing by hand. Kernel patch 931 holds the Kbuild files, laid
# out as the packages are (drivers/gpon/onu/{src,led-trigger,netdev}, optic/src, sfp_i2c, ifxos); this script fills them:
#   · package sources: a farm of SYMLINKS (one per .c / .h) beside each Kbuild — kbuild compiles through them, its objects
#     stay in the kernel tree, and an edit in package/ is seen by kbuild's own dependency files (make stats the link's
#     target). The Makefile adds the package source directories to KERNEL_MAKE_DEPENDS_*, so the tree's "anything newer
#     than the last kernel make?" test (include/kernel-defaults.mk, Kernel/Make) sees such an edit too.
#   · generated files, each written only when its content changes (so its mtime moves only then): pp_driver_rev.h from the
#     package Makefile's PP_DRIVER_REV (as each package's Build/Prepare writes it) and objs.mk: the object list (the
#     package's own Makefile.am / Kbuild list) and GPON_PKG_CFLAGS (the package Makefile's CFLAGS_MODULE, "-O2 -mno-dsp …":
#     the one place those flags are written).
#   · ifxos: the tarball unpacked and its patches applied (OpenWrt's Build/Prepare order), again only when one of them changed.
#   · the EEPROM engine sfp_i2c_tc.bin, built by the package's own src/engine/build_engine.sh, for CONFIG_EXTRA_FIRMWARE
#     (mod_sfp_i2c's init requests it before the root is mounted).
# image: also asserts that what the kernel compiled matches what the .ko packages compiled (built by then): the configure-made
#   config headers (drivers/gpon/{onu,optic}/src/drv_*_config.h are their copies, kernel patch 931) and every module's object
#   list. A difference stops the build: the oracle gates judge the .ko, the image ships vmlinux.
# Environment: TARGET_CC_NOCACHE, TARGET_CROSS (the engine's compiler, as the package's Build/Compile passes them).
set -e
MODE=$1; TOPDIR=$2; L=$3; KB=$4; DL=$5
[ -n "$DL" ] && [ -d "$L" ] || { echo "usage: gpon-builtin.sh compile|image TOPDIR LINUX_DIR KERNEL_BUILD_DIR DL_DIR" >&2; exit 2; }
case "$MODE" in compile|image) ;; *) echo "gpon-builtin: mode '$MODE' is neither compile nor image" >&2; exit 2 ;; esac
G=$L/drivers/gpon
P=$TOPDIR/package/gpon
die() { echo "gpon-builtin: $*" >&2; exit 1; }
[ -f "$G/Kconfig" ] || die "$G/Kconfig missing — kernel patch 931 not applied?"

# write $1 with stdin's content only when it differs
put() {
	cat > "$1.new"
	if cmp -s "$1.new" "$1"; then rm -f "$1.new"; else mv -f "$1.new" "$1"; fi
}

# mirror the *.c / *.h under directory $1 into $2 as symlinks ($3 = -maxdepth 1 for the top level only); drop dangling links
farm() {
	[ -d "$1" ] || die "source directory missing: $1"
	mkdir -p "$2"
	( cd "$1" && find . $3 -type f \( -name '*.c' -o -name '*.h' \) ) | while read -r f; do
		f=${f#./}
		mkdir -p "$2/$(dirname "$f")"
		[ "$(readlink "$2/$f" 2>/dev/null)" = "$1/$f" ] || ln -sfn "$1/$f" "$2/$f"
	done
	find "$2" $3 -type l ! -exec test -e {} \; -exec rm -f {} +
}

# the words of a backslash-continued Makefile.am variable $2 in file $1, *.c -> *.o, one line
am_objs() {
	awk -v v="$2" '
		!on && $0 ~ "^" v "[ \t]*=" { on = 1; sub(/^[^=]*=/, "") }
		on { c = ($0 ~ /\\[ \t]*$/); sub(/\\[ \t]*$/, ""); printf "%s ", $0; if (!c) exit }' "$1" |
	tr ' \t' '\n\n' | sed -n 's|^\(.*\)\.c$|\1.o|p' | tr '\n' ' ' | sed 's/ $//'
}

# CFLAGS_MODULE="…" as the package Makefile passes it to kbuild
pkg_cflags() {
	v=$(sed -n 's/.*CFLAGS_MODULE="\([^"]*\)".*/\1/p' "$1" | head -1)
	[ -n "$v" ] || die "no CFLAGS_MODULE=\"…\" in $1"
	echo "$v"
}

pkg_rev() {
	v=$(sed -n 's/^PP_DRIVER_REV:=//p' "$1")
	[ -n "$v" ] || die "no PP_DRIVER_REV in $1"
	printf '#define PP_DRIVER_REV "%s"\n' "$v"
}

# ---- mod_onu, mod_onu_led_trigger, mod_onu_netdev
O=$P/gpon-onu-drv/src
f=$(pkg_cflags "$P/gpon-onu-drv/Makefile")
farm "$O/src" "$G/onu/src"
farm "$O/led-trigger" "$G/onu/led-trigger"
farm "$O/netdev" "$G/onu/netdev"
pkg_rev "$P/gpon-onu-drv/Makefile" | put "$G/onu/src/include/pp_driver_rev.h"
o=$(am_objs "$O/src/Makefile.am" libonu_sources); [ -n "$o" ] || die "mod_onu: empty object list"
printf 'mod_onu-y := %s\nGPON_PKG_CFLAGS := %s\n' "$o" "$f" | put "$G/onu/src/objs.mk"
o=$(am_objs "$O/led-trigger/Makefile.am" mod_onu_led_trigger_SOURCES); [ -n "$o" ] || die "mod_onu_led_trigger: empty object list"
printf 'mod_onu_led_trigger-y := %s\nGPON_PKG_CFLAGS := %s\n' "$o" "$f" | put "$G/onu/led-trigger/objs.mk"
o=$(am_objs "$O/netdev/Makefile.am" mod_onu_netdev_SOURCES); [ -n "$o" ] || die "mod_onu_netdev: empty object list"
printf 'mod_onu_netdev-y := %s\nGPON_PKG_CFLAGS := %s\n' "$o" "$f" | put "$G/onu/netdev/objs.mk"

# ---- mod_optic
O=$P/gpon-optic-drv/src
farm "$O/src" "$G/optic/src"
pkg_rev "$P/gpon-optic-drv/Makefile" | put "$G/optic/src/include/pp_driver_rev.h"
o=$(am_objs "$O/src/Makefile.am" liboptic_sources); [ -n "$o" ] || die "mod_optic: empty object list"
printf 'mod_optic-y := %s\nGPON_PKG_CFLAGS := %s\n' "$o" "$(pkg_cflags "$P/gpon-optic-drv/Makefile")" | put "$G/optic/src/objs.mk"

# ---- mod_sfp_i2c (its src/Makefile is a plain Kbuild: mod_sfp_i2c-objs := …; engine/ and test/ are not the module)
O=$P/gpon-sfp-i2c-drv/src
farm "$O" "$G/sfp_i2c" "-maxdepth 1"
pkg_rev "$P/gpon-sfp-i2c-drv/Makefile" | put "$G/sfp_i2c/pp_driver_rev.h"
o=$(sed -n 's/^mod_sfp_i2c-objs[ \t]*:=//p' "$O/Makefile"); [ -n "$o" ] || die "mod_sfp_i2c: empty object list"
printf 'mod_sfp_i2c-y := %s\nGPON_PKG_CFLAGS := %s\n' "$(echo $o)" "$(pkg_cflags "$P/gpon-sfp-i2c-drv/Makefile")" | put "$G/sfp_i2c/objs.mk"
E=$KB/gpon-builtin-engine
rm -rf "$E"; mkdir -p "$E" "$G/sfp_i2c/firmware"
"$O/engine/build_engine.sh" "${TARGET_CC_NOCACHE:?}" "${TARGET_CROSS:?}objcopy" "$E"
put "$G/sfp_i2c/firmware/sfp_i2c_tc.bin" < "$E/sfp_i2c_tc.bin"

# ---- drv_ifxos: ltq-ifxos's tarball + patches (its object list is in drivers/gpon/ifxos/Kbuild: Makefile.am's is conditional)
X=$TOPDIR/package/kernel/lantiq/ltq-ifxos
ver=$(sed -n 's/^UGW_VERSION=//p' "$X/Makefile")
[ -n "$ver" ] || die "no UGW_VERSION in $X/Makefile"
tb=$DL/ifxos-ugw_$ver.tar.bz2
[ -f "$tb" ] || die "$tb missing — run: make package/ltq-ifxos/download"
key=$( { md5sum < "$tb"; for p in "$X"/patches/*.patch; do md5sum < "$p"; done; } | md5sum | cut -d' ' -f1)
if [ "$(cat "$G/ifxos/tree/.gpon-builtin-key" 2>/dev/null)" != "$key" ]; then
	rm -rf "$G/ifxos/tree" "$G/ifxos/tree.new"; mkdir -p "$G/ifxos/tree.new"
	bzip2 -dc "$tb" | tar -x -m -C "$G/ifxos/tree.new" --strip-components=1
	for p in "$X"/patches/*.patch; do patch -s -p1 -N --no-backup-if-mismatch -d "$G/ifxos/tree.new" < "$p" || die "$p does not apply"; done
	echo "$key" > "$G/ifxos/tree.new/.gpon-builtin-key"
	mv "$G/ifxos/tree.new" "$G/ifxos/tree"
fi
printf 'GPON_PKG_CFLAGS := %s\n' "$(pkg_cflags "$X/Makefile")" | put "$G/ifxos/objs.mk"

[ "$MODE" = image ] || exit 0

# ---- image: the kernel compiled what the .ko packages compiled (their build directories exist after package/compile)
same_list() {	# $1 module, $2 the package's generated Kbuild, $3 the prefix our list adds, $4 our Kbuild / objs.mk
	[ -f "$2" ] || { echo "gpon-builtin: NOTE $2 absent (package not built): the object list of $1 is not cross-checked" >&2; return 0; }
	theirs=$(sed -n "s/^$1-y[ \t]*:=//p; s/^$1-objs[ \t]*:=//p" "$2" | tr ' \t' '\n\n' | sed -n "s|^\(.*\.o\)\$|$3\1|p")
	ours=$(sed -n "s/^$1-y := //p" "$4")
	[ "$(echo $theirs)" = "$(echo $ours)" ] || die "$1: the kernel's object list ($(echo $ours), $4) is not the package's ($(echo $theirs), $2)"
}
same_hdr() {	# $1 ours, $2 the package's configure output
	[ -f "$2" ] || { echo "gpon-builtin: NOTE $2 absent (package not built): not cross-checked" >&2; return 0; }
	cmp -s "$1" "$2" || die "$1 differs from the package's configure output $2 — copy it into kernel patch 931"
}
pd() { ls -d "$KB"/$1 2>/dev/null | head -1; }
OD=$(pd "gpon_onu_drv-*"); TD=$(pd "gpon_optic_drv-*"); SD=$(pd "gpon_sfp_i2c_drv-*"); ID=$(pd "ifxos-ugw_*")
same_list mod_onu "$OD/src/Kbuild" "" "$G/onu/src/objs.mk"
same_list mod_onu_led_trigger "$OD/led-trigger/Kbuild" "" "$G/onu/led-trigger/objs.mk"
same_list mod_onu_netdev "$OD/netdev/Kbuild" "" "$G/onu/netdev/objs.mk"
same_list mod_optic "$TD/src/Kbuild" "" "$G/optic/src/objs.mk"
same_list mod_sfp_i2c "$SD/Makefile" "" "$G/sfp_i2c/objs.mk"
same_list drv_ifxos "$ID/src/Kbuild" tree/src/ "$G/ifxos/Kbuild"
same_hdr "$G/onu/src/drv_onu_config.h" "$OD/src/drv_onu_config.h"
same_hdr "$G/optic/src/drv_optic_config.h" "$TD/src/drv_optic_config.h"
exit 0
