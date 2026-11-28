# SPDX-License-Identifier: GPL-2.0-only
# src/omci_ngd/tool.mk — omci_ngd, the companion daemon of OUR omcid (W478, 2026-09-25; TASKS #632 N2.7, W828). Included by the
# top Makefile; it only appends to TOOL_BINS / TOOL_TESTS. Notes: port_scoping/omci_utils/IMPL_OMCI_NGD.md
#
#   build/mips/omci_ngd          THE DAEMON: since TASKS #663 (W938) the omng applet `omci_ngd` again (a symlink to omng; the
#                                image's /usr/sbin/omci_ngd -> omng), its file list OMNG_SRC_omci_ngd below; libubus / libubox
#                                are linked STATICALLY into omng (src/omng/tool.mk OMNG_UB_LIBS). From TASKS #632 N2.7 (W828) to
#                                #663 it was its own dynamic program (NEEDED libubus / libubox / libc); a daemon starts once,
#                                and a static applet keeps omng's start cost (W828 Decision 4: spawn_cost.py on the spare —
#                                static 2.6 ms, dynamic + these libraries 13.8 ms) without the dynamic program's private pages
#   build/mips/omci_ngd.sbx      TEST ONLY: same code with -DNGD_SANDBOX (every path relative to $OMCI_NGD_ROOT; its ubusd socket
#                                ./var/run/ubus/ubus.sock), no module; static, the same libubus / libubox archives
#   build/mips/ngd_test          unit tests on MIPS (qemu); build/host/ngd_test the same on x86_64 + ASan/UBSan
#   (W1023: build/host/ngd_parse / wake_parse and test-omci_ngd-diff — the gpon parse against Wake's lib_hook.c — went with the
#    parse: the cfg block it filled read only options TASKS #672 Part 2 retired, ngd.h "config")
#   build/*/ngd_ev_test          unit tests of the driver-event model (ngd_ev.c, step 2d)
#   make test-omci_ngd           unit + gates + qemu sandbox + driver-event sandbox + mutation check
#   make test-omci_ngd-events    step 2d: the daemon against a FAKE driver (sandbox/events_sbx.py): every subscribed
#                                event type, overflow, malformed lengths, redaction (files + the daemon's memory), ring
#                                bounds, missing / refusing / vanishing devices, the optic throttle; ~15 s (one
#                                process per scenario in the shared test pool: sandbox/sbx_par.py)
#   make test-omci_ngd-live      TASKS #498 phases 1 + 1b, the live sampler (ngd_live.[ch], ngd_live_sys.c): ngd_live_test
#                                (host ASan/UBSan + qemu; the never-list gate), live_check.py golden (registry = golden schema
#                                `live` + `live_slow`), live_sbx.py (fake /proc + the sampler's fake ./dev/*.live handles:
#                                tiers, cadences, restore, cli, no device, drain latency; ~65 s = lv_latency alone),
#                                live_check.py rpc (luci.gpon live_get object + raw, inventory_get, software_get, and no
#                                Realtime takeover method left (#531), in the target's ucode, + its mutants). The daemon's mutants are
#                                test/mutate.py's live_* rows.
# TASKS #512: every sandbox driver (integ / events_sbx / live_sbx: one process per scenario, sandbox/sbx_par.py), the
# rpc mutants and test/mutate.py's mutants run in tools/test_slots.py's machine-wide pool; output in the serial order.
#
# NGD_SBXW is where the sandbox and the mutants live (every delete in the scripts is anchored under it).
.DEFAULT_GOAL := all

NGD_DIR   := src/omci_ngd
# the ngd_guard applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_ngd_guard := $(NGD_DIR)/ngd_guard.c
NGD_HDRS  := $(NGD_DIR)/ngd.h $(NGD_DIR)/ngd_ev.h $(NGD_DIR)/ngd_drv.h $(NGD_DIR)/ngd_live.h \
             $(NGD_DIR)/ngd_shaper.h $(NGD_DIR)/ngd_ubus.h $(NGD_DIR)/ngd_api.h $(NGD_DIR)/ngd_drop.h src/common/omci_counters.h \
             src/common/omng_status.h src/common/omng_ident.h src/common/omci_log.h src/common/omng_mem.h \
             src/trace/trace_dec.h $(HDRS)
