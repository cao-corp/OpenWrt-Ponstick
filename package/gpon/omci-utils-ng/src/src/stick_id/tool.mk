# SPDX-License-Identifier: GPL-2.0-only
# src/stick_id/tool.mk — `omng stick_id [--json]`: which FALC ON SFP stick this is (TASKS #640, W847; design
# port_scoping/STICK_IDENTIFICATION.md §5; document: STATUS_SCHEMA.md §33). Included by the top Makefile; it only appends to
# TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk (OMNG_SRC_stick_id).
#
#   src/stick_id/sticks.json    the reference table (boards by U-Boot sha256 + U-Boot's flash map, the factory env marks, the
#                               preboot variants, MAC OUIs); maker NAMES from src/kb/kb.json `vendors`
#   src/stick_id/sticks_gen.h   GENERATED from both by gen_sticks.py (the C tables; kb_check's `tables` clause skips it)
#   build/host/sid_host         the PURE core (sid_core.c + uboot_inspect's ui_core.c) for the host with ASan/UBSan
#   build/mips/stick_id         the applet (a symlink to omng)
#   make test-stick_id          sticks_check.py (the table's shape, every src DATA/INFERENCE, every vendor id a kb.json vendor,
#                               the rows against the git-ignored dumps when present — a G-010S-A mtd0 via SID_CIG_UBOOT=PATH, W1175 — gen_sticks --check) + sid_test.py: every
#                               maker row of the design's table on SYNTHETIC env / U-Boot / cmdline / record fixtures, the
#                               unknown and conflicting-marks cases, user values that must not decide, the EEPROM record
#                               (this boot, another boot, malformed, nobus) and its fallback, the safety line, the committed
#                               tester BUILD.scrubbed.txt corpus, the host core == the applet under qemu, read-only by
#                               `qemu -strace`, D12 (status_check: canaries, strip without consent drops every personal field;
#                               the text summary carries none), the golden schema, a fuzz; then sid_rpc.py: luci.gpon's
#                               STICK-ID block in the target ucode under qemu (BROKEN PROBE, rc 2, until the inner patch
#                               port_scoping/a4_specs/W847_inner_luci_stick_id.patch is applied — or point STICK_ID_LUCI_PLUGIN /
#                               STICK_ID_LUCI_ACL at a patched copy)
#   make test-stick_id-mutants  (in MUTANT_TESTS) sid_mutate.py: each C mutant (a mark mis-weighted, a user value deciding, the
#                               EEPROM from the maker, …) must make a NAMED check fail; then the rpcd block's mutants
#   make test-stick_id-json     a synthetic tree's document (+ canaries) into the status-json fixtures (test-status-json)
#   make test-stick_id-pin SID_PIN=<tester_logs dir>   pin that report's verdict in test/corpus_pins.json (sid_test.py --pin: the
#                               verdict and the env keys it rests on shown; refused when it cannot be decided), then the corpus
#                               group over every report (TASKS #715; tester_report.py --file runs it)
.DEFAULT_GOAL := all

SID_DIR  := src/stick_id
# the stick_id applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_stick_id         := src/stick_id/stick_id.c   # ui_core.c + ui_hash.c: OMNG_SHARED (W852)
OMNG_DEP_stick_id         := src/stick_id/sticks_gen.h
# the core and the board / maker reader are OMNG_SHARED (src/omng/tool.mk); since W1291 only stick_id calls them (sfp_i2c's guard of
# sfp_eeprom.default.a0_source is the census of the router's bus), and the core reads that census through sfp_rd.c
SID_OMNG_SHARED           := src/stick_id/sid_core.c src/stick_id/sid_read.c
SID_INC  := -I$(SID_DIR) -Isrc/uboot_inspect -Isrc/sfp_i2c -Isrc/common
SID_CORE := $(SID_DIR)/sid_core.c src/uboot_inspect/ui_core.c src/uboot_inspect/ui_hash.c src/sfp_i2c/sfp_img.c src/sfp_i2c/sfp_rd.c \
            src/common/omng_status.c
