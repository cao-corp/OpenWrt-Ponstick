# SPDX-License-Identifier: GPL-2.0-only
# src/flash_health/tool.mk — `omng flash_health [--json] [--scan none|linux|all]`: the flash part's own health registers through
# the kernel's read-only debugfs door (TASKS #607 item 2; the door: kernel patch 918, DEVIATIONS §F F-FLASH-HEALTH; document:
# STATUS_SCHEMA.md §23). Included by the top Makefile; it only appends to TOOL_BINS / TOOL_TESTS. The applet is linked into
# omng by src/omng/tool.mk (OMNG_SRC_flash_health).
#
#   build/*/fh_test             unit tests of fh_core.c (host ASan/UBSan + MIPS under qemu): the door's status texts for the
#                               S25FL128S (the spare's own), the W25Q128, an unknown part and a Macronix c22018 with and
#                               without SFDP (W1129: the SFDP spaces five datasheets publish, decoded and told apart), a
#                               GigaDevice GD25Q64 the door does not know (W1434 ZC: a synthetic SFDP — size, QER -> the bit
#                               spi-nor sets, the scan window cut at an 8 MiB chip's end, Macronix words never on another maker),
#                               malformed ones, the unique ID,
#                               /proc/mounts, /proc/mtd, the scan plan (image0- and image1-booted), the scan's accounting
#                               (counts, partitions, runs, events, unreadable units, truncation), the exit code, the document
#   build/mips/flash_health.sbx TEST ONLY: flash_health.c with -DFH_SANDBOX — the same program plus fault injection from
#                               ./fh_faults (-EBUSY, -EIO units as the door fails them, errnos, the per-read cap); no sleeping
#   make test-flash_health      unit + fh_sbx.py: the program under qemu over FAKE door trees (qemu -L maps the real paths
#                               onto them): the spare's S25FL128S with an eccsr file of planted ECCDI / EECCD / EECC units and
#                               -EIO units, the live unit's W25Q128, an unknown part, a GD25Q64 with spi-nor's sysfs SFDP copy
#                               on an 8 MiB layout (and a W25Q128 beside one: never read), no debugfs, no door, busy, malformed,
#                               part mismatch, no "linux" partition — every count recomputed in Python from the planted bytes;
#                               every exit code; the REAL program read-only and STREAMING by `qemu -strace` (O_RDONLY opens only,
#                               no write but fd 1, no mount/ioctl, every eccsr pread <= 4096 bytes); `omng flash_health`
#                               dispatch; the golden schema; D12: unique_id gone after status_check --strip-personal and after
#                               omng_strip (what the logger runs), kept with consent. Then fh_rpc.py: luci.gpon's FLASH-HEALTH
#                               block in the target ucode under qemu (argv per scan mode, bad args, the document unchanged,
#                               timeout / garbage / wrong tool, the ACL)
#   make test-flash_health-mutants  (in MUTANT_TESTS) fh_mutate.py: each C mutant must make a NAMED check fail; then every
#                               mutant of the rpcd block (fh_rpc.py --mutants)
#   make test-flash_health-json the spare tree's document (+ canaries) into the status-json fixtures (test-status-json)
.DEFAULT_GOAL := all

FH_DIR  := src/flash_health
# the flash_health applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_flash_health := $(FH_DIR)/flash_health.c   # fh_core.c: OMNG_FLASH_READERS
FH_INC  := -I$(FH_DIR) -Isrc/common
FH_WORK ?= $(abspath $(SCRATCH))/flash_health
FH_LUCI_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
FH_LUCI_ACL ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/acl.d/luci-app-gpon.json
FH_UCODE_ROOT ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq

$(BH)/fh_test: $(FH_DIR)/test/fh_test.c $(FH_DIR)/fh_core.c src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(FH_INC) -o $@ $< $(FH_DIR)/fh_core.c src/common/omng_status.c $(PURE_SRC)
$(BM)/fh_test: $(FH_DIR)/test/fh_test.c $(FH_DIR)/fh_core.c src/common/omng_status.c $(BM)/libng.a
	$(CC) $(STATICFL) $(FH_INC) $(LDSTATIC) -o $@ $< $(FH_DIR)/fh_core.c src/common/omng_status.c $(BM)/libng.a
$(BM)/flash_health.sbx: $(OMNG_SRC_flash_health) $(FH_DIR)/fh_core.c src/common/omng_status.c $(BM)/libng.a
	$(CC) $(STATICFL) $(FH_INC) -DFH_SANDBOX $(LDSTATIC) -o $@ $(OMNG_SRC_flash_health) $(FH_DIR)/fh_core.c \
	      src/common/omng_status.c $(BM)/libng.a

TOOL_BINS  += $(BH)/fh_test $(BM)/fh_test $(BM)/flash_health.sbx
TOOL_TESTS += test-flash_health test-flash_health-mutants

.PHONY: test-flash_health test-flash_health-unit test-flash_health-sbx test-flash_health-rpc test-flash_health-mutants \
        test-flash_health-json
test-flash_health: test-flash_health-unit test-flash_health-sbx test-flash_health-rpc
test-flash_health-unit: $(BH)/fh_test $(BM)/fh_test
	$(BH)/fh_test
	$(QEMU) $(BM)/fh_test
# (a PER-RUN work dir: several agents run `make test` in this tree at once; removed when the run passed)
test-flash_health-sbx: $(BM)/flash_health.sbx $(BM)/omng $(BM)/flash_health $(BM)/omng_strip | $(SCRATCH)
	d=$(FH_WORK).sbx.$$$$; python3 $(FH_DIR)/test/fh_sbx.py --sbx $(abspath $(BM))/flash_health.sbx \
	        --mips $(abspath $(BM))/flash_health --omng $(abspath $(BM))/omng --strip $(abspath $(BM))/omng_strip \
	        --qemu $(QEMU) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-flash_health-rpc:
	d=$(FH_WORK).rpc.$$$$; python3 $(FH_DIR)/test/fh_rpc.py --plugin $(FH_LUCI_PLUGIN) --acl $(FH_LUCI_ACL) \
	        --root $(FH_UCODE_ROOT) --qemu $(QEMU) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-flash_health-mutants: $(BH)/fh_test $(BM)/flash_health.sbx $(BM)/omng $(BM)/libng.a | $(SCRATCH)
	d=$(FH_WORK).mut.$$$$; python3 $(FH_DIR)/test/fh_mutate.py --top $(abspath .) --work $$d --qemu $(QEMU) && \
	python3 $(FH_DIR)/test/fh_rpc.py --plugin $(FH_LUCI_PLUGIN) --acl $(FH_LUCI_ACL) --root $(FH_UCODE_ROOT) \
	        --qemu $(QEMU) --work $$d/rpc --mutants; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# the spare tree's document (a canary planted in an input it must NOT echo) for common/tool.mk's `test-status-json`
test-status-json: test-flash_health-json
test-flash_health-json: status-json-stamp $(BM)/flash_health.sbx | $(SCRATCH)
	d=$(FH_WORK).json.$$$$; python3 $(FH_DIR)/test/fh_sbx.py --json-only --sbx $(abspath $(BM))/flash_health.sbx \
	        --qemu $(QEMU) --work $$d --status-json $(STATUS_JSON_DIR); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
