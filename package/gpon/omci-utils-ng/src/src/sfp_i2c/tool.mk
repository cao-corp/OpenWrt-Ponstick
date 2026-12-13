# SPDX-License-Identifier: GPL-2.0-only
# src/sfp_i2c/tool.mk — sfp_i2c, the libc-free /usr/sbin/sfp_i2c, stock2's tool reimplemented (W477, 2026-09-25,
# decision D4). Included by ../../Makefile (never edit that file for this tool). Contract: SPEC_SFP_I2C.md §6;
# implementation, deliberate differences, equivalence evidence: port_scoping/omci_utils/IMPL_SFP_I2C.md.
#
#   build/mips/sfp_i2c        THE SHIPPED BINARY (stripped; .full = unstripped for the gates)
#   build/mips/sfp_i2c.sbx    the SANDBOX build: identical code except (a) the device seam is sfp_io_fake.c, which
#                             routes into W472's fakedev.c (linked unchanged) — the device model the stock ELF runs
#                             against in the sandbox — and (b) SFP_I2C_MTD_WRITE=0. Never ship it.
#   make test-sfp_i2c         gates + unit tests (host ASan/UBSan, MIPS/qemu) + the floating-point differential (OUR musl /
#                             libgcc float code, sfp_flt.h, TASKS #617) against stock2's own uClibc/libm/libgcc_s, its
#                             display differences pinned row by row (test/fp_display_ledger.txt) + the stock-vs-ours sandbox differential
#                             + D22's `-P enable` in the same sandbox (test/proc_enable_test.py): the census of the router's bus
#                             -> each bank (SFP-TC-SHARE, W1291) and the monitor's own set-up when the early step loaded nothing
#                             (W1298 §8 B2)
#                             + D31's boot-time restore of all-zero stored thresholds (test/thr_restore_test.py)
#                             + IO4's A0h vendor fields from sfp_eeprom a0_* (test/a0v_test.py, W680)
#                             + #623's A0h byte 12 from the host lane, the EEPROM only (the same test/a0v_test.py, br_* groups)
#   make test-sfp_i2c-a0v-mutate          IO4 (W680): the mutants of sfp_i2c.c / sfp_daemon.c / sfp_img.c in a0v_test.py's
#                             MUTANTS must each fail a named scenario (not in `make test`, like the other -mutate targets)
#   make test-sfp_i2c-thrrestore-mutate   D31's four mutants of sfp_i2c.c must each fail a named scenario (~1.5 min;
#                             not in `make test`, like test-common-envguard-mutate)
#   make test-sfp_i2c-rdmap-mutate        TASKS #546 PHASE 2 (W652): nine mutants of sfp_rd.c (img_test section 11) and seven of
#                             sfp_daemon.c / sfp_dev.c / sfp_io_fake.c (the dm_start / dm_rd_map / dm_vpe1_* sandbox rows) — the
#                             tests of `host_reads` and `vpe1` must catch each (~2 min; not in `make test`)
#   make test-sfp_i2c-wp-mutate           TASKS #624 (SFP-WP): six mutants of sfp_img.c (img_test section 14) and ten of
#                             sfp_i2c.c / sfp_daemon.c / sfp_img.c (named sbx_diff rows) — not in `make test`
#   make test-sfp_i2c-procenable-mutate   SFP-TC-SHARE (W1291; W1244 SFP-A0-SRC; W1298 §8 B2): the mutants of sfp_i2c.c and
#                             sfp_daemon.c in proc_enable_test.py's MUTANTS (the census ignored, an unknown bank served blind, an
#                             OFF bank loaded, `-P enable` after a failed load, the A0h source switch ignored / not validated / its
#                             two refusals by the measurement, the reload's, the chip's A0h read cut to 255 bytes, a blank chip at
#                             0x50 not served / not detected / judged by one byte, the warning beside an invalid one dropped or
#                             always given (RV3), the monitor never
#                             / always setting the EEPROM up, the monitor enabling an empty EEPROM) must each fail a named scenario
#                             (not in `make test`; its wall time: port_scoping/bless_timing/parts/BL7.md)
#   make test-sfp_i2c-thrjson-mutate      TASKS #545 (W646): seven mutants of sfp_thr.c (img_test) and three of sfp_daemon.c
#                             (sandbox scenarios) — the tests of the status `thresholds` object must catch each (~1.5 min)
#
# ⛔ THE SINGLE MTD-WRITE SWITCH. SFP_I2C_MTD_WRITE=1 lets the shipped binary erase/write the U-Boot env on the real
#    /dev/mtdN (what the stock tool's fw_setenv calls did); it is set HERE and only for build/mips/sfp_i2c. With 0 a
#    char-device env is never written (logged). Even with 1, sfp_env.c writes only when the process runs as
#    /usr/sbin/sfp_i2c (an applet of /usr/sbin/omng) and /proc/mtd names that mtdN "uboot_env". Tests never touch a real /dev/mtd*.
SFP_I2C_MTD_WRITE := 1

