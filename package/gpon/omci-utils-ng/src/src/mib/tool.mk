# SPDX-License-Identifier: GPL-2.0-only
# src/mib/tool.mk — the MIB viewer's producer (TASKS #520; spec port_scoping/LUCI_MIB_VIEWER_SPEC_2026-10-01.md, document
# port_scoping/omci_utils/STATUS_SCHEMA.md §17): ucode, no build step except the `omng mib` applet (omng_mib.c, linked into omng by
# src/omng/tool.mk). Included by ../../Makefile; it only appends to TOOL_TESTS.
#
#   mib.uc        -> /usr/share/omci-ng/assist/mib.uc     (a script: loadfile(path)() = { build, key, share, list, text, … })
#   me751.json    -> /usr/share/omci-ng/assist/me751.json (omcid's own ME table: gen_me_table.py; the template sizes, the
#                                                          attributes meg does not print, the G.988 names)
#   omci_mib.uc   -> /usr/bin/omci_mib                    (--json | --text | --list, --share, --build, --key, --force; `omng mib`)
#
#   make test-mib           mib_test.py on the IMAGE's ucode under qemu-mips (MIB_ROOT): the sources match their
#                           generators, the secret set (W813/W815: mib.uc / pon_watch == omio.h's rule, tester_report >= it,
#                           compiled), the template reader on the captured stock2 MIB, the
#                           recorder's golden text, 8 scenarios (the real stock2 capture, both r599 testers' provisioning, a
#                           dangling pointer, pointers to what omcid stored (W1101), tables, canary secrets) through omcid's API on the image's ubusd, the same as
#                           omcid's TEXT (fake_mib.py through src/mib/test/fifo_pipe.sh) and the oracle (pipe_oracle.uc), sharing /
#                           list masks, the cache key and the lock, coverage, BROKEN PROBE, `omng mib` (~1 min)
#   make test-mib-mutants   every mutant of mib_test.py MUTANTS must make a named check fail (~1 min, in parallel)
#   make test-mib-peak      (TASKS #636) the producer's peak memory on the biggest tester MIB, every mode, through the API, under
#                           qemu (tools/guest_peak.py): guest anonymous memory <= 4.5 MiB (it was 5.4-8.3 MB before W822; ~1 min)
#   make test-mib-icount    the producer's own CPU cost per scenario (qemu instruction count; minutes)
#   make test-mib-update    rewrite me751.json and scenarios/*.json from their sources — READ THE DIFF
#   make test-mib-status    (TASKS #523) the secrets scenario document -> $(STATUS_JSON_DIR)/mib/ (a test-status-json producer)
.DEFAULT_GOAL := all

MIB_DIR   := src/mib
# the mib applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_mib              := src/mib/omng_mib.c
MIB_ROOT  ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq
MIB_ARGS   = --root $(MIB_ROOT) --omng-bin $(abspath $(BM)/omng)

TOOL_TESTS += test-mib test-mib-mutants test-mib-peak

.PHONY: test-mib test-mib-mutants test-mib-peak test-mib-icount test-mib-update
# (TASKS #672: the descriptor-table check test-model ran — omcid751_me.json is what stock2's omcid says — moved here with the
#  model's deletion; #514: the re-derived table goes to a per-run file, removed after the cmp)
MIB_STOCK2_OMCID ?= $(BIG)/unpacked/stock2/rootfs/opt/lantiq/bin/omcid
test-mib: $(BM)/omng | $(SCRATCH)
	@if [ -f "$(MIB_STOCK2_OMCID)" ]; then f=$(abspath $(SCRATCH))/omcid751_me.json.$$$$; \
	    python3 src/omcid/me_desc/medesc.py $(MIB_STOCK2_OMCID) --out $$f && \
	    cmp $$f src/omcid/me_desc/omcid751_me.json && \
	    echo "medesc: omcid751_me.json matches $(MIB_STOCK2_OMCID)"; rc=$$?; rm -f "$$f"; exit $$rc; \
	else echo "medesc: $(MIB_STOCK2_OMCID) absent — the descriptor table is not re-derived (NOT a pass of that clause)"; fi
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/mib -- env PON_WATCH_C=$(PON_WATCH_C) python3 $(MIB_DIR)/test/mib_test.py $(MIB_ARGS) \
	    --scratch $(abspath $(SCRATCH))/mib

test-mib-mutants: $(BM)/omng | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/mib_mut -- env PON_WATCH_C=$(PON_WATCH_C) python3 $(MIB_DIR)/test/mib_test.py $(MIB_ARGS) \
	    --scratch $(abspath $(SCRATCH))/mib_mut --mutants-only

test-mib-peak: $(BM)/omng | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/mib_peak -- python3 $(MIB_DIR)/test/mib_test.py $(MIB_ARGS) \
	    --scratch $(abspath $(SCRATCH))/mib_peak --peak

test-mib-icount: $(BM)/omng | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/mib_icount -- python3 $(MIB_DIR)/test/mib_test.py $(MIB_ARGS) \
	    --scratch $(abspath $(SCRATCH))/mib_icount --icount

# the ONE update of everything derived from the table and the scenarios: the ME table, the scenarios, and the page's fixture documents
# (the producer's output for each scenario — r683: scenarios regenerated alone left 7 stale fixtures for test-mib to find 50 min in)
test-mib-update: $(BM)/omng | $(SCRATCH)
	python3 $(MIB_DIR)/gen_me_table.py
	python3 $(MIB_DIR)/test/gen_mib_scenarios.py
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/mib -- python3 $(MIB_DIR)/test/mib_test.py $(MIB_ARGS) --scratch $(abspath $(SCRATCH))/mib --fixtures

# TASKS #523 (W746): mib.json is tool `mib` of the status schema. The secrets scenario's REAL document (+ the canaries that sit in
# its SECRET values) joins the status-json fixtures: test-status-json validates it, the strip tests strip it in both modes.
.PHONY: test-mib-status
test-status-json: test-mib-status
test-mib-status: | status-json-stamp
test-mib-status: $(BM)/omng | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/mib_status -- python3 $(MIB_DIR)/test/mib_test.py $(MIB_ARGS) \
	    --scratch $(abspath $(SCRATCH))/mib_status --status-json $(STATUS_JSON_DIR)
