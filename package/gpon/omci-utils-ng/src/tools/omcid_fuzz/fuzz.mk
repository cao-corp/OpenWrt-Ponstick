# SPDX-License-Identifier: GPL-2.0-only
# tools/omcid_fuzz/fuzz.mk - TASKS #375: the fuzz / soak instruments of OUR omcid (README.md beside this file).
#
#   build/host/omcid_fuzz          the PURE-tier fuzzer (host, ASan + UBSan): src/omcid's PURE sources + rt's PURE sources
#   make test-omcid-fuzz-smoke     the four positive controls (asan / hang / leak / soft: each planted defect must be caught,
#                                  rc 1, reproducer saved) + a fixed-seed run of a few seconds (seed 375) - CI-sized
#   make test-omcid-fuzz-repro     every saved reproducer (repro/*.txt) must replay clean - FAILS while its defect is open
#   make test-omcid-fuzz-long      OMCID_FUZZ_SECONDS (default 600) over the three tracked stock2 templates, seed OMCID_FUZZ_SEED
#   make test-omcid-difffuzz       omcid_difffuzz.py: generated sequences through stock2's omcid AND ours (qemu, the exec-diff
#                                  harness's modules), every difference classified, UNEXPLAINED ones shrunk
#   make test-omcid-soak           omcid_soak.py: a recorded session N times through ours (qemu), RSS / fds per loop
# Read AFTER the top Makefile and src/omcid/tool.mk (OMCID_*, HOST_TEST_FL, PURE_SRC, BM/BH); included by the top Makefile
# (`-include tools/omcid_fuzz/fuzz.mk`). In TOOL_TESTS (orchestrator, 2026-10-14): the ~3-s smoke and the shrunk reproducers;
# -long / difffuzz / soak stay manual (minutes, and difffuzz needs the stock2 rootfs).
OFUZZ_DIR   := tools/omcid_fuzz
OFUZZ_TMPLS := src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini,src/omcid/test/fixtures/mibs/data_1v_8q.ini,src/omcid/test/fixtures/mibs/alu_voice_4g_8q.ini
OMCID_FUZZ_SECONDS  ?= 600
OMCID_FUZZ_SEED     ?= 1
OMCID_DIFFFUZZ_ARGS ?= --sequences 4 --frames 40
OMCID_SOAK_ARGS     ?= --loops 5
OFUZZ_STOCK2        ?= $(STOCK2_ROOT)

$(BH)/omcid_fuzz: $(OFUZZ_DIR)/omcid_fuzz.c $(OMCID_PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(OMCID_INC) -Isrc -o $@ $(OFUZZ_DIR)/omcid_fuzz.c $(OMCID_PURE_SRC) $(PURE_SRC)

.PHONY: omcid-fuzz-bin test-omcid-fuzz-smoke test-omcid-fuzz-repro test-omcid-fuzz-long test-omcid-difffuzz test-omcid-soak
omcid-fuzz-bin: $(BH)/omcid_fuzz

test-omcid-fuzz-smoke: $(BH)/omcid_fuzz
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_fuzz_smoke -- python3 $(OFUZZ_DIR)/fuzz_smoke.py \
	        --fuzz $(abspath $(BH)/omcid_fuzz) --out $(abspath $(SCRATCH))/omcid_fuzz_smoke

# the saved reproducers of findings (tools/omcid_fuzz/repro/*.txt): each must replay WITHOUT a fatal finding - FAILS while the
# defect it reproduces is open (the fix's acceptance test)
test-omcid-fuzz-repro: $(BH)/omcid_fuzz
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_fuzz_repro -- python3 $(OFUZZ_DIR)/fuzz_smoke.py \
	        --fuzz $(abspath $(BH)/omcid_fuzz) --out $(abspath $(SCRATCH))/omcid_fuzz_repro --repro $(OFUZZ_DIR)/repro

test-omcid-fuzz-long: $(BH)/omcid_fuzz
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_fuzz_long -- $(BH)/omcid_fuzz --seed $(OMCID_FUZZ_SEED) \
	        --seconds $(OMCID_FUZZ_SECONDS) --template $(OFUZZ_TMPLS) --out $(abspath $(SCRATCH))/omcid_fuzz_long

test-omcid-difffuzz: $(BM)/omcid_xdiff
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_difffuzz -- python3 $(OFUZZ_DIR)/omcid_difffuzz.py \
	        --stock2 $(OFUZZ_STOCK2) --cc $(CC) --ours $(abspath $(BM)/omcid_xdiff) \
	        --work $(abspath $(SCRATCH))/omcid_difffuzz $(OMCID_DIFFFUZZ_ARGS)

test-omcid-soak: $(BM)/omcid_xdiff
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/omcid_soak -- python3 $(OFUZZ_DIR)/omcid_soak.py \
	        --stock2 $(OFUZZ_STOCK2) --cc $(CC) --ours $(abspath $(BM)/omcid_xdiff) \
	        --work $(abspath $(SCRATCH))/omcid_soak $(OMCID_SOAK_ARGS)
TOOL_TESTS += test-omcid-fuzz-smoke test-omcid-fuzz-repro
