# SPDX-License-Identifier: GPL-2.0-only
# src/lldp_mndp/tool.mk — `omng lldp_mndp run|once [--dev IFNAME]`: the module announces itself to the router on its host link
# with LLDP and MNDP, transmit only (TASKS #789, W1337; the formats and why only an LCT device is accepted: lm.h). Its service is
# files/lldp_mndp.init (the reader of gpon.onu.lldp_mndp, default off). Included by the top Makefile; it only appends to TOOL_BINS /
# TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_lldp_mndp).
#
#   build/host/lm_frames      TEST ONLY: lm_core.c's builders on the host (ASan/UBSan) — the inputs on its command line, the frames
#                             as a pcap on stdout (test/lm_frames.c)
#   make test-lldp_mndp       test/lm_check.py, three parts:
#                             H  the host builders' frames decoded by tcpdump (LLDP TLVs, the IPv4 and UDP checksums) and by the
#                                test's own decoder (LLDP and MNDP, written from the public descriptions lm.h cites), over input
#                                sets with / without an address, long and non-printable texts; lm_dev_ok's table
#                             Q  the REAL program (build/mips/omng) under qemu in the image's userland, in a network namespace of
#                                its own with two veth pairs (lct0 and host): `once` and `run` (a round at start, SIGTERM = the
#                                shutdown LLDPDU, rc 0) put their frames on lct0's peer and NOTHING on host's; --dev host / host6 /
#                                mgmt / br-lan / eth0 are refused (rc 2) and nothing is sent anywhere
#                             I  the init script under the image's sh + /lib/functions.sh, procd stubbed: an instance only when
#                                gpon.onu.lldp_mndp is exactly 1 (absent, 0, '', yes, '1 1' -> none: nothing runs, nothing is
#                                sent), its command line with network.lct.device, the reload trigger on gpon
#   make test-lldp_mndp-mutants  (in MUTANT_TESTS) test/lm_mutate.py: each mutant (frame, MNDP, guard, init, shutdown) must make
#                             a NAMED check of lm_check.py fail. Its standalone MIPS applet is built from OMNG_SRC_lldp_mndp (the
#                             mutated copies) and linked with what omng.full links beside the applet (OMNG_SH_OBJS, libng.a, the
#                             ubus archives, -lpthread -lm; src/omng/tool.mk) — passed from here, never a list of its own (W1341)
.DEFAULT_GOAL := all

LM_DIR  := src/lldp_mndp
# the lldp_mndp applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk)
OMNG_SRC_lldp_mndp := $(addprefix $(LM_DIR)/,lldp_mndp.c lm_core.c)
LM_INC  := -I$(LM_DIR) -Isrc/common
LM_WORK ?= $(abspath $(SCRATCH))/lldp_mndp

$(BH)/lm_frames: $(LM_DIR)/test/lm_frames.c $(LM_DIR)/lm_core.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(LM_INC) -o $@ $< $(LM_DIR)/lm_core.c $(PURE_SRC)

TOOL_BINS  += $(BH)/lm_frames
TOOL_TESTS += test-lldp_mndp

LM_CHECK = python3 $(LM_DIR)/test/lm_check.py --frames $(abspath $(BH))/lm_frames --omng $(abspath $(BM))/omng \
	   --init $(abspath $(LM_DIR))/files/lldp_mndp.init --image $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq

.PHONY: test-lldp_mndp test-lldp_mndp-mutants
test-lldp_mndp: $(BH)/lm_frames $(BM)/omng | $(SCRATCH)
	$(LM_CHECK)
test-lldp_mndp-mutants: $(BH)/lm_frames $(BM)/omng $(BM)/libng.a | $(SCRATCH)
	d=$(LM_WORK).mut.$$$$; python3 $(LM_DIR)/test/lm_mutate.py --top $(abspath .) --work $$d \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(LM_INC)" --pure "$(PURE_SRC)" \
	        --mips-cc "$(CC) $(STATICFL) $(OMNG_INC) $(OMNG_FL_lldp_mndp) $(LDSTATIC)" --mips-src "$(OMNG_SRC_lldp_mndp)" \
	        --mips-link "$(abspath $(OMNG_SH_OBJS)) $(abspath $(BM))/libng.a $(OMNG_UB_LIBS) -lpthread -lm" \
	        --image $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq; rc=$$?; \
	[ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
