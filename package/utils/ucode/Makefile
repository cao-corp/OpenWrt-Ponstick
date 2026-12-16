#
# Copyright (C) 2020-2021 Jo-Philipp Wich <jo@mein.io>
#
# This is free software, licensed under the GNU General Public License v2.
# See /LICENSE for more information.
#

include $(TOPDIR)/rules.mk

PKG_NAME:=ucode
PKG_RELEASE:=1

PKG_SOURCE_PROTO:=git
PKG_SOURCE_URL=https://github.com/ucode-lang/ucode.git
PKG_SOURCE_DATE:=2026-12-13
PKG_SOURCE_VERSION:=fda347dd78e9e5be0bc52ec64ee8b99103ee4cbe
PKG_MIRROR_HASH:=2364d0ef01f119365e003e84b8cf4ee92aef4cd97a4951fc2fdba7f9074b2712
PKG_MAINTAINER:=
PKG_LICENSE:=ISC

PKG_ABI_VERSION:=20261009
PKG_BUILD_DEPENDS:=libmd
HOST_BUILD_DEPENDS:=libjson-c/host

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/host-build.mk
include $(INCLUDE_DIR)/cmake.mk

CMAKE_OPTIONS += \
	-DSOVERSION=$(PKG_ABI_VERSION)

# MA5671A (#534, 2026-10-08): the interpreter and its modules at -O2 (MIPS16 kept). ucode's own BUILD_OPTIMIZE_SIZE appends -Os
# after the package flags, so it is switched off. Measured on the 400 MHz unit: interpreter operations 8-28 % faster (index -28 %,
# int() -22 %, call -18 %), LuCI's dispatcher time -5 %; MIPS32 builds executed MORE instructions (+13..21 %) and were not kept.
# libucode +34 KB stripped. DEVIATIONS §G "ucode -O2".
TARGET_CFLAGS += -O2
CMAKE_OPTIONS += -DBUILD_OPTIMIZE_SIZE=OFF

CMAKE_HOST_OPTIONS += \
	-DCMAKE_SKIP_RPATH=FALSE \
	-DCMAKE_INSTALL_RPATH="${STAGING_DIR_HOSTPKG}/lib"

ifeq ($(HOST_OS),Darwin)
  CMAKE_HOST_OPTIONS += \
	-DCMAKE_MACOSX_RPATH=1
else
  CMAKE_HOST_OPTIONS += \
	-DUSE_RPATH="${STAGING_DIR_HOSTPKG}/lib"
endif

CMAKE_HOST_OPTIONS += \
	-DFS_SUPPORT=ON \
	-DMATH_SUPPORT=ON \
	-DNL80211_SUPPORT=OFF \
	-DRESOLV_SUPPORT=OFF \
	-DRTNL_SUPPORT=OFF \
	-DSTRUCT_SUPPORT=ON \
	-DUBUS_SUPPORT=OFF \
	-DUCI_SUPPORT=OFF \
	-DULOOP_SUPPORT=OFF \
	-DDEBUG_SUPPORT=ON \
	-DLOG_SUPPORT=OFF \
	-DZLIB_SUPPORT=ON \
	-DDIGEST_SUPPORT=OFF \
	-DFFI_SUPPORT=OFF \
	-DNETADDR_SUPPORT=OFF \
	-DSERIAL_SUPPORT=OFF


define Package/ucode/default
  SUBMENU:=ucode
  SECTION:=lang
  CATEGORY:=Languages
  TITLE:=Tiny scripting and templating language
endef

define Package/ucode
  $(Package/ucode/default)
  DEPENDS:=+libucode
endef

define Package/ucode/description
 ucode is a tiny script interpreter featuring an ECMAScript oriented
 script language and Jinja-inspired templating.
endef


