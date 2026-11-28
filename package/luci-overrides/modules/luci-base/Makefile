#
# MA5671A port — CORE OVERRIDE of the luci feed's luci-base (user decision D24, 2026-09-26; TASKS #468 R3; W533;
# DEVIATIONS §G "luci-base dispatcher: ubus connected per request").
#
# WHAT: upstream's luci-base, built from the FEED's own files (Makefile, htdocs/ po/ root/ src/ ucode/, luci.mk, NOTICE,
#   LICENSE — every one a symlink into feeds/luci, so a `./scripts/feeds update` flows through), plus ONE target patch:
#   patches/001-dispatcher-connect-ubus-per-request.patch (connect to ubus in dispatch(), not at module load).
# WHY: the image serves LuCI in-process (uhttpd-mod-ucode, configured as luci-base's postinst does on a device). There the
#   dispatcher module is loaded ONCE, in uhttpd, and every request is a child forked from it, so upstream's module-level
#   `let ubus = connect();` is one socket shared by all concurrent requests: they read each other's replies and hang until
#   script_timeout (502) — under qemu with the image's own binaries 41/48 parallel requests and 16/30 browser-like page loads
#   failed; with the patch 0 (port_scoping/LUCI_UCODE_W533.md §4). As a CGI the patch changes nothing in effect.
# HOW IT OVERRIDES: OpenWrt's own precedence — `./scripts/feeds install` does not install a feed package whose source name
#   exists in the core tree ("Not overriding core package"), so on a fresh checkout feeds/luci's luci-base is never linked;
#   ⚠ a tree where it was ALREADY linked must run `./scripts/feeds uninstall luci-base` once, because include/scan.awk
#   prefers a package/feeds/ copy over a core one (gate 2il fails on the unpatched dispatcher if that happens).
# WHY THIS SHAPE: luci-base's Makefile resolves `../../luci.mk` and `../../NOTICE` against the make cwd and luci.mk reads
#   ${CURDIR}/{po,root,src,ucode,htdocs}; the two-level directory (modules/luci-base under package/luci-overrides, which
#   holds the luci.mk/NOTICE/LICENSE links) lets the FEED'S MAKEFILE be included unchanged. A feed `patches/` dir is not
#   an option: the feed is not tracked, and HOST_PATCH_DIR defaults to PATCH_DIR, so the patch would hit luci-base's host
#   build (po2lmo/jsmin, no ucode/) and fail. Here HOST_PATCH_DIR points at a directory that does not exist.
# VERSION: the version strings are computed IN THE FEED DIRECTORY with luci.mk's own recipe, so the package, its i18n
#   packages and LuCI's footer keep upstream's version (26.189.27935~5b95f7c today) instead of this repo's commit.
# DROP IT when upstream luci-base stops connecting at module load (grep '^let ubus = connect' in dispatcher.uc; or the
#   project moves to OpenWrt master — D24): delete package/luci-overrides/ and run `./scripts/feeds install luci-base`.
#

LUCI_BASE_FEED := $(TOPDIR)/feeds/luci/modules/luci-base
HOST_PATCH_DIR := $(CURDIR)/host-patches-none

# luci.mk's findrev / PKG_GITBRANCH, evaluated in the feed directory (luci.mk assigns these with ?=): the one recipe every
# luci-overrides package uses (W911: this Makefile kept its own copy of override-version.mk until then)
LUCI_OVERRIDE_FEED := $(LUCI_BASE_FEED)
include $(TOPDIR)/package/luci-overrides/override-version.mk

include $(LUCI_BASE_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
