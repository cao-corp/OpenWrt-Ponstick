# SPDX-License-Identifier: GPL-2.0-only
# tools/omcid_exec_diff/xdiff.mk - TASKS #375 phase 2: the INSTRUMENTED build of OUR omcid for omcid_exec_diff.py --ours.
#
#   build/mips/omcid_xdiff   = build/mips/omcid's link line (src/omcid/tool.mk: the same objects, STATICFL/LDDYN, libng.a, the
#                              REAL libuci / libubus glue — a dynamic program since 2026-10-14, its loader + libraries put in
#                              the chroot by tools/omcid_runtime.py) + tools/omcid_exec_diff/omcidev_wrap.c + --wrap of the
#                              five device syscalls (rt_open, rt_close, rt_ioctl, rt_poll_one, rt_poll) -> the fake GPON
#                              driver of omcidev_core.h (libuci / libubus call libc directly: never wrapped). TEST ONLY.
#
# Read AFTER the top Makefile (it needs src/omcid/tool.mk's OMCID_* and the top's CC/STATICFL/LDSTATIC/BM); the top Makefile
# includes it (`-include tools/omcid_exec_diff/xdiff.mk`), so:
#   make -C omci-utils-ng omcid-xdiff-bin              (the instrumented daemon)
#   make -C omci-utils-ng test-omcid-xdiff-encode      (phase 3's encoder proof, host only)
XDIFF_DIR  := tools/omcid_exec_diff
XDIFF_WRAP := -Wl,--wrap=open -Wl,--wrap=close -Wl,--wrap=ioctl -Wl,--wrap=io_poll_one -Wl,--wrap=poll \
              -Wl,--wrap=omcid_cli_request
# (TASKS #632 N2.0: omcid_cli_request's wrap logs every command-line request and reply to /out/cli.log; TASKS #672, W975: the
#  recipe executor's write log (omcid_recipe_wnote, tagged POL) went with the executor)

# W1438 (TASKS #856): the daemon's own OBJECTS (src/omcid/tool.mk OMCID_OBJS, one per source, in its link order) in an ordinary
# link — no LTO (a test twin) — so a mutant of one source rebuilds one object and this link (fallback_mutants.py); api_xdiff.py's
# mutants put their mutated source in the place of its object on this line
$(BM)/omcid_xdiff: $(OMCID_OBJS) $(BM)/libng.a $(XDIFF_DIR)/omcidev_wrap.c $(XDIFF_DIR)/xdiff.mk
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) $(OMCID_INC) $(OMCID_GLUE_FL) -I$(XDIFF_DIR) $(LDDYN) $(XDIFF_WRAP) -o $@ $(OMCID_OBJS) \
	    $(XDIFF_DIR)/omcidev_wrap.c $(BM)/libng.a $(OMCID_GLUE_LIBS)

.PHONY: omcid-xdiff-bin
# (W1446 join, 2026-12-03: the image's recipe installs build/profile_schema.json — part ED1 — and omcid_exec_diff refuses a tree
#  that lacks a file the recipe installs: every decision-values probe read BROKEN until `make library` had run. The harness
#  brings it itself, as the library brings the compact status schema: src/common/tool.mk)
omcid-xdiff-bin: $(BM)/omcid_xdiff | $(B)/profile_schema.json

# phase 3: the recording -> frame ENCODER's proof (host only, no qemu): selftest, the synthetic round trip through the real
# decoder (trace_bytes.c = rp_parse + trc_text), its mutation controls, and every tester recording's round trip.
# rc 0 / 1 / 2 (BROKEN PROBE). Not in TOOL_TESTS (gating it is the orchestrator's call).
XDIFF_CORPUS ?= $(TOP)/port_scoping/tester_logs
.PHONY: test-omcid-xdiff-encode
test-omcid-xdiff-encode:
	python3 $(XDIFF_DIR)/test_omci_encode.py --corpus $(XDIFF_CORPUS)
