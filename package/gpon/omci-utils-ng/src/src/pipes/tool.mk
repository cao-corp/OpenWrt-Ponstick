# SPDX-License-Identifier: GPL-2.0-only
# src/pipes/tool.mk — omci_pipe, ocal_pipe (W474, 2026-09-25; omci_simulate_sh left with W908 — omci_simulate is the one
# replayer). Included by ../../Makefile.
# Design: port_scoping/omci_utils/SPEC_PIPES.md §4.3; notes and the stock-vs-ours table: IMPL_PIPES.md.
# W914 (TASKS #658 D3: omcid has ONE transport): omci_pipe is the front end of omcid's ubus method `cli` (omci_cli_call.c,
# shared with omci_simulate: src/omng/tool.mk OMNG_SHARED); ocal_pipe keeps the lib_cli FIFO engine (pipe_client.c).
#
#   make                      builds build/mips/{omci_pipe,ocal_pipe} (+ .full unstripped)
#   make test-pipes           gates (static, syscall numbers) + the differential qemu test of the FIFO engine against stock2's
#                             ELFs (pipes_test.py: ocal_pipe, and the engine as omci_pipe ran it until W914 —
#                             build/mips/test/fifo_omci_pipe, TEST ONLY) + omci_pipe as the front end of omcid's `cli`
#                             (omci_pipe_fe.py: the shipped program in a chroot, /bin/ubus a recorder)
#   make test-pipes-mutate    each fix removed in a copy must make its scenarios FAIL: the FIFO engine's (mutate.py) and the
#                             `cli` front end's (omci_pipe_fe.py --mutants)
#
# This fragment is read BEFORE the top-level `all:` rule, so its first explicit rule would become the default goal;
# pin it (a plain `make` must keep meaning `all`).
.DEFAULT_GOAL := all

PIPES_DIR    := src/pipes
# the ocal_pipe and omci_pipe applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_omci_pipe        := src/pipes/omci_pipe.c
OMNG_SRC_ocal_pipe        := src/pipes/ocal_pipe.c
PIPES_HDRS   := $(wildcard $(PIPES_DIR)/*.h) src/common/omci_cli.h src/common/omng_ubus.h $(HDRS)
PIPES_BINS   := $(BM)/omci_pipe $(BM)/ocal_pipe
PIPES_STOCK2 ?= $(BIG)/unpacked/stock2/rootfs
# TEST ONLY (W914): the FIFO engine under the name omci_pipe — pipes_test.py's "ours" for the stock2 omci_pipe scenarios
PIPES_FIFO_OMCI := $(BM)/test/fifo_omci_pipe

TOOL_BINS += $(PIPES_BINS) $(PIPES_FIFO_OMCI)
TOOL_TESTS += test-pipes

$(PIPES_FIFO_OMCI): $(PIPES_DIR)/test/fifo_omci_pipe.c $(PIPES_DIR)/pipe_cli.c $(PIPES_DIR)/pipe_client.c $(PIPES_HDRS) \
		$(BM)/libng.a
	mkdir -p $(BM)/test
	$(CC) $(STATICFL) -I$(PIPES_DIR) $(LDSTATIC) -o $@ $(PIPES_DIR)/test/fifo_omci_pipe.c $(PIPES_DIR)/pipe_cli.c \
	      $(PIPES_DIR)/pipe_client.c $(BM)/libng.a

# TEST ONLY: the recorder that stands for /bin/ubus in omci_pipe_fe.py's chroot (libc alone)
PIPES_FAKE_UBUS := $(BM)/test/fake_ubus
$(PIPES_FAKE_UBUS): $(PIPES_DIR)/test/fake_ubus.c
	mkdir -p $(BM)/test
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $<

.PHONY: test-pipes
test-pipes: $(PIPES_BINS) $(PIPES_FIFO_OMCI) $(BM)/omng $(PIPES_FAKE_UBUS) | $(SCRATCH)
	python3 tools/check_static.py --readelf $(READELF) $(PIPES_BINS) $(PIPES_FIFO_OMCI)
	python3 $(PIPES_DIR)/test/pipes_test.py --bin $(abspath $(BM)) --omci-fifo $(abspath $(PIPES_FIFO_OMCI)) \
	        --scratch $(abspath $(SCRATCH))/pipes --stock2 $(PIPES_STOCK2)
	d=$(abspath $(SCRATCH))/omci_pipe_fe.$$$$; python3 -B $(PIPES_DIR)/test/omci_pipe_fe.py --omng $(abspath $(BM)/omng) \
	        --fake $(abspath $(PIPES_FAKE_UBUS)) --work "$$d"; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# mutation proof of both tests (each fix removed in a copy must make its scenarios / cases FAIL); ~2-3 min
.PHONY: test-pipes-mutate
test-pipes-mutate: $(PIPES_BINS) $(PIPES_FAKE_UBUS)
	CC="$(CC)" STRIP="$(STRIP)" STATICFL="$(STATICFL)" LDSTATIC="$(LDSTATIC)" STOCK2="$(PIPES_STOCK2)" \
	    $(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/pipes_mut -- python3 $(PIPES_DIR)/test/mutate.py
	d=$(abspath $(SCRATCH))/omci_pipe_fe_mut.$$$$; CC="$(CC)" STATICFL="$(STATICFL)" LDSTATIC="$(LDSTATIC)" \
	    python3 -B $(PIPES_DIR)/test/omci_pipe_fe.py --mutants --top $(abspath .) --fake $(abspath $(PIPES_FAKE_UBUS)) \
	    --work "$$d"; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