SFP_DIR     := src/sfp_i2c
# the sfp_i2c applet's files, each named ONCE (W917, #658 F-R): its PURE part, its SYS part and its device I/O (the
# sandbox swaps sfp_io_rt.c for sfp_io_fake.c); the applet = all three, which omng links (src/omng/tool.mk, read after every
# tool.mk); SFP_PURE / SFP_SYS add the modules it shares (sfp_img.c, omng_status.c, omng_env.c: OMNG_SHARED there)
SFP_APPLET_PURE := $(addprefix $(SFP_DIR)/,sfp_thr.c sfp_rd.c sfp_getopt.c sfp_chip.c)
SFP_APPLET_SYS  := $(addprefix $(SFP_DIR)/,sfp_i2c.c sfp_dev.c sfp_env.c sfp_chipw.c)
SFP_IO          := $(SFP_DIR)/sfp_io_rt.c
# TASKS #663 (W938): the applet's files are OMNG_SHARED in omng — omci_ngd, an omng applet again, links the EEPROM monitor
# (sfp_daemon.c), which calls sfp_i2c.c's helpers, and a sealed applet keeps none of its symbols — so they are compiled ONCE for
# both, with the switch both had (SFP_I2C_MTD_WRITE=1) and sfp_i2c.c's main renamed sfp_i2c_verbs_main; the applet itself is the
# entry that calls it (sfp_main.c). The test builds below compile the same files with their own main (sfp_i2c.sbx).
SFP_OMNG_SHARED := $(SFP_APPLET_SYS) $(SFP_APPLET_PURE) $(SFP_IO)
$(foreach f,$(SFP_OMNG_SHARED),$(eval OMNG_SH_FL_$(basename $(notdir $(f))) := -DSFP_I2C_MTD_WRITE=1))
OMNG_SH_FL_sfp_i2c := -DSFP_I2C_MTD_WRITE=1 -Dmain=sfp_i2c_verbs_main -include src/omng/applet.h
OMNG_SRC_sfp_i2c := $(SFP_DIR)/sfp_main.c
# TASKS #657 C6 (W933): the EEPROM monitor (sfp_daemon.c, `sfp_i2c -a` until then) is a MODULE of omci_ngd (src/omci_ngd/ngd_mod.h):
# in the omci_ngd applet's list (src/omci_ngd/tool.mk OMNG_SRC_omci_ngd; the helpers it calls are SFP_OMNG_SHARED above) and in
# the sandbox build below, where `-a` runs it on the same module host (-DSFP_DAEMON_SBX); the sfp_i2c applet's -a says where it runs
SFP_DAEMON      := $(SFP_DIR)/sfp_daemon.c
SFP_PURE    := $(SFP_DIR)/sfp_img.c $(SFP_APPLET_PURE)
SFP_SYS     := $(SFP_APPLET_SYS) $(SFP_DAEMON) src/common/omng_gpio.c src/common/omng_status.c src/common/omng_env.c
# W1244 (SFP-A0-SRC): sfp_eeprom.default.a0_source is checked by THE validator (gk_check and the grammars it calls); since W1291 its
# guard is the census of the router's bus (sfp_rd.c), no longer stick_id's board verdict
SFP_SYS     += src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/omng_prof_rows.c src/common/omng_intent.c src/config_onu/co_pure.c
SFP_FAKEDEV := $(TOP)/port_scoping/omci_utils/sandbox_w472/fakedev.c
SFP_STOCK2  ?= $(BIG)/unpacked/stock2/rootfs
SFP_OBIN    := $(BM)/sfp_oracle
SFP_SBXW    := $(abspath $(SCRATCH))/sfp_i2c_sandbox

TOOL_BINS  += $(BM)/sfp_i2c $(BM)/sfp_i2c.sbx
TOOL_TESTS += test-sfp_i2c


