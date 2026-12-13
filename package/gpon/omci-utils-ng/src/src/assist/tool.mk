# SPDX-License-Identifier: GPL-2.0-only
# src/assist/tool.mk — the Connection Assistant, part P3: the diagnoser and the fixes (TASKS #486). Included by ../../Makefile.
# ucode, no build step: the files are installed as they are (port_scoping/isp_compat/IMPL_P3_ASSIST.md §8):
#   src/assist/diagnose.uc     -> /usr/share/omci-ng/assist/diagnose.uc   (0644)
#   src/assist/fixes.uc        -> /usr/share/omci-ng/assist/fixes.uc      (0644)
#   src/assist/mem_admit.uc    -> /usr/share/omci-ng/assist/mem_admit.uc  (0644)
#   src/assist/omci_assist.uc  -> /usr/bin/omci_assist                    (0755)
# Contract: port_scoping/isp_compat/DESIGN_COMPAT_ASSISTANT.md §4; codes the page translates: src/assist/CODES.md.
# TASKS #672 (W974): the services are omcid's Service Map (/var/run/omci-ng/service_map.json, STATUS_SCHEMA §39); the engine's
# automatic tier (engine.uc), the provider profiles (profiles.uc), the per-OLT memory (memory.uc) and every fix that wrote a rules
# file are deleted — a fix is a setting change.
#
#   make test-assist           the TARGET ucode (the image rootfs's /usr/bin/ucode) under qemu -cpu 34Kf: one fixture document
#                              set per stage code and finding against golden assist.json files, the wording standard, the
#                              CLI, junk inputs (never an exception), apply/undo round trips in a sandbox, the attempt counter
#                              (group `refusals` = every refusal in src/assist carries a non-empty `error`, read from the sources +
#                              checked on every result the other groups see; a value equal to the stored one = `unchanged`;
#                              group `trace` = the C reading of the recording `omci_trace --assist` held to trace_norm;
#                              group `journal` = the identity fixes through THIS tree's journal in the agent test's box: kept /
#                              undone by its revert timer — W1334 part R2a)
#   make test-assist-mutants   every signature and safety rule is load-bearing: each mutant must fail assist_test.py (on
#                              tools/mutlib.py since TASKS #834 part BL7: the mutants side by side, each run ending at its first
#                              failing check, the check that caught it last time judged first)
#   make test-assist-golden    rewrite test/golden/*.json from the current code (review the diff before committing it)
.DEFAULT_GOAL := all

ASSIST_DIR    := src/assist
ASSIST_ROOTFS ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq

TOOL_TESTS += test-assist test-assist-mutants

.PHONY: test-assist test-assist-mutants test-assist-golden
ASSIST_TRACE_ARGS = --trace-cli $(abspath $(BM)/omci_trace) --mkring $(abspath $(BM)/trace_mkring) \
                    --corpus $(abspath $(TRACE_ASSIST_CORPUS)) --omng $(abspath $(BM)/omng)
# (omng: group fixes — the sandbox's config_onu hands key_check, THE option validator the asks call, to it (W1026); the library
# build/personas.json: assist_test.py's iop_answers reads it, and a fresh tree has none)
test-assist: $(BM)/omci_trace $(BM)/trace_mkring $(BM)/omng | $(SCRATCH) $(B)/personas.json
	python3 $(ASSIST_DIR)/test/assist_test.py --rootfs $(ASSIST_ROOTFS) $(ASSIST_TRACE_ARGS)

test-assist-mutants: $(BM)/omci_trace $(BM)/trace_mkring $(BM)/omng | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/assist_mut -- python3 $(ASSIST_DIR)/test/mutate_assist.py \
	        --work $(abspath $(SCRATCH))/assist_mut

test-assist-golden: | $(SCRATCH)
	python3 $(ASSIST_DIR)/test/assist_test.py --rootfs $(ASSIST_ROOTFS) --update-golden
