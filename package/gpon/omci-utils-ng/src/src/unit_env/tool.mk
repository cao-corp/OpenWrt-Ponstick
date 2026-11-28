# SPDX-License-Identifier: GPL-2.0-only
# src/unit_env/tool.mk — `omng unit_env snapshot|plan|restore` (W841, TASKS #639; design port_scoping/omci_utils/
# DESIGN_FACTORY_RESET_FLASH_TOOLS.md §4-§5): the unit snapshot (src/common/omng_unitsnap.c: the env copy a backup carries, kept
# current by every env writer of omng) and the restore engine. Included by the top Makefile; it only appends to TOOL_BINS /
# TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_unit_env).
#
#   build/{host,mips}/ue_test   unit tests of the PURE tier (host ASan/UBSan + MIPS under qemu): the class table, the snapshot's
#                               build / parse / damage, the chip fingerprint, the unit decision, the calibration vote on
#                               synthetic calibrations (test/ue_vectors.py), every restore rule (same module / another / an
#                               archive without a snapshot / conflicts / the console / LCT / factory install / the U-Boot
#                               validator), the writer's rule
#   make test-unit_env          unit + test/ue_sbx.py: the RELEASE omng in a user-namespace chroot (binfmt qemu; a file-backed
#                               redundant env; the image's busybox for tar) — snapshot (write-through by config_onu and
#                               sfp_i2c, compare-first, the chip line), plan, restore of synthetic archives: the same module, a
#                               synthetic other one (its calibration / MACs / identity never installed; Q4 both ways), an archive
#                               without a snapshot, a damaged snapshot, a conflict, idempotence, the report against the schema,
#                               no value in any plan / report (canaries), the restore cut at every step and run again;
#                               (W876) own_cycle: own backup -> foreign_archive.py -> restore + stop + boot -> own restore +
#                               stop + boot, the shutdown (K15's config_onu init on the running engine) and the boot chain run
#                               by sfp_i2c.sbx (the W472 fake EEPROM) and config_onu: the env ends exactly as before the cycle
#                               (the declared LCT-gateway case aside)
#   make test-unit_env-reset    (W844, TASKS #637: the reset to defaults; part of test-unit_env) test/reset_sbx.py: the release
#                               omng + the cut build on file-backed mtds (env, rootfs_data, the other slot) and synthetic
#                               /proc/mtd + /proc/mounts — plan, refusals, --go then the preinit run, cancel, --other-slot, a power
#                               cut at every step of both phases (each erase block also half erased; phase B cut twice), and the
#                               preinit hook file under the image's busybox + /lib/functions/preinit.sh before a stub mount_root;
#                               (W880) addip: the first start's address on a slot whose boot hands the OLD env's ip= — the preinit
#                               run's unit_env_reset.ip, then the image's LCT set-up (`config_onu boot lan` step C, lct.sh's body
#                               since the native bring-up: config_onu.vie with CB_TEST_ONLY=C) on the fresh config
#   make test-unit_env-envtest  (W846, TASKS #638 step 7: the env test + rebuild and its calibration gate; part of test-unit_env)
#                               test/envtest_sbx.py: the release omng + the cut build on a file-backed env partition (8 blocks,
#                               the units' layout) — the gate (download / verify / mismatches / another boot / a changed
#                               calibration), plan (read-only), envtest quick / --full / rebuild / --detach, the refusals, faults
#                               (stuck bits, an unprogrammable byte, an address alias, a concurrent writer, a calibration import
#                               meanwhile, the booted copy decaying) and a power cut at EVERY step (each erase / program also
#                               half done) followed by the next run (~4 min)
#   make test-unit_env-rpc      (W844; part of test-unit_env) test/uer_rpc.py: luci.gpon's UNIT-ENV-RESET block (rpcd
#                               unit_env_reset_plan / unit_env_reset / unit_env_reset_cancel) in the target's ucode under qemu
#                               with a stub applet, + its mutants (needs the inner tree with W844's patch: UE_PLUGIN / UE_ACL);
#                               + (W846) test/uee_rpc.py: the UNIT-ENV-ENVTEST block (unit_env_calgate_download / _verify,
#                               unit_env_envtest_plan, unit_env_envtest) the same way (needs W846_inner_envtest.patch too)
#                               + (W853) test/uep_rpc.py: the UNIT-ENV-RESTORE block (unit_env_restore_plan / _report, the flash
#                               view's restore text and last report) the same way (needs the r660 views commit of the inner tree)
#   make test-unit_env-json     (W852; a test-status-json producer) test/ue_status_json.py: the five documents (restore report,
#                               inventory, reset plan, envtest plan, calgate download) of the release omng + canaries
#   make test-unit_env-mutants  (in MUTANT_TESTS) test/ue_mutate.py: each mutant of the rules and of the writer must make a
#                               NAMED check fail (the reset's included: the writer rule, the batch, the envguard exception, the
#                               phase order, the erase read-back, the hook)
.DEFAULT_GOAL := all

