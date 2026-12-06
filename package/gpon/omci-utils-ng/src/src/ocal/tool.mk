# SPDX-License-Identifier: GPL-2.0-only
# src/ocal/tool.mk — TASKS #589 step 7 (W793): the vendor `ocal` CLI, OUR lib_cli-free re-implementation (the omng applet
# `ocal`, its file list OMNG_SRC_ocal below). This fragment builds the standalone test binaries the vendor exec-diff harness
# drives against the shipped uClibc `ocal` ELF, from that list. Included by the top Makefile; appends to TOOL_BINS.
#
#   build/mips/ocal_test       the applet (server + sscanf + dispatch + handlers) + ocal_sim.o (the fake /dev/optic0),
#                              linked -Wl,--wrap=ioctl + pthreads: the "ours" side the harness runs as a DAEMON
#                              under qemu beside the vendor ELF, driven per verb over the ocal_0 FIFO.
#   build/mips/ocal_test_mut1  the same with -DOCAL_MUTANT (ocal_bert_get reads the wrong struct offset): the mutant
#                              that MUST make the suite bite (the ack reply diverges from the vendor).
#
# Isolate with:  make -C omci-utils-ng test-vexd-only TOOL=ocal
.DEFAULT_GOAL := all

OCAL_DIR := src/ocal
# TASKS #657 C6 (W933): the server is a MODULE of omci_ngd (src/omci_ngd/ngd_mod.h) — its files, the ONE list (W917), are
# OCAL_MODULE_SRC: omci_ngd links them (src/omci_ngd/tool.mk) and every test build here derives from them. The omng applet
# `ocal` is only the command line that says where the server runs (ocal_main.c); the test builds compile the same file with
# -DOCAL_HOSTED_TEST, which runs the module on the supervisor's module host (src/omci_ngd/ngd_mod.c)
OCAL_MODULE_SRC := $(addprefix $(OCAL_DIR)/,ocal_cli.c ocal_cal.c ocal_goi.c ocal_table.c ocal_sscanf.c ocal_server.c)
OMNG_SRC_ocal := $(OCAL_DIR)/ocal_main.c
# the module's objects for the test builds, in the list's order (a mutant build swaps one: OBJ_SWAP, the top Makefile), then
# the hosted command line and the module host
OCAL_O    := $(patsubst $(OCAL_DIR)/%.c,$(BM)/obj/%.o,$(OCAL_MODULE_SRC)) $(BM)/obj/ocal_main_hosted.o $(BM)/obj/ngd_mod.o \
             $(BM)/obj/ngd_mod_host.o
OCAL_INC := -I$(OCAL_DIR) -Ilib -Isrc/optic -Isrc/goi_decode -Isrc/config_onu -Isrc/common
# ⛔ ocal's MTD-write switch (W1363: calibration_status_set writes the env in process, omng_env.h's write sequence): 1 only where
# the shipped server is compiled (src/omci_ngd/tool.mk OMNG_FL_omci_ngd); every test build here has 0 (a char-device env is
# never written)
OCAL_TEST_FL := -DOCAL_MTD_WRITE=0
# W845: ocal_optic_drv_init runs the goi engine `optic config_apply` runs — src/optic/optic_cal.c with its key model
# (src/goi_decode) and config_onu's archive parser — linked from the objects src/optic/tool.mk builds (oc_*.o, optic_cal.o).
OCAL_ENGINE_O := $(BM)/obj/optic_cal.o $(BM)/obj/oc_gd_core.o $(BM)/obj/oc_gd_fields.o $(BM)/obj/oc_co_goi.o \
                 $(BM)/obj/oc_co_inflate.o $(BM)/obj/oc_co_pure.o $(BM)/obj/oc_omng_status.o \
                 $(BM)/obj/oc_omng_board.o $(BM)/obj/oc_omng_board_sys.o
# ocal_cal.c holds the %f getters/setters + the search/table verbs (C double + libc %f + libm), ocal_cli.c the integer
# handlers, the server, sscanf and dispatch (its current_level_get averages in float too, as the vendor's engine does) —
# float is allowed in omng (TASKS #606, 2026-10-21). The link appends -lm (after libng.a, before libc) + -lpthread.

