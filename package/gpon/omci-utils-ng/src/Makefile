# SPDX-License-Identifier: GPL-2.0-only
# omci-utils-ng — ONE program, /usr/sbin/omng (every tool an applet), OUR omcid, and their tests (TASKS #492, D29).
#
#   make release         MIPS: what the OpenWrt image package installs (package/gpon/omci-utils-ng), in build/mips/:
#                        omng (static musl, multi-call; omci_ngd one of its applets) and omcid.stripped (OUR omcid); the
#                        package links every tool's path to omng
#   make                 everything above + build/mips/<applet> (symlinks to omng: what the tests and callers run),
#                        build/mips/libng.a (lib/: what no C library has — TASKS #608 (2), W833; lib/README.md)
#   make test            = check + test-host + test-mips + test-lib-regress + every tool's tests (src/*/tool.mk) + test-omng
#   make test-host       lib/'s PURE tier for x86_64 with ASan+UBSan
#   make test-mips       lib_test as a static big-endian MIPS program under qemu-mips-static
#   make test-lib-regress lib/'s regression tests for REVIEW_RT_ENV (W487): test-uenv-fault (every crash point and I/O
#                        failure of the env write, both U-Boot 2011.12 and fw_env selection rules), test-uenv-model (the
#                        write-protocol model), test-uci-race (two concurrent UCI commits), test-clock (bounded waits with a
#                        failing clock)
#   make check           check-gen (the CRC tables, the agent reference: src/agent/ref/gen_ref.py), check-test-payloads, check-syscall-lint (errno read right after the
#                        call, close-on-exec: tools/syscall_lint.py), check-spdx (every source file's licence line:
#                        tools/spdx_check.py, LICENSES/README.md), check-hdr-deps (no host helper can go stale: each depends on
#                        every file its compile reads — the compiler's own list, tools/depcc.sh; tools/hdr_deps.py)
#   make sizes           text/data/bss of every artefact
#
# Toolchain: the OpenWrt musl toolchain. Every program is a musl program (hosted). (Until TASKS #632 step 3, W830, lib_hook.so
# was built freestanding beside them — PICFL, rt/rt_free.c + rt/rt_mem.c, build/mips/librt_pic.a — to run inside the vendor
# uClibc omcid; it left with src/omci_io/.)
TOP        := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
# BIG: the checkout that HOLDS openwrt-build/ (gitignored) — TOP itself, or, in a git worktree (.claude/worktrees/…, agents),
# the main checkout found through git's common dir; every default below that reads the build tree uses it (2026-10-15: the
# worktree defaults pointed at a missing tree, so `make check` / the cross build failed there unless TOOLCHAIN was passed)
BIG        := $(if $(wildcard $(TOP)/openwrt-build/openwrt),$(TOP),$(abspath $(shell git -C $(TOP) rev-parse --path-format=absolute --git-common-dir 2>/dev/null)/..))
TOOLCHAIN  ?= $(BIG)/openwrt-build/openwrt/staging_dir/toolchain-mips_24kc_gcc-15.3.0_musl
CROSS      ?= $(TOOLCHAIN)/bin/mips-openwrt-linux-
CC         := $(CROSS)gcc
READELF    := $(CROSS)readelf
OBJDUMP    ?= llvm-objdump-18
SIZE       := $(CROSS)size
STRIP      := $(CROSS)strip
export STAGING_DIR := $(BIG)/openwrt-build/openwrt/staging_dir
QEMU       ?= qemu-mips-static
HOSTCC     ?= gcc
# (W832: device_backup/ and unpacked/ are gitignored like openwrt-build/ — in a git worktree they live in BIG, the main checkout)
SPARE_ENV  ?= $(BIG)/device_backup/spare/spare_mtd1_uboot_env.bin
STOCK2_ETC ?= $(BIG)/unpacked/stock2/rootfs/etc
# stock2's rootfs (the comparisons with stock2 / the pinned lib_hook.so run its uClibc): src/omci_io/tool.mk defined it until
# TASKS #632 step 3 — every tool.mk and the mutants' --make-vars use it
STOCK2_ROOT ?= $(BIG)/unpacked/stock2/rootfs

B          := build
BM         := $(B)/mips
BH         := $(B)/host
SCRATCH    := $(B)/scratch
# #514 (2026-10-01): several `make test` runs share this tree (agents do that). Within ONE run every target has its own work
# dir; across runs the SAME target meets itself on a fixed build/scratch path. Every recipe that owns such a path runs under
# tools/scratch_lock.py: --ex/--fresh PATH = exclusive (a work dir it deletes and refills), --sh PATH = shared (it only reads
# a DETERMINISTIC product of another target: vlan_ref, the config_onu vectors, the rules codes). A second run waits, then
# runs (BROKEN PROBE rc 2 after an hour). Drivers that lock for themselves (monitor suite.sh, pipes_test, diffrun.sh,
# guard_test.sh, vlan_sbx.py, sbx_diff.py) and per-run dirs (<dir>.<pid>) are left as they are. status_json is per RUN (below).
SCRATCH_LOCK := python3 $(abspath tools/scratch_lock.py)
# The status documents (STATUS_SCHEMA.md §1) are per-run EVIDENCE, not a deterministic product: in a run that stamps them
# (goal test / test-behaviour / test-status-json) they go to status_json.<pid of this make>, which status-json-stamp
# creates EMPTY, so test-status-json and the strip tests read exactly this run's documents (#514: the strip tests had read
# whatever earlier runs left, 181 vs 203 cases). Once test-status-json has validated them, build/scratch/status_json is
# pointed at that directory (a symlink, swapped atomically): run alone, the strip tests and a producer read/write the
# last validated set, as before. A dead run's directory is removed by the next stamp.
STATUS_JSON_LINK := $(abspath $(SCRATCH))/status_json
ifneq ($(filter test test-behaviour test-status-json,$(MAKECMDGOALS)),)
STATUS_JSON_RUN := $(shell echo $$PPID)
STATUS_JSON_DIR := $(STATUS_JSON_LINK).$(STATUS_JSON_RUN)
else
STATUS_JSON_DIR := $(STATUS_JSON_LINK)
endif