UE_DIR   := src/unit_env
# the unit_env applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_unit_env := $(addprefix $(UE_DIR)/,unit_env.c ue_core.c ue_envtest.c)
OMNG_FL_unit_env          := -DUNIT_ENV_MTD_WRITE=1
UE_INC   := -I$(UE_DIR) -Isrc/common -Isrc/config_onu -Isrc/sfp_i2c
# the modules unit_env shares (OMNG_SHARED / OMNG_GOI_ENGINE in omng); UE_PURE = the applet without its main file + them
UE_SHARED := src/common/omng_unitsnap.c src/common/omng_release.c src/common/gpon_keys_table.c src/config_onu/co_uboot.c src/config_onu/co_pure.c src/sfp_i2c/sfp_img.c \
             src/config_onu/co_goi.c src/config_onu/co_inflate.c src/common/omng_cmdline.c src/common/omng_board.c
UE_PURE  := $(filter-out %/unit_env.c,$(OMNG_SRC_unit_env)) $(UE_SHARED)
UE_DEPS  := $(UE_DIR)/ue.h src/common/omng_board.h src/common/omng_board_gen.h src/common/omng_lct.h src/common/omng_unitsnap.h src/common/omng_envguard.h src/config_onu/co_uboot.h src/sfp_i2c/sfp_img.h \
            src/config_onu/co_pure.h src/config_onu/co_goi.h $(HDRS_co_pure) $(HDRS)
UE_WORK  ?= $(abspath $(SCRATCH))/unit_env
UE_ROOT  ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq
# the platform hook that hands a restore to `omng unit_env restore` (inner tree, W841_inner_unit_env.patch)
UE_PLATFORM_SH ?= $(BIG)/openwrt-build/openwrt/target/linux/lantiq/falcon/base-files/lib/upgrade/platform.sh
# the rpcd plugin + ACL whose UNIT-ENV-RESET block calls the reset (inner tree, W844_inner_reset.patch)
UE_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
UE_ACL    ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/acl.d/luci-app-gpon.json
UE_UROOT  ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq
# W880: the image's LCT set-up (lct.sh until the native bring-up, now `config_onu boot lan` step C) — reset_sbx.py's addip case
# runs it after the preinit run, as the sandbox build config_onu.vie limited to step C
UE_CO     ?= $(abspath $(BM))/config_onu.vie

$(BH)/ue_test: $(UE_DIR)/test/ue_test.c $(UE_PURE) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(UE_INC) -o $@ $< $(UE_PURE) $(PURE_SRC)
$(BM)/ue_test: $(UE_DIR)/test/ue_test.c $(UE_PURE) $(UE_DEPS) $(BM)/libng.a
	$(CC) $(STATICFL) $(UE_INC) $(LDSTATIC) -o $@ $< $(UE_PURE) $(BM)/libng.a

# TEST ONLY: the restore with $$UE_CUT_AT (a power cut between two of its operations) — never shipped
$(BM)/unit_env_cut: $(OMNG_SRC_unit_env) $(UE_SHARED) src/common/omng_env.c src/common/omng_status.c src/common/omng_reboot.c \
                    src/common/omng_line.c $(UE_DEPS) src/common/omng_env.h src/common/omng_status.h src/common/omng_reboot.h \
                    src/common/omng_line.h $(BM)/libng.a
	$(CC) $(STATICFL) $(UE_INC) -DUE_TEST_HOOKS $(LDSTATIC) -o $@ $(OMNG_SRC_unit_env) $(UE_SHARED) src/common/omng_env.c \
	      src/common/omng_status.c src/common/omng_reboot.c src/common/omng_line.c $(BM)/libng.a

# W844 (TASKS #637): the FOURTH env writer for src/common/envguard_test.py (make test-common-envguard): unit_env's restore and
# reset rules (ue_write_ok / ue_reset_write_ok, the envguard's one exception armed or not) on ONE batch from argv, then
# omng_uenv_setvars on the chroot's file env (UNIT_ENV_MTD_WRITE off: never a /dev/mtd)
$(BM)/envguard_ue: $(UE_DIR)/test/envguard_ue.c $(UE_PURE) src/common/omng_env.c $(UE_DEPS) src/common/omng_env.h $(BM)/libng.a
	$(CC) $(STATICFL) $(UE_INC) $(LDSTATIC) -o $@ $(UE_DIR)/test/envguard_ue.c $(UE_PURE) src/common/omng_env.c $(BM)/libng.a

TOOL_BINS  += $(BH)/ue_test $(BM)/ue_test $(BM)/unit_env_cut $(BM)/envguard_ue
TOOL_TESTS += test-unit_env test-unit_env-mutants

