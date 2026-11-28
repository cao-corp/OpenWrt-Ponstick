# SPDX-License-Identifier: GPL-2.0-only
# src/profile/tool.mk — `omng profile export|scan|import|list|remove|try`: the owner's ONT profile out of one module and into another
# (TASKS #734; W1189 §1.7, §1.8; pf.h). Included by the top Makefile; it only appends to TOOL_BINS / TOOL_TESTS. The applet is
# linked into omng by src/omng/tool.mk (OMNG_SRC_profile).
#
#   build/*/pf_test         unit tests of the PURE part (host ASan/UBSan + MIPS under qemu): the scan's needle forms (text in any
#                           case, hex in any notation, base64 at the three alignments), its views (W1334 part P1c: every
#                           credential x every spelling — the identity grammar, JSON's escapes, both, hex — x every place of an
#                           export; the ordinary-word rule; part P1d: the template read as omcid's loader reads it, the JSON-escape
#                           view, a key named by its parent, every case of the second reader's; PF_P1C_TABLE=1 prints the
#                           tables), its skips, its shapes and the field it
#                           names; the export writer's allow-list against PROFILE_FIELDS; the import reader's refusals; the plan
#                           (the unit's values against the file's model, THE comparison)
#   make test-profile       unit + test/profile_test.py: the applet in an image box (the image's ubus, ucode, uci, sysupgrade) —
#                           export of every shipped device -> scan -> import --plan / --install-only -> list -> remove; the
#                           privacy cases (a credential in the equipment ID, in a template row, in a label, …: each must refuse
#                           and name the field, never print the value); the import refusals (unknown field, bad row, a fifth
#                           profile, over the caps, the loader's refusal, a model a setting uses removed); the trial through
#                           the journal (a stand-in, and the tree's agent.uc when it takes profile:) writing the base alone,
#                           reverting and removing its file; the plan's overrides[] against the cells[] THE resolver writes
#                           (host profile_rt); /etc/omci-ng/models in `sysupgrade -b` and through `sysupgrade -r` onto another
#                           module (restore_calibration_check's boxes)
#   make test-profile-mutants  (MUTANT_TESTS) test/pf_mutate.py: the scan made a no-op, a needle notation dropped, the refusal
#                           turned into a mask, the allow-list opened, the forced evidence dropped, the plan's comparison undone —
#                           each must make a NAMED check of pf_test fail; and the box mutants (profile.c, the applet's SYS side: the
#                           A0h serial needle read as text, W1334 part M7; the trial typing an option, remove and try not
#                           judging what names a model, the plan against the status) — omng relinked from a copy of build/mips, a NAMED
#                           check of profile_test.py's group must fail (qemu: run it under port_scoping/scripts/host_guard.sh)
.DEFAULT_GOAL := all

PF_DIR  := src/profile
# the applet's files — the ONE list (W917); gpon_keys.c (THE option validator), omng_status.c (the JSON writer), omng_ubus.c and the
# row grammar omng_prof_rows.c are OMNG_SHARED
OMNG_SRC_profile := $(PF_DIR)/profile.c $(PF_DIR)/pf_scan.c $(PF_DIR)/pf_doc.c
PF_INC  := -I$(PF_DIR) -Isrc/common -Isrc/config_onu -Isrc/sfp_i2c
# (CO_PROWS: the row grammar's implementation, src/common/omng_prof_rows.c — src/config_onu/tool.mk's one name for it)
PF_PURE := $(PF_DIR)/pf_scan.c $(PF_DIR)/pf_doc.c src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/omng_draft.c src/common/omng_status.c src/common/omng_intent.c \
           src/config_onu/co_pure.c src/sfp_i2c/sfp_img.c $(CO_PROWS)
PF_DEPS := $(PF_DIR)/pf.h src/common/profile_fields.h src/common/omng_prof_rows.h src/common/omng_draft.h $(HDRS_gpon_keys) $(HDRS_co_pure) $(HDRS)
PF_WORK ?= $(abspath $(SCRATCH))/profile
PF_ROOTFS ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq

$(BH)/pf_test: $(PF_DIR)/test/pf_test.c $(PF_PURE) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(PF_INC) -o $@ $< $(PF_PURE) $(PURE_SRC)
$(BM)/pf_test: $(PF_DIR)/test/pf_test.c $(PF_PURE) $(PF_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(PF_INC) $(LDSTATIC) -o $@ $< $(PF_PURE) $(BM)/libng.a

TOOL_BINS  += $(BH)/pf_test $(BM)/pf_test
TOOL_TESTS += test-profile

.PHONY: test-profile test-profile-unit test-profile-box test-profile-mutants
test-profile: test-profile-unit test-profile-box
test-profile-unit: $(BH)/pf_test $(BM)/pf_test
	$(BH)/pf_test --library $(abspath $(B))/personas.json --persona-dir src/presets/persona
	$(QEMU) $(BM)/pf_test
test-profile-box: $(BM)/omng $(BM)/omcid $(BM)/profile $(B)/personas.json | $(SCRATCH)
	d=$(PF_WORK).box.$$$$; python3 $(PF_DIR)/test/profile_test.py --omng $(abspath $(BM))/omng --rootfs $(PF_ROOTFS) \
	        --library $(abspath $(B))/personas.json --persona-dir src/presets/persona --work $$d; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-profile-mutants: $(BM)/omng $(BM)/omcid $(B)/personas.json | $(SCRATCH)
	d=$(PF_WORK).mut.$$$$; python3 $(PF_DIR)/test/pf_mutate.py --top $(abspath .) --work $$d \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(PF_INC)" --pure "$(PF_PURE) $(PURE_SRC)" \
	        --library $(abspath $(B))/personas.json --persona-dir src/presets/persona \
	        --box-bm $(abspath $(BM)) --rootfs $(PF_ROOTFS) --make "$(MAKE)"; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
