# SPDX-License-Identifier: GPL-2.0-only
# src/gtop/tool.mk — TASKS #589 (W761 §12.5): the `gtop` (ONU/GPE top) batch front end (OUR musl re-derivation; all
# groups, -h, -v, the argv parser and the live display with its driver keys, over the shared src/top engine; the omng applet
# `gtop`, its file list OMNG_SRC_gtop below). This fragment builds the standalone test binaries the vendor exec-diff harness
# drives against the shipped uClibc `gtop` ELF, from that list. Included by the top Makefile; appends to TOOL_BINS only.
#
#   build/mips/gtop_cli_test       the applet (gtop.o + top_core.o + gtop_sim.o) linked with -Wl,--wrap=ioctl.
#   build/mips/gtop_cli_test_mut1  the same with top_core -DTOP_MUTANT_NO_HDR_IOCTL (drops the per-group
#                                  FIO_GPE_SCE_STATUS_GET): the mutant that MUST make the gtop controls FAIL on the
#                                  ioctl-stream axis (W761 §11.5); and -DTOP_MUTANT_NO_QUIT (Ctrl-X / Ctrl-C ignored):
#                                  the interactive quit row (W858) MUST FAIL on it at any host load.
.DEFAULT_GOAL := all

GTOP_DIR  := src/gtop
# the gtop applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_gtop := $(addprefix $(GTOP_DIR)/,gtop.c gtop_fmt.c)
GTOP_O        := $(patsubst $(GTOP_DIR)/%.c,$(BM)/obj/%.o,$(OMNG_SRC_gtop))
GTOP_INC  := -Isrc/top -Isrc/otop

$(GTOP_O): $(BM)/obj/%.o: $(GTOP_DIR)/%.c | $(BM)/obj
	$(CC) $(STATICFL) $(GTOP_INC) -c $< -o $@
$(BM)/obj/gtop_core.o: src/top/top_core.c | $(BM)/obj
	$(CC) $(STATICFL) $(GTOP_INC) -c $< -o $@
$(BM)/obj/gtop_core_mut1.o: src/top/top_core.c | $(BM)/obj
	$(CC) $(STATICFL) $(GTOP_INC) -DTOP_MUTANT_NO_HDR_IOCTL -DTOP_MUTANT_NO_QUIT -DTOP_MUTANT_NO_CUSTOM_KEY -c $< -o $@
$(BM)/obj/gtop_sim.o: $(GTOP_DIR)/gtop_sim.c src/top/top_sim.c | $(BM)/obj
	$(CC) $(STATICFL) $(GTOP_INC) -c $< -o $@

GTOP_LINK = $(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -o $@ $(filter %.o,$^) $(BM)/libng.a -lpthread
$(BM)/gtop_cli_test: $(GTOP_O) $(BM)/obj/gtop_core.o $(BM)/obj/gtop_sim.o $(BM)/obj/otop_common.o $(BM)/libng.a
	$(GTOP_LINK)
$(BM)/gtop_cli_test_mut1: $(GTOP_O) $(BM)/obj/gtop_core_mut1.o $(BM)/obj/gtop_sim.o $(BM)/obj/otop_common.o $(BM)/libng.a
	$(GTOP_LINK)

TOOL_BINS += $(BM)/gtop_cli_test $(BM)/gtop_cli_test_mut1

# vendor_exec_diff (cases/gtop.py): prerequisite binaries + --our-* flags, assembled by the top Makefile's
# test-vendor-exec-diff from every tool.mk's VEXD_BINS/VEXD_ARGS.
VEXD_BINS += $(BM)/gtop_cli_test $(BM)/gtop_cli_test_mut1
VEXD_ARGS += --our-gtop $(abspath $(BM)/gtop_cli_test) --our-gtop-mut1 $(abspath $(BM)/gtop_cli_test_mut1)
