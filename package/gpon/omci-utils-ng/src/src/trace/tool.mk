# SPDX-License-Identifier: GPL-2.0-only
# src/trace/tool.mk — the OMCI recording's reader, omci_trace (TASKS #486 P1, 2026-09-28). Included by the top Makefile.
# The WRITER is OUR omcid (TASKS #632 N2.6: its own log, src/common/omci_log.h + src/omcid/omcid_sys_log.c), the only format
# omci_trace reads (W1352: the version-2 ring of the old hook library, with its test writer, went);
# contract: port_scoping/isp_compat/DESIGN_COMPAT_ASSISTANT.md §2; notes: port_scoping/isp_compat/IMPL_P1_RECORDER.md
#
#   build/mips/omci_trace        the CLI (static, stripped; .full keeps the symbols for the gates). `make release` builds it
#                                (the image installs it at /usr/sbin/omci_trace)
#   build/*/trace_test           unit tests: the redaction table of DESIGN §2.2 (and its pre-check's soundness), the decoder,
#                                omcid's log (writer, snapshot protocol, reader, --since/--last), the KEPT logs omcid writes beside
#                                it (TASKS #737: src/common/omci_keep.h — pins, refusals; K1-K17) (host with ASan/UBSan, and MIPS
#                                under qemu)
#   build/mips/trace_mkring      TEST ONLY: writes scenario logs with omcid's own writer (src/common/omci_log.h; big-endian);
#                                `keep DIR FILE FILL` replays a recording through omcid's kept-log machine (W1157's measure)
#   src/trace/trace_sbc.h        GENERATED (W996) by gen_sbc.py: the set-by-create layouts a Create request's body is decoded
#                                with (OUR omcid's descriptor tables); test-trace-unit runs --check and --selftest
#   make test-trace              unit + gates + the CLI test (trace_cli_test.py: golden text / JSON / raw outputs, the pcap
#                                file, exit codes, no canary in any output)
#   make test-trace-mutants      each recorder behaviour is load-bearing: every mutant (test/mutate_trace.py) must make a
#                                NAMED assertion fail after the unmutated copy passed; ~3 min. TRACE_MUT_ONLY=name,name
#   make test-trace-assist       W714 P1: `omci_trace --assist` (C) == diagnose.uc trace_norm(--json) (the reference) on
#                                logs of every tester recording (x3 fills), the golden / wrapped / off sessions, a 330-record
#                                log and the assistant's fixtures (src/assist/test/trace_equiv.py; test-assist runs it too,
#                                as its group `trace`; here for the C mutants)
.DEFAULT_GOAL := all

TRACE_DIR  := src/trace
# the omci_trace applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_omci_trace       := src/trace/omci_trace.c   # trace_dec.c: OMNG_SEALED_TO_SHARED (W867; omci_rules' replay left omng, W870)
TRACE_INC  := -I$(TRACE_DIR) -I$(TRACE_DIR)/test -Isrc/common
TRACE_HDRS := $(TRACE_DIR)/trace_dec.h $(TRACE_DIR)/trace_sbc.h src/common/omci_cred.h \
              src/common/omci_wire.h src/common/omng_status.h src/common/omci_log.h src/common/omci_keep.h $(HDRS)
TRACE_SRC  := $(TRACE_DIR)/trace_dec.c src/common/omng_status.c
TRACE_MUT_ONLY ?=


$(BH)/trace_test: $(TRACE_DIR)/test/trace_test.c $(TRACE_SRC) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(TRACE_INC) -o $@ $< src/common/omng_status.c $(PURE_SRC)
$(BM)/trace_test: $(TRACE_DIR)/test/trace_test.c $(TRACE_SRC) $(TRACE_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(TRACE_INC) $(LDSTATIC) -o $@ $< src/common/omng_status.c \
	      $(BM)/libng.a
# (W714 P1: `text FILE FILL` rebuilds a recording's messages with the recording parser, src/trace/rec_parse.c — omci_rules
#  replay's until TASKS #672 deleted the rules engine, W975)
TRACE_MKRING_SRC := $(TRACE_DIR)/rec_parse.c $(TRACE_SRC)
$(BM)/trace_mkring: $(TRACE_DIR)/test/trace_mkring.c $(TRACE_MKRING_SRC) $(TRACE_HDRS) $(TRACE_DIR)/rec_parse.h $(BM)/libng.a
	$(CC) $(STATICFL) $(TRACE_INC) -Isrc/omci_ngd $(LDSTATIC) -o $@ $< $(TRACE_MKRING_SRC) $(BM)/libng.a
# the parser SOUND / COMPLETE against the real renderers (rec_parse_test.c; it ran in test-rules-replay until TASKS #672)
REC_PARSE_T := $(TRACE_DIR)/test/rec_parse_test.c $(TRACE_DIR)/rec_parse.c $(TRACE_DIR)/trace_dec.c src/common/omng_status.c
$(BH)/rec_parse_test: $(REC_PARSE_T) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(TRACE_INC) -o $@ $(REC_PARSE_T) $(PURE_SRC)

TOOL_BINS  += $(BM)/omci_trace $(BM)/trace_test $(BM)/trace_mkring $(BH)/rec_parse_test
TOOL_TESTS += test-trace

TRACE_ASSIST_CORPUS ?= $(TOP)/port_scoping/tester_logs

.PHONY: test-trace test-trace-unit test-trace-cli test-trace-mutants test-trace-assist
test-trace: test-trace-unit test-trace-cli
test-trace-unit: $(BH)/trace_test $(BM)/trace_test $(BH)/rec_parse_test
	python3 $(TRACE_DIR)/gen_sbc.py --check
	python3 $(TRACE_DIR)/gen_sbc.py --selftest
	$(BH)/trace_test
	$(BH)/rec_parse_test
	$(QEMU) $(BM)/trace_test
test-trace-cli: $(BM)/omci_trace $(BM)/omci_trace.full $(BM)/trace_mkring | $(SCRATCH)
	python3 tools/check_static.py --readelf $(READELF) $(BM)/omci_trace
	python3 $(TRACE_DIR)/test/trace_cli_test.py --qemu $(QEMU) --trace $(abspath $(BM)/omci_trace) \
	        --mkring $(abspath $(BM)/trace_mkring) --golden $(abspath $(TRACE_DIR)/test/golden) \
	        --work $(abspath $(SCRATCH))/trace_cli.$$$$

test-trace-mutants: $(BH)/trace_test $(BM)/trace_test $(BM)/omci_trace $(BM)/trace_mkring
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/trace_mut -- \
	python3 $(TRACE_DIR)/test/mutate_trace.py --top $(abspath .) --work $(abspath $(SCRATCH))/trace_mut \
	        --only "$(TRACE_MUT_ONLY)" --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR) STOCK2_ROOT=$(STOCK2_ROOT) \
	        ASSIST_ROOTFS=$(ASSIST_ROOTFS) TRACE_ASSIST_CORPUS=$(abspath $(TRACE_ASSIST_CORPUS))"

test-trace-assist: $(BM)/omci_trace $(BM)/trace_mkring | $(SCRATCH)
	python3 src/assist/test/trace_equiv.py --rootfs $(ASSIST_ROOTFS) --lib $(abspath src/assist) \
	        --trace $(abspath $(BM)/omci_trace) --mkring $(abspath $(BM)/trace_mkring) --corpus $(abspath $(TRACE_ASSIST_CORPUS)) \
	        --work $(abspath $(SCRATCH))/trace_equiv.$$$$