# fakedev.c is W472's LD_PRELOAD-style shim, compiled as-is (freestanding, its own raw syscalls, no -Werror)
$(BM)/obj/sfp_fakedev.o: $(SFP_FAKEDEV) | $(BM)/obj
	$(CC) -O2 -ffreestanding -fno-builtin -fno-stack-protector -mno-abicalls -fno-pic -G0 $(ARCHFLAGS) -w \
	      -c $< -o $@.tmp
	@# fakedev's entry points carry libc names (it is an LD_PRELOAD shim for the stock ELF): renamed fdv_* so that in our musl
	@# .sbx they never shadow the C library's for the rest of the program (sfp_io_fake.c calls them by these names)
	$(CROSS)objcopy $(foreach f,open close ioctl kill select,--redefine-sym $(f)=fdv_$(f)) $@.tmp $@ && rm -f $@.tmp
# THE COMMANDS, ONE DEFINITION EACH (TASKS #834 part BL7): the rule below runs them and $(BM)/sfp_i2c.sbx.plan writes them for the
# mutation rows (tools/mutlib.py Plan: a mutant = this build with one file changed — proc_enable_test.py --mutate)
SFP_SBX_IN = $(SFP_PURE) $(SFP_SYS) src/omci_ngd/ngd_mod.c src/omci_ngd/test/ngd_mod_host.c $(SFP_DIR)/sfp_io_fake.c \
             $(BM)/obj/sfp_fakedev.o $(BM)/libng.a
SFP_SBX_CC = $(CC) $(STATICFL) -I$(SFP_DIR) -Isrc/common -Isrc/omci_ngd -Isrc/config_onu -Isrc/stick_id -Isrc/uboot_inspect \
             -DSFP_I2C_MTD_WRITE=0 -DSFP_DAEMON_SBX $(LDSTATIC) -o $(1) $(SFP_SBX_IN) -lm -lpthread
$(BM)/sfp_i2c.sbx: $(SFP_SBX_IN)
	$(call SFP_SBX_CC,$@.full)
	$(call OMNG_STRIP,$@,$@.full)
# THE BUILD PLAN (TASKS #834 part BL7; the format and how it is written: src/omng/tool.mk's omng.plan): the sandbox build's one
# compile-and-link step and its strip, for proc_enable_test.py --mutate — a mutant of sfp_i2c.c / sfp_daemon.c re-runs them in a
# shadow of the tree (no tree copy, no make in the row)
TOOL_BINS += $(BM)/sfp_i2c.sbx.plan
$(BM)/sfp_i2c.sbx.plan: $(BM)/sfp_i2c.sbx
	rm -f $@.tmp
	$(call OMNG_PLAN_REC,# $@ — the sandbox build's plan: written by make (src/sfp_i2c/tool.mk) and read by tools/mutlib.py Plan)
	$(call OMNG_PLAN_REC,P$(OMNG_T)$(BM)/sfp_i2c.sbx)
	$(call OMNG_PLAN_REC,E$(OMNG_T)STAGING_DIR$(OMNG_T)$(STAGING_DIR))
	@test -s $(call BM_DEPFILE,$(BM)/sfp_i2c.sbx.full) || \
	  { echo "$@: no dependency file $(call BM_DEPFILE,$(BM)/sfp_i2c.sbx.full) (its compile did not run through tools/depcc.sh)" >&2; exit 1; }
	$(call OMNG_PLAN_REC,H$(OMNG_T)$(call BM_DEPS_READ,$(BM)/sfp_i2c.sbx.full,$(SFP_SBX_IN)))
	$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/sfp_i2c.sbx.full$(OMNG_T)$(SFP_SBX_IN) @H$(OMNG_T)$(call SFP_SBX_CC,$(BM)/sfp_i2c.sbx.full))
	$(call OMNG_PLAN_REC,S$(OMNG_T)$(BM)/sfp_i2c.sbx$(OMNG_T)$(BM)/sfp_i2c.sbx.full$(OMNG_T)$(call OMNG_STRIP,$(BM)/sfp_i2c.sbx,$(BM)/sfp_i2c.sbx.full))
	mv -f $@.tmp $@

# ---- unit tests (PURE code) ----
# (TASKS #617: test/sf_host_test.c — sfp_sf.c's soft-float against the x86 SSE unit — left with sfp_sf.c; the operations it
#  covered are now libgcc's, compared with stock2's libgcc_s by test-sfp_i2c-fp. The host fp_cli left too: a glibc/x86 build
#  of the float code tests the host's libraries, not the musl/libgcc ones omng ships — fp_cli is MIPS only.)
$(BH)/sfp_img_test: $(SFP_DIR)/test/img_test.c $(SFP_DIR)/sfp_img.c $(SFP_DIR)/sfp_thr.c $(SFP_DIR)/sfp_rd.c $(SFP_DIR)/sfp_chip.c lib/crc32/crc32.c | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -I$(SFP_DIR) -o $@ $(SFP_DIR)/test/img_test.c $(SFP_DIR)/sfp_img.c $(SFP_DIR)/sfp_thr.c $(SFP_DIR)/sfp_rd.c $(SFP_DIR)/sfp_chip.c \
	      lib/crc32/crc32.c -lm
