# SPDX-License-Identifier: GPL-2.0-only
# src/gexdump/tool.mk — TASKS #589 (W761 §4, W790 §2): the `gexdump` GPE exception-dump tool (OUR musl
# re-derivation; the omng applet `gexdump`, its file list OMNG_SRC_gexdump below). This fragment builds the standalone test
# binaries the vendor exec-diff harness drives against the shipped uClibc `gexdump` ELF, from that list. Included by the top
# Makefile; appends to TOOL_BINS / VEXD_BINS / VEXD_ARGS only.
#
#   build/mips/gexdump_cli_test       gexdump.o + gexdump_sim.o (fake /dev/onu0 + fake AF_PACKET + fake clock),
#                                     linked -Wl,--wrap=ioctl + the gx_* seams: the "ours" side the harness runs
#                                     under qemu beside the vendor ELF (gexdump_shim.c).
#   build/mips/gexdump_cli_test_mut1  the same with -DGX_MUTANT_SKIP_RESTORE (ex_cfg_restore becomes a no-op): the
#                                     mutant that MUST make the gexdump controls FAIL — it proves the suite bites
#                                     (the write+restore axis, W761 §11.5).
#
# The harness is the top Makefile's test-vendor-exec-diff (--our-gexdump / --our-gexdump-mut1); isolated:
#   make -C omci-utils-ng test-vexd-only TOOL=gexdump
.DEFAULT_GOAL := all

GX_DIR   := src/gexdump
# the gexdump applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_gexdump := $(GX_DIR)/gexdump.c
# Only ioctl is wrapped (musl's, in libc.a — a cross-object reference). The AF_PACKET/clock seams are
# OMITTED from the test gexdump.o (-DGX_TEST_SEAMS) and DEFINED by gexdump_sim.o, so they bind cross-object.
GX_WRAPS := -Wl,--wrap=ioctl

$(BM)/obj/gexdump.o: $(OMNG_SRC_gexdump) | $(BM)/obj
	$(CC) $(STATICFL) -DGX_TEST_SEAMS -c $< -o $@
$(BM)/obj/gexdump_mut1.o: $(OMNG_SRC_gexdump) | $(BM)/obj
	$(CC) $(STATICFL) -DGX_TEST_SEAMS -DGX_MUTANT_SKIP_RESTORE -c $< -o $@
$(BM)/obj/gexdump_sim.o: $(GX_DIR)/gexdump_sim.c | $(BM)/obj
	$(CC) $(STATICFL) -c $< -o $@

$(BM)/gexdump_cli_test: $(BM)/obj/gexdump.o $(BM)/obj/gexdump_sim.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) $(GX_WRAPS) -o $@ $(BM)/obj/gexdump.o $(BM)/obj/gexdump_sim.o $(BM)/libng.a
$(BM)/gexdump_cli_test_mut1: $(BM)/obj/gexdump_mut1.o $(BM)/obj/gexdump_sim.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) $(GX_WRAPS) -o $@ $(BM)/obj/gexdump_mut1.o $(BM)/obj/gexdump_sim.o $(BM)/libng.a

TOOL_BINS += $(BM)/gexdump_cli_test $(BM)/gexdump_cli_test_mut1

# vendor_exec_diff (cases/gexdump.py): prerequisite binaries + --our-* flags, assembled by the top Makefile's
# test-vendor-exec-diff from every tool.mk's VEXD_BINS/VEXD_ARGS.
VEXD_BINS += $(BM)/gexdump_cli_test $(BM)/gexdump_cli_test_mut1
VEXD_ARGS += --our-gexdump $(abspath $(BM)/gexdump_cli_test) --our-gexdump-mut1 $(abspath $(BM)/gexdump_cli_test_mut1)
