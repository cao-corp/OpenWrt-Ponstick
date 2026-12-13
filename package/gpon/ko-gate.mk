# ko-gate.mk — included by the four packages that build a GPON .ko (gpon-onu-drv, gpon-optic-drv, gpon-sfp-i2c-drv, ltq-ifxos),
# after include $(INCLUDE_DIR)/package.mk.
#
# (W1455 KT, the owner 2026-12-06: "loadable module support can and should go. It's dead weight.") The shipped falcon kernel has
# no loadable-module support, and kbuild builds an external module only against a tree that has it. These .ko files are never
# installed (the drivers are linked into the kernel, W1455 BI2); they exist for the oracle gates. So they are built against the
# gate-only kernel tree target/linux/lantiq/Makefile makes beside the shipped one (gpon-ko-gate.sh: the same sources and .config,
# module support on).
#
# The gate tree's path must not reach the .ko: a kernel header's __FILE__ (ucopysize.h's WARN, in .rodata.str) and the debug
# information would carry ".../ko-gate/linux-<v>/..." where the .ko built against the shipped tree carried ".../linux-<v>/...".
# The two maps below give them the shipped tree's names (the same form kernel.mk's KCFLAGS gives the shipped tree: its iremap of
# BUILD_DIR for the macros, the absolute path in the debug information); they are added after KCFLAGS' own maps, and GCC applies
# the last matching map. Measured (W1455 KT): with them the six .ko files equal the ones built against the module-support kernel
# in every loaded section, the symbol and string tables included; only the build-id note and the DWARF file table (where
# module-common.c is listed) differ.
ifeq ($(CONFIG_TARGET_lantiq_falcon),y)
ifneq ($(wildcard $(KERNEL_BUILD_DIR)/ko-gate/linux-$(LINUX_VERSION)/.config),)
  KO_GATE_SHIPPED_DIR:=$(LINUX_DIR)
  LINUX_DIR:=$(KERNEL_BUILD_DIR)/ko-gate/linux-$(LINUX_VERSION)
  CONFIG_KERNEL_CFLAGS:="$(call qstrip,$(CONFIG_KERNEL_CFLAGS)) \
	$(call iremap,$(LINUX_DIR),$(patsubst $(BUILD_DIR)/%,$(notdir $(BUILD_DIR))/%,$(KO_GATE_SHIPPED_DIR))) \
	-fdebug-prefix-map=$(LINUX_DIR)=$(KO_GATE_SHIPPED_DIR)"
endif
endif
