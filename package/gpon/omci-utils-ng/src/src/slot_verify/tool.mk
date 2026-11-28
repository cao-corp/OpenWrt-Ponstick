# SPDX-License-Identifier: GPL-2.0-only
# src/slot_verify/tool.mk — `omng slot_verify`: a READ-ONLY verification of either flash slot (W840, TASKS #638 step 6; sv.h;
# document STATUS_SCHEMA.md §32). Included by the top Makefile; it only appends to TOOL_BINS / TOOL_TESTS. The applet is linked
# into omng by src/omng/tool.mk (OMNG_SRC_slot_verify): slot_inspect's decoders, flash_test's flash-map parser and flash_health's
# door parser are omng's SHARED copies (OMNG_FLASH_READERS, W852); the standalone builds below still link their own.
#
#   build/mips/slot_verify.sbx TEST ONLY: slot_verify.c with -DSV_SANDBOX — every path under the working directory (./dev/mtdN
#                              a regular file, the door's eccsr a file)
#   make test-slot_verify      sv_test.py: our newest EROFS image and stock2's squashfs written into fake slots; every file
#                              count and byte total against the host's own extraction (fsck.erofs / unsquashfs); the superblock
#                              CRC; a flipped bit in the kernel, the superblock, the root file system (what the walk alone sees,
#                              and that --compare always sees it); an erased slot; planted ECC events per region; the
#                              W25Q128; the slot resolution (running / free / N; an unknown running slot refused); the deadline;
#                              the plan's read-only proof (qemu -strace); the real applet's usage
#   make test-slot_verify-mutants  (in MUTANT_TESTS) sv_mutate.py: each mutant must make a NAMED check fail
.DEFAULT_GOAL := all

SV_DIR  := src/slot_verify
# the slot_verify applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_slot_verify := $(addprefix $(SV_DIR)/,slot_verify.c sv_core.c)   # the decoders: OMNG_FLASH_READERS
SV_INC  := -I$(SV_DIR) -Isrc/slot_inspect -Isrc/slot_inspect/xz-embedded -Isrc/flash_test -Isrc/flash_health -Isrc/common
SV_SRC  := $(OMNG_SRC_slot_verify) $(addprefix src/slot_inspect/,si_core.c si_sqfs.c si_erofs.c si_pkg.c si_xz.c) \
           src/flash_test/ft_core.c src/flash_health/fh_core.c src/common/omng_status.c src/common/omng_env.c
SV_DEPS := $(SV_DIR)/sv.h src/slot_inspect/si.h src/flash_test/ft.h src/flash_health/fh.h src/common/omng_env.h $(HDRS) \
           $(wildcard src/slot_inspect/xz-embedded/*.h src/slot_inspect/xz-embedded/*.c)
SV_WORK ?= $(abspath $(SCRATCH))/slot_verify

$(BM)/slot_verify.sbx: $(SV_SRC) $(SV_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(SV_INC) -DSV_SANDBOX $(LDSTATIC) -o $@ $(SV_SRC) $(BM)/libng.a

TOOL_BINS  += $(BM)/slot_verify.sbx
TOOL_TESTS += test-slot_verify

.PHONY: test-slot_verify test-slot_verify-mutants test-slot_verify-json
test-slot_verify: $(BM)/slot_verify.sbx $(BM)/omng $(BM)/slot_verify | $(SCRATCH)
	d=$(SV_WORK).$$$$; python3 $(SV_DIR)/test/sv_test.py --sbx $(abspath $(BM))/slot_verify.sbx \
	        --omng $(abspath $(BM))/omng --qemu $(QEMU) --stock2 $(SI_STOCK2) --ours $(SI_OURS) --hostbin $(SI_HOSTBIN) \
	        --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-slot_verify-mutants: $(BM)/libng.a | $(SCRATCH)
	d=$(SV_WORK).mut.$$$$; python3 $(SV_DIR)/test/sv_mutate.py --top $(abspath .) --work $$d \
	        --test-args "--qemu $(QEMU) --stock2 $(SI_STOCK2) --ours $(SI_OURS) --hostbin $(SI_HOSTBIN)"; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

test-status-json: test-slot_verify-json
test-slot_verify-json: status-json-stamp $(BM)/slot_verify.sbx | $(SCRATCH)
	d=$(SV_WORK).json.$$$$; python3 $(SV_DIR)/test/sv_test.py --json-only --sbx $(abspath $(BM))/slot_verify.sbx \
	        --qemu $(QEMU) --ours $(SI_OURS) --hostbin $(SI_HOSTBIN) --work $$d --status-json $(STATUS_JSON_DIR); \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
