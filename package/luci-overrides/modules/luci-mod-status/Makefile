#
# MA5671A port — OVERRIDE of the luci feed's luci-mod-status for FLASH (W1439 part FS, 2026-12-01; the user: "it's worth saving
# flash wherever we can, as long as it does not impact performance in a negative way").
# WHAT: the feed's own package — its Makefile included unchanged, htdocs/ root/ ucode/ symlinks into feeds/luci, and NO src/ —
#   minus what this board can never show, and minus the Wi-Fi packages the feed's LUCI_DEPENDS hard-selects:
#   · Status → Channel Analysis, Realtime Graphs → Wireless and the Overview's wireless section (channel_analysis.js, wireless.js,
#     include/60_wifi.js, svg/channel_analysis.svg, wireless.svg, wifirate.svg) and with them libiwinfo (+ libiwinfo-data) and
#     rpcd-mod-iwinfo: no radio, no CONFIG_WLAN / CONFIG_WIRELESS (luci-mod-network's override says the rest). The Overview no
#     longer waits for an iwinfo answer on its first paint (footstrap's fs-overview.js measured 60_wifi among the two slowest);
#   · the Overview's DSL section (include/50_dsl.js): no DSL line, no `dsl` ubus object;
#   · stock's Realtime Graphs tabs Load / Bandwidth / Connections (load.js, bandwidth.js, connections.js and their svg/), and
#     luci-bwc (src/, deliberately not linked: luci.mk builds and installs src/ only when the directory exists), the one program
#     their getRealtimeStats calls: Status → Realtime Graphs IS luci-app-gpon's view since #531 (menu.d/luci-peterpon-realtime.json),
#     and these tabs had no route left (that file hid them; it no longer needs to).
#   Their menu nodes and the ACL groups only they used go too (patches/001-…), so no menu entry points at a missing view.
#   Kept: everything else, the stock Realtime Graphs node itself (its title and order; luci-app-gpon's file gives it our action).
# WHY THIS SHAPE: luci-mod-network's override explains the `override` of LUCI_DEPENDS, its guard and the Build/Prepare hook.
#   PKG_BUILD_DEPENDS:=iwinfo stays as the feed sets it (luci.mk appends its host tools to that variable, so it cannot be
#   overridden here); it builds iwinfo's headers for a src/ we do not compile — build time only, nothing installed.
# HOW IT OVERRIDES: as modules/luci-base: `./scripts/feeds uninstall luci-mod-status` in a tree where the feed's was installed.
#   luci_takeover_check.py T3 fails the image if the feed's package ships instead (its Realtime tabs would be satisfied again).
# DROP IT when the board gains a radio: delete this directory and `./scripts/feeds install luci-mod-status`.
#

LUCI_OVERRIDE_FEED := $(TOPDIR)/feeds/luci/modules/luci-mod-status
include $(TOPDIR)/package/luci-overrides/override-version.mk

LUCI_OVERRIDE_UPSTREAM_DEPENDS := +luci-base +libiwinfo +rpcd-mod-iwinfo
ifneq ($(strip $(shell sed -n 's/^LUCI_DEPENDS:=//p' $(LUCI_OVERRIDE_FEED)/Makefile)),$(LUCI_OVERRIDE_UPSTREAM_DEPENDS))
  $(error luci-mod-status: the feed's LUCI_DEPENDS is no longer "$(LUCI_OVERRIDE_UPSTREAM_DEPENDS)" — re-read it and update this override)
endif
override LUCI_DEPENDS := +luci-base

# Defined BEFORE the feed's Makefile: BuildPackage (at the end of luci.mk) $(eval)s the prepare recipe, expanding
# Build/Prepare — and this hook in it — right then; PKG_BUILD_DIR is set by that time, as luci.mk sets it before BuildPackage.
LUCI_STATUS_RES = $(PKG_BUILD_DIR)/htdocs/luci-static/resources
define Build/Prepare/luci-mod-status
	rm -f $(LUCI_STATUS_RES)/view/status/channel_analysis.js \
		$(LUCI_STATUS_RES)/view/status/wireless.js \
		$(LUCI_STATUS_RES)/view/status/include/60_wifi.js \
		$(LUCI_STATUS_RES)/view/status/include/50_dsl.js \
		$(LUCI_STATUS_RES)/view/status/load.js \
		$(LUCI_STATUS_RES)/view/status/bandwidth.js \
		$(LUCI_STATUS_RES)/view/status/connections.js \
		$(LUCI_STATUS_RES)/svg/channel_analysis.svg \
		$(LUCI_STATUS_RES)/svg/wireless.svg \
		$(LUCI_STATUS_RES)/svg/wifirate.svg \
		$(LUCI_STATUS_RES)/svg/load.svg \
		$(LUCI_STATUS_RES)/svg/bandwidth.svg \
		$(LUCI_STATUS_RES)/svg/connections.svg
	rmdir --ignore-fail-on-non-empty $(LUCI_STATUS_RES)/svg
endef

include $(LUCI_OVERRIDE_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
