# SPDX-License-Identifier: GPL-2.0-only
# src/onu_cli/tool.mk — TASKS #589 (W761 §12.4): the `onu` CLI front end (OUR musl re-derivation, the whole CLI and SCE dumps;
# the omng applet `onu`, its file list OMNG_SRC_onu below). This fragment builds the standalone test binaries the vendor
# exec-diff harness drives against the shipped uClibc `onu` ELF, from that list. Included by the top Makefile; appends to
# TOOL_BINS only.
#
#   build/mips/onu_cli_test       the applet (main stays main) + onu_sim.o (the fake /dev/onu0), linked with
#                                 -Wl,--wrap=ioctl: the "ours" side the harness runs under qemu beside the vendor ELF.
#   build/mips/onu_cli_test_mut1  the same with the CLI join's trailing space dropped (build/mips/test/cli_join_nospace.o,
#                                 the top Makefile: the one join is lib/gpon/cli_join.c since W917): the mutant that MUST make
#                                 the onu controls FAIL — it proves the suite bites (W761 §11.5 M1).
#
# The harness is the top Makefile's test-vendor-exec-diff (--our-onu / --our-onu-mut1).
.DEFAULT_GOAL := all

ONU_DIR   := src/onu_cli
# the onu applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_onu := $(addprefix $(ONU_DIR)/,onu_cli.c onu_sce.c)
ONU_O        := $(patsubst $(ONU_DIR)/%.c,$(BM)/obj/%.o,$(OMNG_SRC_onu))
$(ONU_O) $(BM)/obj/onu_sim.o: $(BM)/obj/%.o: $(ONU_DIR)/%.c | $(BM)/obj
	$(CC) $(STATICFL) -c $< -o $@
$(BM)/obj/onu_sce_scemut.o: $(ONU_DIR)/onu_sce.c | $(BM)/obj
	$(CC) $(STATICFL) -DONU_SCE_MUTANT -c $< -o $@

ONU_LINK = $(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -o $@ $(filter %.o,$^) $(BM)/libng.a
$(BM)/onu_cli_test: $(ONU_O) $(BM)/obj/onu_sim.o $(BM)/libng.a
	$(ONU_LINK)
$(BM)/onu_cli_test_mut1: $(ONU_O) $(BM)/obj/onu_sim.o $(BM)/test/cli_join_nospace.o $(BM)/libng.a
	$(ONU_LINK)
# onu_cli_test_scemut: the SCE generator built with -DONU_SCE_MUTANT (emits "0X" instead of "0x"); the SCE
# controls MUST catch it diverging from the vendor (W761 §11.5).
$(BM)/onu_cli_test_scemut: $(call OBJ_SWAP,onu_sce,onu_sce_scemut,$(ONU_O)) $(BM)/obj/onu_sim.o $(BM)/libng.a
	$(ONU_LINK)

TOOL_BINS += $(BM)/onu_cli_test $(BM)/onu_cli_test_mut1 $(BM)/onu_cli_test_scemut

# vendor_exec_diff (cases/onu.py): prerequisite binaries + --our-* flags, assembled by the top Makefile's
# test-vendor-exec-diff from every tool.mk's VEXD_BINS/VEXD_ARGS.
VEXD_BINS += $(BM)/onu_cli_test $(BM)/onu_cli_test_mut1 $(BM)/onu_cli_test_scemut
VEXD_ARGS += --our-onu $(abspath $(BM)/onu_cli_test) --our-onu-mut1 $(abspath $(BM)/onu_cli_test_mut1) \
             --our-onu-scemut $(abspath $(BM)/onu_cli_test_scemut)
