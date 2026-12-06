#
# MA5671A port — OVERRIDE of the luci feed's luci-mod-network for FLASH (W1439 part FS, 2026-12-01; the user: "it's worth saving
# flash wherever we can, as long as it does not impact performance in a negative way").
# WHAT: the feed's own package — its Makefile included unchanged, htdocs/ and root/ symlinks into feeds/luci — minus the pages this
#   board can never show, and minus the two Wi-Fi packages the feed's LUCI_DEPENDS hard-selects:
#   · Network → Wireless (view/network/wireless.js, its ucitrack file) and with it rpcd-mod-iwinfo + luci-lib-uqr (uqr.js draws the
#     Wi-Fi QR code of that page and nothing else): the kernel has no CONFIG_WLAN / CONFIG_WIRELESS and the stick no radio, no USB;
#   · Network → Switch (switch.js; needs /sbin/swconfig, which no package here installs) and Network → Switch/VLAN config
#     (switch-vlan.js + .css and tools/bridgevlan.js, which only switch-vlan.js requires): the kernel has no CONFIG_BRIDGE
#     (falcon/config-6.18), so no bridge device can exist, and the stick has no switch.
#   Their three menu nodes go with them (patches/001-…), so no menu entry points at a missing view.
# WHY THIS SHAPE: a `-pkg` in DEVICE_PACKAGES cannot unselect what a LUCI_DEPENDS selects (W1437 RAM §5), so the depends are
#   replaced here: `override` keeps the feed Makefile's own `LUCI_DEPENDS:=` from taking effect. The guard below stops the build
#   when upstream's list changes, so a dependency added upstream is never dropped silently — re-read it, then update both lines.
#   Files are dropped in luci.mk's per-package hook Build/Prepare/<name> (run after it copies htdocs/ root/ into the build
#   directory, before the patches): the feed's sources stay untouched and a feed update flows through. One fork of a feed module,
#   not a postinst of ours deleting another package's files: apk's own file list stays true.
# HOW IT OVERRIDES: as modules/luci-base (see its Makefile): a core package named like a feed package wins once the feed's link is
#   gone — `./scripts/feeds uninstall luci-mod-network` in a tree where it was installed (make_overlay_zip.sh's list includes it).
# MEASURED (r688's rootfs, the image's own mkfs.erofs options): this package and luci-mod-status's together −81,920 B of EROFS;
#   port_scoping/a4_specs/W1439_parts/FS.md.
# ⚠ CONFIG_BRIDGE is the likeliest kernel option router mode brings back (TASKS #519, the #613 options): the day it is on, take
#   switch-vlan.js, switch-vlan.css and tools/bridgevlan.js (and the Switch/VLAN config node) out of the list below and the patch.
# DROP IT when the board gains a radio: delete this directory and `./scripts/feeds install luci-mod-network`.
#

LUCI_OVERRIDE_FEED := $(TOPDIR)/feeds/luci/modules/luci-mod-network
include $(TOPDIR)/package/luci-overrides/override-version.mk

LUCI_OVERRIDE_UPSTREAM_DEPENDS := +luci-base +rpcd-mod-iwinfo +luci-lib-uqr
ifneq ($(strip $(shell sed -n 's/^LUCI_DEPENDS:=//p' $(LUCI_OVERRIDE_FEED)/Makefile)),$(LUCI_OVERRIDE_UPSTREAM_DEPENDS))
  $(error luci-mod-network: the feed's LUCI_DEPENDS is no longer "$(LUCI_OVERRIDE_UPSTREAM_DEPENDS)" — re-read it and update this override)
endif
override LUCI_DEPENDS := +luci-base

# Defined BEFORE the feed's Makefile: BuildPackage (at the end of luci.mk) $(eval)s the prepare recipe, expanding
# Build/Prepare — and this hook in it — right then; PKG_BUILD_DIR is set by that time, as luci.mk sets it before BuildPackage.
define Build/Prepare/luci-mod-network
	rm -f $(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/wireless.js \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/switch.js \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/switch-vlan.js \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/switch-vlan.css \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/tools/bridgevlan.js \
		$(PKG_BUILD_DIR)/root/usr/share/ucitrack/luci-mod-network-wireless.json
endef

include $(LUCI_OVERRIDE_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
