# SPDX-License-Identifier: GPL-2.0-only
# src/mgmt_probe/tool.mk — `omng mgmt_probe [--window MS] [--vlan N] [--dev NAME] [--iface NAME] [--json]`: does the
# management-VLAN IP-host path work, and if not, which side is at fault (TASKS #604; evidence + design:
# port_scoping/a4_specs/W779_cpu_bridge_port_datapath.md; document: STATUS_SCHEMA.md §22). Included by the top Makefile;
# it only appends to TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_mgmt_probe).
#
#   build/*/mp_test           unit tests of mp_core.c (host ASan/UBSan + MIPS under qemu): the /proc/net/dev parser (the
#                             right-justified name, the 16 columns, a short/garbled row, a device not present), the PLOAM-state
#                             parser, every verdict and its a/b diagnosis (snapshot and window), the counter selection
#   build/mips/mgmt_probe.sbx TEST ONLY: mgmt_probe.c with -DMP_SANDBOX — its inputs are ./sbx/net_dev.<n> (+ "t_ms=" clock),
#                             status, carrier, ifaddr, mgmt_vlan; no sleeping; a "signal=N" line raises signal N after the read
#   make test-mgmt_probe      unit + mp_sbx.py: the program under qemu over synthetic inputs (every verdict recomputed in Python
#                             from the inputs, independently of mp_core.c), a window with arrivals / with none / torn, a signal
#                             mid-window ("interrupted", document still printed), off-fibre (O1 → not_o5), no netdev, the REAL
#                             program read-only by `qemu -strace` (O_RDONLY opens only; the socket is SIOCGIF* read-only;
#                             no write but fd 1), usage, `omng mgmt_probe` dispatch, the human summary, the golden schema
#   make test-mgmt_probe-mutants  (in MUTANT_TESTS) mp_mutate.py: each mutant must make a NAMED check fail
#   make test-mgmt_probe-json a synthetic document (+ canaries) into the status-json fixtures (test-status-json)
.DEFAULT_GOAL := all

MP_DIR  := src/mgmt_probe
# the mgmt_probe applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_mgmt_probe := $(addprefix $(MP_DIR)/,mgmt_probe.c mp_core.c)
MP_INC  := -I$(MP_DIR) -Isrc/common
MP_DEPS := $(MP_DIR)/mp.h src/common/omng_status.h $(HDRS)
MP_WORK ?= $(abspath $(SCRATCH))/mgmt_probe

$(BH)/mp_test: $(MP_DIR)/test/mp_test.c $(MP_DIR)/mp_core.c src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(MP_INC) -o $@ $< $(MP_DIR)/mp_core.c src/common/omng_status.c $(PURE_SRC)
$(BM)/mp_test: $(MP_DIR)/test/mp_test.c $(MP_DIR)/mp_core.c src/common/omng_status.c $(MP_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(MP_INC) $(LDSTATIC) -o $@ $< $(MP_DIR)/mp_core.c src/common/omng_status.c $(BM)/libng.a
$(BM)/mgmt_probe.sbx: $(OMNG_SRC_mgmt_probe) src/common/omng_status.c $(MP_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(MP_INC) -DMP_SANDBOX $(LDSTATIC) -o $@ $(OMNG_SRC_mgmt_probe) \
	      src/common/omng_status.c $(BM)/libng.a

TOOL_BINS  += $(BH)/mp_test $(BM)/mp_test $(BM)/mgmt_probe.sbx
TOOL_TESTS += test-mgmt_probe test-mgmt_probe-mutants

.PHONY: test-mgmt_probe test-mgmt_probe-unit test-mgmt_probe-sbx test-mgmt_probe-mutants test-mgmt_probe-json
test-mgmt_probe: test-mgmt_probe-unit test-mgmt_probe-sbx
test-mgmt_probe-unit: $(BH)/mp_test $(BM)/mp_test
	$(BH)/mp_test
	$(QEMU) $(BM)/mp_test
# (a PER-RUN work dir: several agents run `make test` in this tree at once; removed when the run passed)
test-mgmt_probe-sbx: $(BM)/mgmt_probe.sbx $(BM)/omng $(BM)/mgmt_probe | $(SCRATCH)
	d=$(MP_WORK).sbx.$$$$; python3 $(MP_DIR)/test/mp_sbx.py --sbx $(abspath $(BM))/mgmt_probe.sbx \
	        --mips $(abspath $(BM))/mgmt_probe --omng $(abspath $(BM))/omng --qemu $(QEMU) --work $$d; rc=$$?; \
	[ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-mgmt_probe-mutants: $(BH)/mp_test $(BM)/mgmt_probe.sbx $(BM)/omng $(BM)/libng.a | $(SCRATCH)
	d=$(MP_WORK).mut.$$$$; python3 $(MP_DIR)/test/mp_mutate.py --top $(abspath .) --work $$d \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(MP_INC)" --pure "$(PURE_SRC)" \
	        --mips-cc "$(CC) $(STATICFL) $(MP_INC) $(LDSTATIC)" --mips-lib $(abspath $(BM))/libng.a --qemu $(QEMU) \
	        --omng $(abspath $(BM))/omng; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# the document of a synthetic probe (canaries planted in an input it must NOT echo) for common/tool.mk's `test-status-json`
test-status-json: test-mgmt_probe-json
test-mgmt_probe-json: status-json-stamp $(BM)/mgmt_probe.sbx | $(SCRATCH)
	d=$(MP_WORK).json.$$$$; python3 $(MP_DIR)/test/mp_sbx.py --json-only --sbx $(abspath $(BM))/mgmt_probe.sbx \
	        --qemu $(QEMU) --work $$d --status-json $(STATUS_JSON_DIR); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
