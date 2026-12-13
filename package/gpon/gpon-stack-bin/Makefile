#
# gpon-stack-bin — what is left of the vendor GPON userland, packaged (task #325), from the STOCK2 donor.
#
# ⛔ files/ HERE IS VENDOR CONTENT, WRITTEN BY port_scoping/scripts/stock2_payload.py AND BY NOTHING ELSE — never hand-edit it;
#    change the script and re-run it (it empties and re-writes files/ on every run).
#    Donor (user decision 2026-09-23): "stock2" = the developer's newest image,
#    huawei-ma5671a_new_busybox_kernel_19.07-squashfs.image (md5 704ae99e…), extracted to
#    unpacked/stock2/rootfs/. Every file is the donor's bytes except the scripts the script edits (stock2_payload.py SCRIPT_EDITS:
#    set_serial_number's usage text and a warning header on set_queue_buffer_cell_num, D34 / TASKS #618; reload_i2c.sh on
#    /etc/init.d/gpon, TASKS #657 B; and since TASKS #657 D1 every call by the vendor path made a bare name on the default
#    PATH). Dropped donor files: stock2_payload.py DROPPED_BIN (show_version.sh since W911); the vendor's image_version left
#    with TASKS #657 D1 (the image's identity is /etc/peterpon_release).
#
# ⭐ LAYOUT (TASKS #657 D1, W932; DEVIATIONS §G "OpenWrt layout"): stock2_payload.py PLACE puts each script in OpenWrt's layout —
#    files/usr/sbin (a command a person runs) or files/usr/libexec/omci-ng (a helper only a program runs: debug, the monitor's;
#    goi_store_uboot.sh, LuCI's). The vendor's /opt/lantiq/bin is not on the image: the compatibility symlink this recipe made
#    for every script (TASKS #657 D1 to r665) was removed by W941 (the user, 2026-10-27; gate 2kr).
#
# ⭐ SINCE TASKS #375's SWAP (2026-10-14) THIS PACKAGE CARRIES NO ELF — only stock2's helper SCRIPTS (debug,
#    gci_xml_table_dump.sh, goi_store_uboot.sh, what.sh, …). Every vendor program was replaced at
#    its path by package/gpon/omci-utils-ng (the omng applets — #463, #589 — and OUR omcid, #375; lib_hook's code lives in
#    our omcid, #608) or dropped (gpon_dti_agent r631, omci_usock_server #610), so the uClibc 0.9.33 world it used to carry (the vendor's /opt/lantiq/lib, /lib/ld-uClibc*, /etc/ld.so.cache and
#    its generator) is GONE (TASKS #608 item 3). stock2_payload.py refuses (rc 5) a donor ELF that would come back.
#    Record: port_scoping/USERLAND_PROVENANCE_2026-09-03.md §7 (the stock2 switch); DEVIATIONS §G "our omcid".
#
# RSTRIP:=: stays: OpenWrt's rstrip (include/package-pack.mk) would rewrite any ELF a future donor change brought back here,
#    destroying byte-identity silently (upstream precedent: package/firmware/linux-firmware). Harmless on scripts.
#
# ⚠ WHY $(CP) AND NOT $(INSTALL_BIN)/$(INSTALL_DATA): rules.mk CP = `cp -fpR` preserves mode and timestamps as the donor has them;
#   files/usr is exactly what stock2_payload.py writes (a script's own output, never a hand-made directory).
#
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-stack-bin
PKG_VERSION:=7.5.1
PKG_RELEASE:=8
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=proprietary

# Files-only package: no PKG_SOURCE, so the default Build/Prepare (which unpacks a tarball) must be
# replaced or the build dies at the unpack step.  Same shape as gpon-pon-watch.
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/gpon-stack-bin
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Lantiq GPON userland: the stock2 donor's helper scripts
  DEPENDS:=@TARGET_lantiq_falcon \
	+kmod-gpon-onu-drv +kmod-gpon-optic-drv +kmod-gpon-sfp-i2c-drv
  # (no DEFAULT since W911: omci-utils-ng, its consumer, selects it)
endef

define Package/gpon-stack-bin/description
  The vendor helper scripts of the stock2 donor image: the donor's bytes, some with corrected text, in /usr/sbin and
  /usr/libexec/omci-ng.
  Every vendor PROGRAM, omcid included, is replaced by omci-utils-ng; no uClibc is shipped.
  See port_scoping/USERLAND_PROVENANCE_2026-09-03.md.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Configure
endef

define Build/Compile
endef

define Package/gpon-stack-bin/install
	$(CP) ./files/usr $(1)/
endef

$(eval $(call BuildPackage,gpon-stack-bin))