GCCINC     := $(shell $(CC) -print-file-name=include)

# D23 (user, 2026-09-26): the image's userland flags — openwrt .config CONFIG_TARGET_OPTIMIZATION "-Os -pipe -mno-branch-likely
# -mips32r2 -mtune=34kc -mdsp" + CONFIG_EXTRA_OPTIMIZATION "-fno-caller-saves -fno-plt".
ARCHFLAGS  := -mips32r2 -mtune=34kc -mno-branch-likely -mno-mips16 -msoft-float -mdsp -EB -mabi=32
# qemu-mips 8.x's default CPU traps on DSP instructions (lwx) — musl itself is -mdsp: every qemu run needs a 34K model
export QEMU_CPU ?= 34Kf
# -Wno-format-truncation (W833): since rt_fmt.c went, snprintf is musl's and GCC sees it; the tree's convention for log lines and
# display text is a bounded buffer whose truncation is accepted (rt_snprintf's contract), which this heuristic flags at 24 sites.
# A PATH must never be cut silently: those sites check snprintf's return (co_stall_sys.c write_atomic and its fd links were the
# two that did not, fixed then); a new path builder uses sb_path_join or checks the return.
WARN       := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wno-unused-parameter -Wno-format-truncation -Werror
# The PROGRAMS (musl, hosted): STATICFL compiles every program object, LDSTATIC links a static program (omng and every test).
# -static-libgcc: the 64-bit division helpers are linked in. (A program reads its environment through `environ` and its
# name through musl's program_invocation_short_name; rt_main.c's record went with W833.)
STATICFL   := -std=gnu11 -Os -fno-caller-saves -fno-plt -fno-common -fvisibility=hidden -fno-asynchronous-unwind-tables \
              -fno-unwind-tables -ffunction-sections -fdata-sections $(ARCHFLAGS) $(WARN) -Ilib
LDSTATIC   := -static -static-libgcc -Wl,--gc-sections -Wl,-z,noexecstack -Wl,--build-id=none
# Objects do not depend on the flags above, so a flag change (D23, 2026-09-26: `make release` then said "Nothing to be done")
# would silently keep the old code. A signature of every MIPS flag set is kept in $(B)/.flagsig; when it changes, the MIPS
# outputs ($(BM)) are removed and rebuilt. Host builds ($(BH)) use host flags and are left alone.
FLAGSIG    := $(shell printf '%s\n' '$(STATICFL)' '$(LDSTATIC)' | md5sum | cut -c1-16)
$(shell mkdir -p $(B); if [ "$$(cat $(B)/.flagsig 2>/dev/null)" != "$(FLAGSIG)" ]; then rm -rf $(BM); echo $(FLAGSIG) > $(B)/.flagsig; fi)
# The HOST helpers ($(BH)/<name>: one command compiles several sources and links them) depend on every file their compile
# reads because the COMPILER says which: tools/depcc.sh runs each one's command with GCC writing <name>.d (one rule per
# source, -MP), and make reads those files, so no host rule lists a header by hand (W1334 T6: hand lists missed one in 21 of
# the 46 helpers, and three helpers did not depend on the lib/ sources they compile; tools/hdr_deps.py checks every helper,
# `make check-hdr-deps`). -MMD would not do: in a several-source command each compile rewrites the one file, and only the
# last source's headers survive. `override`: a HOSTCC given on the command line is wrapped too. A tree whose helpers were
# built before this rule has no .d files: build/host is emptied once (its marker), so no helper outlives the lists it was
# built under. (The MIPS programs and objects still list their headers by hand; the headers a SHARED source reads are one list
# per source, src/common/tool.mk HDRS_<source>, which every MIPS rule compiling it names.)
$(BH)/%: override HOSTCC := $(abspath tools/depcc.sh) $(HOSTCC)
$(shell [ -f $(BH)/.deps_by_compiler ] || { rm -rf $(BH) && mkdir -p $(BH) && : > $(BH)/.deps_by_compiler; })
-include $(wildcard $(BH)/*.d)

# lib/ (TASKS #608 (2), W833: rt/ went — what musl has is musl's; each library here is what no C library, or only an OpenWrt
# shared library, has; lib/README.md gives each one's reason): PURE (also compiled for the host tests) + SYS (MIPS programs)
PURE_SRC   := lib/str/str.c lib/parse/parse.c lib/arena/arena.c lib/crc32/crc32.c lib/sha256/sha256.c lib/sha512crypt/sha512crypt.c lib/ucf/ucf.c \
              lib/uenv/uenv.c lib/mtd/mtd.c lib/gpon/cli_join.c lib/json/json.c
SYS_SRC    := lib/io/io.c lib/mono/mono.c lib/proc/proc.c lib/evloop/evloop.c lib/slog/slog.c lib/gpon/gpon.c
HDRS       := $(wildcard lib/*/*.h)