$(BM)/sfp_img_test: $(SFP_DIR)/test/img_test.c $(SFP_DIR)/sfp_img.c $(SFP_DIR)/sfp_thr.c $(SFP_DIR)/sfp_rd.c $(SFP_DIR)/sfp_chip.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(SFP_DIR) $(LDSTATIC) -o $@ $(SFP_DIR)/test/img_test.c \
	      $(SFP_DIR)/sfp_img.c $(SFP_DIR)/sfp_thr.c $(SFP_DIR)/sfp_rd.c $(SFP_DIR)/sfp_chip.c $(BM)/libng.a -lm
# fp_cli: OUR side of the float differential — the same compiler, flags, musl and libgcc as omng; links sfp_i2c's own
# formatters (sfp_thr.c sfp_fmt_dbm) and the integer ones -t prints through (sfp_img.c)
$(BM)/fp_cli: $(SFP_DIR)/test/fp_cli.c $(SFP_DIR)/sfp_img.c $(SFP_DIR)/sfp_thr.c $(BM)/libng.a
	$(CC) $(STATICFL) -I$(SFP_DIR) $(LDSTATIC) -o $@ $(SFP_DIR)/test/fp_cli.c \
	      $(SFP_DIR)/sfp_img.c $(SFP_DIR)/sfp_thr.c $(BM)/libng.a -lm

# ---- the ORACLE: a dynamic MIPS program NEEDing stock2's libc.so.0/libm.so.0/libgcc_s.so.1 (stub sonames at link
#      time; stock2's real libraries at run time via qemu -L). -msoft-float: every float op is a libgcc_s call.
SFP_OFL := -w -O1 -fPIC -mabicalls -mno-plt -msoft-float -fno-builtin -nostdlib -Wl,--hash-style=sysv
$(SFP_OBIN)/libc.so.0 $(SFP_OBIN)/libm.so.0 $(SFP_OBIN)/libgcc_s.so.1: $(SFP_DIR)/test/oracle_stubs.c
	mkdir -p $(SFP_OBIN)
	$(CC) $(SFP_OFL) -shared -Wl,-soname,$(notdir $@) -o $@ $<
$(SFP_OBIN)/uclibc_oracle: $(SFP_DIR)/test/uclibc_oracle.c $(SFP_DIR)/test/oracle_start.S \
		$(SFP_OBIN)/libc.so.0 $(SFP_OBIN)/libm.so.0 $(SFP_OBIN)/libgcc_s.so.1
	$(CC) $(SFP_OFL) -nostartfiles -I$(SFP_DIR)/test -Wl,--dynamic-linker=/lib/ld-uClibc.so.0 -o $@ \
	      $(SFP_DIR)/test/oracle_start.S $(SFP_DIR)/test/uclibc_oracle.c \
	      $(SFP_OBIN)/libc.so.0 $(SFP_OBIN)/libm.so.0 $(SFP_OBIN)/libgcc_s.so.1

.PHONY: test-sfp_i2c check-sfp_i2c test-sfp_i2c-unit test-sfp_i2c-fp test-sfp_i2c-sandbox test-sfp_i2c-mtdguard \
        test-sfp_i2c-procenable test-sfp_i2c-thrrestore test-sfp_i2c-thrrestore-mutate test-sfp_i2c-thrjson-mutate \
        test-sfp_i2c-rdmap-mutate test-sfp_i2c-a0v test-sfp_i2c-a0v-mutate test-sfp_i2c-procenable-mutate
test-sfp_i2c: check-sfp_i2c test-sfp_i2c-unit test-sfp_i2c-mtdguard test-sfp_i2c-fp test-sfp_i2c-sandbox \
              test-sfp_i2c-procenable test-sfp_i2c-thrrestore test-sfp_i2c-a0v test-sfp_i2c-spawn

