# SPDX-License-Identifier: GPL-2.0-only
# src/omci_simulate/tool.mk — TASKS #589 (W790): the applet `omci_simulate`, OUR musl replacement for the vendor uClibc
# ELF of the same name (the vendor's /opt/lantiq/bin). The applet's source is linked INTO omng by src/omng/tool.mk (OMNG_APPLETS +=
# omci_simulate; the image reaches it at /usr/sbin/omci_simulate, a symlink to omng — package OMNG_SBIN_APPLETS).
# THIS fragment builds only the STANDALONE static test binaries the exec-diff harness drives against the shipped vendor
# ELF (the applet-as-its-own-main, over pipe_client.c + libng.a, as the retired usock_server did):
#
#   build/mips/omci_simulate_test               the applet as a standalone static program (main stays main) — the "ours"
#                                               side the exec-diff harness runs under qemu in the stock2 chroot
#   build/mips/omci_simulate_test_mut_noretry   the same with -DOMCI_SIM_MUTANT_NO_RETRY (drops the errorcode=-15 retry):
#                                               the mutant that MUST make the exec-diff suite FAIL — it proves the suite bites
#
# The harness is the top Makefile's standalone test-vendor-exec-diff / test-vexd-only (cases/omci_simulate.py); it takes
# these two binaries via --our-omci_simulate / --our-omci_simulate-mut_noretry. The flag stems carry NO hyphen before the
# mutant suffix is a single '-' (vendor_exec_diff.py's scoped-run absorb splits the stem on the first '-'): --our-<stem>
# and --our-<stem>-<suffix>, stem = omci_simulate.
.DEFAULT_GOAL := all

OSIM_DIR  := src/omci_simulate
# the omci_simulate applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_omci_simulate := $(OSIM_DIR)/omci_simulate.c
OSIM_SRC  := $(OMNG_SRC_omci_simulate) src/pipes/pipe_client.c src/pipes/omci_cli_call.c src/common/omng_ubus.c
OSIM_INC  := -Isrc/pipes
OSIM_DEPS := $(OSIM_SRC) $(BM)/libng.a $(OSIM_DIR)/tool.mk

$(BM)/omci_simulate_test: $(OSIM_DEPS)
	$(CC) $(STATICFL) $(OSIM_INC) $(LDSTATIC) -o $@ $(OSIM_SRC) $(BM)/libng.a
$(BM)/omci_simulate_test_mut_noretry: $(OSIM_DEPS)
	$(CC) $(STATICFL) $(OSIM_INC) -DOMCI_SIM_MUTANT_NO_RETRY $(LDSTATIC) -o $@ $(OSIM_SRC) $(BM)/libng.a

# W914 (TASKS #658 D3: omcid has ONE transport): OUR applet calls omcid's ubus method `cli`; in the exec-diff chroot its
# /bin/ubus is this bridge onto the case's fake FIFO server (src/pipes/test/ubus_fifo_bridge.c, TEST ONLY), which records the
# bytes beside the vendor's FIFO writes. Named omci_simulate_* so `make test-vexd-only TOOL=omci_simulate` builds it too.
$(BM)/omci_simulate_ubus_bridge: src/pipes/test/ubus_fifo_bridge.c src/pipes/pipe_client.c src/common/omng_ubus.c \
		$(BM)/libng.a $(OSIM_DIR)/tool.mk
	$(CC) $(STATICFL) $(OSIM_INC) $(LDSTATIC) -o $@ src/pipes/test/ubus_fifo_bridge.c src/pipes/pipe_client.c \
	      src/common/omng_ubus.c $(BM)/libng.a

TOOL_BINS += $(BM)/omci_simulate_test $(BM)/omci_simulate_test_mut_noretry $(BM)/omci_simulate_ubus_bridge

# vendor_exec_diff (cases/omci_simulate.py): the prerequisite binaries + the --our-* flags, assembled by the top
# Makefile's test-vendor-exec-diff from every tool.mk's VEXD_BINS/VEXD_ARGS (no central edit when a new tool is added).
# W914: + the /bin/ubus bridge of OUR side's chroot (src/pipes/test/ubus_fifo_bridge.c: our applet calls omcid's `cli`, the
# bridge carries it to the case's fake FIFO server, which records it beside the vendor's FIFO writes)
VEXD_BINS += $(BM)/omci_simulate_test $(BM)/omci_simulate_test_mut_noretry $(BM)/omci_simulate_ubus_bridge
VEXD_ARGS += --our-omci_simulate $(abspath $(BM)/omci_simulate_test) \
             --our-omci_simulate-mut_noretry $(abspath $(BM)/omci_simulate_test_mut_noretry) \
             --our-omci_simulate-ubus_bridge $(abspath $(BM)/omci_simulate_ubus_bridge)