# TASKS #701 (W1097): ngd_drop.c, the drop recorder — it names OMCI actions / results with the recording's own decoder
# (src/trace/trace_dec.c: OMNG_SHARED in omng, so the applet list below filters it out; the test and sandbox links take it here)
NGD_PURE  := $(NGD_DIR)/ngd_pure.c $(NGD_DIR)/ngd_ev.c $(NGD_DIR)/ngd_live.c $(NGD_DIR)/ngd_shaper.c $(NGD_DIR)/ngd_api.c \
             $(NGD_DIR)/ngd_drop.c src/trace/trace_dec.c src/common/omng_status.c
# TASKS #632 N2.7: the rules module is no longer linked — the rule files' change is omcid's policy.loaded `files_changed` (until
# N2.7 this daemon polled rl_signature itself); ngd_ubus.c is the libubus side (plain musl, OpenWrt's headers)
NGD_SYS   := $(NGD_DIR)/ngd_drv.c $(NGD_DIR)/ngd_live_sys.c
NGD_UBUS  := $(NGD_DIR)/ngd_ubus.c
NGD_INC   := -I$(NGD_DIR) -Isrc/common -Isrc/rules -Isrc/trace
NGD_SBXW  ?= $(abspath $(SCRATCH))/omci_ngd
NGD_MUT_ONLY ?=
# BIG, not TOP (W912): wake_omci-utils/ is untracked, so a git worktree reaches it only through the main checkout
STOCK2_GPON ?= $(BIG)/unpacked/stock2/rootfs/etc/config/gpon

# THE DAEMON (TASKS #663, W938): the omng applet `omci_ngd` — its ONE file list, linked by src/omng/tool.mk (read after every
# tool.mk, so the lists of ocal / sfp_i2c named here exist when it expands this one). The files shared with other applets are
# OMNG_SHARED there, never here (src/omng/test/sealed_check.py): ngd_live.c / ngd_drv.c (OMNG_SEALED_TO_SHARED), omng_status.c,
# the goi engine ocal's server runs (OMNG_GOI_ENGINE) and the sfp_i2c helpers its EEPROM monitor calls (SFP_OMNG_SHARED). Since
# TASKS #657 C6 (W933) it is THE SUPERVISOR: it hosts the EEPROM monitor (sfp_daemon.c) and ocal's pipe server
# (OCAL_MODULE_SRC) as MODULES (ngd_mod.h) — NGD_MODULES. ngd_ubus.c is the libubus side (OpenWrt's headers: OMCID_GLUE_FL,
# -isystem; libubus / libubox static: src/omng/tool.mk OMNG_UB_LIBS). The env MTD guard's program is /usr/sbin/omng like every
# applet's (it was /usr/sbin/omci_ngd while omci_ngd was its own program).
OMNG_SRC_omci_ngd = $(NGD_DIR)/omci_ngd.c $(filter-out src/common/omng_status.c $(NGD_DIR)/ngd_live.c src/trace/trace_dec.c,$(NGD_PURE)) \
                    $(filter-out $(NGD_DIR)/ngd_drv.c,$(NGD_SYS)) $(NGD_UBUS) $(NGD_DIR)/ngd_mod.c $(SFP_DAEMON) $(OCAL_MODULE_SRC)
