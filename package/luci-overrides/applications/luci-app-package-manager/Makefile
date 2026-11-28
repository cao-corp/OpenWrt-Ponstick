#
# MA5671A port — OVERRIDE of the luci feed's luci-app-package-manager for its TRANSLATIONS only (2026-09-30, TASKS #506).
# WHAT: the feed's own package — its Makefile included unchanged, htdocs/ root/ and every po/<lang> a symlink into feeds/luci
#   — except po/ms and po/pt, which are OURS: the complete Malay and the European Portuguese (Portugal, AO1990) catalogues.
# WHY: LuCI's ms translates a few percent of this app; its pt mixes Brazilian and European forms. A second .lmo cannot correct
#   them: lmo.c loads every *.<lang>.lmo in readdir order and the server and the browser's translation dump resolve a duplicate
#   msgid differently (port_scoping/scripts/po_work.py), so the translation must be in this domain's own catalogue.
# HOW IT OVERRIDES: as modules/luci-base (see its Makefile): a core package named like a feed package wins once the feed's link
#   is gone (`./scripts/feeds uninstall luci-app-package-manager` in a tree where it was installed). Gate 2ix (po_work.py check) fails if a
#   language dir appears upstream and not here, or if ms/pt stop being complete.
# DROP IT when upstream's ms and pt are complete and European: delete this directory and `./scripts/feeds install luci-app-package-manager`.
#

LUCI_OVERRIDE_FEED := $(TOPDIR)/feeds/luci/applications/luci-app-package-manager
include $(TOPDIR)/package/luci-overrides/override-version.mk
include $(LUCI_OVERRIDE_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