# TASKS #673: the EEPROM monitor's children (sfp_io_rt.c: config_onu's hand-over, the reboot) are SPAWNED (lib/proc proc_spawn:
# posix_spawn, the child started clean), detached without a wait and reaped by pid — a HOST test of the production seam on a fake
# program, from a thread that blocks every signal (the module's): never blocked, own session, no inherited mask / ignored
# signal, no zombie left, the waited form's SIGTERM effective. The mutants (sio_spawn_mutate.py) prove the seam's checks bite;
# proc_spawn's own clean start is test-proc-host's (and its mutants').
SIO_SPAWN_SRC := $(SFP_DIR)/test/sio_spawn_test.c $(SFP_DIR)/sfp_io_rt.c lib/proc/proc.c lib/mono/mono.c lib/str/str.c tests/host_sys_shim.c
$(BH)/sio_spawn_test: $(SIO_SPAWN_SRC) | $(BH)
	$(HOSTCC) $(HOST_TEST_FL) -Isrc/common -I$(SFP_DIR) -Isrc/omci_ngd -DHOST_TEST '-DSIO_PROGRAM_PATH="./fake_omng"' -o $@ $(SIO_SPAWN_SRC) -lpthread
.PHONY: test-sfp_i2c-spawn test-sfp_i2c-spawn-mutate
test-sfp_i2c-spawn: $(BH)/sio_spawn_test | $(SCRATCH)
	d=$$(mktemp -d $(abspath $(SCRATCH))/sio_spawn.XXXXXX) && $(BH)/sio_spawn_test $$d; rc=$$?; rm -rf "$${d:?}"; exit $$rc
test-sfp_i2c-spawn-mutate: | $(SCRATCH)
	d=$(abspath $(SCRATCH))/sio_spawn_mut.$$$$; python3 $(SFP_DIR)/test/sio_spawn_mutate.py --top $(CURDIR) --work $$d; \
	rc=$$?; [ $$rc -ne 0 ] || rm -rf "$${d:?}"; exit $$rc

check-sfp_i2c: $(BM)/sfp_i2c $(BM)/sfp_i2c.sbx $(BM)/omng.full
	python3 tools/check_static.py --readelf $(READELF) $(BM)/sfp_i2c $(BM)/sfp_i2c.sbx
	python3 $(SFP_DIR)/test/gen_defaults.py $(SFP_STOCK2)/opt/lantiq/bin/sfp_i2c --check $(SFP_DIR)/sfp_defaults.h
	@# the switch and the seam are where this file says: shipped = MTD 1 + real syscalls, sandbox = MTD 0 + fakedev. The shipped
	@# sfp_i2c is an applet of the multi-call omng ($(BM)/sfp_i2c links to it): its unstripped image is omng.full. W1200: these
	@# read $(BM)/sfp_i2c.full, which no rule makes since the omng merge — `! strings <missing>` passed without reading anything;
	@# a missing image is now a failure
	@test -s $(BM)/sfp_i2c.sbx.full && test -s $(BM)/omng.full || \
	        { echo "check-sfp_i2c: $(BM)/sfp_i2c.sbx.full or $(BM)/omng.full missing: nothing to check"; exit 1; }
	@strings $(BM)/sfp_i2c.sbx.full | grep -q 'this build has MTD writes disabled' || \
	        { echo "check-sfp_i2c: the sandbox build is not SFP_I2C_MTD_WRITE=0"; exit 1; }
	@! strings $(BM)/omng.full | grep -q 'this build has MTD writes disabled' || \
	        { echo "check-sfp_i2c: the shipped build is not SFP_I2C_MTD_WRITE=1"; exit 1; }
	@! strings $(BM)/omng.full | grep -q '/cfg/w472' || \
	        { echo "check-sfp_i2c: the shipped build contains the sandbox device model"; exit 1; }
	@strings $(BM)/sfp_i2c.sbx.full | grep -q '/cfg/w472/ioctl.log' || \
	        { echo "check-sfp_i2c: the sandbox build lacks fakedev"; exit 1; }

# W487 F2: the shipped MTD guard (SFP_I2C_MTD_WRITE=1, exactly as shipped) run from 6 paths in a user-ns chroot
$(BM)/sfp_mtd_guard_test: $(SFP_DIR)/test/mtd_guard_test.c $(SFP_DIR)/sfp_env.c $(SFP_DIR)/sfp_img.c src/common/omng_env.c \
		$(BM)/libng.a
	$(CC) $(STATICFL) -I$(SFP_DIR) -DSFP_I2C_MTD_WRITE=1 $(LDSTATIC) -o $@ \
	      $(SFP_DIR)/test/mtd_guard_test.c $(SFP_DIR)/sfp_img.c src/common/omng_env.c $(BM)/libng.a