OMNG_FL_omci_ngd  = $(OMCID_GLUE_FL) -DNGD_MODULES -DSFP_I2C_MTD_WRITE=1 -DOCAL_MTD_WRITE=1
# omci_ngd.sbx: TEST ONLY — the same daemon code with -DNGD_SANDBOX (every path relative to $OMCI_NGD_ROOT; its ubusd socket
# ./var/run/ubus/ubus.sock), no module; static like the shipped program, the same libubus / libubox archives (a prerequisite
# added in src/omng/tool.mk: TARGET_STAGING is src/omcid/tool.mk's, read after this file)
$(BM)/omci_ngd.sbx: $(NGD_DIR)/omci_ngd.c $(NGD_PURE) $(NGD_SYS) $(NGD_UBUS) $(NGD_HDRS) $(NGD_DIR)/ngd_mod.c $(NGD_DIR)/ngd_mod.h \
                    $(BM)/libng.a
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) $(NGD_INC) $(OMCID_GLUE_FL) -DNGD_SANDBOX $(LDSTATIC) -o $@ $(NGD_DIR)/omci_ngd.c \
	      $(NGD_PURE) $(NGD_SYS) $(NGD_UBUS) $(NGD_DIR)/ngd_mod.c $(BM)/libng.a $(OMNG_UB_LIBS) -lpthread
