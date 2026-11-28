# SPDX-License-Identifier: GPL-2.0-only
# src/optic/tool.mk — TASKS #589 (W761 §12.6, W792): the vendor `optic` program (OUR musl re-derivation). This
# fragment builds ONLY the standalone test binaries the vendor exec-diff harness drives against the shipped uClibc
# `optic` ELF. The applet IS in src/omng/tool.mk OMNG_APPLETS and the vendor ELF IS dropped (config_apply/config_save
# in optic_cal.c + the daemon modes have landed — #589 complete).
# Included by the top Makefile; appends to TOOL_BINS only.
#
#   build/mips/optic_cli_test       the applet (main stays main) + optic_cal.o + optic_sim.o (the fake /dev/optic0),
#                                   linked -Wl,--wrap=ioctl: the "ours" side the harness runs under qemu beside
#                                   the vendor ELF across the CLI / -v / -t / -d / option / usage cases.
#   build/mips/optic_cli_test_mut1  the same with the CLI join's trailing space dropped (build/mips/test/cli_join_nospace.o,
#                                   the one join, lib/gpon/cli_join.c, W917): the mutant that MUST make the optic controls
#                                   FAIL — it proves the suite bites.
#   build/mips/optic_cli_test_mut2  the laser-table mutant (-DOPTIC_MUTANT_TABLE); build/mips/optic_cli_test_mut3 the
#                                   no-stop mutant (-DOPTIC_MUTANT_NOSTOP, W859) — each MUST be caught by its control.
#   build/mips/optic_cli_test_mut4  RV3: config_save's laser CSV written IN PLACE again (optic_sim.c -DOPTIC_SIM_INPLACE, linked
#                                   -Wl,--wrap=io_replace_file) — cases/optic.py control_config_save_atomic MUST catch it.
#   Every optic test binary is linked -Wl,--wrap=rename too: optic_sim.c's reset fixture (/fix/reset_in_write) kills the
#   program at config_save's rename (a reset inside the write); without the fixture the rename is the real one.
#
# The harness is the top Makefile's test-vendor-exec-diff (--our-optic / --our-optic-mut1); isolate with
#   make -C omci-utils-ng test-vexd-only TOOL=optic
.DEFAULT_GOAL := all

OPTIC_DIR   := src/optic
# the optic applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_optic := $(OPTIC_DIR)/optic_cli.c
# optic_cal.c links config_apply's KEY MODEL from src/goi_decode (gd_core.c/gd_fields.c) via the PUBLIC gd.h, exactly
# as goi_decode's own tool.mk does, plus config_onu's archive parser gd_core.c pulls in. Compiled into optic-prefixed
# objects (oc_*.o) so this fragment never collides with another tool's rule for the same source.
OPTIC_INC   := -I$(OPTIC_DIR) -Isrc/goi_decode -Isrc/config_onu -Isrc/common
OC_SHARED   := src/goi_decode/gd_core.c src/goi_decode/gd_fields.c src/config_onu/co_goi.c \
               src/config_onu/co_inflate.c src/config_onu/co_pure.c src/common/omng_status.c \
               src/common/omng_board.c src/common/omng_board_sys.c
OC_SHARED_O := $(patsubst %.c,$(BM)/obj/oc_%.o,$(notdir $(OC_SHARED)))

$(BM)/obj/oc_gd_core.o: src/goi_decode/gd_core.c $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/oc_gd_fields.o: src/goi_decode/gd_fields.c $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/oc_co_goi.o: src/config_onu/co_goi.c $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/oc_co_inflate.o: src/config_onu/co_inflate.c $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/oc_co_pure.o: src/config_onu/co_pure.c $(HDRS_co_pure) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/oc_omng_status.o: src/common/omng_status.c $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
# W1178: the board fact config_apply's goi_defaults text and legacy-rewrite switch come from (src/common/omng_board.h)
$(BM)/obj/oc_omng_board.o: src/common/omng_board.c src/common/omng_board.h src/common/omng_board_gen.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/oc_omng_board_sys.o: src/common/omng_board_sys.c src/common/omng_board.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@

$(BM)/obj/optic_cli.o: $(OMNG_SRC_optic) $(OPTIC_DIR)/optic_cal.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/optic_cal.o: $(OPTIC_DIR)/optic_cal.c $(OPTIC_DIR)/optic_cal.h src/goi_decode/gd.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@
$(BM)/obj/optic_cal_mut2.o: $(OPTIC_DIR)/optic_cal.c $(OPTIC_DIR)/optic_cal.h src/goi_decode/gd.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -DOPTIC_MUTANT_TABLE -c $< -o $@
$(BM)/obj/optic_sim.o: $(OPTIC_DIR)/optic_sim.c tests/fakedev_reply.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -c $< -o $@