test-sfp_i2c-mtdguard: $(BM)/sfp_mtd_guard_test
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_mtdguard -- bash $(SFP_DIR)/test/mtd_guard_test.sh $(abspath $(BM))/sfp_mtd_guard_test $(abspath $(SCRATCH))/sfp_i2c_mtdguard

# W523: sfp_env.c's env_update on ONE batch from argv, FILE-backed env only (MTD switch 0) — run by
# src/common/envguard_test.py (make test-common-envguard): the credential guard, omng_envguard.h
$(BM)/envguard_sfp: $(SFP_DIR)/test/envguard_sfp.c $(SFP_DIR)/sfp_env.c $(SFP_DIR)/sfp_img.c src/common/omng_env.c \
		$(BM)/libng.a
	$(CC) $(STATICFL) -I$(SFP_DIR) -Isrc/common -DSFP_I2C_MTD_WRITE=0 $(LDSTATIC) -o $@ \
	      $(SFP_DIR)/test/envguard_sfp.c $(SFP_DIR)/sfp_img.c src/common/omng_env.c $(BM)/libng.a

test-sfp_i2c-unit: $(BH)/sfp_img_test $(BM)/sfp_img_test
	$(BH)/sfp_img_test
	$(QEMU) $(BM)/sfp_img_test

test-sfp_i2c-fp: $(SFP_OBIN)/uclibc_oracle $(BM)/fp_cli
	python3 $(SFP_DIR)/test/fp_diff.py --oracle $(SFP_OBIN)/uclibc_oracle --ours $(abspath $(BM))/fp_cli \
	        --stock2 $(SFP_STOCK2) --qemu $(QEMU) --ledger $(SFP_DIR)/test/fp_display_ledger.txt

# sbx_diff: ~160 stock-vs-ours scenarios, a pair of sandboxes each, run in parallel through tools/test_slots.py's
# machine-wide pool (#512: ~25 min serial -> ~2 min at 6 slots); the three sandbox tools below lock and use separate
# subtrees of $(SFP_SBXW) (diff / pe / tr), so make -j runs them side by side
test-sfp_i2c-sandbox: $(BM)/sfp_i2c.sbx
	python3 $(SFP_DIR)/test/sbx_diff.py --selftest
	python3 $(SFP_DIR)/test/sbx_diff.py --ours $(abspath $(BM))/sfp_i2c.sbx --work $(SFP_SBXW) \
	        --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472 --keep-status $(STATUS_JSON_DIR)/sfp_i2c

# D22 (TASKS #470, W534): `-P enable` switches processing on (processing_enable) only on loaded content, in W472's
# sandbox; no stock counterpart (stock's -P only parses), so each scenario states its own property
test-sfp_i2c-procenable: $(BM)/sfp_i2c.sbx
	python3 $(SFP_DIR)/test/proc_enable_test.py --bin $(abspath $(BM))/sfp_i2c.sbx \
	        --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# SFP-A0-CHIP (TASKS #640, W842): the mutants of proc_enable_test.py's MUTANTS, each against its named scenarios; since TASKS
# #834 part BL7 on tools/mutlib.py: each mutant built from $(BM)/sfp_i2c.sbx.plan (no make in the row), each scenario of the
# control and each mutant's named scenarios in sandboxes of their own, side by side through the machine's test pool
test-sfp_i2c-procenable-mutate: $(BM)/sfp_i2c.sbx $(BM)/sfp_i2c.sbx.plan
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_pe_mut -- python3 $(SFP_DIR)/test/proc_enable_test.py --bin $(abspath $(BM))/sfp_i2c.sbx \
	        --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472 \
	        --mutate --make-dir $(CURDIR) --mut-dir $(abspath $(SCRATCH))/sfp_i2c_pe_mut

# D31 (user, 2026-10-01): `-d yes` puts the MA5671A factory thresholds over all-zero STORED ones — once (one env write),
# only on a loaded MA5671A, A2[0..39] only; one attempt per boot when the env write fails. No stock counterpart (stock
# never restores), so each scenario states its own property; --mutate rebuilds four mutants of sfp_i2c.c (the restore
# call, the zero test, the identity test, the per-boot bound) with the sbx's own compile command, each must be caught
test-sfp_i2c-thrrestore: $(BM)/sfp_i2c.sbx
	python3 $(SFP_DIR)/test/thr_restore_test.py --bin $(abspath $(BM))/sfp_i2c.sbx \
	        --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472
