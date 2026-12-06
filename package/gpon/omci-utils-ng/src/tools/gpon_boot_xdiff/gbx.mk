# SPDX-License-Identifier: GPL-2.0-only
# tools/gpon_boot_xdiff/gbx.mk — TEST ONLY: the L2 programs of tools/gpon_boot_xdiff.py (W889, TASKS #657 step B, W884 §5.3).
# Read AFTER the top Makefile (it needs the OMNG_* lists — OMNG_SRC_<applet> in each applet's tool.mk since W917, OMNG_SHARED /
# OMNG_INC in src/omng/tool.mk — and the top's CC/STATICFL/LDSTATIC/BM), WITHOUT an include
# line in the top Makefile — the driver runs:
#   make -C <omci-utils-ng tree> -f Makefile -f <this file> gbx-bins GBX_OUT=<dir>
# so the same rules build the working tree's programs AND a git revision's (an exported tree: the reference side).
#   $(GBX_OUT)/onu         OMNG_SRC_onu        + gbx_dev.c, --wrap open/close/ioctl  (the `onu` the reference's scripts exec)
#   $(GBX_OUT)/optic       OMNG_SRC_optic      + GBX_SHARED + gbx_dev.c, -lm        (`optic`, config_apply included)
#   $(GBX_OUT)/config_onu  OMNG_SRC_config_onu + GBX_SHARED + gbx_dev.c, -DCONFIG_ONU_MTD_WRITE=0 — NOT the sandbox build: its
#                          driver CLI is the shipped gpon_cli/ioctl path, faked below ioctl() only
#   $(GBX_OUT)/sfp_i2c     a copy of $(BM)/sfp_i2c.sbx (its device seam is W472's fakedev: the driver's sfp_eeprom ABI)
# Each program is the applet's sources compiled as ONE standalone program (main stays main; omng's sealing is a link-time
# namespace, not a code change). A source list that changes in src/omng/tool.mk changes these programs with it.
GBX_DIR  := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
GBX_OUT  ?= $(BM)/gbx
GBX_WRAP := -Wl,--wrap=open -Wl,--wrap=close -Wl,--wrap=ioctl
# the selftest's mutants (gpon_boot_xdiff.py m1 / m2), each into its own GBX_OUT: -DGPON_MUTANT_JOIN_NO_SPACE (the CLI join,
# lib/gpon/cli_join.c — compiled into `onu` AND `config_onu` here so the flag reaches both: the native boot sends its words from
# config_onu in process; a revision before W917 has no such file and joins in onu_cli.c), -DOPTIC_MUTANT_TABLE (optic_cal.c —
# `optic` and config_onu, whose boot runs config_apply in process). The join object listed here is the one libng.a holds, so
# without a mutant flag the programs are the same code.
GBX_ONU_JOIN := $(wildcard lib/gpon/cli_join.c)
GBX_ONU_FL   ?=
GBX_OPTIC_FL ?=
# TASKS #663 (W938): OMNG_SHARED carries sfp_i2c's shared modules, whose MTD-write switch must be set; a harness never writes MTD
GBX_SHARED_FL := -DSFP_I2C_MTD_WRITE=1
# …and sfp_i2c.c, whose `main` omng renames per object (-Dmain=sfp_i2c_verbs_main): the harness's programs never call that entry
GBX_SHARED := $(filter-out src/sfp_i2c/sfp_i2c.c,$(OMNG_SHARED))
GBX_DEPS := $(GBX_DIR)/gbx_dev.c $(GBX_DIR)/gbx.mk $(BM)/libng.a
# the headers: each compile's own list (tools/depcc.sh, as the top Makefile's $(BM) rules), kept in GBX_OUT. A reference
# revision whose Makefile has no writer (no DEPCC) builds without them: its sources never change under one GBX_OUT key
ifneq ($(DEPCC),)
$(GBX_OUT)/%: override CC = $(DEPCC) --flat $(GBX_OUT) --target $@ $(MIPSCC)
-include $(wildcard $(GBX_OUT)/*.d)
endif

$(GBX_OUT):
	mkdir -p $@

$(GBX_OUT)/onu: $(OMNG_SRC_onu) $(GBX_ONU_JOIN) $(GBX_DEPS) | $(GBX_OUT)
	$(CC) $(STATICFL) $(OMNG_INC) -I. $(GBX_ONU_FL) $(LDSTATIC) $(GBX_WRAP) -o $@ $(OMNG_SRC_onu) $(GBX_ONU_JOIN) $(GBX_DIR)/gbx_dev.c \
	      $(BM)/libng.a

$(GBX_OUT)/optic: $(OMNG_SRC_optic) $(GBX_SHARED) $(GBX_DEPS) | $(GBX_OUT)
	$(CC) $(STATICFL) $(OMNG_INC) -I. $(GBX_SHARED_FL) $(GBX_OPTIC_FL) $(LDSTATIC) $(GBX_WRAP) -o $@ $(OMNG_SRC_optic) $(GBX_SHARED) $(GBX_DIR)/gbx_dev.c \
	      $(BM)/libng.a -lm

$(GBX_OUT)/config_onu: $(OMNG_SRC_config_onu) $(GBX_SHARED) $(GBX_ONU_JOIN) $(GBX_DEPS) | $(GBX_OUT)
	$(CC) $(STATICFL) $(OMNG_INC) -I. -DCONFIG_ONU_MTD_WRITE=0 $(GBX_SHARED_FL) $(GBX_ONU_FL) $(GBX_OPTIC_FL) $(LDSTATIC) $(GBX_WRAP) -o $@ \
	      $(OMNG_SRC_config_onu) $(GBX_SHARED) $(GBX_ONU_JOIN) $(GBX_DIR)/gbx_dev.c $(BM)/libng.a -lm

# (gbx.mk too, as GBX_DEPS for the others: the driver copies it into every tree it builds, so each run re-copies the sandbox build)
$(GBX_OUT)/sfp_i2c: $(BM)/sfp_i2c.sbx $(GBX_DIR)/gbx.mk | $(GBX_OUT)
	cp $< $@

.PHONY: gbx-bins
gbx-bins: $(GBX_OUT)/onu $(GBX_OUT)/optic $(GBX_OUT)/config_onu $(GBX_OUT)/sfp_i2c
