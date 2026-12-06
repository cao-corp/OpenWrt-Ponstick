# SPDX-License-Identifier: GPL-2.0-only
# src/common/tool.mk — the common status envelope (task #452 step 1, W481, 2026-09-25). Included by the top Makefile
# BEFORE every other tool.mk (alphabetical), so the other fragments name src/common/omng_status.c by its path.
#
#   omng_status.{h,c}          the omci-ng/1 envelope, the JSON escaper, the writer (temp + rename, mkdir -p on
#                              demand) and omng_publish (write only when the body changed). Linked by monitor,
#                              sfp_i2c and omci_ngd. Contract: port_scoping/omci_utils/STATUS_SCHEMA.md
#   status_schema_v1.json      the golden shape of the three documents (every test validates against it)
#   status_check.py            the validator: envelope, v1 schema, no secret (canaries) — also a CLI
#   make test-common-status    unit tests: text (host, ASan/UBSan) + writer/publisher (MIPS under qemu) + the schema's
#                              field classes and the personal-data stripper on a schema-built document (D12)
#   strip_personal.uc          the same stripper in ucode (W509, task #453): strip_personal.uc <schema> <tool> <doc> — a TEST
#                              REFERENCE only since #658 F16 (W910): not installed; the C stripper is held to it (strip_uc_test.py)
#   omng_strip.c               the stripper in C (W529, TASKS #466 item 1): the logger links it as libomng_strip.a (below, W891);
#                              build/mips/omng_strip and build/host/omng_strip are its standalone TEST programs (same contract as
#                              the .uc: omng_strip <schema> <tool> <doc>, the schema read at run time). W908 (#658, one way): the
#                              omng applet and /usr/bin/omng_strip left the image — the logger's report is the one way a
#                              document is stripped on the unit.
#   make test-common-strip-uc  strip_uc_test.py: strip_personal.uc against status_check.strip_personal on every fixture,
#                              schema-built, planted and edge-case document (equal as ordered structures), and the host
#                              omng_strip on the same cases, its stdout byte-identical to the .uc's (the C builds are held to
#                              the host program by test-common-strip-c: the .uc runs ONCE in the behaviour suite). Runs the
#                              TARGET's ucode under $(QEMU) from $(UCODE_ROOT) (no host ucode is built), or UCODE_HOST=<a host
#                              ucode>; with neither it prints SKIPPED (not a pass) and exits 0
#   make test-common-strip-uc-mutants  (MUTANT_TESTS) the same cases, then each of its MUTANTS must fail one (a mutant's run
#                              stops at its first failing case, cheapest first; one NOT caught runs every case)
#   make test-status-json      the documents from THIS run (+ omci_ngd's live documents — the `live` method's fast tail and
#                              slow ring, live_inv.json; TASKS #498, W900 — qos_hw's document, and config_onu boot's boot.json
#                              of a complete and an incomplete start-up, TASKS #657 B) (monitor sandbox, sfp_i2c sandbox,
#                              omci_ngd's events.json from the fake-driver
#                              sandbox and its ngd.json from the json scenario of the omci_ngd sandbox), each with the
#                              LOID/password (or
#                              PLOAM password / key) canaries planted in its inputs, validated together; then the four
#                              persona.json fixtures of tests/persona_cells (persona_fixtures.py check: the schema, the
#                              comparison, the ruled form)
#   make test-common-strip-c   omng_strip: the static/syscall gates, then strip_uc_test.py with the host build (ASan/UBSan) and
#                              the MIPS build (qemu) on every case the .uc runs, each equal to status_check.strip_personal as
#                              an ordered typed structure AND byte-identical to the host program's output (which
#                              test-common-strip-uc holds to the .uc's), the C tool's own cases (broken schemas refused,
#                              arguments, the 1 MiB limit, deep nesting), 3000 fuzzed documents (repeatable seed) held to the
#                              reference; and the LIBRARY (below) the same way:
#                              strip_lib_test (host and MIPS) as one more C stripper on every case, then in ONE process per
#                              build (the schema compiled once per mode, every case and the fuzz set in a shuffled order)
#                              byte for byte against the host program
#   make test-common-strip-c-mutants  (MUTANT_TESTS) the host program on every case, then every C mutant (C_MUTANTS, built for
#                              the host) must fail a case or a C-only check (stopping at its first failing case)
#   libomng_strip.a            the same stripper as a library (W891, TASKS #657): omng_strip.c with -DOMNG_STRIP_LIB + lib/arena +
#                              lib/str in ONE object whose only globals are the omng_strip.h API (ld -r + objcopy, as omng's
#                              applets). `make release` builds it; the OpenWrt package installs it and omng_strip.h to the
#                              staging dir (Build/InstallDev), where gpon-pon-watch links it: the logger compiles the schema
#                              once per start and strips each changed document in process (W886 R5)
#   libomng_proc.a             lib/proc's proc_spawn as a library (W1021): how the logger starts every child, the one way our
#                              programs do (musl's posix_spawn; the child starts with no signal blocked and every signal at its
#                              default, TASKS #673). proc.c + lib/str in ONE object whose only global is proc_spawn; `ld -r
#                              --gc-sections -u proc_spawn` keeps only what proc_spawn reaches (proc.c's waits and captures need
#                              lib/io and lib/mono, which the logger does not link). The OpenWrt package installs it with
#                              proc/proc.h and base/base.h under usr/include/omng (Build/InstallDev)
.DEFAULT_GOAL := all

COMMON_DIR := src/common
# STATUS_JSON_DIR (per-run in a `make test`, #514) is set in the top Makefile

$(BM)/status_test: $(COMMON_DIR)/status_test.c $(COMMON_DIR)/omng_status.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o $@ $(COMMON_DIR)/status_test.c \
	      $(COMMON_DIR)/omng_status.c $(BM)/libng.a
$(BH)/status_test: $(COMMON_DIR)/status_test.c $(COMMON_DIR)/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/status_test.c $(COMMON_DIR)/omng_status.c $(PURE_SRC)

