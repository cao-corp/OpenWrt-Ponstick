# SPDX-License-Identifier: GPL-2.0-only
# src/slot_inspect/tool.mk — `omng slot_inspect <mtd>`: what is on a flash slot (TASKS #498 phase 4, DESIGN_LIVE_PAGES_498.md
# §17.1; notes: port_scoping/omci_utils/IMPL_SLOT_INSPECT.md). Included by the top Makefile; it only appends to TOOL_BINS /
# TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_slot_inspect); xz-embedded is vendored in
# src/slot_inspect/xz-embedded (0BSD, LICENSES/xz-embedded-0BSD) and compiled only through si_xz.c.
#
#   build/host/si_host       the PURE core (uImage, squashfs, EROFS, package parser, document) for the host with ASan/UBSan:
#                            inspect an image file, read every file of its rootfs (--crc-list), or fuzz it (--fuzz)
#   build/mips/slot_inspect  the applet (a symlink to omng)
#   make test-slot_inspect   slot_inspect_test.py: fixtures built NOW from real images (stock2's kernel + squashfs-xz rootfs,
#                            our newest EROFS sysupgrade image, a synthetic squashfs) into file-backed fake mtd slots (never
#                            committed; in $(SI_WORK)); every file of both rootfs byte-compared with the host's own extraction
#                            (fsck.erofs / unsquashfs); the documents' contents; robustness (truncated, erased, bad magic,
#                            bad CRCs, absurd sizes, 2 x 600 fuzzed images); the deadline; the applet under qemu (same
#                            document as the host build, read-only by qemu -strace, usage, `omng slot_inspect`); the golden
#                            schema with a canary + the rpcd method
#                            (slot_inspect_rpc.py: luci.gpon's SLOT-INSPECT block in the target ucode: cache miss / hit /
#                            force / key change / timeout / garbage / bad args / no slot, the ACL line)
#   make test-slot_inspect-json      the synthetic slot's document (+ canaries) into the status-json fixtures (test-status-json)
#   make test-slot_inspect-mutants   every mutant of test/si_mutate.py must make a NAMED check fail (~1 min, mutants in parallel; in `make test`)
.DEFAULT_GOAL := all

SI_DIR   := src/slot_inspect
# the slot_inspect applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_slot_inspect     := src/slot_inspect/slot_inspect.c   # its decoders: OMNG_FLASH_READERS (shared with slot_verify)
SI_INC   := -I$(SI_DIR) -Isrc/common -Isrc/slot_inspect/xz-embedded
SI_CORE  := $(addprefix $(SI_DIR)/,si_core.c si_sqfs.c si_erofs.c si_pkg.c si_xz.c)
SI_WORK  ?= $(abspath $(SCRATCH))/slot_inspect
# our EROFS flash image, named after the .config's OpenWrt device (image_name.py, #541: huawei_ma5671a; lantiq_falcon-sfp through
# r605). Until that device has been built, the newest image of ours in bin/targets stands in (any EROFS image of ours is a valid
# fixture); with neither, the named path, and the test reports it missing (BROKEN).
SI_OURS_NAMED := $(shell python3 $(TOP)/image_name.py --flash --abs 2>/dev/null)
SI_OURS  ?= $(or $(wildcard $(SI_OURS_NAMED)),$(lastword $(shell ls -tr $(BIG)/openwrt-build/openwrt/bin/targets/lantiq/falcon/openwrt-lantiq-falcon-*-erofs-sysupgrade.bin 2>/dev/null)),$(SI_OURS_NAMED))
SI_HOSTBIN ?= $(STAGING_DIR)/host/bin
SI_STOCK2 ?= $(BIG)/unpacked/stock2
SI_LUCI_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
SI_LUCI_ACL ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/acl.d/luci-app-gpon.json
SI_UCODE_ROOT ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq

# si_xz.c #includes the vendored xz-embedded sources; in omng it is a SHARED object (src/omng/tool.mk OMNG_FLASH_READERS, W852)
$(BM)/omngobj/sh/si_xz.o: $(wildcard src/slot_inspect/xz-embedded/*.h src/slot_inspect/xz-embedded/*.c)

$(BH)/si_host: $(SI_DIR)/test/si_host.c $(SI_CORE) src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(SI_INC) -o $@ $< $(SI_CORE) src/common/omng_status.c $(PURE_SRC)

TOOL_TESTS += test-slot_inspect test-slot_inspect-mutants test-slot_inspect-rpc-mutants

.PHONY: test-slot_inspect test-slot_inspect-rpc test-slot_inspect-rpc-mutants test-slot_inspect-mutants
# (a PER-RUN work dir, $(SI_WORK).<pid>: several agents run `make test` in this tree at once; removed when the run passed)
test-slot_inspect: $(BH)/si_host $(BM)/omng $(BM)/slot_inspect | $(SCRATCH)
	d=$(SI_WORK).$$$$; python3 $(SI_DIR)/test/slot_inspect_test.py --host $(abspath $(BH))/si_host \
	        --mips $(abspath $(BM))/slot_inspect --omng $(abspath $(BM))/omng --qemu $(QEMU) --stock2 $(SI_STOCK2) \
	        --ours $(SI_OURS) --hostbin $(SI_HOSTBIN) --work $$d --vendor src/slot_inspect/xz-embedded && \
	python3 $(SI_DIR)/test/slot_inspect_rpc.py --plugin $(SI_LUCI_PLUGIN) --acl $(SI_LUCI_ACL) --root $(SI_UCODE_ROOT) \
	        --qemu $(QEMU) --work $$d/rpc; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
# the rpc block alone (test-slot_inspect-rpc), and its mutants (test-slot_inspect-rpc-mutants, MUTANT_TESTS)
test-slot_inspect-rpc test-slot_inspect-rpc-mutants:
	d=$(SI_WORK).rpc$(if $(filter %-mutants,$@),.mut).$$$$; python3 $(SI_DIR)/test/slot_inspect_rpc.py --plugin $(SI_LUCI_PLUGIN) --acl $(SI_LUCI_ACL) \
	        --root $(SI_UCODE_ROOT) --qemu $(QEMU) --work $$d $(if $(filter %-mutants,$@),--mutants); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# the document of a synthetic slot (credential canaries planted in files it must NOT read) for common/tool.mk's
# `test-status-json` (status_check.py --all validates every tool's document of THIS run against the golden schema)
.PHONY: test-slot_inspect-json
test-status-json: test-slot_inspect-json
test-slot_inspect-json: status-json-stamp $(BM)/omng $(BM)/slot_inspect | $(SCRATCH)
	d=$(SI_WORK).json.$$$$; python3 $(SI_DIR)/test/slot_inspect_test.py --json-only --mips $(abspath $(BM))/slot_inspect \
	        --qemu $(QEMU) --hostbin $(SI_HOSTBIN) --work $$d --status-json $(STATUS_JSON_DIR); rc=$$?; \
	[ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# each mutant: a copy of src/slot_inspect with ONE needle replaced, the host core (or the MIPS program) rebuilt from it, the
# named checks of slot_inspect_test.py run on it — they must FAIL; the unmutated copy must pass first
test-slot_inspect-mutants: $(BH)/si_host $(BM)/libng.a $(BM)/omng $(BM)/slot_inspect | $(SCRATCH)
	d=$(SI_WORK).mut.$$$$; python3 $(SI_DIR)/test/si_mutate.py --top $(abspath .) --work $$d \
	        --mips-cc "$(CC) $(STATICFL) $(SI_INC) $(LDSTATIC)" --mips-lib $(abspath $(BM))/libng.a \
	        --mips-srcs "$(OMNG_SRC_slot_inspect) $(SI_CORE) src/common/omng_status.c" \
	        --test-args "--qemu $(QEMU) --stock2 $(SI_STOCK2) --ours $(SI_OURS) --hostbin $(SI_HOSTBIN) --vendor src/slot_inspect/xz-embedded"; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
