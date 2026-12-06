# SPDX-License-Identifier: GPL-2.0-only
# src/reboot_unit/tool.mk — the ONE reboot mechanism of omci-utils-ng (TASKS #543, W637): src/common/omng_reboot.{h,c} (linked
# by monitor, config_onu, sfp_i2c) and its applet `omng reboot_unit` (luci.gpon's `reboot` method). Included by the top
# Makefile; it only appends to TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk.
#
#   build/mips/reboot_unit            the applet (a symlink to omng)
#   build/mips/reboot_unit_test       TEST ONLY: the same two sources with -DOMNG_REBOOT_TEST_HOOKS (programs from
#                                     $OMNG_REBOOT_BIN, trigger $OMNG_REBOOT_SYSRQ, kernel log $OMNG_REBOOT_KMSG, syslog socket
#                                     $OMNG_REBOOT_LOG, --tick-ms)
#   build/mips/reboot_unit_test_m1..m3 the same with ONE step deleted from omng_reboot.c (m1: the watchdog stop, m2: sysrq-b,
#                                     m3: the kernel-log line naming the requester, TASKS #661)
#   make test-reboot                  test/reboot_test.py: the sequence under qemu with every primitive stubbed (order, the
#                                     20-s sysrq, ubus failing / offline, `reboot` failing, a halt that kills the process,
#                                     the delay, detachment, usage), each mutant must fail a case, and a static gate that the
#                                     SHIPPED objects reach it (omng.full and every standalone build define omng_reboot_start,
#                                     and no shipped program spawns `reboot -f` or kills pid 1 any more)
.DEFAULT_GOAL := all

RU_DIR  := src/reboot_unit
# the reboot_unit applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_reboot_unit := $(RU_DIR)/reboot_unit.c
RU_SRC  := $(OMNG_SRC_reboot_unit) src/common/omng_reboot.c src/common/omng_line.c
RU_DEPS := $(RU_SRC) $(BM)/libng.a
RU_WORK ?= $(abspath $(SCRATCH))/reboot_unit

$(BM)/reboot_unit_test: $(RU_DEPS) $(RU_DIR)/tool.mk
	$(CC) $(STATICFL) -Isrc/common -DOMNG_REBOOT_TEST_HOOKS $(LDSTATIC) -o $@ $(RU_SRC) $(BM)/libng.a

# a mutant = omng_reboot.c with the line carrying the marker deleted; refused (BROKEN PROBE) when the marker is not on exactly one line
define RU_MUTANT
$(BM)/reboot_unit_test_$(1): $(RU_DEPS) $(RU_DIR)/tool.mk | $(BM)/test
	@n=$$$$(grep -c '$(2)' src/common/omng_reboot.c); [ "$$$$n" = 1 ] || { echo "reboot mutant $(1): BROKEN PROBE: '$(2)' on $$$$n lines"; exit 2; }
	grep -v '$(2)' src/common/omng_reboot.c > $(BM)/test/omng_reboot_$(1).c
	$(CC) $(STATICFL) -Wno-unused-function -Isrc/common -DOMNG_REBOOT_TEST_HOOKS $(LDSTATIC) -o $$@ $(OMNG_SRC_reboot_unit) \
	      $(BM)/test/omng_reboot_$(1).c src/common/omng_line.c $(BM)/libng.a
endef
$(eval $(call RU_MUTANT,m1,watchdog_stop(who);))
$(eval $(call RU_MUTANT,m2,r = sysrq_b(who);))
$(eval $(call RU_MUTANT,m3,kmsg_note(who, why);))
$(eval $(call RU_MUTANT,m4,	line_leave(who);))

TOOL_BINS  += $(BM)/reboot_unit_test
# (the behaviour row runs reboot_test.py without its mutants; test-reboot-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-reboot test-reboot-mutants

.PHONY: test-reboot test-reboot-mutants
test-reboot-mutants: $(BM)/reboot_unit_test_m1 $(BM)/reboot_unit_test_m2 $(BM)/reboot_unit_test_m3 $(BM)/reboot_unit_test_m4
test-reboot test-reboot-mutants: $(BM)/reboot_unit_test $(BM)/omng $(BM)/omci_ngd $(BM)/omcid $(BM)/reboot_unit | $(SCRATCH)
	d=$(RU_WORK).$$$$; python3 $(RU_DIR)/test/reboot_test.py --bin $(abspath $(BM))/reboot_unit_test \
	        $(if $(filter %-mutants,$@),--mutant m1=$(abspath $(BM))/reboot_unit_test_m1 --mutant m2=$(abspath $(BM))/reboot_unit_test_m2 \
	        --mutant m3=$(abspath $(BM))/reboot_unit_test_m3 --mutant m4=$(abspath $(BM))/reboot_unit_test_m4,--no-mutants) \
	        --omng $(abspath $(BM))/omng --omcid $(abspath $(BM))/omcid --applet $(abspath $(BM))/reboot_unit --nm $(CROSS)nm --top $(abspath .) \
	        --qemu $(QEMU) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
