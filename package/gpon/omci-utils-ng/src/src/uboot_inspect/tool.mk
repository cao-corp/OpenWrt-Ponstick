# SPDX-License-Identifier: GPL-2.0-only
# src/uboot_inspect/tool.mk — `omng uboot_inspect [<device>]`: what U-Boot is on the unit (TASKS #531 item 16; notes:
# port_scoping/omci_utils/IMPL_UBOOT_INSPECT.md, document: STATUS_SCHEMA.md §14). Included by the top Makefile; it only
# appends to TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_uboot_inspect).
#
#   build/host/ui_host          the PURE core (sizes, md5/sha256, banners, strings, default env, document) for the host with
#                               ASan/UBSan: inspect an image file, or fuzz it (--fuzz)
#   build/mips/uboot_inspect    the applet (a symlink to omng)
#   make test-uboot_inspect     uboot_inspect_test.py: SYNTHESIZED U-Boot-like partitions built NOW (no real binary in the repo):
#                               the document's fields, md5/sha256 against hashlib (every length 0..300 + the partitions), the
#                               default env (copies, a trimmed first entry, cut, none), robustness + a fuzz; the applet under
#                               qemu (same document as the host build, read-only by qemu -strace, usage, missing / too big
#                               device, `omng uboot_inspect`); the golden schema. When the git-ignored device_backup/ dumps
#                               exist (UI_REAL), also the REAL partitions: version string, default-env count, digests
#                               (never copied into the repo). Then uboot_inspect_rpc.py: luci.gpon's UBOOT-INSPECT block in
#                               the target ucode under qemu (partition choice, env diff and its secret rule, errors, ACL)
#   make test-uboot_inspect-mutants  (in MUTANT_TESTS) ui_mutate.py: each C mutant must make a NAMED check fail; then every
#                               mutant of the rpcd block (uboot_inspect_rpc.py --mutants). ~1.5 min
#   make test-uboot_inspect-json    a synthetic partition's document (+ canaries) into the status-json fixtures (test-status-json)
.DEFAULT_GOAL := all

UI_DIR    := src/uboot_inspect
# the uboot_inspect applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_uboot_inspect    := src/uboot_inspect/uboot_inspect.c
UI_INC    := -I$(UI_DIR) -Isrc/common
UI_CORE   := $(addprefix $(UI_DIR)/,ui_core.c ui_hash.c)
UI_WORK   ?= $(abspath $(SCRATCH))/uboot_inspect
UI_REAL   ?= $(BIG)/device_backup/mtd0_uboot.bin $(BIG)/device_backup/spare/spare_mtd0_uboot.bin
UI_REAL_ENV ?= $(BIG)/device_backup/mtd1_uboot_env.bin $(BIG)/device_backup/spare/spare_mtd1_uboot_env.bin
UI_LUCI_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
UI_LUCI_ACL ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/acl.d/luci-app-gpon.json
UI_UCODE_ROOT ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq

$(BH)/ui_host: $(UI_DIR)/test/ui_host.c $(UI_CORE) src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(UI_INC) -o $@ $< $(UI_CORE) src/common/omng_status.c $(PURE_SRC)

TOOL_BINS  += $(BH)/ui_host
TOOL_TESTS += test-uboot_inspect test-uboot_inspect-mutants

.PHONY: test-uboot_inspect test-uboot_inspect-rpc test-uboot_inspect-json test-uboot_inspect-mutants
# (a PER-RUN work dir, $(UI_WORK).<pid>: several agents run `make test` in this tree at once; removed when the run passed)
test-uboot_inspect: $(BH)/ui_host $(BM)/omng $(BM)/uboot_inspect | $(SCRATCH)
	d=$(UI_WORK).$$$$; python3 $(UI_DIR)/test/uboot_inspect_test.py --host $(abspath $(BH))/ui_host \
	        --mips $(abspath $(BM))/uboot_inspect --omng $(abspath $(BM))/omng --qemu $(QEMU) --work $$d \
	        $(foreach r,$(UI_REAL),--real $(r)) $(foreach r,$(UI_REAL_ENV),--real-env $(r)) && \
	python3 $(UI_DIR)/test/uboot_inspect_rpc.py --plugin $(UI_LUCI_PLUGIN) --acl $(UI_LUCI_ACL) --root $(UI_UCODE_ROOT) \
	        --qemu $(QEMU) --work $$d/rpc; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
# the mutation half (#512): every C mutant (ui_mutate.py) and every mutant of the rpcd block must make a NAMED check fail
test-uboot_inspect-mutants: $(BH)/ui_host $(BM)/omng $(BM)/uboot_inspect $(BM)/libng.a | $(SCRATCH)
	d=$(UI_WORK).mut.$$$$; python3 $(UI_DIR)/test/ui_mutate.py --top $(abspath .) --work $$d/c \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(UI_INC)" --pure "$(PURE_SRC)" \
	        --mips-cc "$(CC) $(STATICFL) $(UI_INC) $(LDSTATIC)" --mips-lib $(abspath $(BM))/libng.a \
	        --test-args "--qemu $(QEMU)" && \
	python3 $(UI_DIR)/test/uboot_inspect_rpc.py --plugin $(UI_LUCI_PLUGIN) --acl $(UI_LUCI_ACL) --root $(UI_UCODE_ROOT) \
	        --qemu $(QEMU) --work $$d/rpc --mutants; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-uboot_inspect-rpc:
	d=$(UI_WORK).rpc.$$$$; python3 $(UI_DIR)/test/uboot_inspect_rpc.py --plugin $(UI_LUCI_PLUGIN) --acl $(UI_LUCI_ACL) \
	        --root $(UI_UCODE_ROOT) --qemu $(QEMU) --work $$d --mutants; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# the document of a synthetic partition (canaries planted in bytes it must NOT report) for common/tool.mk's
# `test-status-json` (status_check.py --all validates every tool's document of THIS run against the golden schema)
test-status-json: test-uboot_inspect-json
test-uboot_inspect-json: status-json-stamp $(BM)/omng $(BM)/uboot_inspect | $(SCRATCH)
	d=$(UI_WORK).json.$$$$; python3 $(UI_DIR)/test/uboot_inspect_test.py --json-only --mips $(abspath $(BM))/uboot_inspect \
	        --qemu $(QEMU) --work $$d --status-json $(STATUS_JSON_DIR); rc=$$?; \
	[ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
