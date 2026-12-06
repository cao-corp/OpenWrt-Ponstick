# SPDX-License-Identifier: GPL-2.0-only
# src/gh_issue/tool.mk — TASKS #764 (W1274): the GitHub issue backend, /usr/libexec/omci-ng/gh_issue (LuCI's report form through
# rpcd luci.gpon gh_*, and `omng agent issue --submit`). Design: port_scoping/a4_specs/W1274_github_issue_backend.md.
#
#   build/mips/gh_issue           the program: DYNAMIC musl, a libuclient caller (libuclient dlopen()s libustream-ssl, the TLS
#                                 library — package DEPENDS +libuclient +libubox +libustream-mbedtls; both libraries carry this
#                                 tree's patches, W1281) and zlib (+zlib: the report's own INDEX.txt read from the bytes it
#                                 sends, src/common/omng_report.h — r684 part RV1) and libmbedcrypto (W1446 part RP: the sealed
#                                 block, gh_seal.c — the image's own mbedTLS, which libustream-mbedtls ships), unstripped
#   build/mips/gh_issue.stripped  what the package installs (`make release`)
#   build/host/gh_pure_test       the PURE half (texts, encoders, validators, the input) on x86_64 with ASan/UBSan
#   make test-gh_issue            the host unit test + the real program under qemu against a LOCAL fake GitHub (TLS with a
#                                 throwaway CA; device flow incl. slow_down / expired / denied, gist, issue) in a private
#                                 user+network namespace: every refusal path (no route, no DNS, an untrusted certificate, a
#                                 certificate for another host, an expired one, no login, no consent, a report whose own
#                                 INDEX.txt does not say "masked" — with consent, none, garbled, swapped in after the open —
#                                 and a new report asked for that did not come in the wait), the
#                                 token in no answer / stderr / request but the API's Authorization, the pinned roots file;
#                                 then rpcd luci.gpon's GH block in the image's ucode against a fake gh_issue (rpcd_gh_check.py);
#                                 the job (--detach, busy, stopped); the image's own uclient-fetch on its libuclient +
#                                 libustream-ssl (no request to another host's certificate, Content-Length bodies, a slow
#                                 upload resumed). GH_LIBS_DIR=DIR: a libustream-ssl.so / libuclient.so pair used instead of the
#                                 image's (an image built before the library patches fails those checks: they leak / stall)
#                                 W1446 part RP (TASKS #871): the foreign session (chunks, bounds, the format-3 log the logger
#                                 is handed, its export judged by its own header, the own-values search's refusal) and the model
#                                 reports (dry run, post, fallback: labels, no gist / the gist, no planted value anywhere) in
#                                 gh_issue_test.py; the SEALED block's round trip with a key pair of the test's own, a tampered
#                                 byte refused, the caps (seal_test.py: gh_issue seal under qemu, tools/unseal.py on the host)
#   make test-gh_issue-mutants    each security clause's mutant must make a named check fail (and unseal.py's tag check:
#                                 seal_test.py --mutants)
.DEFAULT_GOAL := all

GH_DIR      := src/gh_issue
GH_PURE     := $(GH_DIR)/gh_pure.c src/common/omng_status.c
GH_SYS      := $(GH_DIR)/gh_issue.c $(GH_DIR)/gh_net.c $(GH_DIR)/gh_seal.c src/common/omng_release.c
# the staging dir's libuclient + libubox: -isystem as omcid's glue (OMCID_GLUE_FL), linked as shared objects (libustream-ssl is
# libuclient's dlopen; recursive: TARGET_STAGING is src/omcid/tool.mk's, read after this file)
GH_LIBS      = -L$(TARGET_STAGING)/usr/lib -Wl,-rpath-link,$(TARGET_STAGING)/usr/lib -luclient -lubox -lz -lmbedcrypto
GH_LIBS_DIR ?=
GH_LIBS_ARG  = $(if $(GH_LIBS_DIR),--libs $(abspath $(GH_LIBS_DIR)))
GH_ROOTFS   ?= $(BIG)/openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq
GH_PEM      ?= $(GH_DIR)/files/gh_issue_ca.pem
# rpcd luci.gpon (the report form's methods, the GH block) — the inner tree's
GH_PLUGIN   ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
# W1441 part FL (TASKS #867): gh_issue — and NOTHING else of ours — is compiled as MIPS16e (the 34Kc implements it): it runs
# a few times per report, never on a hot path, and comes out 16 KB smaller (W1441_parts/FL.md (b)). omcid stays MIPS32 (MIPS16
# cost it 17 % of its speed), and so does omng (one program in two encodings grows the image). -minterlink-mips16: calls into
# libc and the shared libraries (MIPS32) go through JALX. The mutant build below is compiled the same way (what ships is tested)
GH_ISA      := -mips16 -minterlink-mips16