.PHONY: test-unit_env test-unit_env-unit test-unit_env-sbx test-unit_env-reset test-unit_env-rpc test-unit_env-mutants test-unit_env-json \
        test-unit_env-envtest
test-unit_env: test-unit_env-unit test-unit_env-sbx test-unit_env-reset test-unit_env-envtest test-unit_env-rpc
# (PER-RUN work dirs: several agents run `make test` in this tree at once; removed when the run passed)
test-unit_env-unit: $(BH)/ue_test $(BM)/ue_test | $(SCRATCH)
	d=$(UE_WORK).vec.$$$$; python3 $(UE_DIR)/test/ue_vectors.py $$d && $(BH)/ue_test $$d && $(QEMU) $(BM)/ue_test $$d; \
	  rc=$$?; rm -rf "$${d:?}"; exit $$rc
test-unit_env-sbx: $(BM)/omng $(BM)/unit_env_cut $(BM)/sfp_i2c.sbx | $(SCRATCH)
	d=$(UE_WORK).sbx.$$$$; python3 $(UE_DIR)/test/ue_sbx.py --omng $(abspath $(BM))/omng --cut $(abspath $(BM))/unit_env_cut \
	        --root $(UE_ROOT) --upgrade-sh $(UE_DIR)/files/unit_env-upgrade.sh --platform-sh $(UE_PLATFORM_SH) \
	        --status-check src/common/status_check.py --sfp $(abspath $(BM))/sfp_i2c.sbx --work $$d; rc=$$?; \
	  [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-unit_env-reset: $(BM)/omng $(BM)/unit_env_cut $(BM)/config_onu.vie | $(SCRATCH)
	d=$(UE_WORK).rsbx.$$$$; python3 $(UE_DIR)/test/reset_sbx.py --omng $(abspath $(BM))/omng --cut $(abspath $(BM))/unit_env_cut \
	        --root $(UE_ROOT) --hook $(UE_DIR)/files/unit_env-preinit.sh --co $(UE_CO) --status-check src/common/status_check.py \
	        --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-unit_env-envtest: $(BM)/omng $(BM)/unit_env_cut | $(SCRATCH)
	d=$(UE_WORK).esbx.$$$$; python3 $(UE_DIR)/test/envtest_sbx.py --omng $(abspath $(BM))/omng --cut $(abspath $(BM))/unit_env_cut \
	        --root $(UE_ROOT) --status-check src/common/status_check.py --work $$d; \
	  rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
# W852 (the r660 integration): the five unit_env documents of THIS run for common/tool.mk's `test-status-json` (status_check
# --all validates every tool it knows; W841-W846 added theirs to its TOOLS without a producer — the merged tree read BROKEN PROBE)
test-status-json: test-unit_env-json
test-unit_env-json: status-json-stamp $(BM)/omng $(BM)/unit_env_cut | $(SCRATCH)
	d=$(UE_WORK).json.$$$$; python3 $(UE_DIR)/test/ue_status_json.py --omng $(abspath $(BM))/omng \
	        --cut $(abspath $(BM))/unit_env_cut --root $(UE_ROOT) --status-check src/common/status_check.py --work $$d \
	        --status-json $(STATUS_JSON_DIR); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-unit_env-rpc: | $(SCRATCH)
	d=$(UE_WORK).rpc.$$$$; python3 $(UE_DIR)/test/uer_rpc.py --plugin $(UE_PLUGIN) --acl $(UE_ACL) --root $(UE_UROOT) --work $$d \
	        --mutants && python3 $(UE_DIR)/test/uee_rpc.py --plugin $(UE_PLUGIN) --acl $(UE_ACL) --root $(UE_UROOT) --work $$d.e \
	        --mutants && python3 $(UE_DIR)/test/uep_rpc.py --plugin $(UE_PLUGIN) --acl $(UE_ACL) --root $(UE_UROOT) --work $$d.p \
	        --mutants; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}" "$${d:?}.e" "$${d:?}.p"; exit $$rc
test-unit_env-mutants: $(BM)/omng $(BM)/unit_env_cut $(BM)/sfp_i2c.sbx $(BM)/config_onu.vie $(BM)/libng.a | $(SCRATCH)
	d=$(UE_WORK).mut.$$$$; python3 $(UE_DIR)/test/ue_mutate.py --top $(abspath .) --work $$d --root $(UE_ROOT) \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL)" --pure "$(PURE_SRC)" --make-vars "TOOLCHAIN=$(TOOLCHAIN) SFP_FAKEDEV=$(SFP_FAKEDEV)" \
	        --platform-sh $(UE_PLATFORM_SH) --co $(UE_CO) --sfp $(abspath $(BM))/sfp_i2c.sbx; \
	  rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