SID_WORK ?= $(abspath $(SCRATCH))/stick_id
# the rpcd block lives in the inner tree's luci-app-gpon; a worktree may point these at a patched copy
STICK_ID_LUCI_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
STICK_ID_LUCI_ACL ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/acl.d/luci-app-gpon.json
SID_UCODE_ROOT ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq
SID_TESTER_LOGS ?= $(TOP)/port_scoping/tester_logs
SID_REAL ?= $(BIG)/device_backup

$(BH)/sid_host: $(SID_DIR)/test/sid_host.c $(SID_CORE) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(SID_INC) -o $@ $< $(SID_CORE) $(PURE_SRC)

TOOL_BINS  += $(BH)/sid_host
TOOL_TESTS += test-stick_id test-stick_id-mutants

.PHONY: test-stick_id test-stick_id-table test-stick_id-run test-stick_id-rpc test-stick_id-mutants test-stick_id-json test-stick_id-pin
test-stick_id: test-stick_id-table test-stick_id-run test-stick_id-rpc
test-stick_id-table:
	python3 $(SID_DIR)/gen_sticks.py --check
	python3 $(SID_DIR)/sticks_check.py --real $(SID_REAL)
# (a PER-RUN work dir: several agents run `make test` in this tree at once; removed when the run passed)
# (W908: + build/mips/omng_strip — sid_test strips the document as the logger would; the target never named it)
test-stick_id-run: $(BH)/sid_host $(BM)/omng $(BM)/stick_id $(BM)/omng_strip | $(SCRATCH)
	d=$(SID_WORK).$$$$; python3 $(SID_DIR)/test/sid_test.py --host $(abspath $(BH))/sid_host --mips $(abspath $(BM))/stick_id \
	        --omng $(abspath $(BM))/omng --qemu $(QEMU) --work $$d --tester-logs $(SID_TESTER_LOGS) \
	        --real $(SID_REAL); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
# TASKS #715: pin ONE tester report's maker / EEPROM verdict (corpus_pins.json; refused when it cannot be decided), then the corpus
# group over every report — what filing a report needs (port_scoping/scripts/tester_report.py --file runs it)
test-stick_id-pin: $(BH)/sid_host | $(SCRATCH)
	@[ -n "$(SID_PIN)" ] || { echo "test-stick_id-pin: SID_PIN=<tester_logs directory> is required" >&2; exit 2; }
	d=$(SID_WORK).pin.$$$$; python3 $(SID_DIR)/test/sid_test.py --host $(abspath $(BH))/sid_host --work $$d \
	        --tester-logs $(SID_TESTER_LOGS) --pin $(SID_PIN) && \
	python3 $(SID_DIR)/test/sid_test.py --host $(abspath $(BH))/sid_host --work $$d --tester-logs $(SID_TESTER_LOGS) \
	        --only corpus; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-stick_id-rpc:
	d=$(SID_WORK).rpc.$$$$; python3 $(SID_DIR)/test/sid_rpc.py --plugin $(STICK_ID_LUCI_PLUGIN) --acl $(STICK_ID_LUCI_ACL) \
	        --root $(SID_UCODE_ROOT) --qemu $(QEMU) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
test-stick_id-mutants: $(BH)/sid_host $(BM)/omng $(BM)/libng.a | $(SCRATCH)
	d=$(SID_WORK).mut.$$$$; python3 $(SID_DIR)/test/sid_mutate.py --top $(abspath .) --work $$d \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(SID_INC)" --pure "$(PURE_SRC)" --qemu $(QEMU) \
	        --tester-logs $(SID_TESTER_LOGS) --real $(SID_REAL) && \
	python3 $(SID_DIR)/test/sid_rpc.py --plugin $(STICK_ID_LUCI_PLUGIN) --acl $(STICK_ID_LUCI_ACL) --root $(SID_UCODE_ROOT) \
	        --qemu $(QEMU) --work $$d/rpc --mutants; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# the synthetic tree's document (canaries planted in the inputs it must NOT echo outside personal fields)
test-status-json: test-stick_id-json
test-stick_id-json: status-json-stamp $(BM)/omng $(BM)/stick_id | $(SCRATCH)
	d=$(SID_WORK).json.$$$$; python3 $(SID_DIR)/test/sid_test.py --json-only --mips $(abspath $(BM))/stick_id \
	        --qemu $(QEMU) --work $$d --status-json $(STATUS_JSON_DIR); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