define Package/libucode
  $(Package/ucode/default)
  SUBMENU:=
  SECTION:=libs
  CATEGORY:=Libraries
  TITLE+= (library)
  ABI_VERSION:=$(PKG_ABI_VERSION)
  DEPENDS:=+libjson-c
  # MA5671A port (TASKS #534, W657; W682): the bytecode version this VM loads, and its loader revision (include/ucode-bytecode.mk).
  # Packages that ship precompiled ucode depend on the revision, so apk cannot replace this libucode with one that would refuse
  # or misrun their bytecode. ucode-bytecode-2 (revision 0) stays provided: r1 runs every r0 program unchanged (W682 §2).
  # This VM also loads UCODE_BYTECODE_VERSION_MIN, so packages built for it (ucode-bytecode-2r1) stay installable.
  PROVIDES:=@ucode-bytecode-$(UCODE_BYTECODE_VERSION_MIN) @ucode-bytecode-$(UCODE_BYTECODE_VERSION_MIN)r$(UCODE_BYTECODE_LOADER) \
	@ucode-bytecode-$(UCODE_BYTECODE_VERSION) @$(UCODE_BYTECODE_GUARD)
endef

define Package/libucode/description
 The libucode package provides the shared runtime library for the ucode interpreter.
endef

# 1: name
# 2: cmake symbol
# 3: depends
# 4: description
define UcodeModule
  UCODE_MODULES += ucode-mod-$(strip $(1))
  CMAKE_OPTIONS += -D$(strip $(2))=$(if $(CONFIG_PACKAGE_ucode-mod-$(strip $(1))),ON,OFF)
  PKG_CONFIG_DEPENDS += CONFIG_PACKAGE_ucode-mod-$(strip $(1))

 define Package/ucode-mod-$(strip $(1))
  $(Package/ucode/default)
  TITLE+= ($(strip $(1)) module)
  DEPENDS:=+ucode $(3)
 endef

 define Package/ucode-mod-$(strip $(1))/description
 $(strip $(4))
 endef

 define Package/ucode-mod-$(strip $(1))/install
	$(INSTALL_DIR) $$(1)/usr/lib/ucode
	$(INSTALL_BIN) $(PKG_INSTALL_DIR)/usr/lib/ucode/$(strip $(1)).so $$(1)/usr/lib/ucode/
 endef
endef


# MA5671A port (TASKS #534, W657): the version the bytecode packages declare must be the one this source writes and loads.
# W682: and the loader revision it provides must be one this source implements — revision 1 = upstream's export binding
# (lib.c uc_require_imports skips the exports of modules compiled into the loaded one; its comment is the marker).
define UcodeBytecode/CheckVersion
	grep -Eqx '#define UCODE_BYTECODE_VERSION[[:space:]]+0x0*$(UCODE_BYTECODE_VERSION)' $(1)/include/ucode/program.h && \
	grep -Eqx '#define UCODE_BYTECODE_VERSION_MIN[[:space:]]+0x0*$(UCODE_BYTECODE_VERSION_MIN)' $(1)/include/ucode/program.h || { \
		echo "ucode: include/ucode/program.h UCODE_BYTECODE_VERSION / _MIN are not $(UCODE_BYTECODE_VERSION) / $(UCODE_BYTECODE_VERSION_MIN) (include/ucode-bytecode.mk):" \
		     "update them there, then rebuild every package in UCODE_BYTECODE_PACKAGES" >&2; exit 1; }
	[ "$(UCODE_BYTECODE_LOADER)" = 1 ] && grep -q 'exports its own symbols last' $(1)/lib.c || { \
		echo "ucode: UCODE_BYTECODE_LOADER=$(UCODE_BYTECODE_LOADER) (include/ucode-bytecode.mk) is not implemented by this source:" \
		     "revision 1 needs lib.c uc_require_imports to bind a module's own exports" >&2; exit 1; }
endef
Hooks/Prepare/Post += UcodeBytecode/CheckVersion/Target
Hooks/HostPrepare/Post += UcodeBytecode/CheckVersion/Host
UcodeBytecode/CheckVersion/Target = $(call UcodeBytecode/CheckVersion,$(PKG_BUILD_DIR))
UcodeBytecode/CheckVersion/Host = $(call UcodeBytecode/CheckVersion,$(HOST_BUILD_DIR))

