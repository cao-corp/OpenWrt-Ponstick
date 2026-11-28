# SPDX-License-Identifier: GPL-2.0-only
# src/us_grant/tool.mk — `omng us_grant [--window MS] [--no-split]`: the upstream the OLT grants this ONU, from OCTRLG's counters
# (TASKS #593; evidence + design: port_scoping/a4_specs/W769_593_bwmap_upstream_grant.md; document: STATUS_SCHEMA.md §21).
# Included by the top Makefile; it only appends to TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk
# (OMNG_SRC_us_grant).
#
#   build/*/ug_test           unit tests of ug_core.c (host ASan/UBSan + MIPS under qemu): parsers on a fibre capture's text,
#                             rates worked out by hand (a 400 Mbit/s full line, an idle grant), the PLATEAU rule (the live MEO
#                             shape with 10 % idle fill, unstable, the 850 per mille / 50 per mille / 3-bucket edges, a gap, the
#                             longest run, the open bucket), the strict 5 % tier,
#                             32-bit wraps, a stall, a counter reset, the line-rate bound, OCTRLG off, the PLOAM-state rule, the
#                             per-Alloc-ID split
#   build/mips/us_grant.sbx   TEST ONLY: us_grant.c with -DUG_SANDBOX — its views are ./sbx/octrlg.<n> (+ "t_us=" clock), status.0/1,
#                             tcont_grant; no sleeping
#   make test-us_grant        unit + ug_sbx.py: the program under qemu over synthetic sample series (every rate recomputed in
#                             Python from the series, independently of ug_core.c), irregular sampling, a wrap mid-window, the view
#                             vanishing mid-window, a signal mid-window ("interrupted", document still printed), the LIVE MEO
#                             capture test/fixtures/US_GRANT_live_r639_20261009.txt (the speed-test window must give the ~504
#                             Mbit/s cap, the idle baseline none, every sliding 20 s window either that cap or none), usage, the REAL
#                             program read-only by `qemu -strace` (O_RDONLY opens of the three /proc views only, no ioctl, no
#                             write but fd 1), `omng us_grant` dispatch, the golden schema
#   make test-us_grant-mutants  (in MUTANT_TESTS) ug_mutate.py: each mutant must make a NAMED check fail
#   make test-us_grant-json   a synthetic window's document (+ canaries) into the status-json fixtures (test-status-json)
.DEFAULT_GOAL := all

UG_DIR  := src/us_grant
# the us_grant applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_us_grant := $(addprefix $(UG_DIR)/,us_grant.c ug_core.c)
UG_INC  := -I$(UG_DIR) -Isrc/common
UG_DEPS := $(UG_DIR)/ug.h src/common/omng_status.h $(HDRS)
UG_WORK ?= $(abspath $(SCRATCH))/us_grant

$(BH)/ug_test: $(UG_DIR)/test/ug_test.c $(UG_DIR)/ug_core.c src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(UG_INC) -o $@ $< $(UG_DIR)/ug_core.c src/common/omng_status.c $(PURE_SRC)
$(BM)/ug_test: $(UG_DIR)/test/ug_test.c $(UG_DIR)/ug_core.c src/common/omng_status.c $(UG_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(UG_INC) $(LDSTATIC) -o $@ $< $(UG_DIR)/ug_core.c src/common/omng_status.c $(BM)/libng.a
$(BM)/us_grant.sbx: $(OMNG_SRC_us_grant) src/common/omng_status.c $(UG_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(UG_INC) -DUG_SANDBOX $(LDSTATIC) -o $@ $(OMNG_SRC_us_grant) \
	      src/common/omng_status.c $(BM)/libng.a

TOOL_BINS  += $(BH)/ug_test $(BM)/ug_test $(BM)/us_grant.sbx
TOOL_TESTS += test-us_grant test-us_grant-mutants

.PHONY: test-us_grant test-us_grant-unit test-us_grant-sbx test-us_grant-mutants test-us_grant-json
test-us_grant: test-us_grant-unit test-us_grant-sbx
test-us_grant-unit: $(BH)/ug_test $(BM)/ug_test
	$(BH)/ug_test
	$(QEMU) $(BM)/ug_test
# (a PER-RUN work dir: several agents run `make test` in this tree at once; removed when the run passed)
test-us_grant-sbx: $(BM)/us_grant.sbx $(BM)/omng $(BM)/us_grant | $(SCRATCH)
	d=$(UG_WORK).sbx.$$$$; python3 $(UG_DIR)/test/ug_sbx.py --sbx $(abspath $(BM))/us_grant.sbx \
	        --mips $(abspath $(BM))/us_grant --omng $(abspath $(BM))/omng --qemu $(QEMU) --work $$d; rc=$$?; \
	[ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-us_grant-mutants: $(BH)/ug_test $(BM)/us_grant.sbx $(BM)/omng $(BM)/libng.a | $(SCRATCH)
	d=$(UG_WORK).mut.$$$$; python3 $(UG_DIR)/test/ug_mutate.py --top $(abspath .) --work $$d \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(UG_INC)" --pure "$(PURE_SRC)" \
	        --mips-cc "$(CC) $(STATICFL) $(UG_INC) $(LDSTATIC)" --mips-lib $(abspath $(BM))/libng.a --qemu $(QEMU) \
	        --omng $(abspath $(BM))/omng; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# the document of a synthetic window (canaries planted in an input it must NOT echo) for common/tool.mk's `test-status-json`
test-status-json: test-us_grant-json
test-us_grant-json: status-json-stamp $(BM)/us_grant.sbx | $(SCRATCH)
	d=$(UG_WORK).json.$$$$; python3 $(UG_DIR)/test/ug_sbx.py --json-only --sbx $(abspath $(BM))/us_grant.sbx \
	        --qemu $(QEMU) --work $$d --status-json $(STATUS_JSON_DIR); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
