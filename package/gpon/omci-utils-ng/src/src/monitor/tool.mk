# SPDX-License-Identifier: GPL-2.0-only
# src/monitor/tool.mk — the libc-free `monitor` (W476, 2026-09-25). Included by the top Makefile; it only
# appends to TOOL_BINS / TOOL_TESTS (the top Makefile and lib/ are not edited). Notes: port_scoping/omci_utils/IMPL_MONITOR.md
#
#   build/mips/monitor        the shipped binary (static, stripped; monitor.full keeps the symbols for the gates)
#   build/mips/monitor_sim    TEST ONLY: the same two objects + mon_sim.o, linked with -Wl,--wrap=ioctl (fake driver)
#                             + mon_vclock.o and MON_VCLOCK_WRAP (W817: the sandbox's virtual clock; real clock without
#                             /cfg/w476/vc/now)
#   build/mips/mon_vsleep     TEST ONLY: `mon_vsleep MS` — a stub's delay on the sandbox clock (W817)
#   build/mips/mon_test       unit tests of mon_core.c on MIPS (qemu); build/host/mon_test the same on x86_64 + ASan/UBSan
#   make test-monitor         unit (host + MIPS) + gates (static, syscalls <= 4348) + the sandbox suite
#                             (our binary, fast clock, every scenario asserted) — part of `make test`
#   make test-monitor-sbx-mutants  W817: timing / clock / delay mutants of the sandbox suite (sbx/mutate.py; in test-mutants)
#   make monitor-sbs          side-by-side with stock2's ELF in W467's sandbox, real time (~35 min) -> build/scratch/monitor_sbx/sbs_table.txt
# The include happens before `all:` in the top Makefile, so keep `all` the default goal.
.DEFAULT_GOAL := all

MON_DIR  := src/monitor
# the monitor applet's files — the ONE list (W917, #658 F-R): omng links it (src/omng/tool.mk, read after every tool.mk),
# and a build here that links the applet derives from it
OMNG_SRC_monitor := $(addprefix $(MON_DIR)/,monitor.c mon_core.c)
# ⛔ THE SINGLE MTD-WRITE SWITCH of the monitor's env write: 1 in the shipped applet only; every test build below compiles
# monitor.c with 0. W1368: the switch gates the monitor that DECIDES to write — its parent runs omng_env.h 7. with it before it
# starts the `--env-write` child, which is always the INSTALLED program (whose own switch is 1): a build with 0 starts no child
# for a char-device env, and the child's own guard (the write sequence's MTD step) is the second belt
OMNG_FL_monitor  := -DMONITOR_MTD_WRITE=1
MON_TEST_FL      := -DMONITOR_MTD_WRITE=0
MON_O            := $(patsubst $(MON_DIR)/%.c,$(BM)/obj/%.o,$(OMNG_SRC_monitor))
MON_HDRS := $(MON_DIR)/mon_core.h src/common/omng_lct.h src/common/omng_status.h src/common/omng_envguard.h src/common/omng_reboot.h \
            src/common/omng_env.h src/common/omng_mac.h src/common/omng_cmdline.h src/common/omng_ubus.h src/common/omng_line.h $(HDRS)
# (W908: + omng_ubus.c — the OLT type through omcid's ubus me.get — and omng_cmdline.c — the restore's MACs from this boot's
#  ethaddr=; both OMNG_SHARED in the shipped program)
# (TASKS #672 (3): + omng_line.c — omng_reboot's leave of the PON line, omng_line_leave_dev)
# (W1280: + gpon_keys_table.c — the option table and gk_flag, THE flag truth rule mon_core.c reads every flag with)
MON_OBJS := $(MON_O) $(BM)/obj/mon_omng_status.o $(BM)/obj/mon_omng_reboot.o $(BM)/obj/mon_omng_line.o \
            $(BM)/obj/mon_omng_env.o $(BM)/obj/mon_omng_ubus.o $(BM)/obj/mon_omng_cmdline.o $(BM)/obj/mon_gpon_keys_table.o