TOOL_BINS  += $(BM)/status_test
TOOL_TESTS += test-common-status test-status-json

# W1441 part FL (TASKS #867): the status schema as the image installs it — build/status_schema_v1.json, the source's document
# written compact (schema_dist.py; the package installs THIS file, the repository keeps the readable one)
SCHEMA_DIST := $(B)/status_schema_v1.json
release: $(SCHEMA_DIST)
# every row that lays a box "as the image's recipe installs it" (tools/omcid_exec_diff: its recipe reader copies each build/ file
# the recipe names) asks for the built library by $(B)/personas.json: the schema is one of the recipe's build/ files, so the
# library's index brings it (order-only: the index is not rebuilt for it; the schema's own rule keeps it current)
$(B)/personas.json: | $(SCHEMA_DIST)
$(SCHEMA_DIST): $(COMMON_DIR)/status_schema_v1.json $(COMMON_DIR)/schema_dist.py
	@mkdir -p $(dir $@)
	python3 $(COMMON_DIR)/schema_dist.py $< $@

# W1025: THE shell log helper files/omng_say.sh (/lib/functions/omng_say.sh: the kernel log before logd, logger after) — its
# cases and mutants on the host's sh, and every shell script of ours that runs before logd (uci-defaults, START <= 12, what they
# run from /usr/libexec/omci-ng) logs through it (say_test.py; the inner tree's uci-defaults and init scripts are read)
TOOL_TESTS += test-common-say
.PHONY: test-common-say
test-common-say: | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/common_say -- python3 $(COMMON_DIR)/say_test.py --say $(COMMON_DIR)/files/omng_say.sh \
	        --owrt $(BIG)/openwrt-build/openwrt --work $(abspath $(SCRATCH))/common_say

# W523: the credential guard (omng_envguard.h) in all three env writers — sfp_i2c sfp_env.c, config_onu co_sys.c,
# monitor env_set (+ W844: unit_env's restore and reset rules, the reset's one exception — nPassword's delete, armed only from a
# committed marker) — each on the delete of a present nPassword / nSerial / goi_config / ethaddr (refused whole), the
# pre-W523 `sfp_i2c -g` mode-1 batch, the deletes that stay allowed (omci_loid / omci_lpwd) and the no-ops
# W1368: + the monitor's own cases (MON_CASES: the restore's MAC kept when its first read fails or another writer changes it
# before the write, `--env-write` only for the monitor's names and values, a refusal never counted as a failure, no child
# started by a monitor that may not write) — envguard_mon is linked with envtest_wrap.c (ENVTEST_WRAP)
TOOL_TESTS += test-common-envguard
.PHONY: test-common-envguard
test-common-envguard: $(BM)/envguard_sfp $(BM)/envguard_co $(BM)/envguard_mon $(BM)/envguard_ue
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/envguard -- python3 $(COMMON_DIR)/envguard_test.py --sfp $(abspath $(BM))/envguard_sfp --co $(abspath $(BM))/envguard_co \
	        --mon $(abspath $(BM))/envguard_mon --ue $(abspath $(BM))/envguard_ue --mkenv src/config_onu/sandbox/mkenv_ng.py \
	        --work $(abspath $(SCRATCH))/envguard
# W1368: TEST ONLY — the link flags of src/common/envtest_wrap.c (a read that fails or gives no MAC, another writer's change
# before a write's lock, a char-device env config whose reads reach a file): envguard_mon, config_onu.envtest. Never shipped.
ENVTEST_WRAP = -Wl,--wrap=omng_uenv_open -Wl,--wrap=uenv_getvar -Wl,--wrap=omng_uenv_write -Wl,--wrap=io_write_all
# each guard's mutant must make its named test fail (envguard_mutate.py; ~1 min per mutant, NOT in `make test`)
.PHONY: test-common-envguard-mutate
test-common-envguard-mutate:
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/envguard_mut -- \
	python3 $(COMMON_DIR)/envguard_mutate.py --top $(TOP) --work $(abspath $(SCRATCH))/envguard_mut

# 2026-10-17 (a non-Huawei Falcon stick back on its old firmware after one boot of ours): the env-SAFETY layer —
# omng_envsafe.h's verdict (UNREADABLE / DISAGREE: U-Boot 2011.12 and fw_env would pick different copies / GEOMETRY: U-Boot's
# own env_offs* vs /etc/fw_env.config) and omng_env.c's
# omng_uenv_setvars (refuses a write, -EPROTO, unless OK), omng_env_boot_check (the published flag file) and
# omng_uenv_preinit_cfg (the env config a preinit program opens, by the uboot_env partition's size). Host unit test
# (ASan/UBSan) of the pure verdict, then the MIPS glue end to end on file envs under qemu (envsafe_test.py: the outcome on the
# file AND on what U-Boot would boot; the T&W board's one-copy env from port_scoping/scripts/pmg3000_sim.py written and read back,
# W1434 part ZB; the preinit config
# over env_copies_vectors.json, the vectors gate 2kq runs the shell copy over), the spare's real mtd1 as positive control, then
# every mutant of the layer must be caught.
$(BH)/envsafe_test: $(COMMON_DIR)/envsafe_test.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/envsafe_test.c $(PURE_SRC)
# (envsafe_test.py, envwrite_test.py and envlock_test.py accept only their own work dir: each goal pair shares it, in turn — --ex)
# (the behaviour row runs envsafe_test.py without its mutants; test-common-envsafe-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-common-envsafe test-common-envsafe-mutants
.PHONY: test-common-envsafe test-common-envsafe-mutants
test-common-envsafe test-common-envsafe-mutants: $(BH)/envsafe_test $(BM)/libng.a | $(SCRATCH)
	$(BH)/envsafe_test
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/envsafe -- python3 $(COMMON_DIR)/envsafe_test.py --work $(abspath $(SCRATCH))/envsafe \
	        --dump $(SPARE_ENV) $(if $(filter %-mutants,$@),--mutants) \
	        --mips-build '$(CC) $(STATICFL) -DOMNG_ENVSAFE_TEST_HOOKS -I{dir} $(LDSTATIC) -o {out} {dir}/envsafe_prog.c {dir}/omng_env.c $(abspath $(BM))/libng.a'

