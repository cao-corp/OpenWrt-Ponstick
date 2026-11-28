# SPDX-License-Identifier: GPL-2.0-only
# src/qos_hw/tool.mk — `omng qos_hw`, the GPE QoS configuration read back (TASKS #498 phase 5, the hardware half;
# DESIGN_LIVE_PAGES_498.md §17.2). Included by the top Makefile; it only appends to TOOL_BINS / TOOL_TESTS. The applet itself is
# linked into omng by src/omng/tool.mk (OMNG_SRC_qos_hw). Notes: port_scoping/omci_utils/IMPL_QOS_HW.md
#
#   build/*/qh_test          unit tests of qh.c (host ASan/UBSan + MIPS under qemu): parsers, the verb gate, the walk's bounds
#                            and keep-rules against a synthetic GPE, errors (dead transport, missing field, driver refusal)
#   build/mips/qos_hw.sbx    TEST ONLY: qos_hw.c with -DNGD_SANDBOX — its device is ./dev/onu0.live, served by the live
#                            sampler's fake driver (src/omci_ngd/sandbox/live_sbx.py LiveDev)
#   make test-qos_hw         unit + qh_sbx.py (the program under qemu against the fake driver: golden schema with a canary,
#                            values, EVERY command received is a qh_verbs[] getter and none a never-list verb, the walk's exact
#                            command count, no device rc 2, the device vanishing mid-walk, usage rc 1, `omng qos_hw` dispatch)
#                            + test/qh_rpc.py (luci.gpon's QOS-HW block in the target's ucode under qemu, end to end through the
#                            real qos_hw.sbx: the answer, the 60 s cache, errors not cached, no_device, the ACL; + its mutants)
#                            + the mutants (test/qh_mutate.py: each must make a NAMED assertion fail; ~10 s, in parallel)
.DEFAULT_GOAL := all

QH_DIR  := src/qos_hw
# the qos_hw applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_qos_hw := $(QH_DIR)/qos_hw.c
QH_INC  := -I$(QH_DIR) -Isrc/common -Isrc/omci_ngd
QH_HDRS := $(QH_DIR)/qh.h src/common/omng_status.h src/omci_ngd/ngd_drv.h src/omci_ngd/ngd_live.h $(HDRS)
# the live sampler's never-list (ngd_live_verb_forbidden): qh_cmd refuses its verbs too; gc-sections drops the rest of the file
QH_NEVER := src/omci_ngd/ngd_live.c
QH_WORK ?= $(abspath $(SCRATCH))/qos_hw

$(BH)/qh_test: $(QH_DIR)/test/qh_test.c $(QH_DIR)/qh.c $(QH_NEVER) src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(QH_INC) -o $@ $< $(QH_DIR)/qh.c $(QH_NEVER) src/common/omng_status.c $(PURE_SRC)
$(BM)/qh_test: $(QH_DIR)/test/qh_test.c $(QH_DIR)/qh.c $(QH_NEVER) src/common/omng_status.c $(QH_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(QH_INC) $(LDSTATIC) -o $@ $< $(QH_DIR)/qh.c $(QH_NEVER) src/common/omng_status.c $(BM)/libng.a
$(BM)/qos_hw.sbx: $(OMNG_SRC_qos_hw) $(QH_DIR)/qh.c $(QH_DIR)/qh_main.c $(QH_NEVER) src/omci_ngd/ngd_drv.c src/common/omng_status.c \
                   $(QH_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(QH_INC) -DNGD_SANDBOX $(LDSTATIC) -o $@ $(OMNG_SRC_qos_hw) $(QH_DIR)/qh.c $(QH_DIR)/qh_main.c $(QH_NEVER) src/omci_ngd/ngd_drv.c \
	      src/common/omng_status.c $(BM)/libng.a

TOOL_BINS  += $(BM)/qh_test $(BM)/qos_hw.sbx
TOOL_TESTS += test-qos_hw

.PHONY: test-qos_hw test-qos_hw-unit test-qos_hw-sbx test-qos_hw-mutants test-qos_hw-rpc
# QH_BEHAVIOUR_TESTS: every part but the mutation run (the top Makefile's test-behaviour / test-mutants split, #512)
QH_BEHAVIOUR_TESTS := test-qos_hw-unit test-qos_hw-sbx test-qos_hw-rpc
test-qos_hw: $(QH_BEHAVIOUR_TESTS) test-qos_hw-mutants
test-qos_hw-unit: $(BH)/qh_test $(BM)/qh_test
	$(BH)/qh_test
	$(QEMU) $(BM)/qh_test
# the document (+ its canary) goes to the status-json fixtures (test-status-json validates it with every other tool's)
test-qos_hw-sbx: $(BM)/qos_hw.sbx $(BM)/omng $(BH)/qh_test | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(QH_WORK)/sbx -- \
	python3 $(QH_DIR)/test/qh_sbx.py --root $(QH_WORK)/sbx --bin $(abspath $(BM)/qos_hw.sbx) --omng $(abspath $(BM)/omng) \
	        --unit $(abspath $(BH)/qh_test) --keep-status $(STATUS_JSON_DIR)
test-qos_hw-mutants: $(BM)/libng.a
	$(SCRATCH_LOCK) --ex $(QH_WORK)/mut -- \
	python3 $(QH_DIR)/test/qh_mutate.py --top $(abspath .) --work $(QH_WORK)/mut \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(QH_INC)" --host-lib "$(QH_NEVER) src/common/omng_status.c $(PURE_SRC)" \
	        --mips-cc "$(CC) $(STATICFL) $(QH_INC) -DNGD_SANDBOX $(LDSTATIC)" \
	        --mips-lib "$(QH_NEVER) src/omci_ngd/ngd_drv.c src/common/omng_status.c $(abspath $(BM)/libng.a)" --qemu $(QEMU)
LUCI_GPON_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
test-qos_hw-rpc: $(BM)/qos_hw.sbx
	$(SCRATCH_LOCK) --ex $(QH_WORK)/rpc -- python3 $(QH_DIR)/test/qh_rpc.py --plugin $(LUCI_GPON_PLUGIN) --root $(UCODE_ROOT) --bin $(abspath $(BM)/qos_hw.sbx) \
	        --qemu $(QEMU) --work $(QH_WORK)/rpc --mutants