define Build/InstallDev
	$(INSTALL_DIR) $(1)/usr/lib $(1)/usr/include/ucode
	$(CP) $(PKG_INSTALL_DIR)/usr/include/ucode/*.h $(1)/usr/include/ucode/
	$(CP) $(PKG_INSTALL_DIR)/usr/lib/libucode.so* $(1)/usr/lib/
endef


define Package/ucode/install
	$(INSTALL_DIR) $(1)/usr/bin
	$(CP) $(PKG_INSTALL_DIR)/usr/bin/u* $(1)/usr/bin/
endef

define Package/libucode/install
	$(INSTALL_DIR) $(1)/usr/lib
	$(CP) $(PKG_INSTALL_DIR)/usr/lib/libucode.so.* $(1)/usr/lib/
endef


$(eval $(call UcodeModule, \
	debug, DEBUG_SUPPORT, +libubox +libucode, \
	The debug plugin module provides runtime debugging and introspection facilities.))

$(eval $(call UcodeModule, \
	ffi, FFI_SUPPORT, +libffi, \
	The ffi plugin module allows ucode scripts to call C functions in shared libraries through libffi.))

$(eval $(call UcodeModule, \
	fs, FS_SUPPORT, , \
	The filesystem plugin module allows interaction with the local file system.))

$(eval $(call UcodeModule, \
	log, LOG_SUPPORT, +libubox, \
	The log plugin module provides access to the syslog and libubox ulog APIs.))

$(eval $(call UcodeModule, \
	math, MATH_SUPPORT, , \
	The math plugin provides access to various <math.h> procedures.))

$(eval $(call UcodeModule, \
	netaddr, NETADDR_SUPPORT, , \
	The netaddr plugin provides IPv4, IPv6 and MAC address parsing and calculation.))

$(eval $(call UcodeModule, \
	nl80211, NL80211_SUPPORT, +libnl-tiny +libubox, \
	The nl80211 plugin provides access to the Linux wireless 802.11 netlink API.))

$(eval $(call UcodeModule, \
	resolv, RESOLV_SUPPORT, , \
	The resolv plugin implements simple DNS resolving.))

$(eval $(call UcodeModule, \
	rtnl, RTNL_SUPPORT, +libnl-tiny +libubox, \
	The rtnl plugin provides access to the Linux routing netlink API.))

$(eval $(call UcodeModule, \
	serial, SERIAL_SUPPORT, , \
	The serial plugin provides termios, modem control line and serial port configuration access.))

$(eval $(call UcodeModule, \
	socket, SOCKET_SUPPORT, , \
	The socket plugin provides access to IPv4, IPv6, Unix and packet socket APIs.))

$(eval $(call UcodeModule, \
	struct, STRUCT_SUPPORT, , \
	The struct plugin implements Python 3 compatible struct.pack/unpack functionality.))

$(eval $(call UcodeModule, \
	ubus, UBUS_SUPPORT, +libubus +libblobmsg-json, \
	The ubus module allows ucode template scripts to enumerate and invoke ubus procedures.))

$(eval $(call UcodeModule, \
	uci, UCI_SUPPORT, +libuci, \
	The uci module allows templates to read and modify uci configuration.))

$(eval $(call UcodeModule, \
	uloop, ULOOP_SUPPORT, +libubox, \
	The uloop module allows ucode scripts to interact with OpenWrt uloop event loop implementation.))

$(eval $(call UcodeModule, \
	digest, DIGEST_SUPPORT, , \
	The digest module allows ucode scripts to use libmd digests.))

$(eval $(call UcodeModule, \
	io, IO_SUPPORT, , \
	The io module allows direct file descriptor read/write (including non-blocking).))

$(eval $(call UcodeModule, \
	zlib, ZLIB_SUPPORT, +zlib, \
	The zlib module allows ucode scripts to de/compress gzip and zlib formats.))

$(eval $(call BuildPackage,libucode))
$(eval $(call BuildPackage,ucode))

$(foreach mod,$(UCODE_MODULES), \
	$(eval $(call BuildPackage,$(mod))))

$(eval $(call HostBuild))