# W1363 (TASKS #792 X2/X3): THE write sequence of every in-process env writer — omng_env.c omng_uenv_write: the credential
# guard, the simulation, the tripwire, the MTD guard, the env-safety verdict and the write; config_onu, sfp_i2c, the monitor and
# ocal write through it — step by step on file envs under qemu (envwrite_test.py: the step that ended the call, its code, and the
# outcome on the file and on what U-Boot would boot), then each mutant of a step must fail a case. envwrite_prog is linked with
# --wrap=uenv_set: its --corrupt makes the simulation change a variable outside the batch, the one way to make the tripwire fire;
# --wrap=io_write_all (W1368): its --fail-write makes a write fail after it touched the media (the one "failed" outcome). W1368
# also: the keep-a-stored-MAC condition, every step's outcome (ok / refused / failed) and omng_env.h 7. (the child guard).
# (the behaviour row runs envwrite_test.py without its mutants; test-common-envwrite-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-common-envwrite test-common-envwrite-mutants
.PHONY: test-common-envwrite test-common-envwrite-mutants
test-common-envwrite test-common-envwrite-mutants: $(BM)/libng.a | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/envwrite -- python3 $(COMMON_DIR)/envwrite_test.py --work $(abspath $(SCRATCH))/envwrite \
	        $(if $(filter %-mutants,$@),--mutants) \
	        --mips-build '$(CC) $(STATICFL) -I{dir} $(LDSTATIC) -Wl,--wrap=uenv_set -Wl,--wrap=io_write_all -o {out} {dir}/envwrite_prog.c {dir}/omng_env.c $(abspath $(BM))/libng.a'

# TASKS #732 (W1147): the bounded wait for the U-Boot environment lock (omng_env.c lock_take): silent for a reader's normal hold
# (OMNG_UENV_LOCK_NOTICE_MS), then a notice NAMING the holder (pid + name from /proc/locks), a warning when the bound runs out —
# the MIPS glue on a file env under qemu against a holder process on the host (envlock_test.py), then each mutant of the rule
# must fail a case. ~40 s; inside port_scoping/scripts/host_guard.sh like every qemu suite.
# (the behaviour row runs envlock_test.py without its mutants; test-common-envlock-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-common-envlock test-common-envlock-mutants
.PHONY: test-common-envlock test-common-envlock-mutants
test-common-envlock test-common-envlock-mutants: $(BM)/libng.a | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/envlock -- python3 $(COMMON_DIR)/envlock_test.py --work $(abspath $(SCRATCH))/envlock \
	        $(if $(filter %-mutants,$@),--mutants) \
	        --mips-build '$(CC) $(STATICFL) -I{dir} $(LDSTATIC) -o {out} {dir}/envlock_prog.c {dir}/omng_env.c $(abspath $(BM))/libng.a'

.PHONY: test-common-status test-status-json status-json-stamp
test-common-status: $(BH)/status_test $(BM)/status_test | $(SCRATCH)
	python3 $(COMMON_DIR)/status_check.py --selftest-synthetic
	$(BH)/status_test
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/common_status -- $(QEMU) $(BM)/status_test $(abspath $(SCRATCH))/common_status

# TASKS #643 (W857): the logger memory-request client (omng_yield.{h,c}, omcid's mem_yield seam) against fake loggers in forked
# children — answered, another id, a stale answer, no logger, the logger KILLED mid-request (the wait ends at the next liveness
# check, not at the bound), a logger that never answers, no door; host (ASan/UBSan) and MIPS under qemu. The same binary's
# `ask` mode is what port_scoping/scripts/pon_watch_lifecycle_test.py runs against the REAL logger.
# W1337: THE reader of the release files (omng_release.c: strict os-release(5)) — its parser's cases and the three files as the
# image ships them (fixtures/release/, DATA by its directory for tools/spdx_check.py: peterpon_release made by release_write.sh, THE writer; openwrt_release and os-release copied
# from the image). The writer's round trip through this reader, with the inner package Makefile's own key list:
# port_scoping/scripts/release_syntax_check.py (it runs build/mips/release_test --get under qemu)
$(BH)/release_test: $(COMMON_DIR)/release_test.c $(COMMON_DIR)/omng_release.c | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/release_test.c $(COMMON_DIR)/omng_release.c
$(BM)/release_test: $(COMMON_DIR)/release_test.c $(COMMON_DIR)/omng_release.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o $@ $(COMMON_DIR)/release_test.c $(COMMON_DIR)/omng_release.c $(BM)/libng.a
TOOL_BINS  += $(BH)/release_test $(BM)/release_test
TOOL_TESTS += test-common-release
.PHONY: test-common-release
# RELEASE_TREE: the inner tree whose package/gpon/omci-utils-ng/Makefile holds the writer's lines (the main checkout's by default)
RELEASE_TREE ?= $(BIG)/openwrt-build/openwrt
test-common-release: $(BH)/release_test $(BM)/release_test
	$(BH)/release_test $(COMMON_DIR)/fixtures/release
	$(QEMU) $(BM)/release_test $(COMMON_DIR)/fixtures/release
	python3 ../port_scoping/scripts/release_syntax_check.py --tree $(RELEASE_TREE) --reader '$(QEMU) $(abspath $(BM))/release_test' --selftest