$(MON_O): $(BM)/obj/%.o: $(MON_DIR)/%.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -I$(MON_DIR) -Isrc/common $(MON_TEST_FL) -c $< -o $@
$(BM)/obj/mon_omng_status.o: src/common/omng_status.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
$(BM)/obj/mon_omng_reboot.o: src/common/omng_reboot.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
$(BM)/obj/mon_omng_line.o: src/common/omng_line.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
$(BM)/obj/mon_omng_env.o: src/common/omng_env.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
$(BM)/obj/mon_omng_ubus.o: src/common/omng_ubus.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
$(BM)/obj/mon_omng_cmdline.o: src/common/omng_cmdline.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
$(BM)/obj/mon_gpon_keys_table.o: src/common/gpon_keys_table.c src/common/gpon_keys.h | $(BM)/obj
	$(CC) $(STATICFL) -Isrc/common -c $< -o $@
$(BM)/obj/mon_sim.o: $(MON_DIR)/mon_sim.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -I$(MON_DIR) -c $< -o $@
$(BM)/obj/mon_test.o: $(MON_DIR)/mon_test.c $(MON_HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -I$(MON_DIR) -c $< -o $@
$(BM)/obj/mon_vclock.o: $(MON_DIR)/mon_vclock.c | $(BM)/obj
	$(CC) $(STATICFL) -c $< -o $@
$(BM)/obj/mon_vsleep.o: $(MON_DIR)/mon_vsleep.c $(HDRS) | $(BM)/obj
	$(CC) $(STATICFL) -c $< -o $@

# W817: TEST BUILDS ONLY — every musl time / sleep / poll / timerfd call of the runtime goes to mon_vclock.c (the sandbox's
# virtual clock). Never on a shipped link line: the shipped monitor is omng's applet (src/omng/tool.mk), objects untouched.
# (musl's 32-bit time64 names: <time.h> redirects clock_gettime/nanosleep/timerfd_settime to them)
MON_VCLOCK_WRAP := -Wl,--wrap=__clock_gettime64 -Wl,--wrap=__nanosleep_time64 -Wl,--wrap=poll -Wl,--wrap=timerfd_create \
                   -Wl,--wrap=__timerfd_settime64
$(BM)/monitor_sim: $(MON_OBJS) $(BM)/obj/mon_sim.o $(BM)/obj/mon_vclock.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -Wl,--wrap=ioctl $(MON_VCLOCK_WRAP) -o $@ $(MON_OBJS) $(BM)/obj/mon_sim.o \
	      $(BM)/obj/mon_vclock.o $(BM)/libng.a
$(BM)/mon_vsleep: $(BM)/obj/mon_vsleep.o $(BM)/obj/mon_vclock.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) $(MON_VCLOCK_WRAP) -o $@ $(BM)/obj/mon_vsleep.o $(BM)/obj/mon_vclock.o $(BM)/libng.a
# TASKS #632 step 3 (W830): the monitor's stuck check on a REAL omcid (api_xdiff.py --checks stuck: SIGSTOP / slow / alive)
$(BM)/mon_stuck_probe: $(MON_DIR)/stuck_probe.c $(BM)/obj/mon_core.o $(BM)/obj/mon_gpon_keys_table.o $(MON_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) -I$(MON_DIR) $(LDSTATIC) -o $@ $(MON_DIR)/stuck_probe.c $(BM)/obj/mon_core.o $(BM)/obj/mon_gpon_keys_table.o \
	      $(BM)/libng.a
$(BM)/mon_test: $(BM)/obj/mon_test.o $(BM)/obj/mon_core.o $(BM)/obj/mon_gpon_keys_table.o $(BM)/libng.a
	$(CC) $(STATICFL) $(LDSTATIC) -o $@ $(BM)/obj/mon_test.o $(BM)/obj/mon_core.o $(BM)/obj/mon_gpon_keys_table.o $(BM)/libng.a
