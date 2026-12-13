# Copyright (C) 2009-2012 OpenWrt.org
#
# This is free software, licensed under the GNU General Public License v2.
# See /LICENSE for more information.

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=ifxos
PKG_VERSION:=1.7.1
PKG_RELEASE:=5

UGW_VERSION=8.5.2.10
UGW_BASENAME=$(PKG_NAME)-ugw_$(UGW_VERSION)

PKG_SOURCE:=$(UGW_BASENAME).tar.bz2
PKG_BUILD_DIR:=$(KERNEL_BUILD_DIR)/$(UGW_BASENAME)
PKG_SOURCE_URL:=https://gitlab.com/prpl-foundation/intel/$(PKG_NAME)/-/archive/ugw_$(UGW_VERSION)/
PKG_HASH:=055a1f5eab0abfaac34ac7b1613b93ec341fe9ae8462cb11c36c2b0989ce0ca7
PKG_MAINTAINER:=John Crispin <john@phrozen.org>
PKG_LICENSE:=GPL-2.0 BSD-2-Clause
PKG_LICENSE_FILES:=LICENSE
PKG_EXTMOD_SUBDIRS:=src

PKG_FIXUP:=autoreconf
PKG_BUILD_FLAGS:=no-mold

include $(INCLUDE_DIR)/package.mk

define KernelPackage/ltq-ifxos
  SECTION:=sys
  CATEGORY:=Kernel modules
  SUBMENU:=Libraries
  TITLE:=Lantiq OS abstraction library
  DEPENDS:=@(TARGET_lantiq||TARGET_ipq40xx)
  FILES:=$(PKG_BUILD_DIR)/src/drv_ifxos.ko
  AUTOLOAD:=$(call AutoLoad,10,drv_ifxos)
endef

# Falcon builds drv_ifxos into vmlinux via CONFIG_FALCON_GPON_BUILTIN=y
define KernelPackage/ltq-ifxos/lantiq/falcon
  FILES:=
  AUTOLOAD:=
endef

MAKE_FLAGS += \
	$(KERNEL_MAKE_FLAGS)

# ⭐ -O2 PINNED FOR THE GPON DRIVERS (2026-09-23). The kernel is built -Os (CONFIG_KERNEL_CC_OPTIMIZE_FOR_SIZE — it cuts
#   the kernel's RAM footprint), and kbuild appends CFLAGS_MODULE AFTER the kernel's own -O level
#   ⚠ If the kernel is ever built -O2 again: KERNEL_CFLAGS needs -fno-tree-vectorize and THIS line needs
#   -ftree-vectorize -fvect-cost-model=very-cheap as well (the recipe and why: BOOT_BASELINE_2026-09-27.md §8, #482).
#   (scripts/Makefile.lib: `c_flags = … $(_c_flags) $(modkern_cflags)`), so this one variable keeps the module at -O2,
#   the level every gate and byte comparison against the oracle was calibrated on (and -mno-dsp below keeps the emission
#   those gates were written against).
#   Verified by comparing each rebuilt module's .text with the previous image's (STATUS.md, r543).
# ⛔ -mno-dsp FOR NOW (r548). `-mdsp -ffixed-ac1hi -ffixed-ac1lo -ffixed-ac2hi -ffixed-ac2lo -ffixed-ac3hi -ffixed-ac3lo`
#   is SAFE for these drivers — measured by recompiling every mod_onu + mod_optic object with GCC 15.3: 221 DSP indexed
#   loads, 0 accumulator ($ac1-$ac3, which belong to user programs), 0 SIMD, 149,094 -> 148,960 instructions (-0.09 %);
#   modules load after trap_init() sets Status.MX. r547 built it and its bless FAILED on instruments, not code: gates 2hc
#   and 2dy match zero stores only as `sw/sh $zero` (GCC now stores a register holding 0), 6au imm_diff and 6u-c ret_set
#   do not recognise a switch table dispatched with `lwx`. Re-enable (the flag string above) only together with those
#   instruments taught the -mdsp forms — never by loosening a gate. Plain -mdsp puts 6 accumulator instructions into
#   mod_onu (psm_total_counter_get); port_scoping/scripts/kernel_dsp_check.py (gate 2ht) fails any module that has one.
MAKE_FLAGS += CFLAGS_MODULE="-O2 -mno-dsp"

CONFIGURE_ARGS += \
	ARCH=$(LINUX_KARCH) \
	--enable-linux-26 \
	--enable-kernelbuild="$(LINUX_DIR)" \
	--enable-kernelincl="$(LINUX_DIR)/include" \
	--with-kernel-module

define Build/InstallDev
	$(INSTALL_DIR) $(1)/usr/{lib,include/ifxos}
	$(CP) $(PKG_BUILD_DIR)/src/include/* $(1)/usr/include/ifxos
	mkdir -p $(1)/usr/lib
	$(CP) $(PKG_BUILD_DIR)/src/.libs/libifxos.a $(1)/usr/lib/libifxos.a
endef

$(eval $(call KernelPackage,ltq-ifxos))