$(BH)/yield_test: $(COMMON_DIR)/yield_test.c $(COMMON_DIR)/omng_yield.c | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/yield_test.c $(COMMON_DIR)/omng_yield.c
$(BM)/yield_test: $(COMMON_DIR)/yield_test.c $(COMMON_DIR)/omng_yield.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o $@ $(COMMON_DIR)/yield_test.c $(COMMON_DIR)/omng_yield.c $(BM)/libng.a
TOOL_BINS  += $(BM)/yield_test
TOOL_TESTS += test-common-yield
.PHONY: test-common-yield
test-common-yield: $(BH)/yield_test $(BM)/yield_test
	$(BH)/yield_test
	$(QEMU) $(BM)/yield_test

# The stamp is made first (serial make runs prerequisites left to right); status_check refuses a document older than it,
# so a producer whose scenario did not run in THIS invocation is a BROKEN PROBE, never a stale pass. In a `make test`
# (STATUS_JSON_DIR = status_json.<pid>, top Makefile, #514) the stamp also EMPTIES the run's directory and removes the
# directories of runs that are no longer alive (never the one status_json points at); run alone it only stamps, as before.
status-json-stamp: | $(SCRATCH)
ifneq ($(STATUS_JSON_DIR),$(STATUS_JSON_LINK))
	@for d in $(STATUS_JSON_LINK).[0-9]*; do [ -d "$$d" ] && [ ! -L "$$d" ] || continue; n=$${d##*.}; \
	  case "$$n" in *[!0-9]*) continue ;; esac; [ "$$d" = "$(STATUS_JSON_DIR)" ] && continue; \
	  [ "$$(readlink $(STATUS_JSON_LINK) 2>/dev/null)" = "$${d##*/}" ] && continue; kill -0 "$$n" 2>/dev/null && continue; \
	  echo "status-json-stamp: removing $$d (its run is gone)"; rm -rf -- "$${d:?}"; done
	@D="$(STATUS_JSON_DIR)"; case "$${D:?}" in */build/scratch/status_json.[0-9]*) ;; *) echo "refusing $$D"; exit 2 ;; esac; \
	 rm -rf -- "$${D:?}" && mkdir -p "$${D:?}"
	touch $(STATUS_JSON_DIR)/.stamp
else
	mkdir -p $(STATUS_JSON_DIR)
	touch $(STATUS_JSON_DIR)/.stamp
endif
# W948: the Connection assistant's assist.json (tool `assist`, a BARE document the logger packs through the stripper): its
# golden loop_micallan.json — the current code's output, held equal to it by test-assist — after the corpus check (every key
# of every golden classed, the no-consent strip planted-value proof: port_scoping/scripts/assist_strip_check.py)
.PHONY: test-assist-doc-status
test-assist-doc-status: status-json-stamp
	python3 $(TOP)/port_scoping/scripts/assist_strip_check.py --status-out $(STATUS_JSON_DIR)
test-status-json: status-json-stamp test-monitor-sbx test-sfp_i2c-sandbox test-omci_ngd-events \
                  test-omci_ngd-json-status test-omci_ngd-live-sbx test-qos_hw-sbx test-assist-doc-status
	python3 $(COMMON_DIR)/status_check.py --all $(STATUS_JSON_DIR) --newer-than $(STATUS_JSON_DIR)/.stamp --selftest
# W1334 §5.6 THE STATUS DOCUMENTS: the four persona.json fixtures (tests/persona_cells/, the renderer's own output for four
# states) — each validated against the schema by THE validator, every leaf of persona.json carried by one of them; each `same`
# what THE comparison answers (persona_cmp, built by config_onu/tool.mk), its form the ruled one. (The pending rows of rule 7
# and their check left with part O6a, the last renderer: every contracted member is the schema's)
	python3 tests/persona_cells/persona_fixtures.py check --cmp $(BH)/persona_cmp --keys $(BH)/keys_tsv --selftest
ifneq ($(STATUS_JSON_DIR),$(STATUS_JSON_LINK))
# publish the validated set: status_json -> status_json.<pid>, one rename (a pre-#514 real directory is replaced once)
	@L=$(STATUS_JSON_LINK); if [ -d "$$L" ] && [ ! -L "$$L" ]; then rm -rf -- "$${L:?}"; fi; \
	 ln -sfn $(notdir $(STATUS_JSON_DIR)) "$$L.tmp.$$$$" && mv -Tf "$$L.tmp.$$$$" "$$L"
endif

UCODE_HOST ?=
UCODE_ROOT ?= $(STAGING_DIR)/target-mips_24kc_musl/root-lantiq
TOOL_TESTS += test-common-strip-uc test-common-strip-uc-mutants
.PHONY: test-common-strip-uc test-common-strip-uc-mutants
test-common-strip-uc: $(BH)/omng_strip
test-common-strip-uc test-common-strip-uc-mutants:
	python3 $(COMMON_DIR)/strip_uc_test.py --ucode "$(UCODE_HOST)" --qemu $(QEMU) --root $(UCODE_ROOT) \
	        --fixtures $(STATUS_JSON_DIR) $(if $(filter %-mutants,$@),--mutants,--c-host $(abspath $(BH))/omng_strip)

# TASKS #550 (2026-10-09): the two SoC-pin -> sysfs-number translators — gpio_setup.sh's gpio_num (the vendor scripts, run by
# the image's busybox) and omng_gpio.h (config_onu, the sfp_i2c daemon; MIPS build) — against each other and a model of the
# layout, on 9 /sys/class/gpio fixtures (the fixed bases, the dynamic ones, another registration order, none, no directory,
# foreign chips, missing banks, a 3-digit label) x 167 pins; the pure half on the host; 4 shell + 4 C mutants must be caught
GPIO_SH ?= $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files/usr/sbin/gpio_setup.sh
$(BM)/gpio_test: $(COMMON_DIR)/gpio_test.c $(COMMON_DIR)/omng_gpio.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o $@ $(COMMON_DIR)/gpio_test.c $(COMMON_DIR)/omng_gpio.c $(BM)/libng.a
$(BH)/gpio_test: $(COMMON_DIR)/gpio_test.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/gpio_test.c $(PURE_SRC)
TOOL_BINS  += $(BM)/gpio_test
# (the behaviour row runs gpio_test.py without its mutants; test-common-gpio-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-common-gpio test-common-gpio-mutants
.PHONY: test-common-gpio test-common-gpio-mutants
test-common-gpio test-common-gpio-mutants: $(BH)/gpio_test $(BM)/gpio_test | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/common_gpio$(if $(filter %-mutants,$@),.mut) -- python3 $(COMMON_DIR)/gpio_test.py --sh $(GPIO_SH) \
	        --root $(UCODE_ROOT) --qemu $(QEMU) --mips $(abspath $(BM))/gpio_test --host $(abspath $(BH))/gpio_test \
	        --work $(abspath $(SCRATCH))/common_gpio$(if $(filter %-mutants,$@),.mut) $(if $(filter %-mutants,$@),--mutants) --header $(COMMON_DIR)/omng_gpio.h \
	        --host-build '$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o {out} {src} $(PURE_SRC)'