$(patsubst $(OCAL_DIR)/%.c,$(BM)/obj/%.o,$(OCAL_MODULE_SRC)): $(BM)/obj/%.o: $(OCAL_DIR)/%.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) $(OCAL_TEST_FL) -c $< -o $@
$(BM)/obj/ocal_main_hosted.o: $(OCAL_DIR)/ocal_main.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) -Isrc/omci_ngd -DOCAL_HOSTED_TEST -c $< -o $@
$(BM)/obj/ngd_mod.o: src/omci_ngd/ngd_mod.c | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/omci_ngd -c $< -o $@
$(BM)/obj/ngd_mod_host.o: src/omci_ngd/test/ngd_mod_host.c | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/omci_ngd -c $< -o $@
$(BM)/obj/ocal_cli_mut1.o: $(OCAL_DIR)/ocal_cli.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) $(OCAL_TEST_FL) -DOCAL_MUTANT -c $< -o $@
$(BM)/obj/ocal_cal_mut1.o: $(OCAL_DIR)/ocal_cal.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) -DOCAL_MUTANT -c $< -o $@
$(BM)/obj/ocal_sim.o: $(OCAL_DIR)/ocal_sim.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) -c $< -o $@

# W1337: the release files' one reader (ocal_cli.c's image revision)
$(BM)/obj/omng_release.o: src/common/omng_release.c | $(BM)/obj
	$(CC) $(STATICFL) -c $< -o $@
# W1363: THE env write sequence calibration_status_set runs (src/common/omng_env.c)
$(BM)/obj/oc_omng_env.o: src/common/omng_env.c | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
OCAL_TAIL_O := $(BM)/obj/ocal_sim.o $(OCAL_ENGINE_O) $(BM)/obj/omng_release.o $(BM)/obj/oc_omng_env.o

# every test build: the applet's objects (one swapped for its mutant where named) + the fake device + the goi engine
OCAL_LINK = $(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl -Wl,--wrap=proc_capture -o $@ $(filter %.o,$^) $(BM)/libng.a -lpthread -lm
$(BM)/ocal_test: $(OCAL_O) $(OCAL_TAIL_O) $(BM)/libng.a
	$(OCAL_LINK)
$(BM)/ocal_test_mut1: $(call OBJ_SWAP,ocal_cal,ocal_cal_mut1,$(call OBJ_SWAP,ocal_cli,ocal_cli_mut1,$(OCAL_O))) $(OCAL_TAIL_O) $(BM)/libng.a
	$(OCAL_LINK)

# W843: the debug-printer mutants (cases/ocal.py control_print_mutants must see their stdout diverge from the vendor's):
#   ocal_test_mut_gate  the ERR level test signed (-DOCAL_MUT_GATE: level -1 then prints ERR lines the vendor never prints)
#   ocal_test_mut_text  one site's text changed (-DOCAL_MUT_TEXT: bosa_loopmode_set's "... execution FAILED")
$(BM)/obj/ocal_cli_mut_gate.o: $(OCAL_DIR)/ocal_cli.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) $(OCAL_TEST_FL) -DOCAL_MUT_GATE -c $< -o $@
$(BM)/obj/ocal_cli_mut_text.o: $(OCAL_DIR)/ocal_cli.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) $(OCAL_TEST_FL) -DOCAL_MUT_TEXT -c $< -o $@
$(BM)/ocal_test_mut_gate: $(call OBJ_SWAP,ocal_cli,ocal_cli_mut_gate,$(OCAL_O)) $(OCAL_TAIL_O) $(BM)/libng.a
	$(OCAL_LINK)
$(BM)/ocal_test_mut_text: $(call OBJ_SWAP,ocal_cli,ocal_cli_mut_text,$(OCAL_O)) $(OCAL_TAIL_O) $(BM)/libng.a
	$(OCAL_LINK)

TOOL_BINS += $(BM)/ocal_test $(BM)/ocal_test_mut1 $(BM)/ocal_test_mut_gate $(BM)/ocal_test_mut_text

# W845 mutants (cases/ocal.py control_w845_mutants must see each diverge from the vendor):
#   ocal_test_mut_fit      the characterisation's parabola zero crossing moved by 0.25 (-DOCAL_MUT_FIT, ocal_cal.c)
#   ocal_test_mut_restore  the loop-mode restore gate widened to "found anything but 1" (-DOCAL_MUT_RESTORE, ocal_cal.c)
#   ocal_test_mut_errtext  one goi-loader stderr text changed (-DOCAL_MUT_ERRTEXT, ocal_goi.c)
$(BM)/obj/ocal_cal_mut_fit.o: $(OCAL_DIR)/ocal_cal.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) -DOCAL_MUT_FIT -c $< -o $@
$(BM)/obj/ocal_cal_mut_restore.o: $(OCAL_DIR)/ocal_cal.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) -DOCAL_MUT_RESTORE -c $< -o $@
$(BM)/obj/ocal_goi_mut_errtext.o: $(OCAL_DIR)/ocal_goi.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) -DOCAL_MUT_ERRTEXT -c $< -o $@
$(BM)/ocal_test_mut_fit: $(call OBJ_SWAP,ocal_cal,ocal_cal_mut_fit,$(OCAL_O)) $(OCAL_TAIL_O) $(BM)/libng.a
	$(OCAL_LINK)
