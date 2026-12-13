# SPDX-License-Identifier: GPL-2.0-only
#
# Copyright (C) 2007-2011 OpenWrt.org

include $(TOPDIR)/rules.mk

BOARD:=lantiq
BOARDNAME:=Lantiq
FEATURES:=squashfs
SUBTARGETS:=xrx200 xrx200_legacy xway xway_legacy falcon ase

KERNEL_PATCHVER:=6.18

define Target/Description
	Build firmware images for Lantiq SoC
endef

include $(INCLUDE_DIR)/target.mk

# Build the Falcon GPON drivers (drv_ifxos, mod_sfp_i2c, mod_optic, mod_onu*) into
# the kernel via patches-6.18/931 + gpon-builtin.sh (CONFIG_FALCON_GPON_BUILTIN=y),
# while keeping CONFIG_MODULES=y for netfilter/fw4 modules.
ifeq ($(SUBTARGET),falcon)
  GPON_BUILTIN_SRC := $(TOPDIR)/package/gpon/gpon-onu-drv $(TOPDIR)/package/gpon/gpon-optic-drv \
	$(TOPDIR)/package/gpon/gpon-sfp-i2c-drv $(TOPDIR)/package/kernel/lantiq/ltq-ifxos $(CURDIR)/gpon-builtin.sh
  KERNEL_MAKE_DEPENDS_modules += $(GPON_BUILTIN_SRC)
  KERNEL_MAKE_DEPENDS_image += $(GPON_BUILTIN_SRC)
  define GponBuiltin/Sync
	TARGET_CC_NOCACHE="$(TARGET_CC_NOCACHE)" TARGET_CROSS="$(TARGET_CROSS)" \
		$(CURDIR)/gpon-builtin.sh $(1) $(TOPDIR) $(LINUX_DIR) $(KERNEL_BUILD_DIR) $(DL_DIR)
  endef
  define Kernel/CompileModules
	$(call GponBuiltin/Sync,compile)
	$(call Kernel/CompileModules/Default)
  endef
  define Kernel/CompileImage
	$(call GponBuiltin/Sync,image)
	$(call Kernel/CompileImage/Default)
	$(call Kernel/CompileImage/Initramfs)
  endef
endif

$(eval $(call BuildTarget))