TOOL_BINS += $(BM)/gh_issue $(BH)/gh_pure_test
TOOL_TESTS += test-gh_issue test-gh_issue-mutants
.PHONY: test-gh_issue test-gh_issue-mutants

# (a release program, W1438: compiled and linked with the top Makefile's LTO_LD, against the release objects' libng.a — REL)
$(BM)/gh_issue: $(GH_SYS) $(GH_PURE) $(REL)/libng.a
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) $(GH_ISA) $(LTO_LD) -Isrc/common $(OMCID_GLUE_FL) $(LDDYN) -o $@ $(GH_SYS) $(GH_PURE) $(REL)/libng.a $(GH_LIBS)

$(BM)/gh_issue.stripped: $(BM)/gh_issue
	$(STRIP) -o $@ $<

$(BH)/gh_pure_test: $(GH_DIR)/test/gh_pure_test.c $(GH_PURE) lib/str/str.c lib/json/json.c | $(BH)
	$(HOSTCC) -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -Wno-unused-parameter \
	    -Ilib -Isrc/common -I$(GH_DIR) -DHOST_TEST -o $@ $(GH_DIR)/test/gh_pure_test.c $(GH_PURE) lib/str/str.c lib/json/json.c

# the qemu half runs inside `unshare -rn` (its own user + network namespace: the fake GitHub binds 443 on its loopback; no
# packet leaves) — host_guard.sh wraps it (the program under test must never reach the host's own paths)
test-gh_issue: $(BH)/gh_pure_test $(BM)/gh_issue | $(SCRATCH)
	$(BH)/gh_pure_test
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/gh_issue -- python3 $(GH_DIR)/test/gh_issue_test.py --prog $(abspath $(BM)/gh_issue) \
	    --rootfs $(GH_ROOTFS) --pem $(GH_PEM) --work $(abspath $(SCRATCH))/gh_issue $(GH_LIBS_ARG)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/gh_issue_rpcd -- python3 $(GH_DIR)/test/rpcd_gh_check.py --plugin $(GH_PLUGIN) \
	    --rootfs $(GH_ROOTFS) --work $(abspath $(SCRATCH))/gh_issue_rpcd
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/gh_issue_seal -- python3 $(GH_DIR)/test/seal_test.py --prog $(abspath $(BM)/gh_issue) \
	    --rootfs $(GH_ROOTFS) --work $(abspath $(SCRATCH))/gh_issue_seal
test-gh_issue-mutants: $(BM)/libng.a $(BM)/gh_issue | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/gh_issue_mut -- python3 $(GH_DIR)/test/gh_issue_test.py --mutants \
	    --make-vars 'TOOLCHAIN=$(TOOLCHAIN) TARGET_STAGING=$(TARGET_STAGING)' --rootfs $(GH_ROOTFS) --work $(abspath $(SCRATCH))/gh_issue_mut \
	    $(GH_LIBS_ARG)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/gh_issue_seal_mut -- python3 $(GH_DIR)/test/seal_test.py --mutants \
	    --prog $(abspath $(BM)/gh_issue) --rootfs $(GH_ROOTFS) --work $(abspath $(SCRATCH))/gh_issue_seal_mut

# a mutant build (gh_issue_test.py --mutants): the program from GH_MUT_DIR's copies of this directory's sources (one mutated)
.PHONY: gh-issue-mut
gh-issue-mut: $(BM)/libng.a
	$(OMCID_GLUE_CHK)
	@test -n "$(GH_MUT_DIR)" -a -n "$(GH_MUT_OUT)" || { echo "gh-issue-mut: GH_MUT_DIR and GH_MUT_OUT are needed" >&2; exit 2; }
	$(CC) $(STATICFL) $(GH_ISA) -I$(abspath $(GH_DIR)) -Isrc/common $(OMCID_GLUE_FL) $(LDDYN) -o $(GH_MUT_OUT) \
	    $(addprefix $(GH_MUT_DIR)/,gh_issue.c gh_net.c gh_seal.c gh_pure.c) src/common/omng_status.c src/common/omng_release.c $(BM)/libng.a $(GH_LIBS)
