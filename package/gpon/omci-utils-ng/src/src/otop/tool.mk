# SPDX-License-Identifier: GPL-2.0-only
# src/otop/tool.mk — TASKS #589 (W761 §12.5): the `otop` (optic top) batch front end (OUR musl re-derivation; the
# groups, -h, -v, the argv parser and the live display, over the shared src/top engine; the omng applet `otop`, its file list
# OMNG_SRC_otop below). This fragment builds the standalone test binaries the vendor exec-diff harness drives against the
# shipped uClibc `otop` ELF, from that list. Included by the top Makefile; appends to TOOL_BINS only.
#
#   build/mips/otop_cli_test       the applet (otop.o + top_core.o + otop_sim.o) linked with -Wl,--wrap=ioctl: the
#                                  "ours" side the harness runs under qemu beside the vendor ELF.
#   build/mips/otop_cli_test_mut1  the same with top_core -DTOP_MUTANT_PAGE_NOSPACE (the "Page: " header loses its
#                                  space): the mutant that MUST make the otop controls FAIL on stdout (W761 §11.5).
#                                  Also -DTOP_MUTANT_NO_QUIT (Ctrl-X / Ctrl-C ignored): the interactive quit row
#                                  (W858) MUST FAIL on it at any host load.
.DEFAULT_GOAL := all

OTOP_DIR  := src/otop
# the otop applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_otop := $(addprefix $(OTOP_DIR)/,otop.c otop_status.c otop_monitor.c otop_range.c otop_fusing.c otop_alarms.c \
                 otop_config.c)
OTOP_O        := $(patsubst $(OTOP_DIR)/%.c,$(BM)/obj/%.o,$(OMNG_SRC_otop))
OTOP_INC  := -Isrc/top -Isrc/otop
# the FORMATTED-group objects (the W761 §12.5 groups ported so far) + the shared helpers, linked into every otop test
# binary (status.o and monitor.o are listed separately so the mut2 (status dBm) / mut3 (monitor tia-gain) builds can
# swap in their float mutant objects). Add a group's .o here when its otop_*.c lands.

$(OTOP_O) $(BM)/obj/otop_common.o: $(BM)/obj/%.o: $(OTOP_DIR)/%.c | $(BM)/obj
	$(CC) $(STATICFL) $(OTOP_INC) -c $< -o $@
$(BM)/obj/otop_monitor_mut3.o: $(OTOP_DIR)/otop_monitor.c | $(BM)/obj
	$(CC) $(STATICFL) $(OTOP_INC) -DOTOP_MONITOR_MUTANT_TIA -c $< -o $@
$(BM)/obj/otop_core.o: src/top/top_core.c | $(BM)/obj
	$(CC) $(STATICFL) $(OTOP_INC) -c $< -o $@
$(BM)/obj/otop_core_mut1.o: src/top/top_core.c | $(BM)/obj
	$(CC) $(STATICFL) $(OTOP_INC) -DTOP_MUTANT_PAGE_NOSPACE -DTOP_MUTANT_NO_QUIT -c $< -o $@
# the status-formatter mutant (W761 §11.5 M5-style): a value scaled wrong by MORE than the §G float tolerance, so the
# float-aware comparison MUST still catch it (proves the comparison is not a float rubber-stamp).
$(BM)/obj/otop_status_mut2.o: $(OTOP_DIR)/otop_status.c | $(BM)/obj
	$(CC) $(STATICFL) $(OTOP_INC) -DOTOP_STATUS_MUTANT_DBM -c $< -o $@
$(BM)/obj/otop_sim.o: $(OTOP_DIR)/otop_sim.c src/top/top_sim.c | $(BM)/obj
	$(CC) $(STATICFL) $(OTOP_INC) -c $< -o $@

OTOP_LINK = $(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -o $@ $(filter %.o,$^) $(BM)/libng.a
OTOP_TAIL_O := $(BM)/obj/otop_sim.o $(BM)/obj/otop_common.o
$(BM)/otop_cli_test: $(OTOP_O) $(BM)/obj/otop_core.o $(OTOP_TAIL_O) $(BM)/libng.a
	$(OTOP_LINK)
$(BM)/otop_cli_test_mut1: $(OTOP_O) $(BM)/obj/otop_core_mut1.o $(OTOP_TAIL_O) $(BM)/libng.a
	$(OTOP_LINK)
$(BM)/otop_cli_test_mut2: $(call OBJ_SWAP,otop_status,otop_status_mut2,$(OTOP_O)) $(BM)/obj/otop_core.o $(OTOP_TAIL_O) $(BM)/libng.a
	$(OTOP_LINK)
$(BM)/otop_cli_test_mut3: $(call OBJ_SWAP,otop_monitor,otop_monitor_mut3,$(OTOP_O)) $(BM)/obj/otop_core.o $(OTOP_TAIL_O) $(BM)/libng.a
	$(OTOP_LINK)

TOOL_BINS += $(BM)/otop_cli_test $(BM)/otop_cli_test_mut1 $(BM)/otop_cli_test_mut2 $(BM)/otop_cli_test_mut3

# vendor_exec_diff (cases/otop.py): prerequisite binaries + --our-* flags, assembled by the top Makefile's
# test-vendor-exec-diff from every tool.mk's VEXD_BINS/VEXD_ARGS.
VEXD_BINS += $(BM)/otop_cli_test $(BM)/otop_cli_test_mut1 $(BM)/otop_cli_test_mut2 $(BM)/otop_cli_test_mut3
VEXD_ARGS += --our-otop $(abspath $(BM)/otop_cli_test) --our-otop-mut1 $(abspath $(BM)/otop_cli_test_mut1) \
             --our-otop-mut2 $(abspath $(BM)/otop_cli_test_mut2) --our-otop-mut3 $(abspath $(BM)/otop_cli_test_mut3)