# cases/optic.py's config_apply control cross-checks our SET payloads against omng goi_decode's wire values (the
# decode-free witness, W792 §5.2). build/host/gd_host runs that same proven-exact model on the host; order-only so a
# `make test-vexd-only TOOL=optic` (whose prereqs are filtered to $(BM)/optic%) still builds it first.
# optic_cal.o and gd_core.o use C double + libm (exp/log/sqrt/round) + strtod — float is allowed in omng (TASKS #606,
# 2026-10-21) — so the link appends -lm (after libng.a, before libc), as the omng link does.
$(BM)/optic_cli_test: $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal.o $(BM)/obj/optic_sim.o $(OC_SHARED_O) $(BM)/libng.a | $(BH)/gd_host
	$(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -Wl,--wrap=rename -o $@ $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal.o \
		$(BM)/obj/optic_sim.o $(OC_SHARED_O) $(BM)/libng.a -lm
$(BM)/optic_cli_test_mut1: $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal.o $(BM)/obj/optic_sim.o $(OC_SHARED_O) \
		$(BM)/test/cli_join_nospace.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -Wl,--wrap=rename -o $@ $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal.o \
		$(BM)/obj/optic_sim.o $(OC_SHARED_O) $(BM)/test/cli_join_nospace.o $(BM)/libng.a -lm
# mut2: the laser-table mutant (optic_cal with -DOPTIC_MUTANT_TABLE, Ith scale 256->255) — cases/optic.py asserts the
# config_apply table matrix CATCHES it (the type-3 bytes diverge from the vendor).
$(BM)/optic_cli_test_mut2: $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal_mut2.o $(BM)/obj/optic_sim.o $(OC_SHARED_O) $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -Wl,--wrap=rename -o $@ $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal_mut2.o \
		$(BM)/obj/optic_sim.o $(OC_SHARED_O) $(BM)/libng.a -lm

# mut3: the no-stop mutant (optic_cal with -DOPTIC_MUTANT_NOSTOP: a failed SET stage keeps sending, the pre-W859 rule) —
# cases/optic.py control_config_apply_lines asserts its fail.* rows CATCH it (the ioctl stream and the exit code diverge).
$(BM)/obj/optic_cal_mut3.o: $(OPTIC_DIR)/optic_cal.c $(OPTIC_DIR)/optic_cal.h src/goi_decode/gd.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -DOPTIC_MUTANT_NOSTOP -c $< -o $@
$(BM)/optic_cli_test_mut3: $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal_mut3.o $(BM)/obj/optic_sim.o $(OC_SHARED_O) $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -Wl,--wrap=rename -o $@ $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal_mut3.o \
		$(BM)/obj/optic_sim.o $(OC_SHARED_O) $(BM)/libng.a -lm

# mut4 (RV3): the in-place laser CSV write (optic_sim.c's -DOPTIC_SIM_INPLACE seam over io_replace_file) — cases/optic.py
# control_config_save_atomic asserts a reset inside the write CATCHES it (the file left cut).
$(BM)/obj/optic_sim_inplace.o: $(OPTIC_DIR)/optic_sim.c tests/fakedev_reply.h $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) $(OPTIC_INC) -DOPTIC_SIM_INPLACE -c $< -o $@
$(BM)/optic_cli_test_mut4: $(BM)/obj/optic_cli.o $(BM)/obj/optic_cal.o $(BM)/obj/optic_sim_inplace.o $(OC_SHARED_O) $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -Wl,--wrap=rename -Wl,--wrap=io_replace_file -o $@ $(BM)/obj/optic_cli.o \
		$(BM)/obj/optic_cal.o $(BM)/obj/optic_sim_inplace.o $(OC_SHARED_O) $(BM)/libng.a -lm

TOOL_BINS += $(BM)/optic_cli_test $(BM)/optic_cli_test_mut1 $(BM)/optic_cli_test_mut2 $(BM)/optic_cli_test_mut3 \
             $(BM)/optic_cli_test_mut4

# vendor_exec_diff (cases/optic.py): prerequisite binaries + --our-* flags, assembled by the top Makefile's
# test-vendor-exec-diff from every tool.mk's VEXD_BINS/VEXD_ARGS.
VEXD_BINS += $(BM)/optic_cli_test $(BM)/optic_cli_test_mut1 $(BM)/optic_cli_test_mut2 $(BM)/optic_cli_test_mut3 \
             $(BM)/optic_cli_test_mut4
VEXD_ARGS += --our-optic $(abspath $(BM)/optic_cli_test) --our-optic-mut1 $(abspath $(BM)/optic_cli_test_mut1) \
             --our-optic-mut2 $(abspath $(BM)/optic_cli_test_mut2) --our-optic-mut3 $(abspath $(BM)/optic_cli_test_mut3) \
             --our-optic-mut4 $(abspath $(BM)/optic_cli_test_mut4)