test-sfp_i2c-thrrestore-mutate: $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_thr_mut -- python3 $(SFP_DIR)/test/thr_restore_test.py --bin $(abspath $(BM))/sfp_i2c.sbx \
	        --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472 \
	        --mutate --make-dir $(CURDIR) --mut-dir $(abspath $(SCRATCH))/sfp_i2c_thr_mut

# TASKS #545 (W646): the status `thresholds` object — known answers in img_test (section 10, part of test-sfp_i2c-unit), the
# driver-byte check in sbx_diff (dm_start, dm_status_loid, dm_thr_hostwrite) and thr_restore_test (status). This target proves
# those tests BITE: seven mutants of sfp_thr.c (img_test must fail) and three of sfp_daemon.c (the named sandbox scenarios must
# fail), each after the unmutated control passed (~1.5 min; not in `make test`, like the other -mutate targets)
test-sfp_i2c-thrjson-mutate: $(BH)/sfp_img_test $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_thrjson_mut -- python3 $(SFP_DIR)/test/thr_json_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_thrjson_mut --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# TASKS #546 PHASE 2 (W652): the read-presence drain (`host_reads`, the oracle ioctl rd_get once per DDM pass) and the VPE1 counter
# view (`vpe1`, /proc/driver/sfp_i2c/stats) — known answers in img_test section 11 (part of test-sfp_i2c-unit) and the sbx_diff rows
# dm_start (idle: every bucket 0, vpe1 null), dm_rd_map (host reads -> buckets against a model of the drained replies), dm_vpe1_present
# / dm_vpe1_notpresent; every daemon row checks the drain's shape and cadence (rd_drain_check). This target proves those tests BITE:
# nine mutants of sfp_rd.c (img_test must fail) and seven of sfp_daemon.c / sfp_dev.c / sfp_io_fake.c (the named rows must fail)
test-sfp_i2c-rdmap-mutate: $(BH)/sfp_img_test $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_rdmap_mut -- python3 $(SFP_DIR)/test/rd_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_rdmap_mut --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# TASKS #624 (SFP-WP): EEPROM write protection — img_test section 14 (the SDK set, the -p split, the option, the status runs, the
# engine counter line; part of test-sfp_i2c-unit) and the sbx_diff rows p_* / d_wp_* / dm_wp_* (every daemon row also checks the
# write-protect read-back's shape). This target proves those tests BITE: six mutants of sfp_img.c (img_test must fail) and ten of
# sfp_i2c.c / sfp_daemon.c / sfp_img.c (the named rows must fail) — protection not applied, a writable byte protected, the A2h 110
# mask wrong among them (not in `make test`, like the other -mutate targets; the engine's mutants are gate 2jn's sim_test)
.PHONY: test-sfp_i2c-wp-mutate
test-sfp_i2c-wp-mutate: $(BH)/sfp_img_test $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_wp_mut -- python3 $(SFP_DIR)/test/wp_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_wp_mut --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# TASKS #586 (W751): the auth mode A2[232] an EMPTY LOID / LOID password write leaves (sfp_img.h sfp_loid_write_mode) — known
# answers in img_test (part of test-sfp_i2c-unit), the sbx_diff rows w523_loid_set_clear + s586_* (stock2 ends in 1, ours in the
# decided mode, device and stored image) and config_onu's cred_test loid586_* (the LuCI Save & Apply path). This target proves
# the sbx_diff rows BITE: eight mutants of sfp_img.c / sfp_i2c.c, each must turn its named rows UNEXPECTED (~2 min; not in
# `make test`, like the other -mutate targets)
.PHONY: test-sfp_i2c-loid586-mutate
test-sfp_i2c-loid586-mutate: $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_loid586_mut -- python3 $(SFP_DIR)/test/loid586_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_loid586_mut --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# W922 (TASKS #657 D2 step 3): a host write of the A2 identity fields, once D7 has STORED it, is handed to config_onu
# (`config_onu host_identity <fields>`, sfp_io.h sio_handover; the sandbox build records the request) — sbx_diff checks the
# hand-over on every daemon row against its own model (handover_check) and pins the identity rows (chk_handover). This target
# proves those checks BITE: four mutants of sfp_daemon.c / sfp_i2c.c / sfp_img.c, each must turn its named rows UNEXPECTED
.PHONY: test-sfp_i2c-handover-mutate
test-sfp_i2c-handover-mutate: $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_handover_mut -- python3 $(SFP_DIR)/test/handover_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_handover_mut --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# W1038 (R4 #1): the stop's flush is bounded for the synchronous shutdown stop (omci_ngd.init K05) and a save it could not store
# is said — sbx_diff's dm_stop_locked / dm_stop_flush must BITE: three mutants of sfp_daemon.c (~1 min; not in `make test`)
.PHONY: test-sfp_i2c-stopflush-mutate
test-sfp_i2c-stopflush-mutate: $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_stopflush_mut -- python3 $(SFP_DIR)/test/stopflush_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_stopflush_mut --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# TASKS #681 (W1047 F1): the status identity (auth_mode among it) follows the EEPROM when the sfp_i2c CLI writes it from another
# process (no driver event): sbx_diff's dm_auth_cli_clear / dm_auth_cli_set must BITE — two mutants of sfp_daemon.c (the old
# refresh rule; a re-read that does not rebuild the document), ~1 min
.PHONY: test-sfp_i2c-authmode-mutate
test-sfp_i2c-authmode-mutate: $(BM)/sfp_i2c.sbx
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_authmode_mut -- python3 $(SFP_DIR)/test/authmode_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_authmode_mut --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472

