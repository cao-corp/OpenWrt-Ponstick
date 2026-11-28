# SPDX-License-Identifier: GPL-2.0-only
# src/vlan_hw/tool.mk — `omng vlan_hw`, the GPE's VLAN tables read back (TASKS #542, the VLAN view's hardware column;
# oracle evidence port_scoping/a4_specs/W642_gpe_vlan_tables.md). Included by the top Makefile; it only appends to TOOL_BINS /
# TOOL_TESTS. The applet itself is linked into omng by src/omng/tool.mk (OMNG_SRC_vlan_hw); its readers are the logger
# (pon_watch's slow tier) and the CLI — no rpcd method since W1011 (its page went with W983). Notes: W642 §5
#
#   build/*/vh_test          unit tests of vh.c (host ASan/UBSan + MIPS under qemu): the verb gate, the per-table row bounds, the
#                            rule decoder on synthesized rows (W642 §1), the walk against a synthetic GPE, errors
#   build/mips/vlan_hw.sbx   TEST ONLY: vlan_hw.c with -DNGD_SANDBOX — its device is ./dev/onu0.live (a fake driver)
#   make test-vlan_hw        unit + test/vh_sbx.py (the program under qemu against a fake driver whose rows are built from the
#                            spec's bit positions, the expected section decoded HERE by an independent Python decoder; golden
#                            schema with a canary; every command a vh_verbs[] getter in bounds; nodev / vanish / usage / omng)
#                            + the mutants
#                            (test/vh_mutate.py: each must make a NAMED assertion fail)
.DEFAULT_GOAL := all

VH_DIR  := src/vlan_hw
# the vlan_hw applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_vlan_hw := $(addprefix $(VH_DIR)/,vlan_hw.c vh.c)
VH_INC  := -I$(VH_DIR) -Isrc/qos_hw -Isrc/common -Isrc/omci_ngd
VH_HDRS := $(VH_DIR)/vh.h src/qos_hw/qh.h src/common/omng_status.h src/omci_ngd/ngd_drv.h src/omci_ngd/ngd_live.h $(HDRS)
# qh.c for the CLI reply parsers (qh_field / qh_errorcode / qh_words); ngd_live.c for the sampler's never-list
VH_LIB  := src/qos_hw/qh.c src/omci_ngd/ngd_live.c
VH_WORK ?= $(abspath $(SCRATCH))/vlan_hw

$(BH)/vh_test: $(VH_DIR)/test/vh_test.c $(VH_DIR)/vh.c $(VH_LIB) src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(VH_INC) -o $@ $< $(VH_DIR)/vh.c $(VH_LIB) src/common/omng_status.c $(PURE_SRC)
$(BM)/vh_test: $(VH_DIR)/test/vh_test.c $(VH_DIR)/vh.c $(VH_LIB) src/common/omng_status.c $(VH_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(VH_INC) $(LDSTATIC) -o $@ $< $(VH_DIR)/vh.c $(VH_LIB) src/common/omng_status.c $(BM)/libng.a
$(BM)/vlan_hw.sbx: $(OMNG_SRC_vlan_hw) $(VH_LIB) src/qos_hw/qh_main.c src/omci_ngd/ngd_drv.c src/common/omng_status.c $(VH_HDRS) \
                   $(BM)/libng.a
	$(CC) $(STATICFL) $(VH_INC) -DNGD_SANDBOX $(LDSTATIC) -o $@ $(OMNG_SRC_vlan_hw) $(VH_LIB) src/qos_hw/qh_main.c src/omci_ngd/ngd_drv.c \
	      src/common/omng_status.c $(BM)/libng.a

TOOL_BINS  += $(BM)/vh_test $(BM)/vlan_hw.sbx
# its document joins the status-json fixtures (test-status-json validates every tool's together; the strip tests read them)
test-status-json: test-vlan_hw-sbx
test-vlan_hw-sbx: | status-json-stamp
TOOL_TESTS += test-vlan_hw

.PHONY: test-vlan_hw test-vlan_hw-unit test-vlan_hw-sbx test-vlan_hw-mutants
VH_BEHAVIOUR_TESTS := test-vlan_hw-unit test-vlan_hw-sbx
test-vlan_hw: $(VH_BEHAVIOUR_TESTS) test-vlan_hw-mutants
test-vlan_hw-unit: $(BH)/vh_test $(BM)/vh_test
	$(BH)/vh_test
	$(QEMU) $(BM)/vh_test
test-vlan_hw-sbx: $(BM)/vlan_hw.sbx $(BM)/omng $(BH)/vh_test | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(VH_WORK)/sbx -- \
	python3 $(VH_DIR)/test/vh_sbx.py --root $(VH_WORK)/sbx --bin $(abspath $(BM)/vlan_hw.sbx) --omng $(abspath $(BM)/omng) \
	        --unit $(abspath $(BH)/vh_test) --keep-status $(STATUS_JSON_DIR)
test-vlan_hw-mutants: $(BM)/libng.a $(BM)/omng
	$(SCRATCH_LOCK) --ex $(VH_WORK)/mut -- \
	python3 $(VH_DIR)/test/vh_mutate.py --top $(abspath .) --work $(VH_WORK)/mut \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(VH_INC)" --host-lib "$(VH_LIB) src/common/omng_status.c $(PURE_SRC)" \
	        --mips-cc "$(CC) $(STATICFL) $(VH_INC) -DNGD_SANDBOX $(LDSTATIC)" \
	        --mips-lib "$(VH_LIB) src/omci_ngd/ngd_drv.c src/common/omng_status.c $(abspath $(BM)/libng.a)" --qemu $(QEMU)
