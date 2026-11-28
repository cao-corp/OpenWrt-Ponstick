# SPDX-License-Identifier: GPL-2.0-only
# src/omcid/pol/pol.mk — TASKS #632 N2.7 (W828): THE ENGINE'S DETECTORS of OUR omcid (pol_det.h) and their proofs. Included by the
# top Makefile.
#
#   make test-pol-det          pol_det_test, host ASan + MIPS: omci_ngd's stats-page engine scenarios (ngd_test t_engine_aim's
#                              refusal signatures / silences / O5 silences, t_engine's provisioning) re-hosted on OMCI frames and
#                              answers
#   make test-pol-det-mutants  each one needle of pol_det.c (test/pol_det_mutants.py) must make pol_det_test FAIL
#
# (TASKS #672, W975: the POLICY STAGE that lived here — pol_build.c / pol_eval.c / pol_model.c, the floor, the recipe triggers
#  pol_trig.c / pol_runs.c — is deleted with the rules engine and the recipe executor, and with it test-pol (the floor's check,
#  the pinned headers, the grid against the pinned bank and lib_hook's floor, pol_xdiff, pol_entry_test, pol_n25_test,
#  pol_trig_test) and test-pol-mutants / test-pol-trig-mutants: their subject is gone. The provisioning tracker the detectors
#  use moved into pol_det.c.)
POL_DIR      := src/omcid/pol
POL_INC      := -I$(POL_DIR) -Isrc/common -Isrc/omci_ngd
# omcid's renderer of `detect` and its JSON builder — the tests check the document as omcid writes it (-I$(OMCID_DIR) for their
# headers)
POL_FACTS    := $(OMCID_DIR)/omcid_facts.c $(OMCID_DIR)/omcid_rbjson.c
POL_FACTS_H  := $(OMCID_DIR)/omcid_facts.h $(OMCID_DIR)/omcid_rbjson.h $(OMCID_DIR)/sysglue/omcid_rb.h
POL_TD_INC   := $(POL_INC) -I$(OMCID_DIR)

POL_DET_SRC := $(POL_DIR)/pol_det.c src/omci_ngd/ngd_pure.c src/common/omng_status.c $(POL_FACTS)
$(BH)/pol_det_test: $(POL_DIR)/test/pol_det_test.c $(POL_DET_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(POL_TD_INC) -o $@ $(POL_DIR)/test/pol_det_test.c $(POL_DET_SRC) $(PURE_SRC)
$(BM)/pol_det_test: $(POL_DIR)/test/pol_det_test.c $(POL_DET_SRC) $(POL_DIR)/pol_det.h $(POL_FACTS_H) src/omci_ngd/ngd.h $(BM)/libng.a
	$(CC) $(STATICFL) $(POL_TD_INC) $(LDSTATIC) -o $@ $(POL_DIR)/test/pol_det_test.c $(POL_DET_SRC) $(BM)/libng.a
TOOL_BINS  += $(BH)/pol_det_test $(BM)/pol_det_test
TOOL_TESTS += test-pol-det
test-pol-det: $(BH)/pol_det_test $(BM)/pol_det_test
	$(BH)/pol_det_test
	$(QEMU) $(BM)/pol_det_test
test-pol-det-mutants: | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/pol_det_mut -- python3 $(POL_DIR)/test/pol_det_mutants.py --top $(abspath .) \
	        --work $(abspath $(SCRATCH))/pol_det_mut --cc "$(HOSTCC) $(HOST_TEST_FL) $(POL_TD_INC)" \
	        --srcs "$(POL_DET_SRC) $(PURE_SRC)"
.PHONY: test-pol-det test-pol-det-mutants