$(BM)/ocal_test_mut_restore: $(call OBJ_SWAP,ocal_cal,ocal_cal_mut_restore,$(OCAL_O)) $(OCAL_TAIL_O) $(BM)/libng.a
	$(OCAL_LINK)
$(BM)/ocal_test_mut_errtext: $(call OBJ_SWAP,ocal_goi,ocal_goi_mut_errtext,$(OCAL_O)) $(OCAL_TAIL_O) $(BM)/libng.a
	$(OCAL_LINK)
TOOL_BINS += $(BM)/ocal_test_mut_fit $(BM)/ocal_test_mut_restore $(BM)/ocal_test_mut_errtext

# ---- css fail-closed test (W523 envguard style): h_css (ocal_calibration_status_set) can ONLY ever write the literal key
# "goi_calibrated" with the numeric value, never a credential — and only for a uint-parsed input. W1363: the handler writes in
# process (omng_env.h's write sequence), so the test runs it for REAL on a file env in a chroot (css_env_test.py) and compares
# the env before / after. The module has no main (W933); the test provides its own. ----
$(BM)/obj/ocal_css_env_test.o: $(OCAL_DIR)/test/css_env_test.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) $(OCAL_TEST_FL) -c $< -o $@
$(BM)/ocal_css_test: $(BM)/obj/ocal_css_env_test.o $(filter-out %/ocal_server.o %/ocal_main_hosted.o %/ngd_mod.o %/ngd_mod_host.o,$(OCAL_O)) \
		$(OCAL_ENGINE_O) $(BM)/obj/omng_release.o $(BM)/obj/oc_omng_env.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $(filter %.o,$^) $(BM)/libng.a -lpthread -lm

.PHONY: test-ocal-css
test-ocal-css: $(BM)/ocal_css_test | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/ocal_css -- python3 $(OCAL_DIR)/test/css_env_test.py --prog $(abspath $(BM)/ocal_css_test) \
	        --mkenv src/config_onu/sandbox/mkenv_ng.py --work $(abspath $(SCRATCH))/ocal_css

TOOL_BINS += $(BM)/ocal_css_test
TOOL_TESTS += test-ocal-css

# ---- the calibration file is replaced whole or not at all (#CLONE-DELTA(ocal goi atomic save)): og_sanitize run for real in a
# chroot, once with every file write past 64 bytes failing (goi_config and the VAPD table must be as before) and once without
# (the positive control: both rewritten). ----
$(BM)/obj/ocal_goi_save_test.o: $(OCAL_DIR)/test/goi_save_test.c | $(BM)/obj
	$(CC) $(STATICFL) $(OCAL_INC) $(OCAL_TEST_FL) -c $< -o $@
$(BM)/ocal_goi_save_test: $(BM)/obj/ocal_goi_save_test.o $(filter-out %/ocal_server.o %/ocal_main_hosted.o %/ngd_mod.o %/ngd_mod_host.o,$(OCAL_O)) \
		$(OCAL_ENGINE_O) $(BM)/obj/omng_release.o $(BM)/obj/oc_omng_env.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $(filter %.o,$^) $(BM)/libng.a -lpthread -lm

.PHONY: test-ocal-goi-save
test-ocal-goi-save: $(BM)/ocal_goi_save_test | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/ocal_goi_save -- python3 $(OCAL_DIR)/test/goi_save_test.py \
	        --prog $(abspath $(BM)/ocal_goi_save_test) --work $(abspath $(SCRATCH))/ocal_goi_save

TOOL_BINS += $(BM)/ocal_goi_save_test
TOOL_TESTS += test-ocal-goi-save

# vendor_exec_diff (cases/ocal.py): the prerequisite binaries + the --our-* flags the top Makefile assembles.
VEXD_BINS += $(BM)/ocal_test $(BM)/ocal_test_mut1 $(BM)/ocal_test_mut_gate $(BM)/ocal_test_mut_text \
             $(BM)/ocal_test_mut_fit $(BM)/ocal_test_mut_restore $(BM)/ocal_test_mut_errtext
VEXD_ARGS += --our-ocal $(abspath $(BM)/ocal_test) --our-ocal-mut1 $(abspath $(BM)/ocal_test_mut1) \
             --our-ocal-mut-gate $(abspath $(BM)/ocal_test_mut_gate) --our-ocal-mut-text $(abspath $(BM)/ocal_test_mut_text) \
             --our-ocal-mut-fit $(abspath $(BM)/ocal_test_mut_fit) --our-ocal-mut-restore $(abspath $(BM)/ocal_test_mut_restore) \
             --our-ocal-mut-errtext $(abspath $(BM)/ocal_test_mut_errtext)