# W529 (TASKS #466 item 1): omng_strip. -Wl,--gc-sections keeps only what it calls; check-static/syscalls gate the binary.
# W908: the MIPS program is a standalone TEST build (the image ships the source only inside libomng_strip.a): the MIPS side
# of strip_uc_test.py and the sandboxes that strip a document as the logger would (fh_sbx, sid_test)
$(BH)/omng_strip: $(COMMON_DIR)/omng_strip.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -o $@ $< $(PURE_SRC)
$(BM)/omng_strip: $(COMMON_DIR)/omng_strip.c $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $< $(BM)/libng.a
TOOL_BINS += $(BM)/omng_strip
TOOL_TESTS += test-common-strip-c
.PHONY: test-common-strip-c
test-common-strip-c: $(BH)/omng_strip $(BM)/omng_strip $(BH)/strip_lib_test $(BM)/strip_lib_test
	python3 tools/check_static.py --readelf $(READELF) $(BM)/omng_strip
	python3 $(COMMON_DIR)/strip_uc_test.py --qemu $(QEMU) \
	        --fixtures $(STATUS_JSON_DIR) --c-host $(abspath $(BH))/omng_strip --c-mips $(abspath $(BM))/omng_strip --fuzz 3000 \
	        --c-lib $(abspath $(BH))/strip_lib_test --c-lib-mips $(abspath $(BM))/strip_lib_test
TOOL_TESTS += test-common-strip-c-mutants
.PHONY: test-common-strip-c-mutants
test-common-strip-c-mutants: $(BH)/omng_strip
	python3 $(COMMON_DIR)/strip_uc_test.py --fixtures $(STATUS_JSON_DIR) --c-host $(abspath $(BH))/omng_strip \
	        --c-mutants-cc "$(HOSTCC) $(HOST_TEST_FL) -o {out} {src} $(PURE_SRC)"

# W891 (TASKS #657): libomng_strip.a — built in a per-run directory and renamed (a concurrent make never links a half-written
# archive); built like omng's applet objects (STATICFL, no -fPIC: localising a -fPIC object's cross-object calls leaves
# CALL16 relocations against local symbols, which ld refuses — a PIE program linking it would fail LOUDLY). The symbol gate: every global the archive DEFINES is an
# omng_strip_* function of omng_strip.h (anything else would collide with the linking program's own names). The three libraries
# here first remove their previous run's dependency files (named after its per-run directory), so only this run's are read.
STRIP_LIB_API := omng_strip_schema_load omng_strip_schema_free omng_strip_schema_bytes omng_strip_path omng_strip_doc
$(BM)/libomng_strip.a: $(COMMON_DIR)/omng_strip.c lib/arena/arena.c lib/str/str.c | $(BM)/obj
	rm -f $(BM)/obj,strip_lib.*.d && rm -rf $(BM)/obj/strip_lib.$$$$ && mkdir -p $(BM)/obj/strip_lib.$$$$ && d=$(BM)/obj/strip_lib.$$$$ && \
	$(CC) $(STATICFL) -DOMNG_STRIP_LIB -I$(COMMON_DIR) -c -o $$d/omng_strip.o $(COMMON_DIR)/omng_strip.c && \
	$(CC) $(STATICFL) -c -o $$d/arena.o lib/arena/arena.c && \
	$(CC) $(STATICFL) -c -o $$d/str.o lib/str/str.c && \
	$(CROSS)ld -r -o $$d/strip.rel $$d/omng_strip.o $$d/arena.o $$d/str.o && \
	$(CROSS)objcopy $(addprefix --keep-global-symbol=,$(STRIP_LIB_API)) $$d/strip.rel $$d/libomng_strip.o && \
	$(CROSS)ar rcs $$d/libomng_strip.a $$d/libomng_strip.o && \
	g=$$($(CROSS)nm -g --defined-only $$d/libomng_strip.a | awk 'NF == 3 { print $$3 }' | sort | tr '\n' ' ') && \
	test "$$g" = "$$(printf '%s\n' $(STRIP_LIB_API) | sort | tr '\n' ' ')" || { echo "libomng_strip.a: globals '$$g'" >&2; exit 1; } && \
	mv -f $$d/libomng_strip.a $@ && rm -rf $$d
