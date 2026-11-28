ARCH:=mips
SUBTARGET:=falcon
BOARDNAME:=Falcon
# (2026-09-23) no `nand`: the only device this tree builds (huawei_ma5671a since #541, the generic lantiq_falcon-sfp
# through r605) is SPI-NOR; the feature
# made base-files/fstools select ubi-utils and enabled a ubihealthd service for a flash that has no UBI.
# ⚠ Re-add it before building lantiq_easy98000-nand.
FEATURES+=source-only
CPU_TYPE:=24kc
# OUR package architecture (user decision 2026-10-14, DECISIONS D33 / TASKS #609; DEVIATIONS §G "own package arch"): the image's
# userland is NOT a mips_24kc build — CONFIG_TARGET_OPTIMIZATION adds -mtune=34kc -mdsp, and include/package.mk links every
# package max-page-size=16384 for this target's 16 KiB-page kernel (#553). Upstream's mips_24kc packages are linked 4096 and
# crash here (measured on the spare: SIGFPE), so apk must never mix them in: a distinct arch name makes it refuse them. CPU_TYPE
# stays 24kc, so the toolchain, build_dir and staging_dir paths do not move. include/target.mk reads ARCH_PACKAGES as-is.
ARCH_PACKAGES:=mips_34kc_16k

DEFAULT_PACKAGES+= kmod-leds-gpio \
	kmod-gpio-button-hotplug

define Target/Description
	Lantiq Falcon
endef