# W892 (TASKS #657 C4): TEST ONLY — the stall guardian (ngd_guard.c, in the image the omng applet `ngd_guard`) built static with
# -DNGD_SANDBOX: its suspend is the fake driver's "SUSP" record (ngd_drv.c). The sandboxes (events_sbx.py Tree) link it at
# <tree>/usr/sbin/omng, the path omci_ngd.sbx execs relative to its root; test/mutate.py builds one per mutant beside its
# omci_ngd.sbx (a mutant in ngd_guard.c reaches the guardian)
NGD_GUARD_SRC := $(OMNG_SRC_ngd_guard) $(NGD_DIR)/ngd_drv.c
$(BM)/ngd_guard.sbx: $(NGD_GUARD_SRC) $(NGD_PURE) $(NGD_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(NGD_INC) -DNGD_SANDBOX $(LDSTATIC) -o $@ $(NGD_GUARD_SRC) $(NGD_PURE) $(BM)/libng.a
$(BM)/ngd_test: $(NGD_DIR)/test/ngd_test.c $(NGD_PURE) $(NGD_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(NGD_INC) $(LDSTATIC) -o $@ $< $(NGD_PURE) $(BM)/libng.a
$(BH)/ngd_test: $(NGD_DIR)/test/ngd_test.c $(NGD_PURE) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(NGD_INC) -o $@ $< $(NGD_PURE) $(PURE_SRC)
# TASKS #701 (W1097): the drop recorder — a replayed drop through the real event model, a day of ring traffic, the bounds
$(BM)/ngd_drop_test: $(NGD_DIR)/test/ngd_drop_test.c $(NGD_PURE) $(NGD_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(NGD_INC) $(LDSTATIC) -o $@ $< $(NGD_PURE) $(BM)/libng.a
$(BH)/ngd_drop_test: $(NGD_DIR)/test/ngd_drop_test.c $(NGD_PURE) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(NGD_INC) -o $@ $< $(NGD_PURE) $(PURE_SRC)
$(BM)/ngd_ev_test: $(NGD_DIR)/test/ngd_ev_test.c $(NGD_PURE) $(NGD_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(NGD_INC) $(LDSTATIC) -o $@ $< $(NGD_PURE) $(BM)/libng.a
$(BH)/ngd_ev_test: $(NGD_DIR)/test/ngd_ev_test.c $(NGD_PURE) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(NGD_INC) -o $@ $< $(NGD_PURE) $(PURE_SRC)
# -DNGD_LIVE_PUSH_PROBE (r626 P7): ngd_live_push calls the test's probe between a sample's values and its time
$(BM)/ngd_live_test: $(NGD_DIR)/test/ngd_live_test.c $(NGD_PURE) $(NGD_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(NGD_INC) -DNGD_LIVE_PUSH_PROBE=ngd_live_test_probe $(LDSTATIC) -o $@ $< $(NGD_PURE) $(BM)/libng.a
$(BH)/ngd_live_test: $(NGD_DIR)/test/ngd_live_test.c $(NGD_PURE) $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) $(NGD_INC) -DNGD_LIVE_PUSH_PROBE=ngd_live_test_probe -o $@ $< $(NGD_PURE) $(PURE_SRC)

TOOL_BINS  += $(BM)/omci_ngd.sbx $(BM)/ngd_guard.sbx $(BM)/ngd_test \
              $(BM)/ngd_ev_test $(BM)/ngd_live_test $(BM)/ngd_drop_test
TOOL_TESTS += test-omci_ngd

.PHONY: test-omci_ngd test-omci_ngd-unit test-omci_ngd-gates test-omci_ngd-sbx test-omci_ngd-mutants \
        test-omci_ngd-init test-omci_ngd-events test-omci_ngd-live test-omci_ngd-live-unit test-omci_ngd-live-golden \
        test-omci_ngd-live-sbx test-omci_ngd-live-rpc
# NGD_BEHAVIOUR_TESTS: every part but the mutation run — the top Makefile's test-behaviour takes them, test-mutants the rest (#512)
NGD_BEHAVIOUR_TESTS := test-omci_ngd-unit test-omci_ngd-gates test-omci_ngd-init test-omci_ngd-sbx \
                       test-omci_ngd-events test-omci_ngd-live test-omci_ngd-modcrash
test-omci_ngd: $(NGD_BEHAVIOUR_TESTS) test-omci_ngd-mutants

# TASKS #498 phase 1: the live sampler
test-omci_ngd-live: test-omci_ngd-live-unit test-omci_ngd-live-golden test-omci_ngd-live-sbx test-omci_ngd-live-rpc
test-omci_ngd-live-unit: $(BH)/ngd_live_test $(BM)/ngd_live_test
	$(BH)/ngd_live_test
	$(QEMU) $(BM)/ngd_live_test
test-omci_ngd-live-golden: $(BH)/ngd_live_test
	$(SCRATCH_LOCK) --ex $(NGD_SBXW)/live_golden -- \
	python3 $(NGD_DIR)/test/live_check.py golden --unit $(BH)/ngd_live_test --work $(NGD_SBXW)/live_golden
# lv_basic's `live` method tail (as live_tail.json) / live_inv.json (+ canaries) are kept for test-status-json
test-omci_ngd-live-sbx: $(BM)/omci_ngd.sbx $(BM)/ngd_guard.sbx | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(NGD_SBXW)/live -- \
	python3 $(NGD_DIR)/sandbox/live_sbx.py --root $(NGD_SBXW)/live --bin $(abspath $(BM)/omci_ngd.sbx) --scen all \
	        --keep-status $(STATUS_JSON_DIR)
# the cost harness (NOT part of `make test`): FAST/SLOW ticks against a fake /proc in a directory, counted with
# port_scoping/scripts/icount.py (IMPL_OMCI_NGD.md "§ live sampler" has the recipe and the numbers)
$(BM)/live_bench: $(NGD_DIR)/test/live_bench.c $(NGD_DIR)/ngd_live.c $(NGD_DIR)/ngd_shaper.c $(NGD_DIR)/ngd_live_sys.c \
                  $(NGD_DIR)/ngd_drv.c $(NGD_DIR)/ngd_drop.c src/common/omng_status.c $(NGD_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) $(NGD_INC) -DNGD_LIVE_BENCH $(LDSTATIC) -o $@ $(NGD_DIR)/test/live_bench.c $(NGD_DIR)/ngd_live.c \
	      $(NGD_DIR)/ngd_shaper.c $(NGD_DIR)/ngd_live_sys.c $(NGD_DIR)/ngd_drv.c $(NGD_DIR)/ngd_drop.c src/common/omng_status.c \
	      $(BM)/libng.a
LUCI_GPON_PLUGIN ?= $(BIG)/openwrt-build/openwrt/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
test-omci_ngd-live-rpc:
	$(SCRATCH_LOCK) --ex $(NGD_SBXW)/live_rpc -- \
	python3 $(NGD_DIR)/test/live_check.py rpc --plugin $(LUCI_GPON_PLUGIN) --root $(UCODE_ROOT) --qemu $(QEMU) \
	        --work $(NGD_SBXW)/live_rpc --mutants

# the init script against stubbed procd helpers, and its START against our image's omcid.sh (#482: the slot right before it)
OMCID_INITS ?= $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/init.d/omcid.sh
# W1038: the inits whose K link must come AFTER this one's (the logger's report, config_onu init's EEPROM identity write)
NGD_STOP_BEFORE ?= $(BIG)/openwrt-build/openwrt/package/gpon/gpon-stack-config/files/etc/init.d/config_onu \
                   $(BIG)/openwrt-build/openwrt/package/gpon/gpon-pon-watch/files/pon_watch.init
test-omci_ngd-init:
	$(SCRATCH_LOCK) --ex $(NGD_SBXW)/init_test -- sh $(NGD_DIR)/test/init_test.sh $(NGD_SBXW) $(NGD_DIR)/files/omci_ngd.init \
	        $(foreach i,$(NGD_STOP_BEFORE),--stop-before $(i)) $(OMCID_INITS)

test-omci_ngd-unit: $(BH)/ngd_test $(BM)/ngd_test $(BH)/ngd_ev_test $(BM)/ngd_ev_test $(BH)/ngd_drop_test $(BM)/ngd_drop_test
	$(BH)/ngd_test
	$(QEMU) $(BM)/ngd_test
	$(BH)/ngd_ev_test
	$(QEMU) $(BM)/ngd_ev_test
	$(BH)/ngd_drop_test
	$(QEMU) $(BM)/ngd_drop_test

# TASKS #701 (W1097): the drop recorder's document (ngd_drop_test's replay of the 2026-11-03 drop) for test-status-json — validated
# there, stripped by the strip tests; here through both strippers (status_check.py, OUR C stripper) in both consent modes: kept
# whole (every field diagnostic), no serial, no credential, no PON-ID (the unit test itself is test-omci_ngd-unit)
.PHONY: test-omci_ngd-drops
test-status-json: test-omci_ngd-drops
test-omci_ngd-drops: | status-json-stamp
test-omci_ngd-drops: $(BH)/ngd_drop_test $(BH)/omng_strip
	mkdir -p $(STATUS_JSON_DIR)/drops
	NGD_DROP_TEST_DOC=$(abspath $(STATUS_JSON_DIR)/drops) $(BH)/ngd_drop_test > /dev/null
	python3 $(NGD_DIR)/test/drops_strip_check.py --doc $(STATUS_JSON_DIR)/drops/drops.json --checker src/common/status_check.py \
	        --c $(BH)/omng_strip --schema src/common/status_schema_v1.json

# the daemon (TASKS #663, W938): the omng applet — build/mips/omci_ngd is a symlink to omng, omng is static (check_static.py:
# no PT_INTERP, no PT_DYNAMIC, so no libubus / libubox NEEDED), its libubus code is IN it (ubus_connect_ctx defined), and
# omng.full defines omng_omci_ngd_main. The daemon's own strings are read from its applet object (NGD_AP: what the daemon
# carries, ngd_guard / /usr/sbin/omng included — the whole omng names both anyway); every "the shipped program must not
# contain" check reads the WHOLE omng (no applet may carry a sandbox switch either). It subscribes to omcid's mib.reset and
# olt.identity events only (TASKS #672: the five that fed the deleted compatibility engine are gone) and reads none of omcid's
# documents but omcid.json; the sandbox build is static too
NGD_AP := $(BM)/omngobj/ap/omci_ngd.o
test-omci_ngd-gates: $(BM)/omci_ngd $(BM)/omng $(BM)/omng.full $(BM)/omci_ngd.sbx $(BM)/ngd_guard.sbx $(BM)/obj/ocal_cli.o
	@test -L $(BM)/omci_ngd && test "$$(readlink $(BM)/omci_ngd)" = omng || { echo "gate: build/mips/omci_ngd is not the omng applet symlink (TASKS #663)"; exit 1; }
	python3 tools/check_static.py --readelf $(READELF) $(BM)/omng $(BM)/omci_ngd.sbx
	@$(CROSS)nm $(BM)/omng.full | grep -qE ' T omng_omci_ngd_main$$' || { echo "gate: omng.full does not define omng_omci_ngd_main"; exit 1; }
	@$(CROSS)nm $(BM)/omng.full | grep -qE ' T ubus_connect_ctx$$' || { echo "gate: omng.full does not carry libubus (ubus_connect_ctx)"; exit 1; }
	@! $(READELF) -dW $(BM)/omng | grep -q NEEDED || { echo "gate: omng NEEDs a shared library"; exit 1; }
	@strings $(NGD_AP) | grep -qx 'olt.identity' && strings $(NGD_AP) | grep -qx 'mib.reset' || { echo "gate: the omci_ngd applet does not take omcid's mib.reset / olt.identity events (probe broken)"; exit 2; }
	@! strings $(NGD_AP) | grep -qxE 'omci\.(refused|stall|provisioned)|recipe\.run|policy\.loaded|/usr/bin/omci_assist' || { echo "gate: the omci_ngd applet still takes the deleted engine's events or starts its tick (TASKS #672)"; exit 1; }
	@strings $(BM)/omci_ngd.sbx | grep -q OMCI_NGD_ROOT || { echo "gate: sandbox build lacks OMCI_NGD_ROOT (probe broken)"; exit 2; }
	@! strings $(BM)/omng | grep -q OMCI_NGD_ROOT || { echo "gate: the shipped omng contains omci_ngd's sandbox switch"; exit 1; }
	@strings $(NGD_AP) | grep -qx '/var/run/omci-ng/omcid.json' || { echo "gate: the omci_ngd applet lacks the absolute omcid.json path (probe broken)"; exit 2; }
	@! strings $(BM)/omng | grep -q 'evt\.sock' || { echo "gate: the shipped omng still names evt.sock (TASKS #632 N2.3 deleted it)"; exit 1; }
	@! strings $(NGD_AP) | grep -qE 'rules\.json|recipe\.json|/usr/share/omci-ng/rules\.d' || { echo "gate: the omci_ngd applet still reads omcid's rules.json / recipe.json / the rule files (TASKS #632 N2.7: omcid's events)"; exit 1; }
	@strings $(BM)/omci_ngd.sbx | grep -qx './etc/live_cli.test' || { echo "gate: sandbox build lacks the test cli row (probe broken)"; exit 2; }
	@! strings $(BM)/omng | grep -qE 'live_cli\.test|sbxget' || { echo "gate: the shipped omng contains omci_ngd's test-only cli row"; exit 1; }
	@strings $(BM)/omci_ngd.sbx | grep -qx './etc/drops_s5.test' || { echo "gate: sandbox build lacks the drop recorder's test switch (probe broken)"; exit 2; }
	@! strings $(BM)/omng | grep -q 'drops_s5\.test' || { echo "gate: the shipped omng contains the drop recorder's test-only switch (TASKS #701)"; exit 1; }
	@strings $(NGD_AP) | grep -qx '/var/run/omci-ng/drops.json' && strings $(NGD_AP) | grep -qx '/var/run/omci-ng/drops.bin' || { echo "gate: the omci_ngd applet lacks the drop recorder's absolute paths (TASKS #701)"; exit 1; }
	@strings $(NGD_AP) | grep -qx '/var/run/omci-ng/live_now.json' || { echo "gate: the omci_ngd applet lacks the absolute live_now.json path"; exit 1; }
	@strings $(NGD_AP) | grep -qx '/usr/sbin/omng' && strings $(NGD_AP) | grep -qx 'ngd_guard' || { echo "gate: the omci_ngd applet does not start its guardian as /usr/sbin/omng ngd_guard (W892)"; exit 1; }
	@strings $(BM)/omci_ngd.sbx | grep -qx './usr/sbin/omng' || { echo "gate: the sandbox omci_ngd does not exec its guardian at ./usr/sbin/omng (probe broken)"; exit 2; }
	@strings $(BM)/omci_ngd.sbx | grep -qx './wake.delay' || { echo "gate: sandbox build lacks the test-only wake delay (probe broken)"; exit 2; }
	@strings $(BM)/omci_ngd.sbx | grep -qx './react.delay' && strings $(BM)/ngd_guard.sbx | grep -qx './guard.delay' || { echo "gate: sandbox builds lack the test-only reaction / guardian delays (probe broken)"; exit 2; }
	@! strings $(BM)/omng | grep -qE '^\./(spawn|wake|block|react|guard)\.delay$$' || { echo "gate: the shipped omng contains a test-only delay"; exit 1; }
	@strings $(BM)/omci_ngd.sbx | grep -qx './api.page' || { echo "gate: sandbox build lacks the test-only page knob (probe broken)"; exit 2; }
	@! strings $(BM)/omng | grep -qx './api.page' || { echo "gate: the shipped omng contains the test-only page knob (W895)"; exit 1; }
	@strings $(NGD_AP) | grep -qx 'slow_since' && strings $(NGD_AP) | grep -qx 'inventory' && strings $(NGD_AP) | grep -qx 'watch' || { echo "gate: the omci_ngd applet does not serve the object omci_ngd's methods (W895, W900's watch)"; exit 1; }
	@# W1368: ocal's MTD switch, pinned as test-monitor-gates pins the monitor's — the shipped server (ocal_cli.c as the omci_ngd
	@# applet compiles it, OCAL_MTD_WRITE=1) carries no copy of the switch-off text, the test build's (OCAL_MTD_WRITE=0) does
	@strings $(BM)/obj/ocal_cli.o | grep -q 'this build has MTD writes disabled' || { echo "gate: ocal's test build is not OCAL_MTD_WRITE=0 (probe broken)"; exit 2; }
	@test -f $(BM)/omngobj/ap/omci_ngd.d/ocal_cli.o || { echo "gate: the omci_ngd applet's ocal_cli.o is missing (probe broken)"; exit 2; }
	@! strings $(BM)/omngobj/ap/omci_ngd.d/ocal_cli.o | grep -q 'this build has MTD writes disabled' || { echo "gate: the shipped ocal server is not OCAL_MTD_WRITE=1"; exit 1; }

# TASKS #528: sbx_reap.py's selftest first — every sandbox daemon dies with its harness (prctl + atexit, each proven alone)
# TASKS #632 N2.7: the sandboxes run the sandbox build beside the image's ubusd (one user namespace per run: unshare -r); since
# TASKS #663 (W938) that build is static like the shipped program — no loader, no sysroot
test-omci_ngd-sbx: $(BM)/omci_ngd.sbx $(BM)/ngd_guard.sbx
	python3 $(NGD_DIR)/sandbox/sbx_reap.py --selftest
	$(SCRATCH_LOCK) --ex $(NGD_SBXW)/sbx -- bash $(NGD_DIR)/sandbox/run.sh $(NGD_SBXW) $(abspath $(BM)/omci_ngd.sbx) $(abspath $(NGD_DIR)) all

# ngd.json (+ canaries) from the json scenario, kept for test-status-json (the whole integ run is test-omci_ngd-sbx).
# TASKS #632 N2.3: THIS daemon's document — until N2.3 test-omio-hub kept it.
.PHONY: test-omci_ngd-json-status
test-omci_ngd-json-status: $(BM)/omci_ngd.sbx $(BM)/ngd_guard.sbx | $(SCRATCH)
	$(SCRATCH_LOCK) --ex $(NGD_SBXW)/json_status -- \
	bash $(NGD_DIR)/sandbox/run.sh $(NGD_SBXW)/json_status $(abspath $(BM)/omci_ngd.sbx) $(abspath $(NGD_DIR)) json \
	     $(STATUS_JSON_DIR)

# TASKS #632 N2.7: OUR omcid's omci_stats.json (the counters ngd.json carried until N2.7) rendered by the daemon's own code
# (omng_env + ngd_omci_json over a page, its ring and a tally), a canary in the page's reserved words, for test-status-json
.PHONY: test-omci_ngd-stats-status
test-status-json: test-omci_ngd-stats-status
TOOL_TESTS += test-omci_ngd-stats-status
test-omci_ngd-stats-status: status-json-stamp $(BH)/ngd_test
	NGD_STATUS_JSON=$(abspath $(STATUS_JSON_DIR)) $(BH)/ngd_test > /dev/null
	test -s $(STATUS_JSON_DIR)/omci_stats/omci_stats.json

# step 2d: the fake driver. Its ev_basic document (+ canaries) is kept for test-status-json.
# TASKS #657 C6 (W933): THE SUPERVISOR in a box — the shipped omci_ngd (its EEPROM monitor and ocal modules) chrooted under
# qemu-user, killed mid-run, started again as procd would, stopped (src/omci_ngd/sandbox/mod_crash.py: clauses S0-S5; its
# --expect-fail control is an omci_ngd without the modules). Since TASKS #663 (W938) the box holds the shipped omng at
# /usr/sbin/omng and /usr/sbin/omci_ngd -> omng, as the image does (S0), and the guardian it spawns is the real one
.PHONY: test-omci_ngd-modcrash
test-omci_ngd-modcrash: $(BM)/omng $(BM)/omci_ngd | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(NGD_SBXW)/modcrash -- \
	python3 $(NGD_DIR)/sandbox/mod_crash.py --work $(NGD_SBXW)/modcrash --bin $(abspath $(BM)/omng)
test-omci_ngd-events: $(BM)/omci_ngd.sbx $(BM)/ngd_guard.sbx | $(SCRATCH)
	$(SCRATCH_LOCK) --fresh $(NGD_SBXW)/events -- \
	python3 $(NGD_DIR)/sandbox/events_sbx.py --root $(NGD_SBXW)/events --bin $(abspath $(BM)/omci_ngd.sbx) --scen all \
	        --keep-status $(STATUS_JSON_DIR)/ngd_events

# every mutant must make a named assertion FAIL (the runner's rc 0 means: all mutants were caught)
test-omci_ngd-mutants: $(BM)/libng.a
	$(OMCID_GLUE_CHK)
	$(SCRATCH_LOCK) --ex $(NGD_SBXW)/mut -- \
	python3 $(NGD_DIR)/test/mutate.py --src $(abspath $(NGD_DIR)) --work $(NGD_SBXW)/mut \
	        --mips-cc "$(CC) $(STATICFL) $(NGD_INC) $(OMCID_GLUE_FL) -DNGD_SANDBOX $(LDSTATIC)" \
	        --mips-lib "$(abspath src/common/omng_status.c) $(addprefix $(abspath .)/,$(filter-out $(NGD_DIR)/%,$(NGD_SYS))) \
	                    $(abspath $(BM)/libng.a) $(OMNG_UB_LIBS) -lpthread" \
	        --guard-cc "$(CC) $(STATICFL) $(NGD_INC) -DNGD_SANDBOX $(LDSTATIC)" \
	        --guard-lib "$(abspath src/common/omng_status.c) $(abspath $(BM)/libng.a)" \
	        --host-cc "$(HOSTCC) $(HOST_TEST_FL) $(NGD_INC)" --host-lib "$(PURE_SRC) src/common/omng_status.c" \
	        --stock2 $(STOCK2_GPON) --top $(abspath .) --gpon-pkg $(BIG)/openwrt-build/openwrt/package/gpon --only "$(NGD_MUT_ONLY)"