release: $(BM)/libomng_strip.a
# W1021: libomng_proc.a (above): the same build, plus --strip-unneeded (it drops the symbol entries the discarded sections left
# behind, so `nm -u` lists only what proc_spawn really calls: ~1.5 KB of code, libc alone); the gate also refuses an undefined
# lib/ symbol (a proc.c change that made proc_spawn reach lib/io or lib/mono fails here, not in the logger's link)
PROC_LIB_API := proc_spawn
$(BM)/libomng_proc.a: lib/proc/proc.c lib/str/str.c | $(BM)/obj
	rm -f $(BM)/obj,proc_lib.*.d && rm -rf $(BM)/obj/proc_lib.$$$$ && mkdir -p $(BM)/obj/proc_lib.$$$$ && d=$(BM)/obj/proc_lib.$$$$ && \
	$(CC) $(STATICFL) -c -o $$d/proc.o lib/proc/proc.c && \
	$(CC) $(STATICFL) -c -o $$d/str.o lib/str/str.c && \
	$(CROSS)ld -r --gc-sections $(addprefix -u ,$(PROC_LIB_API)) -o $$d/proc.rel $$d/proc.o $$d/str.o && \
	$(CROSS)objcopy --strip-unneeded $(addprefix --keep-global-symbol=,$(PROC_LIB_API)) $$d/proc.rel $$d/libomng_proc.o && \
	$(CROSS)ar rcs $$d/libomng_proc.a $$d/libomng_proc.o && \
	g=$$($(CROSS)nm -g --defined-only $$d/libomng_proc.a | awk 'NF == 3 { print $$3 }' | sort | tr '\n' ' ') && \
	test "$$g" = "$$(printf '%s\n' $(PROC_LIB_API) | sort | tr '\n' ' ')" || { echo "libomng_proc.a: globals '$$g'" >&2; exit 1; } && \
	u=$$($(CROSS)nm -u $$d/libomng_proc.a | awk '{ print $$NF }' | grep -E '^(io|mono|sb|str|arena|parse|slog|evloop)_' | tr '\n' ' ') && \
	test -z "$$u" || { echo "libomng_proc.a: undefined lib/ symbols '$$u'" >&2; exit 1; } && \
	mv -f $$d/libomng_proc.a $@ && rm -rf $$d
release: $(BM)/libomng_proc.a
# W1334 part G1b (the second reader's F3): libomng_keys.a — THE option validator (gpon_keys.c gk_check / gk_check_items, the
# registry gpon_keys_table.c and what they call: omng_intent, omng_prof_rows, co_pure, sfp_img, lib/str), built without the
# registry's texts (-DGK_NO_TEXTS, as omcid), in ONE object whose only globals are the five calls the logger makes and the
# PROFILE_FIELDS table it reads (W1437: the table is DEFINED once, in omng_prof_rows.c, which this library holds) (ld -r
# --gc-sections + objcopy, as libomng_proc.a: lib/str's sb_* names would collide with the logger's own). The OpenWrt package
# installs it with gpon_keys.h and omng_ident.h (Build/InstallDev): the logger judges every `uci show` value of an option the
# registry has by THE validator (a refused text is never quoted) and reads a custom profile option's report class from its row
KEYS_LIB_SRC := src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/omng_intent.c src/common/omng_prof_rows.c \
                src/config_onu/co_pure.c src/sfp_i2c/sfp_img.c lib/str/str.c