LIB_OBJS   := $(patsubst lib/%.c,$(BM)/obj/lib/%.o,$(PURE_SRC) $(SYS_SRC))

.PHONY: all test test-host test-mips check check-gen check-syscall-lint check-spdx sizes clean
.PHONY: test-lib-regress test-uenv-fault test-uenv-model test-uci-race test-clock
# ---- per-tool fragments (2026-09-25): each tool lives in src/<tool>/ and ships src/<tool>/tool.mk, which appends its test
#      binaries to TOOL_BINS and its tests to TOOL_TESTS; src/omng/tool.mk builds THE program from their sources.
#      src/omng/tool.mk is read LAST (W917, #658 F-R): an applet's file list (OMNG_SRC_<applet>) is defined ONCE, in its own
#      tool.mk, and omng's per-applet rules expand it in their prerequisites when they are read.
TOOL_BINS :=
TOOL_TESTS :=
# for a tool.mk's test builds: OBJ_SWAP(name,variant,objects) = the objects with $(BM)/obj/<name>.o replaced by its mutant
# $(BM)/obj/<variant>.o (W917: each applet's objects derive from its one list, OMNG_SRC_<applet>, and a mutant build swaps one)
OBJ_SWAP = $(patsubst $(BM)/obj/$(1).o,$(BM)/obj/$(2).o,$(3))
.DEFAULT_GOAL := all
-include $(filter-out src/omng/tool.mk,$(sort $(wildcard src/*/tool.mk))) src/omng/tool.mk
# the omcid exec-diff harness (#375): `make omcid-xdiff-bin` = OUR daemon linked with the fake-driver --wrap backend
-include tools/omcid_exec_diff/xdiff.mk
# the omcid coverage ledger (#375): stock2's handler-reachable functions + ioctls vs ours (`make test-omcid-coverage`)
-include tools/omcid_coverage.mk
-include tools/omcid_fuzz/fuzz.mk
# the policy stage's deterministic-classifier tests that outlived it (src/omcid/pol/pol.mk: test-pol-det)
-include src/omcid/pol/pol.mk
# TASKS #672 (W963): the chip forwarding model — frame_walk's mutation selftest (host python, no qemu, ~2 s; it reads only
# tools/frame_walk/fixtures/)
TOOL_TESTS += test-frame-walk
.PHONY: test-frame-walk
test-frame-walk:
	python3 tools/frame_walk/fw_selftest.py
# TASKS #672 (W974): the corpus gate's mutation selftest (host python, no qemu, < 1 s; reads tools/corpus/goldens, the MEO report's
# read-back tick and its frame-walk label) + W1187 (TASKS #717): the owner-delivery guard's judge mutants (delivery_check.py, < 1 s;
# its corpus run is a measurement: host_guard.sh -- delivery_check.py run --trees T --out DIR) + W1334 T12: the replay box's
# persona library, laid as the image's package recipe lays it (omcid_exec_diff.py --selftest-library, no qemu, < 1 s)
TOOL_TESTS += test-corpus-gate
.PHONY: test-corpus-gate
test-corpus-gate:
	python3 tools/corpus/corpus_gate.py selftest
	python3 tools/corpus/delivery_check.py selftest
	python3 -I tools/omcid_exec_diff/omcid_exec_diff.py --selftest-library
# W1080 (TASKS #685): the identity-only replay's selftest (host python, no qemu, ~2 s; reads tools/corpus/identity_fixtures/ — one
# tester session's unit / identity-only / identity + one setting end states, pinned by `selftest --live --write-fixtures`): a
# mutant SETTING must change the count, and every scorer mutant must move the score
TOOL_TESTS += test-corpus-identity
.PHONY: test-corpus-identity
test-corpus-identity:
	python3 tools/corpus/corpus_identity.py selftest
# W1334 part T31 (W1427 V8): a landing's walk — the three readings' judge on planted end states and olt_asked records (host
# python, no qemu, < 5 s; the standing PPTP session's golden as the end state), each of its mutants caught
TOOL_TESTS += test-landing-walk
.PHONY: test-landing-walk
test-landing-walk:
	python3 tools/corpus/landing_walk.py --selftest

# what the OpenWrt image package installs (package/gpon/omci-utils-ng; nothing sandbox-only, nothing outside this tree):
# omng and, since TASKS #375's swap (2026-10-14), OUR omcid (stripped; build/mips/omcid keeps the symbols for the gates).
# libomio.so left the release then: lib_hook's code is inside our omcid (TASKS #608 item 1); the library is still built
# for the tests that ran it under stock2's omcid; TASKS #632 step 3 (W830) deleted it with src/omci_io/ — the comparisons that
# needed a lib_hook.so ran THE LAST one until TASKS #672 Part 2 (W975) deleted the policy stage and its pinned references.
# (TASKS #632 N2.7 (W828) added omci_ngd as its own dynamic program; TASKS #663 (W938) made it an omng applet again — libubus /
#  libubox linked statically into omng: src/omng/tool.mk)
# TASKS #764 (W1274): gh_issue, the GitHub issue backend — its own DYNAMIC program (libustream-ssl is a shared object: a static
# omng cannot load TLS), installed at /usr/libexec/omci-ng/gh_issue (src/gh_issue/tool.mk)
RELEASE_BINS := $(BM)/omng $(BM)/omcid.stripped $(BM)/gh_issue.stripped
.PHONY: release
release: $(RELEASE_BINS)

all: $(TOOL_BINS) $(BM)/libng.a $(BM)/lib_test

$(BM)/obj $(BM)/test $(BH) $(SCRATCH):
	mkdir -p $@

# ---- MIPS objects ----
$(BM)/obj/lib/%.o: lib/%.c $(HDRS) | $(BM)/obj
	@mkdir -p $(dir $@)
	$(CC) $(STATICFL) -c $< -o $@

# built under a temporary name and renamed: a concurrent make in the same tree never links a half-written archive
$(BM)/libng.a: $(LIB_OBJS)
	rm -f $@.tmp.$$$$ && $(CROSS)ar rcs $@.tmp.$$$$ $^ && mv -f $@.tmp.$$$$ $@

# lib/proc/proc.c is compiled into lib_test with its test hooks (-DPROC_TEST_HOOKS: the forced fallback and the back-off
# counters, W1352) ahead of libng.a, whose proc.o is then never pulled; libng.a carries no hook
$(BM)/lib_test: tests/lib_test.c lib/proc/proc.c $(BM)/libng.a $(HDRS)
	$(CC) $(STATICFL) $(LDSTATIC) -DPROC_TEST_HOOKS -o $@ tests/lib_test.c lib/proc/proc.c $(BM)/libng.a

# ---- tests ----
# #512 (2026-10-01): the suite in TWO halves —
#   test-behaviour  every test of the code itself (gate 2iz: every bless needs it; bless.sh runs it when its inputs changed)
#   test-mutants    the MUTATION runs, which test the TESTS (each mutant must be caught): ~72 % of the suite's CPU; the tester
#                   release needs them — bless.sh runs them since W1172 (suite omci-utils-ng-mutants) and 2iz requires them.
# `make test` = both. STAMPS (W912, 2026-10-25): tools/suite_stamp.py runs each GOAL of these two lists under strace and stamps it
# for the inputs it read (its make closure's files + its traced reads), so `suite_stamp.py --suite omci-utils-ng run` re-runs only
# the goals whose inputs changed; a plain `make test` runs everything and stamps nothing. EVERY test target is in one of the two
# lists, run by a suite list row, or exempted with its reason — `make check` (check-test-targets) fails otherwise.
# W912 (2026-10-25): mutation proofs and harnesses that ran in NO suite (each said "not in `make test`"; `make test` showed some
# broken for days, and one mutant's anchor had rotted): every one is a test of a test, so it gates the tester release.
# The per-row stamps (tools/suite_stamp.py) re-run each only when the inputs it reads change.
ORPHAN_MUTANT_TESTS := test-common-envguard-mutate test-config_onu-mutate test-config_onu-ident-mutate test-pipes-mutate \
                   test-sfp_i2c-a0v-mutate test-sfp_i2c-a2keep-mutate test-sfp_i2c-loid586-mutate \
                   test-sfp_i2c-handover-mutate test-sfp_i2c-stopflush-mutate test-sfp_i2c-authmode-mutate test-sfp_i2c-spawn-mutate \
                   test-proc-host-mutate \
                   test-sfp_i2c-procenable-mutate test-sfp_i2c-rdmap-mutate test-sfp_i2c-thrjson-mutate test-sfp_i2c-thrrestore-mutate \
                   test-sfp_i2c-wp-mutate test-ident-matrix-mutants
MUTANT_TESTS    := test-assist-mutants test-status-mutants test-config_onu-uboot-mutate \
                   test-slot_inspect-mutants test-omci_ngd-mutants test-qos_hw-mutants test-mib-mutants \
                   test-uboot_inspect-mutants test-vlan_hw-mutants test-qos_prov-mutants test-slog-mutants \
                   test-us_grant-mutants test-flash_health-mutants test-stick_id-mutants test-omcid-hook-mutants test-omcid-mutants \
                   test-monitor-sbx-mutants test-pol-det-mutants test-trace-mutants \
                   test-unit_env-mutants test-agent-mutants \
                   test-flash_test-mutants test-slot_verify-mutants test-omcid-fallback-mutants test-omcid-record-mutants test-omcid-logtarget-mutants test-omcid-envopen-mutants test-flash_map-mutants \
                   test-config_onu-keys-mutants test-omcid-persona-mutants test-omcid-accept-mutants test-omcid-mode-mutants test-omcid-asked-mutants \
                   test-omcid-olt-mutants test-omcid-request-mutants \
                   test-config_onu-credchange-mutants test-config_onu-migrate-mutants test-config_onu-boot-mutants \
                   test-config_onu-boot-estop-mutants test-mgmt_probe-mutants test-profile-mutants test-gh_issue-mutants \
                   test-lldp_mndp-mutants test-omcid-netifd-mutants \
                   $(ORPHAN_MUTANT_TESTS)
# W912: behaviour checks that ran in no suite — the omcid encoder's proof (2 s), omci_trace --assist == diagnose.uc (~40 s), the
# identity matrix against r657 (~45 s), the vendor-CLI exec diff (#589's onu / otop / gtop applets vs the vendor ELFs, ~6 min)
# W1168: the vendor-CLI exec diff as one goal per TOOL (test-vendor-exec-diff-<tool>; test-vendor-exec-diff is their aggregate) so
# make runs the tools side by side: one goal ran them one after another (~11 min, the suite's third-longest row)
VEXD_TOOLS  := $(sort $(basename $(notdir $(filter-out tools/vendor_exec_diff/cases/_%,$(wildcard tools/vendor_exec_diff/cases/*.py)))))
VEXD_SHARDS := $(addprefix test-vendor-exec-diff-,$(VEXD_TOOLS))
ORPHAN_BEHAVIOUR_TESTS := test-omcid-xdiff-encode test-trace-assist test-ident-matrix $(VEXD_SHARDS)
BEHAVIOUR_TESTS := $(filter-out $(MUTANT_TESTS) test-omci_ngd test-qos_hw test-vlan_hw,check test-host test-mips test-lib-regress \
                   $(TOOL_TESTS)) $(NGD_BEHAVIOUR_TESTS) $(QH_BEHAVIOUR_TESTS) $(VH_BEHAVIOUR_TESTS) $(ORPHAN_BEHAVIOUR_TESTS)
.PHONY: test-behaviour test-mutants
test: test-behaviour test-mutants
test-behaviour: $(BEHAVIOUR_TESTS)
test-mutants: $(MUTANT_TESTS)

# #512 (2026-10-01): the test targets run IN PARALLEL by default — `make -k test` was 30-60 min serial, mostly sandboxes sitting
# out wall-clock windows one after another. TEST_JOBS targets at once (a command-line -jN overrides it: `make -j1 -k test` is
# the serial reference), each target's output printed whole when it ends (--output-sync=target). The drivers fan their own cases
# out through tools/test_slots.py, whose machine-wide slot pool bounds the total however many targets and `make test` runs
# overlap. Only for test goals: a plain build (and the OpenWrt package build, which runs `make release`) is untouched.
# never empty: a bare -j is UNLIMITED (it happened under suite_profile's wrapper SHELL, which also ran this $(shell): 64 targets at once)
TEST_JOBS ?= $(or $(strip $(shell n=$$(nproc 2>/dev/null || echo 4); echo $$(( n > 4 ? n / 2 : 2 )))),4)
ifneq ($(filter test test-% check check-%,$(MAKECMDGOALS)),)
MAKEFLAGS += -j$(TEST_JOBS) --output-sync=target
endif
# Every producer of a status document must start after status-json-stamp (status_check refuses a document older than the
# stamp): a serial make got that from test-status-json's left-to-right prerequisites, a parallel one needs it said.
STATUS_JSON_PRODUCERS := test-monitor-sbx test-sfp_i2c-sandbox test-omci_ngd-events test-omci_ngd-json-status \
                         test-omci_ngd-live-sbx test-qos_hw-sbx
$(STATUS_JSON_PRODUCERS): | status-json-stamp
# The strip tests (D12) read EVERY document under $(STATUS_JSON_DIR): in a full `make test` (this run's own directory, above)
# they start only once test-status-json and all its producers are done, so they read this run's complete, validated set.
# (Only when test-status-json runs in the same make — `test`, `test-behaviour`, or suite_stamp's goal list with both: run alone
# they read the last validated set, instead of first running every sandbox.)
ifneq ($(filter test test-behaviour test-status-json,$(MAKECMDGOALS)),)
test-common-strip-uc test-common-strip-c: | test-status-json
endif

HOST_TEST_FL := -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra \
                -Wno-unused-parameter -Wno-format-truncation -Ilib -DHOST_TEST
$(BH)/lib_test: tests/lib_test.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -o $@ tests/lib_test.c $(PURE_SRC)
test-host: $(BH)/lib_test | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/host -- $(BH)/lib_test $(abspath $(SCRATCH))/host $(SPARE_ENV) $(STOCK2_ETC)

# a PER-RUN scratch dir (mips.<pid>), named RELATIVE to build/scratch: several agents run `make test` in this tree at
# once, and a shared dir let one run's FIFO/lock tests see another's; relative, so no path nears the 96-byte env
# path / 108-byte socket path limits wherever the tree lives
test-mips: $(BM)/lib_test | $(SCRATCH)
	cd $(SCRATCH) && d=mips.$$$$ && $(QEMU) $(abspath $(BM)/lib_test) $$d $(SPARE_ENV) $(STOCK2_ETC); \
	  rc=$$?; rm -rf "./$${d:?}"; exit $$rc

# ---- lib/'s regression tests (REVIEW_RT_ENV W487 -> W493). Each links a copy of ONE lib source compiled with a
#      force-included test header (tests/*_inject.h / *_delay_*.h) into build/mips/test/; libng.a is never altered.
#      Synthetic data only: nothing here reads or copies unit data.
test-lib-regress: test-uenv-model test-uenv-fault test-uci-race test-clock test-proc-host test-slog-drop

# TASKS #812 follow-up: slog.c on a FULL /dev/log queue — a burst, a frozen / killed / absent logd, threads, a fork, a module
# thread of the supervisor restarted on one structure (src/omci_ngd/ngd_mod.c, linked in: the descriptors stay flat), a module
# stream ending with the queue full (its count said by its next run, or by the process's report at exit): no slog() call waits,
# every dropped line is counted and said once in front of the next line taken, a kernel-log line is not a drop. Where a verdict
# must not depend on the machine's load the producer syncs with the fake logd (it waits until the queue was read).
# In a fresh network namespace (unshare -rn): net.unix.max_dgram_qlen 10, the unit's — the laptop's 512 would hide every case;
# the program measures the queue first and is a BROKEN PROBE (rc 2) on any other. Its mutants: test-slog-mutants.
$(BM)/slog_drop_test: tests/slog_drop_test.c src/omci_ngd/ngd_mod.c src/omci_ngd/ngd_mod.h $(BM)/libng.a $(HDRS)
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ tests/slog_drop_test.c src/omci_ngd/ngd_mod.c $(BM)/libng.a
.PHONY: test-slog-drop
test-slog-drop: $(BM)/slog_drop_test | $(SCRATCH)
	@unshare -rn true || { echo "test-slog-drop: BROKEN PROBE — no user + network namespace (unshare -rn refused)"; exit 2; }
	cd $(SCRATCH) && d=slog_drop.$$$$ && unshare -rn $(QEMU) $(abspath $(BM)/slog_drop_test) $$d; \
	  rc=$$?; rm -rf "./$${d:?}"; exit $$rc

# TASKS #673: proc_spawn always starts its child clean (no signal blocked, every signal at its default) — a NATIVE host build of
# lib/proc (tests/host_sys_shim.c; qemu-user would hide an inherited mask), run from a thread that blocks every signal:
# proc_spawn + proc_wait, proc_capture (ocal's fw_setenv path), opt.keep / opt.setsid. Its mutants: test-proc-host-mutate.
PROC_HOST_SRC := tests/proc_host_test.c lib/proc/proc.c lib/mono/mono.c lib/str/str.c tests/host_sys_shim.c
$(BH)/proc_host_test: $(PROC_HOST_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -DPROC_TEST_HOOKS -o $@ $(PROC_HOST_SRC) -lpthread
.PHONY: test-proc-host test-proc-host-mutate
test-proc-host: $(BH)/proc_host_test | $(SCRATCH)
	d=$$(mktemp -d $(abspath $(SCRATCH))/proc_host.XXXXXX) && $(BH)/proc_host_test $$d; rc=$$?; rm -rf "$${d:?}"; exit $$rc
test-proc-host-mutate: | $(SCRATCH)
	d=$(abspath $(SCRATCH))/proc_host_mut.$$$$; python3 tests/proc_host_mutate.py --top $(CURDIR) --work $$d; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

test-uenv-model:
	python3 tests/protocol_model.py

$(BM)/test/uenv_inj.o: lib/uenv/uenv.c tests/uenv_inject.h $(HDRS) | $(BM)/test
	$(CC) $(STATICFL) -include tests/uenv_inject.h -c $< -o $@
$(BM)/uenv_fault: tests/uenv_fault.c $(BM)/test/uenv_inj.o $(BM)/libng.a $(HDRS)
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ tests/uenv_fault.c $(BM)/test/uenv_inj.o $(BM)/libng.a
test-uenv-fault: $(BM)/uenv_fault | $(SCRATCH)
	python3 tests/uenv_fault.py $(BM)/uenv_fault $(abspath $(SCRATCH))/uenv_fault.$$$$ --qemu $(QEMU)

$(BM)/test/ucf_slow.o: lib/ucf/ucf.c tests/uci_delay_rename.h $(HDRS) | $(BM)/test
	$(CC) $(STATICFL) -include tests/uci_delay_rename.h -c $< -o $@
$(BM)/uci_race: tests/uci_race.c $(BM)/libng.a $(HDRS)
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ tests/uci_race.c $(BM)/libng.a
$(BM)/uci_race_slow: tests/uci_race.c $(BM)/test/ucf_slow.o $(BM)/libng.a $(HDRS)
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ tests/uci_race.c $(BM)/test/ucf_slow.o $(BM)/libng.a
test-uci-race: $(BM)/uci_race $(BM)/uci_race_slow | $(SCRATCH)
	tests/uci_race.sh $(QEMU) $(abspath $(BM)/uci_race) $(abspath $(BM)/uci_race_slow) $(abspath $(SCRATCH))/uci_race.$$$$

# the ONE CLI join (lib/gpon/cli_join.c, W917 #658 F-Q) with its trailing space dropped — linked BEFORE libng.a, so it is the
# join the program uses (the archive's member is then never pulled): the mutant vexd's onu / optic mut1 builds carry, which
# their controls MUST catch
$(BM)/test/cli_join_nospace.o: lib/gpon/cli_join.c $(HDRS) | $(BM)/test
	$(CC) $(STATICFL) -DGPON_MUTANT_JOIN_NO_SPACE -c $< -o $@

$(BM)/test/mono_noclock.o: lib/mono/mono.c tests/clock_inject.h $(HDRS) | $(BM)/test
	$(CC) $(STATICFL) -include tests/clock_inject.h -c $< -o $@
$(BM)/clock_fail: tests/clock_fail.c $(BM)/test/mono_noclock.o $(BM)/libng.a $(HDRS)
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ tests/clock_fail.c $(BM)/test/mono_noclock.o $(BM)/libng.a
test-clock: $(BM)/clock_fail | $(SCRATCH)
	cd $(SCRATCH) && d=clock.$$$$ && mkdir "$$d" && cd "$$d" && timeout 60 $(QEMU) $(abspath $(BM)/clock_fail); \
	  rc=$$?; cd .. && rm -rf "./$${d:?}"; exit $$rc

# #591 (W767): slog.c's /dev/kmsg fallback — each mutant of a COPY of lib/slog/slog.c, linked into lib_test, must fail [syslog-kmsg]
.PHONY: test-slog-mutants
test-slog-mutants: $(BM)/libng.a | $(SCRATCH)
	python3 tests/slog_mutants.py --cc '$(CC)' --cflags '$(STATICFL)' --ldflags '$(LDSTATIC)' --lib $(abspath $(BM)/libng.a) \
	  --qemu $(QEMU) --work $(abspath $(SCRATCH))/slog_mut.$$$$ -- $(SPARE_ENV) $(STOCK2_ETC)

# ---- #589 step 0: the vendor-CLI exec-diff harness (W761 sec 11). STANDALONE on purpose - NOT in `make test` and NOT in
#      TOOL_TESTS: it becomes a gate only when the first #589 replacement lands (W761 sec 11.6). It runs the shipped
#      vendor CLIs under qemu-mips in a per-case chroot and proves its controls GREEN (determinism, the instrument bites,
#      broken-probe detection). Needs the stock2 rootfs (libs + vendor ELFs), the cross gcc (builds the fakedev shim +
#      sh stub), binfmt qemu-mips, and unshare.
#      The first replacement (omci_usock_server, W761 sec 12.3) is RETIRED (2026-10-15, TASKS #610 / #618): the applet
#      left the image with usock.sh, so there is no OUR side left to compare — tools/vendor_exec_diff/vendor_exec_diff.py
#      RETIRED holds the verdict and refuses `--only usock`.
#      Since the second replacement (onu CLI front end, W761 sec 12.4) it runs OUR onu applet too: the static
#      build/mips/onu_cli_test vs the vendor `onu` ELF across the CLI/-v/-h/option cases (--our-onu), all byte-identical,
#      and the no-trailing-space mutant (--our-onu-mut1) which MUST make it fail.
#      Since the third/fourth replacements (the otop/gtop batch "top" tools, W761 sec 12.5) it runs OUR otop/gtop
#      applets too: the static build/mips/{otop,gtop}_cli_test vs the vendor ELFs across the proc-group / -h / -v /
#      invalid-option cases (--our-otop/--our-gtop), all byte-identical, and the mutants (--our-otop-mut1 drops the
#      "Page: " space -> stdout must diverge; --our-gtop-mut1 drops the per-group header ioctl -> ioctl stream must
#      diverge) which MUST make them fail.
#      The harness itself is now the CORE + per-tool cases/ modules (tools/vendor_exec_diff/cases/*.py); the prerequisite
#      binaries and the --our-* flags are NOT listed here — each src/<tool>/tool.mk appends them to VEXD_BINS / VEXD_ARGS
#      (so a new tool's binaries build without a central edit here), exactly as each cases/<tool>.py declares its OUR_BINS.
#      W1168: one goal per tool (VEXD_TOOLS = every cases/*.py not starting with `_`, the harness's own discovery rule), each
#      the scoped run test-vexd-only makes (its tool's binaries, VEXD_ONLY_LOAD + --only): a new cases/<tool>.py gets its goal
#      with no edit here. test-vendor-exec-diff is their aggregate (no recipe; the full harness run in one process is
#      `python3 tools/vendor_exec_diff/vendor_exec_diff.py … $(VEXD_ARGS)` by hand).
.PHONY: test-vendor-exec-diff $(VEXD_SHARDS)
test-vendor-exec-diff: $(VEXD_SHARDS)
define VEXD_SHARD_RULE
test-vendor-exec-diff-$(1): $$(filter $(BM)/$(1)%,$(VEXD_BINS))
	VEXD_ONLY_LOAD=$(1) python3 tools/vendor_exec_diff/vendor_exec_diff.py \
	        --stock2 $(BIG)/unpacked/stock2/rootfs --cc $(CC) --readelf $(READELF) --only $(1) $(VEXD_ARGS)
endef
$(foreach t,$(VEXD_TOOLS),$(eval $(call VEXD_SHARD_RULE,$(t))))

# ---- #589 PARALLEL/ISOLATED per-tool run (cases/README.md "Parallel/isolated runs"). A port agent working on ONE tool
#      in a shared tree runs `make test-vexd-only TOOL=<onu|otop|gtop|...>`: the prerequisite is filtered to JUST that
#      tool's binaries ($(BM)/<tool>*, the naming convention every VEXD tool follows), so a sibling tool whose binary does
#      NOT compile yet is never built; VEXD_ONLY_LOAD + --only scope the harness to import and run ONLY that tool's cases
#      module (plus the shared _top_common helper), so a sibling's half-written cases/*.py is never imported either. The
#      full $(VEXD_ARGS) is still passed - the harness absorbs the non-loaded tools' --our-* flags and ignores them.
.PHONY: test-vexd-only
test-vexd-only: $(if $(strip $(TOOL)),$(filter $(BM)/$(strip $(TOOL))%,$(VEXD_BINS)),)
	@test -n "$(strip $(TOOL))" || { echo "usage: make test-vexd-only TOOL=<onu|otop|gtop|optic|ocal|omci_simulate|gexdump>"; exit 2; }
	VEXD_ONLY_LOAD=$(strip $(TOOL)) python3 tools/vendor_exec_diff/vendor_exec_diff.py \
	        --stock2 $(BIG)/unpacked/stock2/rootfs --cc $(CC) --readelf $(READELF) --only $(strip $(TOOL)) $(VEXD_ARGS)

# ---- checks ----
check: check-gen check-test-payloads check-syscall-lint check-spdx check-test-targets check-hdr-deps

# W1334 T5.4 / T6: no host helper can go stale — every file its compile reads (the compiler's -MM) is a prerequisite once it is
# built (its depcc.sh-written .d, read above), and one not built compiles through the writer (tools/hdr_deps.py, every target
# make knows under build/host). build/host/keys_tsv did not depend on profile_fields.h: the agent reference gen_ref.py makes
# from its output stayed stale while agent_ref_check.py passed.
# It runs AFTER check-gen: gen_ref.py --check builds build/host/keys_tsv (its own make of that one file), and this check reads
# build/host. Run beside it under the Makefile's -j, the check read make's prerequisites before the helper's .d existed and its
# state after (built, .d written) and named every header "NOT a prerequisite" — 2 failed runs in the first 14 of `make check`
# from an empty build/host (W1334 T12). A prerequisite on the FILE instead would have two makes build it at once.
.PHONY: check-hdr-deps
check-hdr-deps: check-gen
	python3 tools/hdr_deps.py --selftest >/dev/null || python3 tools/hdr_deps.py --selftest
	python3 tools/hdr_deps.py --under $(BH)

# W912 (2026-10-25): every test target runs in a suite — test-behaviour, test-mutants, a port_scoping/suites list row — or is
# exempted with its reason (tools/suite_stamp.py TARGET_EXEMPT): `make test` had shown targets broken for days that nothing ran
.PHONY: check-test-targets
check-test-targets:
	python3 tools/suite_stamp.py targets
	@# W1166: a mutation run is a test of a test — it gates the tester release (MUTANT_TESTS, the zip), never the bless's behaviour
	@# suite: five such rows had drifted into TOOL_TESTS and were 60 % of the behaviour suite's CPU (2026-11-08)
	@m='$(filter %-mutants %-mutate,$(BEHAVIOUR_TESTS))'; [ -z "$$m" ] || { echo "check-test-targets: mutation rows in the behaviour suite (add them to MUTANT_TESTS): $$m" >&2; exit 1; }

# no test input may be a command that hurts the HOST if a mutant hands it to a shell (2026-10-14: fh_rpc's "all; reboot"
# rebooted the laptop through qemu's host-path fallback) — tools/test_payload_check.py
.PHONY: check-test-payloads
check-test-payloads:
	python3 tools/test_payload_check.py --selftest
	python3 tools/test_payload_check.py

# TASKS #608 (2), W833: every program calls musl's system calls itself — errno read right after the failing call, every
# descriptor close-on-exec unless it is handed to a child on purpose (tools/syscall_lint.py, its LEDGER)
check-syscall-lint:
	python3 tools/syscall_lint.py --selftest >/dev/null || python3 tools/syscall_lint.py --selftest
	python3 tools/syscall_lint.py

# every source file of ours says GPL-2.0-only on its first line (the second after a shebang); third-party files keep their
# own id (user, 2026-10-25; LICENSE, LICENSES/README.md)
check-spdx:
	python3 tools/spdx_check.py --selftest >/dev/null || python3 tools/spdx_check.py --selftest
	python3 tools/spdx_check.py

check-gen: | $(BM)/obj
	f=$(B)/crc_check.h.$$$$; python3 tools/gen_crc_tables.py $$f && cmp $$f lib/crc32/crc32_tab.h; rc=$$?; rm -f "$$f"; exit $$rc
	python3 src/agent/ref/gen_ref.py --check

# the expanded value of make variables, for the harnesses that build a mutated copy by hand (tools/mkvars.py): read from make
# itself, never re-modelled from tool.mk text — three regex readers missed $(CO_BOOT) on a continuation line (2026-10-25)
.PHONY: print-vars
print-vars:
	@$(foreach v,$(VARS),printf '%s=%s\n' '$(v)' '$(strip $($(v)))';)

sizes: all
	$(SIZE) $(BM)/omng.full $(BM)/omcid $(BM)/lib_test $(LIB_OBJS)
	ls -l $(BM)/omng $(BM)/omcid.stripped

clean:
	rm -rf $(B)
