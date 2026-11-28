# SPDX-License-Identifier: GPL-2.0-only
# tools/omcid_coverage.mk — TASKS #375: the omcid coverage ledger (which of stock2's omcid behaviours we have not ported).
#
#   build/host/omcid_coverage_dump   OUR ME-class registry (every group's classes + the model fallbacks, every non-NULL hook
#                                    and action) printed as offsets for omcid_coverage.py to name with `nm`. Linked with
#                                    the PURE tier exactly like build/host/omcid_test (src/omcid/tool.mk). Never installed.
#   make test-omcid-coverage         the selftest (decoder vs objdump when the toolchain is built; mutant ledgers / record
#                                    table / model must fail), then the check against port_scoping/omcid_build/
#                                    COVERAGE_LEDGER.md: rc 1 = an unported stock2 item with no ledger verdict, or a stale /
#                                    duplicate / unknown-verdict row; rc 2 = BROKEN PROBE.
#   make omcid-coverage-report       every item, PORTED ones included (for a human).
#
# The stock2 ELF is found by the tool (unpacked/stock2/... in this tree or, from a git worktree, the main checkout);
# override with OMCID_COV_ARGS='--stock2 PATH'.
# Read AFTER the top Makefile and src/omcid/tool.mk (it needs OMCID_*, PURE_SRC, HOSTCC, HOST_TEST_FL, BH):
#   make -C omci-utils-ng -f Makefile -f tools/omcid_coverage.mk test-omcid-coverage
# or, once the top Makefile carries `-include tools/omcid_coverage.mk` after its `-include $(wildcard src/*/tool.mk)`,
#   make -C omci-utils-ng test-omcid-coverage
# --roots all (2026-10-15): EVERY function of the binary, not only the ME-record-reachable ones — the whole-binary wave closed the
# 240 items outside the records; the records scope alone had let the daemon infrastructure go unaccounted
OMCID_COV_ARGS ?= --roots all

$(BH)/omcid_coverage_dump: tools/omcid_coverage_dump.c $(OMCID_PURE_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(OMCID_INC) -o $@ tools/omcid_coverage_dump.c $(OMCID_PURE_SRC) $(PURE_SRC)

# part of `make test` (2026-10-15): the check had gone stale unnoticed while it ran only by hand (a row ported by the parity
# work kept the target red for a day); the bless runs it through the omci-utils-ng suite stamp
TOOL_TESTS += test-omcid-coverage

.PHONY: test-omcid-coverage omcid-coverage-report
test-omcid-coverage: $(BH)/omcid_coverage_dump
	python3 tools/omcid_coverage.py --registry-bin $(BH)/omcid_coverage_dump $(OMCID_COV_ARGS) --selftest
	python3 tools/omcid_coverage.py --registry-bin $(BH)/omcid_coverage_dump $(OMCID_COV_ARGS)

omcid-coverage-report: $(BH)/omcid_coverage_dump
	python3 tools/omcid_coverage.py --registry-bin $(BH)/omcid_coverage_dump $(OMCID_COV_ARGS) --all