$(BH)/mon_test: $(MON_DIR)/mon_test.c $(MON_DIR)/mon_core.c src/common/gpon_keys_table.c $(PURE_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(MON_DIR) -o $@ $(MON_DIR)/mon_test.c $(MON_DIR)/mon_core.c src/common/gpon_keys_table.c $(PURE_SRC)

# W523: monitor.c's env_set on ONE batch from argv (monitor's main renamed away) — run by src/common/envguard_test.py
# (make test-common-envguard): the credential guard, omng_envguard.h. W1363: the same program answers `--env-write` (the
# monitor's env write child, which the test's chroot holds at the monitor's path). W1368: also the restore's batch
# (`--restore`), linked with src/common/envtest_wrap.c (ENVTEST_WRAP: the test's read / writer / char-device triggers)
$(BM)/envguard_mon: $(MON_DIR)/envguard_mon.c $(MON_DIR)/monitor.c $(BM)/obj/mon_core.o $(BM)/obj/mon_omng_status.o \
		$(BM)/obj/mon_omng_reboot.o $(BM)/obj/mon_omng_env.o $(BM)/obj/mon_omng_ubus.o $(BM)/obj/mon_omng_cmdline.o \
		$(BM)/obj/mon_gpon_keys_table.o src/common/envtest_wrap.c $(MON_HDRS) $(BM)/libng.a
	$(CC) $(STATICFL) -I$(MON_DIR) -Isrc/common $(MON_TEST_FL) $(LDSTATIC) $(ENVTEST_WRAP) -o $@ $(MON_DIR)/envguard_mon.c \
	      src/common/envtest_wrap.c \
	      $(BM)/obj/mon_core.o $(BM)/obj/mon_omng_status.o $(BM)/obj/mon_omng_reboot.o $(BM)/obj/mon_omng_env.o \
	      $(BM)/obj/mon_omng_ubus.o $(BM)/obj/mon_omng_cmdline.o $(BM)/obj/mon_gpon_keys_table.o $(BM)/libng.a
TOOL_BINS += $(BM)/monitor $(BM)/monitor_sim $(BM)/mon_vsleep $(BM)/mon_test $(BM)/mon_stuck_probe
TOOL_TESTS += test-monitor

.PHONY: test-monitor test-monitor-unit test-monitor-gates test-monitor-sbx test-monitor-sbx-mutants monitor-sbs
test-monitor: test-monitor-unit test-monitor-gates test-monitor-sbx

test-monitor-unit: $(BH)/mon_test $(BM)/mon_test
	$(BH)/mon_test
	$(QEMU) $(BM)/mon_test

# the shipped binary: self-contained static ELF, and every syscall it issues is a vetted number <= 4348;
# D1 (r626): every value monitor.json prints is an input of its write decision (status_inputs_check.py)
test-monitor-gates: $(BM)/monitor $(BM)/monitor.full $(BM)/monitor_sim $(BM)/mon_vsleep $(BM)/envguard_mon
	python3 tools/check_static.py --readelf $(READELF) $(BM)/monitor $(BM)/monitor_sim $(BM)/mon_vsleep
	@# W817: every clock wrap reaches the test builds (--gc-sections drops a __wrap_* nothing calls: a musl rename would
	@# leave the sandbox silently on the REAL clock), and none reaches the shipped program (omng.full = the monitor applet)
	@for s in __wrap___clock_gettime64 __wrap___nanosleep_time64 __wrap_poll __wrap_timerfd_create __wrap___timerfd_settime64; do \
	  $(READELF) -sW $(BM)/monitor_sim | grep -q " $$s$$" || { echo "test-monitor-gates: monitor_sim lacks $$s"; exit 1; }; \
	  ! $(READELF) -sW $(BM)/monitor.full | grep -q " $$s$$" || { echo "test-monitor-gates: the SHIPPED monitor has $$s"; exit 1; }; \
	done; for s in __wrap___clock_gettime64 __wrap___nanosleep_time64; do \
	  $(READELF) -sW $(BM)/mon_vsleep | grep -q " $$s$$" || { echo "test-monitor-gates: mon_vsleep lacks $$s"; exit 1; }; \
	done; echo "test-monitor-gates: the virtual clock's 5 wraps are in monitor_sim (2 in mon_vsleep), none in the shipped monitor"
	python3 $(MON_DIR)/status_inputs_check.py $(MON_DIR)/monitor.c
	@# W1363: the MTD switch — the shipped monitor (omng.full) carries no copy of the switch-off refusal text, the test build does
	@! strings $(BM)/monitor.full | grep -q 'this build has MTD writes disabled' || \
	  { echo "test-monitor-gates: the shipped monitor is not MONITOR_MTD_WRITE=1"; exit 1; }
	@strings $(BM)/monitor_sim | grep -q 'this build has MTD writes disabled' || \
	  { echo "test-monitor-gates: monitor_sim is not MONITOR_MTD_WRITE=0"; exit 1; }
	@echo "test-monitor-gates: MONITOR_MTD_WRITE is 1 in the shipped monitor, 0 in monitor_sim"
	@# W1373: the TEST-ONLY env hooks (src/common/envtest_wrap.c: every __wrap_* it defines, and its /tmp/envtest.* trigger
	@# paths) are in the test build that links them (envguard_mon) and nowhere in the shipped program (omng.full)
	@w=$$(sed -n 's/^[a-z].*[ *]\(__wrap_[A-Za-z0-9_]*\)(.*/\1/p' src/common/envtest_wrap.c | sort -u); \
	  [ $$(echo "$$w" | wc -w) -ge 4 ] || { echo "test-monitor-gates: no __wrap_* read from envtest_wrap.c (probe broken)"; exit 2; }; \
	  strings $(BM)/envguard_mon | grep -q '^/tmp/envtest\.' || { echo "test-monitor-gates: envguard_mon lacks the envtest triggers (probe broken)"; exit 2; }; \
	  ! strings $(BM)/monitor.full | grep -q '/tmp/envtest\.' || { echo "test-monitor-gates: the SHIPPED omng carries envtest_wrap.c's triggers"; exit 1; }; \
	  for s in $$w; do \
	    $(READELF) -sW $(BM)/envguard_mon | grep -q " $$s$$" || { echo "test-monitor-gates: envguard_mon lacks $$s (probe broken)"; exit 2; }; \
	    ! $(READELF) -sW $(BM)/monitor.full | grep -q " $$s$$" || { echo "test-monitor-gates: the SHIPPED omng has $$s (envtest_wrap.c)"; exit 1; }; \
	  done; echo "test-monitor-gates: envtest_wrap.c's $$(echo $$w | wc -w) hooks are in envguard_mon, none in the shipped omng"

# our binary in W467's stock2 sandbox (fake driver, fake env FILE, real stock2 uci/fw_setenv), on the player's VIRTUAL clock
# (W817: every scenario's timeline advances by its own events, never by the host's load)
test-monitor-sbx: $(BM)/monitor_sim $(BM)/monitor $(BM)/mon_vsleep | $(SCRATCH)
	MON_SBX_CC=$(CC) MON_SBX_STOCK2=$(STOCK2_ROOT) MON_STATUS_KEEP=$(STATUS_JSON_DIR)/monitor bash $(MON_DIR)/sbx/suite.sh fast \
	        $(abspath $(SCRATCH))/monitor_sbx $(abspath $(BM))

# W817: the sandbox's MUTANTS (sbx/mutate.py): a stall verdict a monitor second early / late, the reboot re-run a second early,
# W808's two tick-scaled program bounds, a stub delay that never happens, a monitor reading the real clock — each must FAIL its
# named assertion, and the unmutated copies built the same way must pass (the control). Part of `make test-mutants`.
test-monitor-sbx-mutants: $(BM)/libng.a | $(SCRATCH)
	MON_SBX_STOCK2=$(STOCK2_ROOT) $(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/monitor_sbx_mut -- python3 $(MON_DIR)/sbx/mutate.py --cc '$(CC)' \
	        --cflags '$(STATICFL)' --ldflags '$(LDSTATIC)' --wrap '$(MON_VCLOCK_WRAP)' --lib $(abspath $(BM)/libng.a) \
	        --work $(abspath $(SCRATCH))/monitor_sbx_mut

monitor-sbs: $(BM)/monitor_sim $(BM)/monitor $(BM)/mon_vsleep | $(SCRATCH)
	MON_SBX_CC=$(CC) MON_SBX_STOCK2=$(STOCK2_ROOT) bash $(MON_DIR)/sbx/suite.sh sbs $(abspath $(SCRATCH))/monitor_sbx $(abspath $(BM))