KEYS_LIB_API := gk_check gk_check_items gk_row gk_persona_devices_set gk_profile_section PROFILE_FIELDS
$(BM)/libomng_keys.a: $(KEYS_LIB_SRC) | $(BM)/obj
	rm -f $(BM)/obj,keys_lib.*.d && rm -rf $(BM)/obj/keys_lib.$$$$ && mkdir -p $(BM)/obj/keys_lib.$$$$ && d=$(BM)/obj/keys_lib.$$$$ && \
	for s in $(KEYS_LIB_SRC); do $(CC) $(STATICFL) -DGK_NO_TEXTS -I$(COMMON_DIR) -c -o $$d/$$(basename $$s .c).o $$s || exit 1; done && \
	$(CROSS)ld -r --gc-sections $(addprefix -u ,$(KEYS_LIB_API)) -o $$d/keys.rel $$d/*.o && \
	$(CROSS)objcopy --strip-unneeded $(addprefix --keep-global-symbol=,$(KEYS_LIB_API)) $$d/keys.rel $$d/libomng_keys.o && \
	$(CROSS)ar rcs $$d/libomng_keys.a $$d/libomng_keys.o && \
	g=$$($(CROSS)nm -g --defined-only $$d/libomng_keys.a | awk 'NF == 3 { print $$3 }' | sort | tr '\n' ' ') && \
	test "$$g" = "$$(printf '%s\n' $(KEYS_LIB_API) | sort | tr '\n' ' ')" || { echo "libomng_keys.a: globals '$$g'" >&2; exit 1; } && \
	mv -f $$d/libomng_keys.a $@ && rm -rf $$d
release: $(BM)/libomng_keys.a
$(BM)/strip_lib_test: $(COMMON_DIR)/strip_lib_test.c $(BM)/libomng_strip.a
	$(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o $@ $(COMMON_DIR)/strip_lib_test.c $(BM)/libomng_strip.a
$(BH)/strip_lib_test: $(COMMON_DIR)/strip_lib_test.c $(COMMON_DIR)/omng_strip.c lib/arena/arena.c lib/str/str.c | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -DOMNG_STRIP_LIB -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/strip_lib_test.c $(COMMON_DIR)/omng_strip.c \
	        lib/arena/arena.c lib/str/str.c
TOOL_BINS += $(BM)/libomng_strip.a $(BM)/strip_lib_test $(BM)/libomng_proc.a $(BM)/libomng_keys.a

# every #452 behaviour is load-bearing: each mutant (src/common/mutate_status.py MUTANTS) must make a NAMED assertion
# fail in a copy of the tree; the unmutated copy must pass first. ~1 min (the mutants run in parallel, #512).
TOOL_TESTS += test-status-mutants
.PHONY: test-status-mutants
STATUS_MUT_ONLY ?=
test-status-mutants: $(BM)/omci_ngd $(BM)/omci_ngd.sbx $(BM)/sfp_i2c.sbx $(BM)/status_test \
                     $(BM)/omci_trace $(BM)/omcid_hook_test
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/status_mut -- \
	python3 $(COMMON_DIR)/mutate_status.py --top $(abspath .) --work $(abspath $(SCRATCH))/status_mut \
	        --sfp-sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472 --only "$(STATUS_MUT_ONLY)" \
	        --make-vars "TOOLCHAIN=$(TOOLCHAIN) STAGING_DIR=$(STAGING_DIR) STOCK2_ROOT=$(STOCK2_ROOT) SFP_FAKEDEV=$(SFP_FAKEDEV) \
	                     SPARE_ENV=$(SPARE_ENV) STOCK2_ETC=$(STOCK2_ETC) N2REF=$(N2REF) LHREF=$(LHREF)"

# TASKS #523 (W746): a NO-CONSENT logger report built from the producers' fixtures (the Service Map fixture, mib fixtures) carries
# the Service Map whole and mib.json's structure and no identity value — the REAL pon_watch (built for this host), the REAL omng_strip
# and the schema, both consent modes (with consent every personal value keeps its bytes — W753), then the pon_watch mutants of
# report_d12_test.py's MUTANTS list, each of which must fail a named check. W1334 part G1b: also omcid's own persona.json and
# owner.json for a custom profile on a shipped model (the round trip's profile_rt over the built library: `library`)
PON_WATCH_C ?= $(BIG)/openwrt-build/openwrt/package/gpon/gpon-pon-watch/src/pon_watch.c
# (the behaviour row runs report_d12_test.py without its mutants; test-common-report-d12-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-common-report-d12 test-common-report-d12-mutants
.PHONY: test-common-report-d12 test-common-report-d12-mutants
test-common-report-d12 test-common-report-d12-mutants: library | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/report_d12$(if $(filter %-mutants,$@),.mut) -- python3 $(COMMON_DIR)/report_d12_test.py \
	        --pon-watch $(PON_WATCH_C) --work $(abspath $(SCRATCH))/report_d12$(if $(filter %-mutants,$@),.mut) \
	        --cc $(HOSTCC) $(if $(filter %-mutants,$@),--mutants)

# TASKS #786 / #791 (W1335, DECISIONS D40): a household-shaped REPORT — the REAL logger as a daemon with its pack, the owner's and
# the OLT's identity set, omcid's lines that print them, and the drop record the REAL omci_ngd model writes for the household's
# 2026-11-03 drop (ngd_drop_test's replay: our Assign_ONU-ID and a neighbour's back to back) — carries the three maker codes in
# clear and no personal identity value (no consent), and no other module's ONU-ID / serial (both modes) in any member; then
# report_ident_test.py's mutants, both ways (an equipment id in clear, a maker code masked)
# (the behaviour row runs report_ident_test.py without its mutants; test-common-report-ident-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-common-report-ident test-common-report-ident-mutants
.PHONY: test-common-report-ident test-common-report-ident-mutants
test-common-report-ident test-common-report-ident-mutants: $(BH)/ngd_drop_test | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/report_ident$(if $(filter %-mutants,$@),.mut) -- sh -c '\
	    NGD_DROP_TEST_DOC=$(abspath $(SCRATCH))/report_ident$(if $(filter %-mutants,$@),.mut) $(abspath $(BH))/ngd_drop_test >/dev/null && \
	    python3 $(COMMON_DIR)/report_ident_test.py --pon-watch $(PON_WATCH_C) --drops $(abspath $(SCRATCH))/report_ident$(if $(filter %-mutants,$@),.mut)/drops.json \
	            --work $(abspath $(SCRATCH))/report_ident$(if $(filter %-mutants,$@),.mut)/w $(if $(filter %-mutants,$@),--mutants)'

# W855: the daemon applet procd starts bare (monitor; ocal's server is omci_ngd's module since W933) answers --help / -h without
# starting, refuses an unknown argument
# (rc 2), and refuse a second copy while one runs (omng_single.h: an flock the kernel drops with the holder) — and take the
# lock again after the holder was SIGKILLed. Each in one bubblewrap sandbox (src/common/single_instance_test.py).
TOOL_TESTS += test-common-single
.PHONY: test-common-single
test-common-single: $(BM)/omng $(BM)/monitor
	python3 $(COMMON_DIR)/single_instance_test.py --bin $(abspath $(BM)) --qemu $(QEMU)

# W1447 part USO: the upstream grant scheme's starting point (omng_soe.c) — the precedence (16 combinations), the three drop rules,
# no write while nothing changes, the OLT swap, the boot step on a fake driver; host (ASan/UBSan) + MIPS under qemu
TOOL_TESTS += test-soe
$(BH)/soe_test: $(COMMON_DIR)/soe_test.c $(COMMON_DIR)/omng_soe.c | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/soe_test.c $(COMMON_DIR)/omng_soe.c
$(BM)/soe_test: $(COMMON_DIR)/soe_test.c $(COMMON_DIR)/omng_soe.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o $@ $(COMMON_DIR)/soe_test.c $(COMMON_DIR)/omng_soe.c $(BM)/libng.a
TOOL_BINS  += $(BM)/soe_test
.PHONY: test-soe
test-soe: $(BH)/soe_test $(BM)/soe_test
	$(BH)/soe_test
	$(QEMU) $(BM)/soe_test

# TASKS #672 (3) (W974): omng_line_leave — the ONE deliberate leave of the PON line (re-registration, reboot, upgrade).
# test-line: its decision table on a fake driver (line_test.c), host (ASan/UBSan) + MIPS under qemu, then each marked rule of
# omng_line.c deleted in turn (`line-mutant:NAME`): every mutant must FAIL the test (a marker not on exactly one line =
# BROKEN PROBE, rc 2). TASKS #688 (W1092): + the Dying_Gasp's outcome words and omcid's published decision (the document's
# reader: wanted / doc-tool / doc-false). W1107: + rereg-quiet — a re-registration never sends one, whatever the caller passes.
# W1334 part R1: the reader walks the identity document to the row dying_gasp with lib/json (+ doc-valid: a cut / corrupt
# document decides nothing; doc-row: the row found by its id; doc-inforce: its in_force half read) — LINE_JSON links it.
# (the behaviour row runs line_test without its mutants; test-line-mutants — MUTANT_TESTS — runs it with them)
TOOL_TESTS += test-line test-line-mutants
LINE_MUTANTS := o5 stock-reset grace readback wanted rereg-quiet doc-tool doc-false doc-valid doc-row doc-inforce
LINE_JSON := lib/json/json.c lib/str/str.c
$(BH)/line_test: $(COMMON_DIR)/line_test.c $(COMMON_DIR)/omng_line.c $(LINE_JSON) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/line_test.c $(COMMON_DIR)/omng_line.c $(LINE_JSON)
$(BM)/line_test: $(COMMON_DIR)/line_test.c $(COMMON_DIR)/omng_line.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o $@ $(COMMON_DIR)/line_test.c $(COMMON_DIR)/omng_line.c $(BM)/libng.a
TOOL_BINS  += $(BM)/line_test
.PHONY: test-line test-line-mutants
test-line: $(BH)/line_test $(BM)/line_test
	$(BH)/line_test
	$(QEMU) $(BM)/line_test
# the unmutated host test first (the control), then each marked rule deleted must make it fail
test-line-mutants: $(BH)/line_test
	$(BH)/line_test >/dev/null
	@for m in $(LINE_MUTANTS); do \
	    n=$$(grep -c "line-mutant:$$m " $(COMMON_DIR)/omng_line.c); \
	    [ "$$n" = 1 ] || { echo "line mutant $$m: BROKEN PROBE: marker on $$n lines"; exit 2; }; \
	    grep -v "line-mutant:$$m " $(COMMON_DIR)/omng_line.c > $(BH)/omng_line_$$m.c; \
	    $(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $(BH)/line_test_$$m $(COMMON_DIR)/line_test.c $(BH)/omng_line_$$m.c \
	        $(LINE_JSON) || exit 2; \
	    if $(BH)/line_test_$$m >/dev/null; then echo "line mutant $$m: SURVIVED (the test does not pin it)"; exit 1; fi; \
	    echo "line mutant $$m: killed"; done

# W1005: the module's interfaces in the firewall zones' network lists + the ssh / web reachability model (omng_fwzone.{h,c}) on
# the host (ASan/UBSan): every plan rule, idempotence, the mgmt scope, the owner's zones untouched, the verdict texts. The
# image-level proof (the image's uci and fw4, a kernel's nftables) is port_scoping/scripts/gate_fw_zones.py (build_verify 2ku).
$(BH)/fwzone_test: $(COMMON_DIR)/fwzone_test.c $(COMMON_DIR)/omng_fwzone.c $(COMMON_DIR)/omng_status.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -o $@ $(COMMON_DIR)/fwzone_test.c $(COMMON_DIR)/omng_fwzone.c \
	      $(COMMON_DIR)/omng_status.c $(PURE_SRC)
TOOL_BINS  += $(BH)/fwzone_test
TOOL_TESTS += test-common-fwzone
.PHONY: test-common-fwzone
test-common-fwzone: $(BH)/fwzone_test
	$(BH)/fwzone_test

# W1178: the board fact (omng_board.h — sticks.json's bring-up rows, the U-Boot partition / env `ver` match, the goi_defaults
# text) and what config_apply's key model (gd_render) makes of a board's values on the G-010S-A's calibration key set, on the
# host; the two real U-Boot partitions when present (device_backup/mtd0_uboot.bin; a G-010S-A mtd0 via SID_CIG_UBOOT=PATH, the
# variable stick_id's tests read — never in the tree); then 8 mutants of omng_board.c / gd_core.c, each caught by its named check
BOARD_BUILD = $(HOSTCC) $(HOST_TEST_FL) -I$(COMMON_DIR) -Isrc/goi_decode -Isrc/config_onu -o {out} $(COMMON_DIR)/board_test.c \
              {omng_board} {gd_core} src/goi_decode/gd_fields.c src/config_onu/co_goi.c src/config_onu/co_inflate.c \
              src/config_onu/co_pure.c src/common/omng_status.c $(PURE_SRC) -lm
# W1183: + the `sys` clause — the SYSTEM reader (omng_board_sys.c, MIPS: build/mips/board_sys_test under qemu) in a bwrap
# sandbox whose /proc/mtd and /dev/mtdN are a G-010S-A after the layout conversion (7424k/8192k), before it, and an MA5671A
BOARD_SYS_BUILD = $(CC) $(STATICFL) -I$(COMMON_DIR) $(LDSTATIC) -o {out} $(COMMON_DIR)/board_sys_test.c $(COMMON_DIR)/omng_board.c \
                  {omng_board_sys} $(abspath $(BM))/libng.a
$(BM)/board_sys_test: $(COMMON_DIR)/board_sys_test.c $(COMMON_DIR)/omng_board.c $(COMMON_DIR)/omng_board_sys.c \
                      $(BM)/libng.a
	$(subst {omng_board_sys},$(COMMON_DIR)/omng_board_sys.c,$(subst {out},$@,$(BOARD_SYS_BUILD)))
TOOL_BINS  += $(BM)/board_sys_test
TOOL_TESTS += test-common-board
.PHONY: test-common-board
test-common-board: $(COMMON_DIR)/board_test.c $(COMMON_DIR)/omng_board.c \
                   $(BM)/board_sys_test | $(SCRATCH)
	python3 src/stick_id/gen_sticks.py --check
	$(SCRATCH_LOCK) --fresh $(abspath $(SCRATCH))/common_board -- python3 $(COMMON_DIR)/board_test.py --build '$(BOARD_BUILD)' \
	        --defaults $(GD_DEFAULTS) --ma $(BIG)/device_backup/mtd0_uboot.bin $(if $(SID_CIG_UBOOT),--cig $(SID_CIG_UBOOT)) \
	        --sys $(abspath $(BM))/board_sys_test --sys-build '$(BOARD_SYS_BUILD)' --qemu $(QEMU) \
	        --work $(abspath $(SCRATCH))/common_board
