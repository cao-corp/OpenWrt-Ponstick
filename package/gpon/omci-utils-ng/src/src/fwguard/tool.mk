# SPDX-License-Identifier: GPL-2.0-only
# src/fwguard/tool.mk — the OLT firmware guard (TASKS #485, 2026-09-28). Included by ../../Makefile.
# Three shell wrappers (mtd, fw_setenv, fw_printenv) that the image installs in /usr/libexec/omci-ng/guard/, FIRST in
# omcid's PATH only (omcid.sh), so an OLT-pushed software image is never written to flash nor committed in the U-Boot
# env while gpon.onu.olt_fw_guard is not '0'. Design and evidence: files/common.sh; port_scoping/isp_compat/ISP_COMPAT_REPORT.md §5.
#
#   make test-fwguard   17 scenarios under the host sh and the image's own static busybox (qemu), + 6 mutants
.DEFAULT_GOAL := all

FWGUARD_DIR := src/fwguard
FWGUARD_BB  ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq/bin/busybox

# (the behaviour row runs fwguard_test.py without its mutants; test-fwguard-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-fwguard test-fwguard-mutants

.PHONY: test-fwguard test-fwguard-mutants
test-fwguard test-fwguard-mutants:
	python3 $(FWGUARD_DIR)/test/fwguard_test.py $(if $(filter %-mutants,$@),--mutate) $(if $(wildcard $(FWGUARD_BB)),--target-busybox $(FWGUARD_BB))
