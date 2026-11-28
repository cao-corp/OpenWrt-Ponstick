# SPDX-License-Identifier: GPL-2.0-only
# src/flash_test/tool.mk — `omng flash_test plan|run|status`: erase and pattern-test the FREE flash slot, retire a slot whose flash
# fails (W840, TASKS #638 step 5; ft.h; document STATUS_SCHEMA.md §31). Included by the top Makefile; it only appends to
# TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_flash_test).
#
#   build/*/ft_test            unit tests of ft_core.c (host ASan/UBSan + MIPS under qemu): /proc/mtd, the command line's
#                              mtdparts=, mounts, every refusal rule on hand-written layouts, flash_bad's text, the patterns,
#                              the engine on an in-memory fake NOR with every fault, the exit code, the document
#   build/mips/flash_test.sbx  TEST ONLY: flash_test.c with -DFT_SANDBOX — the same program over a FILE flash (NOR semantics,
#                              the env inside it, the door's ECC status from the model) with faults and power cuts from ./ft_faults
#   make test-flash_test       unit + ft_sbx.py: the program under qemu — refusals (booted, committed, mtd0, mtd1, RAM boot, no
#                              mtdparts, retired, running slot invalid, busy), a passing slot, every fault class, a power cut
#                              after EVERY operation of a run (U-Boot's selection recomputed from the flash file each time:
#                              the running slot boots, nothing outside the slot changed, a re-run finishes), the env as U-Boot
#                              reads it, the status verb, the read-only plan (qemu -strace: no write)
#   make test-flash_test-rpc   ft_rpc.py: luci.gpon's FLASH-TEST block (flash_test_plan / _start / _status, slot_verify_start /
#                              _result) in the target ucode under qemu with a stub applet: argv, documents, bad arguments and
#                              injection, timeout, the slot_verify cycle, the ACL (start = write, the rest read)
#   make test-flash_test-mutants  (in MUTANT_TESTS) ft_mutate.py: each mutant must make a NAMED check fail; then ft_rpc.py --mutants
.DEFAULT_GOAL := all

FT_DIR  := src/flash_test
# the flash_test applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_flash_test := $(FT_DIR)/flash_test.c   # ft_core.c, fh_core.c: OMNG_FLASH_READERS
OMNG_FL_flash_test        := -DFLASH_TEST_MTD_WRITE=1
FT_INC  := -I$(FT_DIR) -Isrc/flash_health -Isrc/common
FT_DEPS := $(FT_DIR)/ft.h src/flash_health/fh.h src/common/omng_status.h src/common/omng_env.h $(HDRS)
FT_WORK ?= $(abspath $(SCRATCH))/flash_test
FT_SBX_SRC := $(OMNG_SRC_flash_test) $(FT_DIR)/ft_core.c src/flash_health/fh_core.c src/common/omng_status.c src/common/omng_env.c

$(BH)/ft_test: $(FT_DIR)/test/ft_test.c $(FT_DIR)/ft_core.c src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(FT_INC) -o $@ $< $(FT_DIR)/ft_core.c src/common/omng_status.c $(PURE_SRC)
$(BM)/ft_test: $(FT_DIR)/test/ft_test.c $(FT_DIR)/ft_core.c src/common/omng_status.c $(FT_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(FT_INC) $(LDSTATIC) -o $@ $< $(FT_DIR)/ft_core.c src/common/omng_status.c $(BM)/libng.a
$(BM)/flash_test.sbx: $(FT_SBX_SRC) $(FT_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(FT_INC) -DFT_SANDBOX -DOMNG_ENVSAFE_TEST_HOOKS $(LDSTATIC) -o $@ $(FT_SBX_SRC) $(BM)/libng.a

TOOL_BINS  += $(BH)/ft_test $(BM)/ft_test $(BM)/flash_test.sbx
TOOL_TESTS += test-flash_test

.PHONY: test-flash_test test-flash_test-unit test-flash_test-sbx test-flash_test-rpc test-flash_test-mutants test-flash_test-json
test-flash_test: test-flash_test-unit test-flash_test-sbx test-flash_test-rpc
test-flash_test-unit: $(BH)/ft_test $(BM)/ft_test
	$(BH)/ft_test
	$(QEMU) $(BM)/ft_test
# (a PER-RUN work dir: several agents run `make test` in this tree at once; removed when the run passed)
test-flash_test-sbx: $(BM)/flash_test.sbx $(BM)/omng $(BM)/flash_test | $(SCRATCH)
	d=$(FT_WORK).sbx.$$$$; python3 $(FT_DIR)/test/ft_sbx.py --sbx $(abspath $(BM))/flash_test.sbx \
	        --mips $(abspath $(BM))/flash_test --omng $(abspath $(BM))/omng --qemu $(QEMU) --work $$d; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
# luci.gpon's FLASH-TEST block (the rpcd methods; the block arrives with port_scoping/a4_specs/W840_inner_rpcd_flash_test.patch)
test-flash_test-rpc:
	d=$(FT_WORK).rpc.$$$$; python3 $(FT_DIR)/test/ft_rpc.py --plugin $(FH_LUCI_PLUGIN) --acl $(FH_LUCI_ACL) \
	        --root $(FH_UCODE_ROOT) --qemu $(QEMU) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-flash_test-mutants: $(BH)/ft_test $(BM)/flash_test.sbx $(BM)/libng.a | $(SCRATCH)
	d=$(FT_WORK).mut.$$$$; python3 $(FT_DIR)/test/ft_mutate.py --top $(abspath .) --work $$d \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(FT_INC)" --pure "$(PURE_SRC)" \
	        --mips-cc "$(CC) $(STATICFL) $(FT_INC) -DFT_SANDBOX -DOMNG_ENVSAFE_TEST_HOOKS $(LDSTATIC)" \
	        --mips-lib $(abspath $(BM))/libng.a --qemu $(QEMU) && \
	python3 $(FT_DIR)/test/ft_rpc.py --plugin $(FH_LUCI_PLUGIN) --acl $(FH_LUCI_ACL) --root $(FH_UCODE_ROOT) \
	        --qemu $(QEMU) --work $$d/rpc --mutants; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# the document of a sandbox run for common/tool.mk's `test-status-json`
test-status-json: test-flash_test-json
test-flash_test-json: status-json-stamp $(BM)/flash_test.sbx | $(SCRATCH)
	d=$(FT_WORK).json.$$$$; python3 $(FT_DIR)/test/ft_sbx.py --json-only --sbx $(abspath $(BM))/flash_test.sbx \
	        --qemu $(QEMU) --work $$d --status-json $(STATUS_JSON_DIR); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