# W862 (r659 nosy F14): the stored A2 image changes only in bytes someone owns — the run-time bytes (DDM, flags, the daemon-start
# bytes) never cause a write (S1) and a due save keeps the STORED ones (sfp_img_keep_stored_volatile), so a LOID set + clear leaves
# sfp_a2_info byte-identical. The rows are config_onu's cred_test w862_* (part of test-config_onu-cred); this target proves they
# BITE: five mutants of sfp_img.c / sfp_i2c.c / sfp_env.c, each must FAIL its named rows (~1 min; not in `make test`)
.PHONY: test-sfp_i2c-a2keep-mutate
test-sfp_i2c-a2keep-mutate: $(BM)/config_onu $(BM)/config_onu.sbx $(BM)/sfp_i2c.sbx $(BM)/co_omcidstub $(BM)/co_argrec
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_a2keep_mut -- python3 $(SFP_DIR)/test/a2keep_mutate.py --make-dir $(CURDIR) \
	        --mut-dir $(abspath $(SCRATCH))/sfp_i2c_a2keep_mut

# IO4 (W680, harvest decision APPLY; port_scoping/omci_utils/IMPL_EEPROM_VENDOR_FIELDS.md): the SFF-8472 A0h vendor fields from
# /etc/config/sfp_eeprom a0_* — `-d yes` puts them over the loaded A0 (EEPROM + stored image, one env write, only on a change,
# CC_BASE/CC_EXT recomputed), the daemon on SIGHUP (D7's save), empty = untouched, refusals named without the value, -g's A0
# serial fallback never takes a user-set serial. No stock counterpart: each scenario states its own property (<work>/av)
# + TASKS #623 (SFP-BR-LANE): A0h byte 12 follows the host lane in the EEPROM only — the br_* groups (every env sgmii_mode x every
# sfp_eeprom.default.a0_br_nominal value: byte 12, CC_BASE, the env byte-identical; the saves keep the stored byte 12; SIGHUP; status)
# + TASKS #893 b: the fields written into the board's OWN chip (sfp_chipw.c) on sfp_io_fake.c's file-backed chip — the cw_* groups
# (the target, the journal and its roll-forward after a power cut at every page, each driver refusal / failure, --chip-test; the
# C stripper build/host/omng_strip is run on the status document)
# both targets run the same scenarios, so both build and name the same inputs: the sandbox binary AND the C stripper cw_all_six
# runs on the status document (the mutate target's control lacked it: cw_all_six failed there and the whole table was BROKEN)
test-sfp_i2c-a0v: $(BM)/sfp_i2c.sbx $(BH)/omng_strip
	python3 $(SFP_DIR)/test/a0v_test.py --bin $(abspath $(BM))/sfp_i2c.sbx --strip $(abspath $(BH))/omng_strip \
	        --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472
test-sfp_i2c-a0v-mutate: $(BM)/sfp_i2c.sbx $(BH)/omng_strip
	$(SCRATCH_LOCK) --ex $(abspath $(SCRATCH))/sfp_i2c_a0v_mut -- python3 $(SFP_DIR)/test/a0v_test.py --bin $(abspath $(BM))/sfp_i2c.sbx \
	        --strip $(abspath $(BH))/omng_strip --work $(SFP_SBXW) --sandbox $(TOP)/port_scoping/omci_utils/sandbox_w472 \
	        --mutate --make-dir $(CURDIR) --mut-dir $(abspath $(SCRATCH))/sfp_i2c_a0v_mut
