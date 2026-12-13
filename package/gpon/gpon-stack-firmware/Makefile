#
# gpon-stack-firmware — the vendor PE firmware blobs mod_onu requests at runtime (#325).
#
# ⚠ THE PREFIX IS MEASURED, NOT CONVENTIONAL:
#     lib/firmware/sfu/*.bin        mod_onu's GPE + TSE images.  `sfu/` is the ORACLE's prefix; the
#                                   4.5.0 `a2x/` duplicate tree was dropped (DEVIATIONS §G).
#     (lib/firmware/sfp_i2c_vpe.bin, the vendor's SFP EEPROM engine for VPE1, is NOT shipped since W915 (TASKS #658 D3, user
#     2026-10-25: "We only ship one thing"): the EEPROM engine is OURS, sfp_i2c_tc.bin, installed by kmod-gpon-sfp-i2c-drv, and
#     mod_sfp_i2c has no path that loads the vendor's — DEVIATIONS §G "one EEPROM engine".)
#     (lib/firmware/phy11g.bin, the GPHY firmware, is NOT shipped since 2026-10-04: the MA5671A has no copper PHY — its LAN
#     is the SGMII lane; DEVIATIONS §G "GPHY firmware not shipped".)
#   The files are installed BY NAME (W911): until then `$(CP) ./files/lib/firmware` copied the directory, and with it an
#   untracked empty lib/firmware/lantiq/ of this working tree into the image (no module asks for a lantiq/ name).
#   ⛔ Do not "tidy" these into one prefix.
#
# ⚠ NO RSTRIP OVERRIDE IS NEEDED HERE and that is deliberate rather than an omission:
#   scripts/rstrip.sh's find already excludes  -not -path \*/lib/firmware/\*  , so these seven blobs
#   are out of scope for stripping.
# DEPENDS: none but the target (W911, W904 F6): the CONSUMERS name this package — kmod-gpon-onu-drv (+gpon-stack-firmware, the
#   GPE / TSE images). Until W911 it was the other way round (this package DEPENDS on the kmods and DEFAULT y with them).
#
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-stack-firmware
PKG_VERSION:=7.5.1
PKG_RELEASE:=4
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=proprietary

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

define Package/gpon-stack-firmware
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Lantiq FALC ON GPON firmware blobs (GPE/TSE)
  DEPENDS:=@TARGET_lantiq_falcon
endef

define Package/gpon-stack-firmware/description
  falcon_gpe_fw.bin + tse0..tse5.bin (mod_onu, requested under the sfu/ prefix). The GPHY firmware
  (phy11g.bin) is not shipped: no copper PHY on this stick. The SFP EEPROM engine is not a vendor
  blob: kmod-gpon-sfp-i2c-drv builds and installs its own (sfp_i2c_tc.bin).
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Configure
endef

define Build/Compile
endef

define Package/gpon-stack-firmware/install
	$(INSTALL_DIR) $(1)/lib/firmware/sfu
	$(INSTALL_DATA) ./files/lib/firmware/sfu/falcon_gpe_fw.bin ./files/lib/firmware/sfu/tse0.bin ./files/lib/firmware/sfu/tse1.bin \
		./files/lib/firmware/sfu/tse2.bin ./files/lib/firmware/sfu/tse3.bin ./files/lib/firmware/sfu/tse4.bin \
		./files/lib/firmware/sfu/tse5.bin $(1)/lib/firmware/sfu/
endef

$(eval $(call BuildPackage,gpon-stack-firmware))
