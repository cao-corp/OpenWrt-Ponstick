# SPDX-License-Identifier: GPL-2.0-only
# src/goi_decode/tool.mk — `omng goi_decode`: the U-Boot goi_config calibration decoded the way stock `optic config_apply`
# consumes it (TASKS #539; the record of every field: port_scoping/a4_specs/W630_goi_config_decode.md). Included by the top
# Makefile; it only appends to TOOL_BINS / TOOL_TESTS. The applet is linked into omng by src/omng/tool.mk
# (OMNG_SRC_goi_decode); its core (gd_core.c, gd_fields.c) and config_onu's archive parser (co_goi.c, co_inflate.c, co_pure.c)
# are omng's ONE shared copy, OMNG_GOI_ENGINE (W867; a sealed copy per applet until then).
#
#   build/host/gd_host      the PURE core for the host with ASan/UBSan (documents from given inputs; --conv one conversion)
#   build/mips/goi_decode   the applet (a symlink to omng)
#   make test-goi_decode    goi_decode_test.py: synthetic calibrations built NOW (never a unit's values) through the real
#                           archive format; the key set against the strings of the vendor optic binary; every conversion
#                           against an exact rational model; the CLI's parser, overlay, sanitizer, slot and section rules;
#                           the /proc temptable parser on text printed with the oracle's own format strings; robustness;
#                           the applet under qemu (same document as the host, read-only by -strace, --env through a fake
#                           fw_env.config, usage rc 2) and the rpcd method (goi_decode_rpc.py: the GOI-DECODE block of
#                           luci.gpon in the target ucode under qemu + the ACL line)
.DEFAULT_GOAL := all

GD_DIR   := src/goi_decode
# the goi_decode and goi_normalise applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_goi_decode       := src/goi_decode/goi_decode.c
OMNG_SRC_goi_normalise    := src/goi_decode/goi_normalise.c
GD_INC   := -I$(GD_DIR) -Isrc/common -Isrc/config_onu
GD_CORE  := $(addprefix $(GD_DIR)/,gd_core.c gd_fields.c) src/config_onu/co_goi.c src/config_onu/co_goirec.c src/config_onu/co_inflate.c \
            src/config_onu/co_pure.c
GD_WORK  ?= $(abspath $(SCRATCH))/goi_decode
# The vendor `optic` ELF is the goi_decode/goi_normalise REFERENCE oracle. Since #589 it is DROPPED from the shipped
# payload (gpon-stack-bin/files — we ship OUR musl optic), so the test takes the reference from the DONOR rootfs
# (unpacked/stock2, byte-identical: the payload used to be copied from it). GD_STOCK2 already points at the donor.
GD_OPTIC ?= $(GD_STOCK2)/rootfs/opt/lantiq/bin/optic
GD_DEFAULTS ?= $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/config/goi_defaults
GD_STOCK2 ?= $(BIG)/unpacked/stock2
GD_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
GD_ACL   ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/acl.d/luci-app-gpon.json
GD_UCODE_ROOT ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq

$(BH)/gd_host: $(GD_DIR)/test/gd_host.c $(GD_CORE) src/common/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(GD_INC) -o $@ $< $(GD_CORE) src/common/omng_status.c $(PURE_SRC) -lm

TOOL_TESTS += test-goi_decode

.PHONY: test-goi_decode
# (a PER-RUN work dir: several agents run `make test` in this tree at once; removed when the run passed)
test-goi_decode: $(BH)/gd_host $(BM)/omng $(BM)/goi_decode | $(SCRATCH)
	d=$(GD_WORK).$$$$; python3 $(GD_DIR)/test/goi_decode_test.py --host $(abspath $(BH))/gd_host \
	        --mips $(abspath $(BM))/goi_decode --omng $(abspath $(BM))/omng --qemu $(QEMU) --optic $(GD_OPTIC) \
	        --defaults $(GD_DEFAULTS) --stock2 $(GD_STOCK2) --plugin $(GD_PLUGIN) --acl $(GD_ACL) \
	        --ucode-root $(GD_UCODE_ROOT) --work $$d; rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

# TASKS #544 (W645): `omng goi_normalise`, the P0/P1 normaliser optic.sh runs around `optic config_apply`
#   make test-goi_normalise   goi_normalise_test.py: gd_norm's plan on synthetic vectors against an independent model of the CLI
#                             parser, goi_decode's modelling, the applet under qemu in a user+mount namespace (bind / unbind /
#                             idempotence / refusals / strace), the VENDOR optic CLI's ioctls with and without the bind (a
#                             test-only ioctl shim), and four gd_core.c mutants that must each fail
GN_WORK ?= $(abspath $(SCRATCH))/goi_normalise
# (the behaviour row runs goi_normalise_test.py without its mutants; test-goi_normalise-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-goi_normalise test-goi_normalise-mutants

.PHONY: test-goi_normalise test-goi_normalise-mutants
test-goi_normalise test-goi_normalise-mutants: $(BH)/gd_host $(BM)/omng | $(SCRATCH)
	d=$(GN_WORK).$$$$; python3 $(GD_DIR)/test/goi_normalise_test.py --host $(abspath $(BH))/gd_host \
	        --omng $(abspath $(BM))/omng --optic $(GD_OPTIC) --stock2 $(GD_STOCK2) --defaults $(GD_DEFAULTS) \
	        --cc $(CC) --work $$d $(if $(filter %-mutants,$@),--mutants); rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc
