# omcid_exec_diff — the omcid fidelity harness (TASKS #375): stock2's omcid vs the recording (phase 1), OUR omcid vs stock2's (phase 2), the WHOLE recorded session (phase 3)

**Phase 1** runs **stock2's shipped omcid** (`unpacked/stock2/rootfs/opt/lantiq/bin/omcid`, md5 `5a40144b…`) on the host
under qemu-user with a **fake GPON driver**, feeds it **real OLT OMCI frames** rebuilt from a tester's recording, records
**every upstream reply and every driver ioctl**, and compares each reply with the reply the real unit sent on the real OLT.
**Phase 2** (`--ours`) runs **OUR omcid** (`src/omcid/`, an instrumented second build of `build/mips/omcid`) through the
**same driver model** and the **same feed**, and diffs the two daemons: the startup ioctl stream, every reply, every
frame's ioctls. It is the daemon analogue of `tools/vendor_exec_diff/` (#589).
**Phase 3** (2026-10-14, the default feed): the feed is the WHOLE recorded session — Create / Set / Delete / Test /
Synchronize time / Get next / Get current data as well as Get / MIB reset / upload / alarms — built by an ENCODER
(`omci_encode.py`) from the recording's text plus the tester's own MIB snapshot, every frame carrying the source of each
of its bytes, and proved against the recording's own decoder. `--readback` appends Gets that read every snapshot-sourced
value back out of the daemon. Phase 1's comparison now classifies each difference (lib_hook / encoder fill / cascade /
environment) before any daemon is blamed.

Every claim here is tagged **DATA** (a record, an strace line, a file:offset) or **INFERENCE**.

## Invocation

```
# phase 1 + 3 - stock2's omcid vs the recording, the whole session (Creates and Sets included)
python3 omci-utils-ng/tools/omcid_exec_diff/omcid_exec_diff.py \
    --stock2 unpacked/stock2/rootfs \
    --cc openwrt-build/openwrt/staging_dir/toolchain-mips_24kc_gcc-15.3.0_musl/bin/mips-openwrt-linux-gcc \
    --recording port_scoping/tester_logs/2026-10-02_r604_wacke_pptp/run-omci_trace.scrubbed.txt --lct \
    [--mib data_1v_8q.ini] [--readback] [--controls [--mutant lanport|committed|capability|portmap]] [--json OUT.json]
    [--work DIR --keep] [--debug-level 0] [--strace] [--feed all|prefix] [--start auto|first|reset]
    [--snapshot RUN-MIB.txt | --no-snapshot] [--max-frames N] [--frame-quiet 0.3]
    [--mib-file PATCHED.ini] [--cli SEQ:CMD ...]
python3 …/omcid_exec_diff.py --stock2 … --cc … --hand          # 8 hand-built G.988 frames, no recording
# frames written by hand (`TCI ACTION CLASS INSTANCE [HEX]` per line; an ACTION ending in `-` = AR clear, no reply expected;
# `pause SECONDS` = the OLT waits that long after the frame above, W879)
# — a class no recording reaches (ME 53, ZTE 65282), or an OLT's software download + ME 158 (hand_swdl.txt, TASKS #622):
python3 …/omcid_exec_diff.py --stock2 … --cc … --hand-file omci-utils-ng/tools/omcid_exec_diff/hand_zte_pots.txt \
    --mib alu_voice_1g_8q.ini --lct --omcc 162 [--ior c4140508.0=00000000000000400000000080000000 \
    --ior c4140508.1=0000000100000040] [--in-cap 1044] --ours omci-utils-ng/build/mips/omcid_xdiff --then-reset
#   --omcc N        the -o both daemons get (default 160, omcid.sh's; 162 = OMCC 0xA2)
#   --env NAME=VALUE  an extra U-Boot env variable both daemons read (stock2 through fw_printenv, ours in process from the
#                   env image; repeatable; SYNTHETIC values only).
#                   ONU-G attrs 10-12 + CTC ME 65530 (OMCID-FIX(onu-g logical at any omcc), 2026-10-17):
#                   --hand-file …/hand_onug_logical.txt --omcc 160|161|162 --env omci_loid=TESTLOID0001 --env omci_lpwd=TESTPW01
# the later-G.988 attributes from MaxLinear omcid 8.19.3 (TASKS #629: ME 341 attr 7, ME 268 attr 10, ME 310 attr 7, ME 336):
#                   --hand-file …/hand_later_g988.txt [--omcc 160|162]   (ledger entries later-*: 0 differences at 160;
#                   at 162 the 310 attr-7 Get differs, ours 0 + size 0 vs stock2 1). OMCC 0xA4 (164): stock2 never reads a
#                   frame there (OMCID-FIX(omcc a3 and later): 84 start-up calls, no FIFO read — rc 2), so ours at 164 is run
#                   through the reload step: --reload gpon.onu.omcc_version=164 --reload-only (ours at 160 vs ours at 164)
# ME 135 (IP host PM) Create / Get current data / Get / Delete, its counters from the /proc/net/snmp + /proc/net/netstat fixtures
# the harness always puts in the chroot (src/omcid/test/fixtures/proc_net/; W986, `make test-omcid-iphost`):
#                   --hand-file …/hand_iphost_pm.txt   (0 / 7 differ with the ledger entry iphost-pm-baseline-at-create; a
#                   build without the counter source wired answers 9 and differs on 4 of 7)
# a Set whose me_update REFUSES the row, on every Set-able table ME (49, 50, 84, 171, 281, 309, 310), on an absent instance
# and on 0xffff (TASKS #630 — stock2's Set core answers any update error 3 + the whole mask, @0x42a032-0x42a03e):
#                   --hand-file …/hand_table_set.txt --lct   (2026-10-17, after #630: 0 / 52 replies and 0 frames' ioctls
#                   differ, no ledger entry; before it 49's refused rows answered 1 + exec 0 — 4 frames — and fb 0x01 on an
#                   absent index 0 where stock2 answers 3)
# every pool our omcid held in a fixed array driven ONE PAST its old bound (W874, TASKS #648 (4); GENERATED by gen_hand_w874.py:
# ME 281's address rows, a 300-address SACL applied as static groups, ME 310's packages, 12 ME 309s, ME 171 rows that match no
# rule + sudo's B rows (the custom Ethertype's CUSTOM_SET), 850 ME 272s — the MIB past 512 nodes, the upload past 1,024 entries):
#                   --hand-file …/hand_w874_bounds.txt --mib data_1g_8q_us1280_ds512.ini --lct --omcc 162 --then-reset
#                   (a4_specs/W874_omcid_bounds.md §6: 0 replies / 0 frames differ; master 579addeb as --ours, the control: 518 / 41)
# table copies of misc (49 / 50 / 158 / 305) and non-misc (171 / 281) classes held at once in stock2's ONE 5-slot copy store,
# the sixth evicting the FIRST valid slot, then `pause 65` past every copy's 60-s timeout (W878, TASKS #652; GENERATED by
# gen_hand_w878.py; a hand-file line `pause S` waits S s of REAL time — both daemons run on the host's clock — so the run takes
# ~2 min longer):
#                   --hand-file …/hand_w878_tblcopy.txt --mib data_1g_8q_us1280_ds512.ini --lct --omcc 162 --then-reset
#                   (a4_specs/W878_misc_table_copies.md §5)
# an OLT reading ME 310's service package table right after its Create (sudo's CIG OLT, W935):
#                   --hand-file …/hand_w935_msc.txt --lct --omcc 160|162   (2026-11-15, W1289: rc 0 at both; at 160 Get 6 ->
#                   stock2 1, ours 0 + size 0 (me310-a6-get, OMCID-FIX(me310 a6 at any omcc)) and Get 7 -> stock2 1, ours 9
#                   (get-undefined-attr); at 162 Get 6 0 + size 0 on both, Get 7 later-310-preview-get; the Get-Nexts msc-get-next)
# a Get of an attribute the class does not define (TASKS #686, W1289; OMCID-FIX(get undefined attr), ledger get-undefined-attr —
# any class, stock2 1 / masks 0 against ours 9 with the optional-attribute mask or a bare 9):
#                   --hand-file …/hand_w1289_undef.txt   (2026-11-15: 14 passed, 0 failed, 3 ledgered replies)
#   --ior REQ[.IDX]=HEX   an extra typed-read fixture for both daemons (per _IOWR index when .IDX is given), repeatable
#   --in-cap N      record and compare up to N in-bytes of every typed request (default 512; 1044 = a whole ext-VLAN SET)
# a raw recording (`omci_trace --raw`) is given the same way: its frames are fed verbatim
# a provisioned MIB as the target: the session rebuilt from its history (+ optionally a later recording), both MIBs compared
python3 …/omcid_exec_diff.py --stock2 … --cc … --from-mib MIB.json [--recording LATER.txt] --lct --mib T --readback --mibcompare

# phase 2 - the instrumented build of OUR omcid, then the same run with --ours
make -C omci-utils-ng omcid-xdiff-bin                                                  # -> build/mips/omcid_xdiff
python3 …/omcid_exec_diff.py --stock2 … --cc … --recording … --lct --ours omci-utils-ng/build/mips/omcid_xdiff \
    [--controls] [--max-silent 3] [--selftest-rc2 no-loop|no-pop|bad-encoder] [--abi-dir port_scoping/oracle_751]
    [--ours-argv stock2|none] [--ours-mutant testmode|drop:0x<req>] [--then-reset] [--action-timeout 30000]
    [--term-timeout 30] [--uci OPTION=VALUE ...]     # gpon.onu edits of OUR side
# run it (like every test that starts qemu) inside the host guard:
port_scoping/scripts/host_guard.sh --log GUARD.log -- python3 …/omcid_exec_diff.py …

# phase 3's encoder on its own (no qemu): one recording frame by frame, or the coverage of every recording
python3 …/omci_encode.py --recording … [--mib RUN-MIB.txt] [--list] [--json OUT]
python3 …/omci_encode.py --corpus port_scoping/tester_logs [--json OUT]
python3 …/mib2rec.py MIB.json OUT.txt                  # the session a mib.json's history holds, as a text recording
make -C omci-utils-ng test-omcid-xdiff-encode          # the encoder's + the ledger's proof: test_omci_encode.py --corpus
```

- `--recording` feeds every downstream request of the session (`--feed all`, the default since phase 3), each built by
  `omci_encode.py` (PHASE 3 below); a RAW (or mixed raw + text) recording's frames are fed verbatim. `--feed prefix` is
  phase 1's feed — Get / MIB reset / MIB upload / MIB upload next / Get all alarms (next), up to the first other request
  — and every run checks that phase 1's own builder's frames are the encoder's, byte for byte (text recordings; a recording
  whose feed OPENS with a request the builder does not read — sudo's B, the OLT's Sets from #437 — has no prefix to compare and
  prints a note instead: until W871 that case FAILED every run).
  `--start auto` (default) begins at the first MIB reset when the ring WRAPPED (the recording does not begin at record
  #1: mid-session, which a daemon fresh from its template cannot answer like the unit did), else at the first record; a
  wrapped ring with no MIB reset is fed from its first record with a NOTE (its gaps are then classified "created before
  the recording begins"). `--snapshot` = the tester's MIB snapshot (default: `run-mib.scrubbed.txt` beside the recording).
  `--readback` / `--mibcompare` / `--from-mib`: PHASE 3. `--max-frames N` (default 0 = all). `--frame-quiet S` (default
  0.3): after each reply, wait until the driver traffic has been quiet S seconds (at most 3) before the next frame.
  `--lct` = `-g1` (what our image passes when `network.lct` is `lct0`). `--mib` = the template the tester's unit used
  (its syslog line `Use OMCI mib file: …`). OUR omcid parses stock2's options and gets the SAME argv (`--ours-argv
  stock2`, the default; `--ours-argv none` starts it bare), so `--mib`/`--lct` reach both daemons.
- `--mib-file FILE` (2026-10-15, anime4000): a template FILE instead of stock2's `etc/mibs/<--mib>` — e.g. a copy patched the way
  the tester's `omcid.sh` did (`pon_slot`, `veip_layout`, ME 158 removed: run its own `mib_slot_patch` / `mib_veip_prx126` on a
  copy), installed as `/etc/mibs/<basename>` for both daemons; the harness still does not APPLY a tester's patches by itself.
- `--cli SEQ:CMD` (repeatable, in order; 2026-10-15): CMD through omcid's command pipe (lib_cli, cli_xdiff's client) after the
  last fed frame whose recording seq is ≤ SEQ — a LOCAL write such as vlan_injector's `meads 47 257 3 0b`, which the OLT
  recording never holds. Its driver calls land in that frame's list (attributed by pop); the replies are the JSON's per-session
  `cli`. Every session also records `ioctl_lines_at_term`: the `out/ioctl.log` line where the SIGTERM teardown begins (a
  reader of the end state cuts there). ⚠ A local write that sets a value omcid already holds drives nothing (stock2's
  is_data_updated): a snapshot taken AFTER such a write bakes it into the Creates — give `--snapshot` a copy with the
  pre-write value (the anime4000 run: ISSUE_ANIME4000_VEIP_MULTIVLAN A3).
- `--controls`: phase 1's protocol controls (good Get, bad MIC, an AK-set frame, unknown ME 999, good Get) and the
  MUTATION control — a stock2 session with one fixture changed (`--mutant`: `lanport` = no LAN-port-0 config, the PPTP
  control; `committed` = the U-Boot env's committed_image=1, any template; `capability` / `portmap` measured useless on
  a VEIP template) must CHANGE the comparison with the recording (a reply the unmutated run matches now differs, or a
  differing field changes value); with `--ours` also the COMPARATOR's own controls — stock2 vs a second stock2 run must
  AGREE (it can pass), stock2 vs the mutant must DIFFER somewhere (startup, replies or frames' ioctls; it can fail).
  They run before any rc-2 exit about ours, on the whole fed session.
- `--ours-mutant`: the EXPECTED-DIFFERENCE LEDGER's mutants of OUR daemon's driver traffic (PHASE 3) — the ledgered
  verdict must fail on each.
- `--max-silent N` (default 3): stop feeding a daemon after N consecutive unanswered requests; a frame that is never
  read stops the feed at once (no later frame can be read before it).
- With `--ours` three more comparisons run on every session (phase 3b): **the SIGTERM teardown** (the calls each daemon
  makes between SIGTERM and its exit, normalised like a frame's — stock2's mib_destroy 0x40c2f0: every ME's shutdown hook,
  then the api tail) and **the driver state** the model holds at the last frame's pop and after the shutdown (T-CONTs,
  GEM ports, indexed table entries, one line each). `--then-reset` appends a MIB reset + a Get of ONU data after the feed
  (and the readback / mibcompare Gets): the reset's calls are compared like any frame's, and the state it leaves.
  `--term-timeout S` (default 30): the shutdown's allowance before SIGKILL (a killed shutdown is BROKEN, not a
  difference). `--action-timeout MS` (default 30000; 0 = leave it): sent to BOTH daemons as `ats` through the command
  pipe before frame 0 — stock2's 900-ms action wait drops answers under qemu (r605 k209/k210 answered as recorded only
  with it). After a Test, or a Create / Set of ME 309 / 65531 (a 1-s daemon timer), the feed waits `TIMER_SETTLE` (1.3 s)
  so the timer's calls land in the same frame on both sides.
- `--uci OPTION=VALUE` (repeatable): `/etc/config/gpon` section `onu` set on OUR side before it starts (with `--ours-b`: on both
  sides), printed as `--- OUR side's gpon.onu edits: …`. **Refused (rc 2, by name) unless it can test what it says** (W1334
  T5.3): OPTION is the BARE name of a `gpon.onu` option of the option table `src/common/gpon_keys.h` (`--uci persona=X`;
  `gpon.onu.persona=X` used to be written as an option literally named so, and the run exited 0 with no persona in force); the
  VALUE has no quote or newline; it needs `--ours` and a run that starts phase 2 or `--ours-b`; and it needs **`--ours-argv
  none`** — with stock2's argv (the default) OUR omcid gets `-p` and resolves no UCI option (omcid_config.c: no identity, persona
  or template; only `olt_fw_download` and `omci_record` are still read, and `none` reads those too). ⚠ With `--ours-argv none`
  OUR omcid takes its template from UCI as on the unit: `--mib` reaches stock2 only (give `--uci mib_file=…` for the same one).
  (Until TASKS #672 the harness also put `gpon.onu.iopmask 0` first and checked that OUR omcid ran no VLAN recipe of its own —
  W875; the option and the recipe executor are gone, W1011.)
- `--selftest-args` (alone; no qemu, no stock2): the known answers of those refusals and of the library each build gets.
- `--selftest-rc2 no-loop|no-pop|bad-encoder`: SELF-TEST of the rc-2 paths (`/dev/onu0` absent in ours's chroot / no frame
  ever released to ours / one text-fixed bit of the first encoded request flipped before the encoder's proof).
- Exit: **0** every check passed; **1** a difference (a reply vs the recording — classified or not, ours vs stock2
  outside the ledger, a ledgered FIX difference that no longer occurs, an unanswered request, a readback value, a
  control); **2 BROKEN PROBE**: no binfmt/toolchain/stock2 file; the encoder's host helper does not build; the encoder's
  round trip fails (a frame would contradict the recording); `--start reset` on a recording with no MIB reset;
  `--from-mib` with no history; stock2 never reached its loop or never read a fed frame; no value compared; `--ours`
  missing / not a 32-bit big-endian MIPS ELF / dynamic (PT_INTERP: stock2's) / not instrumented (no `omcidev_wrap`
  marker); OUR daemon never opened a GPON device through the wrap (no `BACKEND` line), never reached its receive loop,
  or reached it and consumed no frame. Every rc-2 path was run 2026-10-14 (RESULTS).
- Run time (with `--frame-quiet 0.3`): ~1.5-2 min per daemon session of ~250 frames; fs_r647 (1574 frames) ~12 min;
  `--ours --controls` = 5 sessions.
- Needs: binfmt `qemu-mips` (qemu 8.2), `unshare` with unprivileged user namespaces, `chroot`, `ip` (iproute2) and the
  `dummy` netdev (unprivileged inside the user-owned netns), the OpenWrt MIPS cross gcc, a host `gcc` (`--host-cc`: the
  encoder's helper `trace_bytes.c`). **No hardware, no network.** Reads (never writes) `src/trace/trace_dec.c`
  (`--trace-dec`; compiled into the helper), `src/omcid/me_desc/omcid751_me.json`
  (`--model`) and `port_scoping/oracle_751/abi_{onu,optic}_751.json`; writes only into its work dir.

## Two builds of OUR omcid (`--ours-b`, TASKS #632 N2.0, W809), the env writes

```
make -C omci-utils-ng omcid-xdiff-bin    # B: this tree; A: another tree's build/mips/omcid_xdiff (a git archive of the base, built)
python3 …/omcid_exec_diff.py --stock2 … --cc … --recording … --lct [--mib T] --ours A_XDIFF --ours-b B_XDIFF \
    [--uci OPTION=VALUE …] [--ours-b-mutant testmode|drop:0xREQ]
```

- **`--ours-b`** (DESIGN_N2_POLICY_STAGE.md §3.1 item 2): side A = `--ours`, side B = `--ours-b`, each in its own chroot with
  `--uci`'s edits and **its own tree's persona library** (the build's `<tree>/omci-utils-ng/build/personas.json` + oem_tables +
  `src/presets/persona/`; printed per side as `its persona library …`). Until W1334 T5.3 every OUR build got THIS harness's tree's
  library, so an A from before a library-format change ran with no library (`unknown field "models"`) and the run passed; a build
  outside any tree is refused here (rc 2), and so is a missing `build/mips/omci_trace` (the renderings' reader: it read "rc 1",
  a FAIL), before any session. stock2 is not run. Compared with NO ledger: start-up ioctls, replies, frames' ioctls, the SIGTERM teardown, the
  driver state, what each side COUNTED (its own `omci_stats.json` section, clock-valued keys 0, written at its SIGTERM end), the end
  MIB (`mda` through the command line after the last frame, SysUpTime masked), the env writes, the olt_type store, and omci_trace's
  renderings of the two recordings (`var/run/omci-ng/omci.log`, SysUpTime zeroed; `tools/trace_render_cmp.py`'s declared
  differences D1-D5). Control that must FAIL: `--ours-b-mutant` (DATA 2026-10-30, W1011: A = B = this tree's omcid_xdiff on `--hand
  --mib data_1g_8q.ini`: 14 passed, 0 failed; with `--ours-b-mutant testmode` the start-up stream FAILS, 600 vs 601 calls).
- Until TASKS #672 this mode also carried the rule sets (`--rules shipped|vendor-on`, `--b-rules`, `--rules-dir`, `--b-rules-dir`),
  the cfg / stats pages and the version-2 ring a pinned `omci_ngd --prepare` published (`--ngd`, `--b-ngd`, `--a-inputs` /
  `--b-inputs page|files`), and the N2.1 / N2.3 / N2.5 ledgers (`--b-ledger`) between the policy stage's steps; the rules engine,
  the policy stage and the recipe executor are gone, and so is that machinery (W1011). Its results (28 / 28 runs at N2.1, W811;
  28 / 28 at TASKS #608 (2), W833) are in git history of this file.
- **env writes** (every session, TASKS #632 N2.0 (d)): `env_writes` = the U-Boot env writes the daemon attempted (OUR omcid's
  `fw_setenv` argv through the omsh stub's `[argv0:fw_setenv]` lines; stock2's only when they pass through `/bin/sh` or the
  usock root shell — its `execlp("fw_setenv")` finds no such program on its PATH here), `olt_type_file` = what the daemon left
  in `/etc/omci-ng/olt_type`. Phase 2 and `--ours-b` FAIL on any env write by OUR omcid but `ploam_emergency_stop_state` (O7;
  no session here drives it) — OMCID-FIX(olt type not in the env). DATA 2026-10-18, `2026-10-11_anime4000_veip_2` (ALCL):
  this branch 0 writes, file `2`; the omcid of f81a5d30 (before the move) `fw_setenv olt_type 2` → FAIL.
- **`/out/cli.log`** (the xdiff build only, `-Wl,--wrap=omcid_cli_request` in xdiff.mk, omcidev_wrap.c): every command-pipe
  request and reply as `<seq> CLI REQ|REP <len> <hex>`, the seq shared with `/out/ioctl.log`. The ubus API never passes there.

## How it works (each mechanism MEASURED before it was coded)

1. **Chroot** (`Root`): stock2's uClibc 0.9.33 `ld-uClibc.so.0`, every library omcid NEEDs and theirs
   (`lib/`: libc libm libpthread librt libdl libgcc_s libuci libubus libubox libblobmsg_json; `usr/lib/`: libjson-c
   libcli), omcid at its real path (OUR omcid at `/usr/sbin/omcid`), `/etc/mibs/<template>`,
   `/etc/config/{gpon,omci,network}`, `/etc/{passwd,group}`, `/dev/{onu0,optic0}` as empty regular files, `/dev/urandom`
   as a regular file of fixed bytes, `/dev/log` (a datagram socket the runner binds and reads: `<tag>.syslog` — ours's
   `slog` lines land there), `/proc/mtd` (a capture), `/proc/driver/onu/gpe_omci_dl_data` (TASKS #622: a regular file the
   driver model rewrites — empty until a download window closes, as the real file is), `/fix` (fixtures, the feed), `/out`
   (records). Run as
   `unshare -r -m -n sh -c 'ip link add exc/host/lct0 type dummy …; exec chroot <root> <daemon argv>'` through the host's
   binfmt qemu-mips, `QEMU_CPU=34Kf`. The daemon's stdout is a pty (uClibc line-buffers a tty; a pipe would hold
   everything until a clean exit that the sleeping SIGSEGV handler never makes).
2. **lib_hook.so = a NO-OP stub** whose only content is `DT_NEEDED libcli.so.1` (omcid's `cli_*` imports reach it
   through stock2's lib_hook.so's NEEDED; DATA `readelf -d`): the BARE vendor daemon is measured, never our omio library.
3. **THE DRIVER MODEL `omcidev_core.h`, shared by two fronts** — so both daemons meet ONE model and write ONE record
   grammar, and the runner compares them with one code path. Each arm cites `port_scoping/oracle_751/ko/mod_onu.ko`
   (DATA, `llvm-objdump-18 -d -r --section=.text`; the ioctl entry is the anonymous function at 0x4c1b0):
   - **every ioctl's arg is the 12-byte exchange header** `{s32 error; u32 length; void *p_data}`, copied in at
     0x4c268 and back out at 0x4c6d8; the driver never checks its `__copy_user` results.
   - **`FIO_ONU_EVENT_FIFO` 0x400802c8** (type 2 nr 0xc8, 0x4c550..0x4c5d8): the FIFO is PER OPEN FILE (ctx+0x2d80,
     created by `onu_event_enable_set` @0x21054 only for a nonzero mask, 0x210bc); no FIFO or an empty one → `hdr.error
     = -1, hdr.length = 0`, rc 0 (0x4c554/0x4c568 → 0x4c5dc). Otherwise the element `{BE u32 id=4; BE u32 len; BE u32
     len; frame}` (`len = 4 + frame bytes`, W622 §3.3) is copied WHOLE to `hdr.p_data` — `hdr.length` is not checked —
     and consumed; `hdr.length = len + 8`, `hdr.error` = the overflow flag (0). INFERENCE: OMCI events reach only a file
     whose enable mask has bit 4 (event_add @0x21240 tests the per-file mask for event 12; id 4 goes through the central
     queue first) — modelled per fd. (Phase 1's stock2 runs are unchanged by the per-fd model: it enables on the fd it
     reads, DATA.)
   - **`FIO_ONU_EVENT_ENABLE_SET` 0x800402c9** (0x4c5ec..0x4c640): `hdr.length` must be 4, else rc −EINVAL (−22) at
     0x4c72c with NO header copy-back and NO `IFXOS_MutexRelease` — the per-file mutex (ctx+0x2970; `IFXOS_MutexGet` =
     `down()`, drv_ifxos.ko 0x1968) stays held, so the next ioctl on that file never returns (modelled: a `WEDGED`
     record, then the call blocks). Length 4: the mask is read from `p_data`, the header goes back unchanged, rc 0.
   - **`FIO_GPE_OMCI_SEND` 0x87c00424** and every typed request (dispatcher 0x4bee0): `min(hdr.length, size_in)` bytes
     from `p_data` into a per-file kernel buffer that keeps the previous call's bytes; a failed copy sends what it held.
   - **typed ioctls** otherwise as `fakedev.c`: the reply (fixture or zeros, `IOC_SIZE` bytes) only for a READ direction;
     per-index fixtures for `_IOWR` (`/fix/ior/<req>.<first in-word>.bin`), else `/fix/ior/<req>.bin`, else zeros.
   - **the driver's STATE** (phase 3b, 2026-10-14; the header comment of `omcidev_core.h` cites every arm): the tables
     both daemons provision and read back are kept per run — T-CONTs (`FIO_GPE_TCONT_GET/SET/DELETE`, 32 slots: `{idx,
     valid ? alloc : 0xff, reg, pre}`, the epn registers at their `octrlg_init` values, the Alloc-IDs PLOAM assigned before
     OMCI in the first free slots — `/fix/state/tcont_alloc`, written by the runner from the feed's ME 262 Sets, INFERENCE
     that the OLT assigned each before provisioning it; the live unit's own table agrees), GEM ports (`ADD/GET/SET/DELETE`:
     an unmapped id answers −3011 with the entry zeroed, ADD takes the first free gpix, the OMCC port lives at gpix 0xff)
     and the GPE tables the driver reads BY INDEX (`TABLE_ENTRY_SET/WRITE` store, `GET/READ` answer the stored data with
     the caller's id / instance / index — the driver restores them; COP tables of `cop_tbl_cfg` type ≥ 2 are SEARCHED and
     not modelled). A modelled request's input is `min(hdr.length, size_in)` bytes, its result is `hdr.error` and its
     `size_out` bytes go back whatever the result, as the dispatcher 0x4bee0 does. Until then every typed read answered
     zeros: a T-CONT never free and never matching (ours refused the Set, OMCID-FIX(tcont no free slot); stock2 fell
     through), every GEM port "already defined at gpix 0" (stock2 never ADDed one), and a table read lost its id (3381 of
     stock2's SETs in one baseline went to table 0).
   - **readiness**: an onu fd is readable only while its FIFO holds a released frame; an optic/sfp fd never.
   **Front 1, `omcidev.c` (stock2)** — injected as before (omcid's `DT_NEEDED libgcc_s.so.1` renamed to the same-length
   `libvxdf0.so.1`; the shim NEEDs a stub `libgcc_s.so.1` so the real one stays loaded; it precedes libc in omcid's
   lookup scope, DATA `readelf -sDW`); overrides `open`/`close`/`ioctl`/`select` (setting errno); user memory is copied
   plainly (stock2 hands valid pointers). `select()`: omcid's receive thread waits in `select({onu nfc fd, optic nfc fd},
   5 s)` (DATA: qemu strace `_newselect([7,6],…,{5,0})`); GPON fds are answered from the model, other fds go to the real
   select in ≤ 20 ms slices until the caller's own timeout.
   **Front 2, `omcidev_wrap.c` (OURS)** — OUR omcid is a musl program calling musl's `open`/`close`/`ioctl`/`poll` directly
   (no DT_NEEDED to inject), so a second build of the daemon (`xdiff.mk`: `build/mips/omcid`'s link line — the same sources,
   `libng.a` — plus this file) is linked with `-Wl,--wrap=open,close,ioctl,io_poll_one,poll` (+ the two recorders). These
   are every device call of the daemon (DATA 2026-10-14, re-aimed at musl's names by W833: `dev_ctl`/`open_pair` in
   `omcid_api.c`; the loop's ONE `poll` on the onu event fd, the optic event fd and the MCC's "exc" socket in
   `omcid_main.c` — the GPON fds answered from the model, the socket by the real poll in <= 20 ms slices, as omcidev.c's
   select()). Every call of these names in the daemon's objects and `libng.a` reaches the wrap (cross-object references),
   which passes every non-GPON path and fd to the real function (`tests/wrap_musl.h`) — `omcid_sys_uni.c`'s and
   `omcid_sys_mcc.c`'s `ioctl` on sockets, `io_read_file`'s `open`; musl's own internals (stdio, `posix_spawn`) make the
   system call directly and are never wrapped. Every user-memory access goes through a pipe (`write()` from the address
   = copy_from_user, `read()` into it = copy_to_user), so a daemon that hands the model a payload where the header
   belongs gets the driver's treatment — arbitrary words as length and pointer, `FAULT` records — instead of crashing
   the harness. The model reflects the DRIVER, not our daemon's current code.
4. **What the daemons talk to beside the driver** (2026-10-14, the libuci / libubus step): stock2's `/sbin/ubusd` in its
   own `unshare -r -m chroot`, and two HOST threads — the usock server (`UsockServer`: stock2's protocol, every command
   recorded, ack 0 — what the vendor server's `system()` into the sh stub answered; until 2026-10-14 the vendor ELF ran
   here as a third qemu) and a fake netifd (`FakeNetifd`: the ubus objects `/sbin/ifup` calls — `network`,
   `network.interface`, `network.interface.<if>` per `config interface` of the chroot's `/etc/config/network` — each
   call answered 0 and recorded). Started for both daemons: stock2 needs both (its `ifup` is a usock command), OUR omcid
   needs only ubusd + netifd (libuci in-process, ifup over libubus; no usock client left). OUR omcid is a DYNAMIC musl
   program: `tools/omcid_runtime.py` puts musl's loader in `/lib` and its libraries in `/usr/lib/omcid-musl`
   (`/etc/ld-musl-mips-sf.path`; stock2's uClibc `/lib/libgcc_s.so.1` holds the name the libraries NEED). AF_UNIX
   pathname sockets are found by inode, across namespaces (DATA: omcid's `connect()` succeeds).
5. **`/bin/sh` = `omsh.c`**: logs every command (`/out/stublog`) and answers `fw_printenv <key>` from `/fix/sh.map`
   (values from the spare's env dump `device_backup/spare/spare_env_preasc0_20261013_150130.txt`). OUR omcid reads the
   env IN PROCESS since W906 F16 (`src/common/omng_env.c`): `/etc/fw_env.config` names two image files `/fix/uenv{0,1}.bin`
   (a redundant env, CRC big-endian, flags 1 / 0) written from the same map (`env_of_sh`, `env_image`); stock2 vs ours
   checks it ran no `fw_printenv` child. OUR omcid runs `fw_setenv` by argv, no shell: the same stub, built HOST-static,
   is installed as `/usr/sbin/fw_setenv` (and `/usr/sbin/fw_printenv`, for an --ours build from before F16; logged
   `[argv0:<name>]`, answered from the same map) — a MIPS child of ours starts without `QEMU_CPU` (our `proc_spawn` hands
   it PATH only) and dies with SIGILL (DATA, run by hand).
   `/dev/null` is an empty regular file (our `proc_spawn` opens it for a child's unused stdio; no device node can be made in
   the user namespace).
6. **Lock-step OLT**: frame k is released (`/fix/feed/release` = k+1) only after the reply to frame k-1 was sent
   (matched by TCI with AK set) or `--frame-timeout`. Nothing is released before the startup ioctl stream has been
   quiet for `--quiet` s (the receive thread waits long before the main thread has built the MIB).
7. **Phase 1 comparison**: each reply vs the recorded reply to the same request (first upstream record after it with the
   same TCI), on every field the recording's TEXT fixes: action, class, instance, result, masks, upload count, the
   uploaded ME/instance/mask, and every attribute value — the reply's bytes rendered by the recording's own rules, parsed
   at run time from `src/trace/trace_dec.c` (`TraceTable`) and compared as TEXT. `[masked …]`/`[blanked …]` values are
   not compared (counted). VOLATILE values are reported, not compared: ONU2-G attr 10 SysUpTime. Every DIFFERING reply is
   then CLASSIFIED (`classify()`, first match wins; the check still fails on any difference — the class is the
   diagnosis, not an exemption): **lib_hook** (the recorded reply carries `[changed by a rule: as sent]`; or lib_hook
   injected a write into this ME — only its answer, `[not sent: the answer to a message the OLT did not send]`, is in the
   recording) · **encoder fill** (the frame's TRUST — its worst byte source, or an earlier write to its ME's — is STALE,
   SUBST or ZERO) · **cascade** (an earlier write to the same ME already got a different result in this run; ONU data's MIB
   data sync after any earlier differing write; a MIB reset clears it) · **environment**: the daemon's OWN log names the
   cause on this ME (`ME ERR: <cls>@<inst> DRV ERR(…)` = a driver call the fake driver answered unlike the tester's;
   `SBC validation error` = a set-by-create pointer to an ME this MIB lacks), every differing field is a FIXTURE value
   (`ENV_ATTRS`: PPTP UNI Configuration ind = the LAN link; ME 7 versions/flags = the spare's U-Boot env; ONU-G vendor
   id / version = the zeroed GTC serial; ONU2-G equipment id), or — only when the tester's own syslog shows `Patching
   MIB:` lines — the tester's omcid.sh MIB patches (the uploaded MIB's shape, VEIP's TCP/UDP pointer, an instance that
   exists in one MIB only); a raw recording's PM reads whose only difference is the counter bytes (`driver counters`);
   a feed that starts mid-session, on an ME it never created (`created before the recording begins`). Anything else is
   **UNEXPLAINED**. A `--readback` / `--mibcompare` Get is compared with the snapshot values it was built from (PHASE 3).
8. **Phase 2 comparison** (`xdiff`, the same function for stock2-vs-ours and for its controls):
   - **startup ioctl stream** (the lines before the first popped frame): each call normalised — `seq` and fd numbers
     dropped, the request named and its in-bytes cut to the 7.5.1 `size_in` (`abi_{onu,optic}_751.json`, the oracle's
     function tables: the driver copies `min(hdr.length, size_in)`, 0x4bf34 — bytes beyond never reach it; phase 1 saw
     stack garbage there run to run), a string request's tail after its NUL masked (`0x8020010b`), addresses masked —
     and compared as a MULTISET + PER-REQUEST ORDER (threads interleave; the global order is not a verdict) + the FIRST
     ordered divergence (difflib) for the reader. `hdr.length` is part of the key (it decides what the driver copies).
     `OPEN` lines are listed per side, not compared. A request absent from the 7.5.1 tables is flagged.
   - **every reply** byte for byte outside the VOLATILE attribute spans (offsets from the trace table).
   - **every frame's ioctls**, normalised the same way, as ordered lists.

## OBSTACLES met on the way to the receive loop, and how each was cleared (in the order met)

| # | symptom (DATA) | cause | fix |
|---|---|---|---|
| O1 | (none — `omcid -h` printed its usage, rc 0) | dynamic load of 11 libraries | the chroot above |
| O2 | `open("/proc/mtd") = -1 ENOENT` → `SIGSEGV si_addr=0x4` → "Segmentation fault, thread ID…", then the handler sleeps forever (qemu strace, run r2) | omcid derefs the NULL `FILE*` (INFERENCE) | `/proc/mtd` fixture (the spare's capture, `device_backup/spare/pre_491_stock2_2026-10-09/proc_mtd.txt`) |
| O3 | `[omcia] API ERR: Failed to connect to ubus!` / `Ubus init failed!` → `IFXOS ThreadDelete` → main thread `pthread_cancel` (dlopen libgcc_s) → `SIGSEGV si_addr=0x4` | no ubusd: `connect(/var/run/ubus.sock) = ENOENT` | run stock2's `/sbin/ubusd` in the chroot |
| O4 | ubusd: `open("/dev/urandom") = ENOENT` → `exit_group(1)` | no device node can be made in a user namespace | a REGULAR `/dev/urandom` of fixed bytes (deterministic) |
| O5 | omcid `connect()=0`, `read(…,12)=0` (EOF); ubusd: `accept` → `getsockopt(SO_PEERCRED)` → `open("/etc/passwd") ENOENT` → `close` | ubusd's ACL names the peer uid | stock2's `/etc/passwd` + `/etc/group` |
| O6 | `API ERR: lport 0 >= defined lports 0` (PPTP UNI create fails) | `FIO_GPE_CAPABILITY_GET` answered zeros | capability fixture = the live unit on stock 7.5.1, 2026-07-11 (`port_scoping/oracle_751/live_dump_2026-07-11/datapath_full2.txt` ===CAP===: 256 256 1 0 88 2594 4); portmap fixture = the live unit's `onu onupg` (`cnt_lport=4 map="0 1 2 3 0…"`) |
| O7 | `socket(PF_PACKET,SOCK_RAW,768) = EPERM` → `MCC ERR: raw socket open failed` → `OMCI MCC init failed` → `omci_init(-1)` → `OMCI daemon initialize failed` → shutdown → SIGABRT (debug log) | no CAP_NET_RAW in the host netns; then `SIOCGIFINDEX "exc"` fails | `unshare -n` (a netns owned by the user ns) + dummy netdevs `exc`, `host` (ME 134 reads its MAC by `SIOCGIFHWADDR "host"`), `lct0` |
| O8 | `connect(14, sun_path len 15) = ENOENT` → `MCC ERR: exc ifup failed` → init failed | omcid runs its shell commands through `/tmp/omci_usock` (the usock server's `system()`): `ifconfig exc up`, `ifup host > /dev/null &` (DATA: `/out/stublog`) | run stock2's `omci_usock_server` |
| O9 | (loop reached) but the MIB upload has 204 commands where the recording has 205: ME 11 (PPTP Ethernet UNI) 0x0101 missing; `API ERR: lan port 0 isn't configured yet, skip configuration` | `FIO_LAN_PORT_CFG_GET` 0xc0340704 port 0 answered zeros | per-index fixture = stock2's `onu lanpcg 0` on the spare (`port_scoping/boot_captures/readback_r536_r537/stock_r536cmp.txt`) |

⚠ An early run (h7) "answered" all 8 hand frames BEFORE the O7 shutdown completed: the receive thread works during the
startup race. That is why "loop reached" = SELECT-WAIT recorded **and** the startup went quiet **and** the process is
alive **and** neither `initialize failed` nor `Segmentation fault` was printed — SELECT-WAIT alone is a false positive.

Benign at the end of the startup (DATA, debug log, NOT fixed): `ME 83@257 init handler error -16` / `LCT create failed`
(ME 83 looks up ME 329 @257, absent from a PPTP template); `134@0 SYS ERR shell cmd failed!`; `MCC PRN: packet receive
failed`; `dummy CLI start failed` / `CLI start failed` (printed at SIGTERM: the pipe CLI's `/tmp/pipe/omci_0_{cmd,ack,
dump,event}` exist while it runs).

## RESULTS — phase 1, the PREFIX feed (2026-10-13; re-run 2026-10-14 with `--feed prefix`: every number identical)

| recording (tester, image) | template | frames fed | replies | compared fields (attr values) | differ |
|---|---|---|---|---|---|
| 2026-10-02_r604_wacke_pptp | data_1g_8q_us1280_ds512.ini | 209 | 209 | 1313 (65) | **0** |
| 2026-10-02_r604_wacke_veip | data_1v_8q.ini | 210 | 210 | 1309 (55) | **0** |
| 2026-10-11_wacke_tr069 | data_1v_8q.ini | 210 | 210 | 1308 (54) | **0** |
| 2026-10-11_anime4000_veip_2 | data_1v_8q.ini (+ his pon_slot=1, veip_layout=prx126, identity) | 211 | 211 | 1324 (58) | 6 — every one a CONFIG the harness does not apply: ME 7 versions, ME 256 vendor/version/traffic option, ME 257 equipment id, ME 329 TCP/UDP pointer 0xffff (prx126) |

Controls (`--controls`, r604 PPTP): good Get answered; **a frame with a wrong MIC is ANSWERED** (stock2's omcid does
not check the MIC on this path — DATA); an AK-set frame gets no reply; Get on ME 999 → result 4 (unknown ME); omcid
answers after all of them; the mutation (no LAN port 0 fixture) makes **191 replies differ**.

No frame of these prefixes triggered a GPON ioctl in a recording run (DATA: per-frame ioctl lists are empty); the OLT's
MIB reset is logged `MIB reset complete, time spent 0 ms` and does not re-read the template. INFERENCE: a reset of an
unprovisioned MIB is a no-op in the driver; W758 saw the template re-read on a PROVISIONED one. The `--hand` set's
`Get ONU-G vendor id + version` DOES: stock2 reads `FIO_GTC_SERIAL_NUMBER_GET 0x40080314` twice (DATA, 2026-10-14).

The startup (PPTP template, `-g1`): 608 GPON ioctls / 55 distinct request ids before frame 0 (327 distinct after
normalisation); stock2 opens onu, optic, onu, optic, onu; the first seven calls, before the receive thread waits:
`GPE_CAPABILITY_GET 0x401c0461`, `ONU_PORTMAP_GET 0x400c0111`, `GTC_CFG_GET 0x403a0302`, event enable `0x800402c9`
mask `0x00346018` (event ids 3 4 13 14 18 20 21), `GPE_OMCI_MT_ENABLE_SET 0x80040478` `ffffffff`, optic event enable
`0x8004dc01` `1`, `ONU_TEST_MODE_SET 0x8020010b` `"omci_download_enable=1"` + 9 uninitialised bytes. VEIP template: 584.

## PHASE 2 — OUR omcid vs stock2's (2026-10-14)

**History (DATA, kept as the first finding):** master's daemon at d5a3dd9a exited at its FIRST driver call — EVENT_ENABLE
passed the payload where the 12-byte exchange header belongs (`hdr.length = 0` → −EINVAL at 0x4c5f4..0x4c5fc; on a
7.5.1 driver the file's mutex would stay held). The framework branch (`worktree-agent-a7855b8c2d156826b`, master 9653bcda)
fixed the transport and closed every startup and reply difference of the PREFIX feed it could attribute:

| recording | template | fed / answered | startup calls stock2 / ours | replies equal | frames' ioctls equal | ours vs the recording |
|---|---|---|---|---|---|---|
| r604 PPTP (`--controls`) | data_1g_8q_us1280_ds512 | 209 / 209 | 608 / 607 | 209 / 209 | 209 / 209 | 1313 / 1313 fields |
| r604 VEIP | data_1v_8q | 210 / 210 | 584 / 583 | 210 / 210 | 210 / 210 | 1309 / 1309 |
| tr069 | data_1v_8q | 210 / 210 | 584 / 583 | 210 / 210 | 210 / 210 | 1308 / 1308 |
| anime4000 VEIP 2 | data_1v_8q | 211 / 211 | 584 / 583 | 210 / 211 | 211 / 211 | the 6 replies stock2's own run differs in too (his config, not applied) |
| `--hand` | data_1g_8q_us1280_ds512 | 8 / 8 | 608 / 607 | 8 / 8 | 8 / 8 | — |

The prefix differences left were each explained and are now LEDGERED (PHASE 3, "the expected-difference ledger"):
startup row 6 `FIO_ONU_TEST_MODE_SET "omci_download_enable=1"` (then OMCID-FIX(no download test mode); since TASKS #622
ours issues it — no entry), the LAN-port table
reads' bytes 32..47 (stock2's table_read stack residue, VA 0x4440d0), anime4000's Get ME 287 attr 1 (OMCID-FIX(me type
table dup)). **With the ledger, r604 PPTP `--feed prefix` with master's daemon is rc 0** (PHASE 3).

**The WHOLE session — the BEFORE; PHASE 3b holds the after (0 / 0 on every session) —, master 9653bcda's daemon (`omcid_xdiff` built from this branch), `--readback`, the ledger applied
(DATA, 2026-10-14; the last rows are the live fixture: `--from-mib` + its raw PM polling, and the raw dump alone):**

| recording | startup stock2 / ours (ledgered) | frames | replies differ | frames' ioctls differ | provisioning replies equal | provisioning ioctls equal | first provisioning reply divergence (stock2 / ours result) | first provisioning ioctl divergence |
|---|---|---|---|---|---|---|---|---|
| 10-02_r604_tester2_pptp_2h | 607 / 607 equal | 282 | 1 | 27 | 43 / 44 | 21 / 44 | k230 Set 262 0x8001: 0 / 1 | k210 Create 45 0x0001 |
| 10-02_r604_tester2_veip | 583 / 583 equal | 273 | 4 | 20 | 29 / 31 | 16 / 31 | k225 Create 84 0x0e01: 3 / 1 | k219 Create 45 0x0001 |
| 10-02_r604_wacke_pptp | 607 / 607 equal | 254 | 7 | 12 | 22 / 23 | 13 / 23 | k214 Set 262 0x8000: 0 / 1 | k210 Create 272 0x0fff |
| 10-02_r604_wacke_veip | 583 / 583 equal | 261 | 7 | 11 | 25 / 26 | 17 / 26 | k219 Set 262 0x8000: 0 / 1 | k211 Create 272 0x0fff |
| 10-03_r605_pedro-live | 607 / 607 equal | 495 | 2 | 92 | 141 / 143 | 119 / 143 | k261 Set 262 0x8000: 0 / 1 | k213 Create 24 0x0101 |
| 10-05_r614_wacke_pptp | 607 / 607 equal | 273 | 16 | 21 | 31 / 32 | 13 / 32 | k214 Set 262 0x8000: 0 / 1 | k210 Create 272 0x0fff |
| 10-05_r614_wacke_veip | 583 / 583 equal | 263 | 8 | 12 | 26 / 27 | 17 / 27 | k219 Set 262 0x8000: 0 / 1 | k211 Create 272 0x0fff |
| 10-07_r621_wacke_pptp | 607 / 607 equal | 253 | 6 | 11 | 21 / 22 | 13 / 22 | k214 Set 262 0x8000: 0 / 1 | k210 Create 272 0x0fff |
| 10-07_r621_wacke_veip | 583 / 583 equal | 267 | 8 | 11 | 25 / 26 | 17 / 26 | k219 Set 262 0x8000: 0 / 1 | k211 Create 272 0x0fff |
| 10-11_anime4000_veip_2 | 583 / 583 equal | 427 | 15 | 57 | 128 / 142 | 92 / 142 | k231 Create 171 0x0101: 0 / 1 | k218 Set 256 0x0000 |
| 10-11_wacke_tr069 | 583 / 583 equal | 267 | 10 | 14 | 28 / 29 | 17 / 29 | k219 Set 262 0x8000: 0 / 1 | k211 Create 272 0x0fff |
| 10-11_wacke_tr069_run2 | 583 / 583 equal | 263 | 8 | 12 | 26 / 27 | 17 / 27 | k219 Set 262 0x8000: 0 / 1 | k211 Create 272 0x0fff |
| 10-12_fs_r647 | 607 / 607 equal | 1574 | 32 | 339 | 693 / 723 | 457 / 723 | k266 Set 262 0x8000: 0 / 1 | k219 Create 24 0x0101 |
| 10-13_anime4000_veip_multivlan | 583 / 583 equal | 855 | 11 | 96 | 274 / 284 | 203 / 284 | k241 Set 262 0x8000: 0 / 1 | k218 Set 256 0x0000 |
| mibraw | 607 / 607 equal | 1110 | 6 | 317 | 394 / 396 | 336 / 396 | k52 Set 262 0x8000: 0 / 1 | k6 Create 24 0x0101 |
| raw | 607 / 607 equal | 511 | 0 | 0 | 256 / 256 | 256 / 256 |  |  |

(provisioning = Create / Set / Test / Synchronize time / Get next / Get current data; "frames' ioctls" after the ledger's
child / periodic / noise entries.) What that says (DATA unless tagged):
- **Ours's FIRST provisioning reply divergence, on 12 of the 14 tester sessions and on the live end state: Set T-CONT
  (ME 262) attr 1 Alloc-ID → ours result 1 (processing error), stock2 0.** Ours issues stock2's first 32 calls of that
  frame and stops before `FIO_GPE_TCONT_GET` + `FIO_GPE_TCONT_SET` (r604 PPTP k214: 34 vs 32 calls). The ME's later
  readback Gets and ONU data's MIB data sync (0x0f vs 0x0e) follow from it. anime4000 VEIP 2: Create ME 171 0x0101 →
  ours 1 (stock2 0), then its Sets → 5. tester2 VEIP: Create ME 84 0x0e01 (stock2 3 — his pon_slot config — ours 1).
- **Ours's first provisioning IOCTL divergence**: Create ME 272 (GAL Ethernet profile) on the wacke sessions — ours
  issues `FIO_GPE_CFG_GET` + `FIO_GPE_CFG_SET` (all zeros), stock2 none; Create ME 45 / 24 elsewhere; on anime4000 the
  Set ONU-G (ME 256) — ours issues 19 calls (LAN port / GPE config get+set, two GTC serial reads), stock2 none. The
  bridge Creates are the largest gaps: r604 PPTP Create ME 45 38 vs 4 calls (ours lacks stock2's FIO_GPE_SHORT_FWD_DELETE
  sweep), Create ME 47 56 vs 22.
- **ANI-G Get mask 0x004c** (attrs 10 / 13 / 14): ours answers attr 14 (Transmit optical level) 0x8000, stock2 0x0000
  (r604 PPTP k229 and every later ANI-G Get).
- **The live end state** (`--from-mib` + raw): the readback of every SNAP-sourced value is 308 / 308 on BOTH daemons; the
  whole-MIB comparison against the unit: stock2 1599 / 1821 values, ours 1617 / 1839 (the rest: counters, ONU-owned
  state, identity fixtures, priority-queue attributes of ME 277 — 144 of the differences on either side); between the
  daemons 6 replies differ (2 Set T-CONT + their consequences: ONU data MIB data sync, two T-CONT Alloc-IDs, ANI-G).
  The PM threads' counter reads over that 1110-frame session: stock2 14969 `FIO_GPE_TMU_COUNTER_GET` / 3328
  `FIO_LAN_TOTAL_COUNTER_GET` / 156 `FIO_GTC_STATUS_GET`, ours 10764 / 2392 / 40 (DATA, the ledger's run totals;
  INFERENCE: a different polling period).
- On the raw PM-polling dump ALONE (its MEs were created before the ring began) both daemons answer the same 511 "unknown
  ME instance" replies — equal, and meaningless until the provisioning is fed first (the `--from-mib` row).

**The comparator's own controls, full sessions with `--readback` (DATA, ctlZ 2026-10-14, recomputed with the committed
comparator):**

| recording | can PASS: stock2 vs stock2 (startup / replies / frames' ioctls) | can FAIL: stock2 vs the mutant | phase-1 mutation check |
|---|---|---|---|
| r604 PPTP (`--mutant lanport`) | equal / 0 / 0 — PASS | startup differs (52 calls), 192 replies, 1 frame — FAILS | 191 replies the unmutated run matches now differ |
| tr069 VEIP (`--mutant committed`) | equal / 0 / 0 — PASS | 4 replies — FAILS | 4 replies now differ |
| anime4000 VEIP 2 (`--mutant committed`) | equal / 0 / **1** (k236, Create ME 310) — FAIL | 2 replies, 3 frames — FAILS | 2 differing fields changed value (his ME 7 replies were already rewritten by a rule) |

anime4000's one frame: stock2's PE 67 table worker (GPE_TABLE_ENTRY_GET/SET after Create ME 310) made ONE pair in one run
and TWO in the next (run totals 48 / 49 reads) — stock2's own nondeterminism here (INFERENCE: a timer-driven worker),
not ledgerable narrowly; an earlier run (ctlV) saw 8 such frames before the boundary-shift rule. And in 1 of the 104
stock2 sessions run 2026-10-14 the reply to the Set OLT-G was lost (r604 PPTP, the second stock2 run of ctlF) — the
frame where stock2 forks (Findings); every other session answered it.

**Every rc-2 path, run 2026-10-14 (DATA):** `--ours /nonexistent` · `--ours build/mips/omcid` (uninstrumented: no
marker) · `--ours /bin/ls` (not MIPS) · `--ours` stock2's omcid (PT_INTERP) · `--selftest-rc2` without `--ours` ·
master's d5a3dd9a daemon (never reached its loop) · `--selftest-rc2 no-loop` (no `/dev/onu0`: no BACKEND line) ·
`--selftest-rc2 no-pop` (loop reached, frame 0 never read) — each rc 2 with its own message; re-run after the framework
branch's harness edits: `--ours build/mips/omcid` (no marker), `no-loop`, `no-pop` — rc 2 each. Phase 3's:
`--selftest-rc2 bad-encoder` (rc 2: "the encoder's round trip failed", the flipped instance bit shown) · `--start reset`
on a recording with no MIB reset (rc 2) · four r599 recordings (mid-session, header-only or no snapshot: rc 2 "no
attribute value compared").

## PHASE 3 — the whole recorded session (2026-10-14)

### What the recordings hold (DATA, all 18 `port_scoping/tester_logs/*/run-omci_trace.scrubbed.txt`)

- **No recording keeps raw frame bytes.** Every one is `omci_trace` TEXT (`--last 256` in the four r599 ones, `--last
  1023` / `--since N` after; `--mask` in 14); none was taken with `--raw` (rp_parse reads raw lines — 0 found). Two
  (r599 wacke PPTP / VEIP) are pon_watch's HEADERS-ONLY dumps: no attribute line at all, a credential record's
  ` [secret]` printed as ` [redacted]`.
- The text never holds a **Create's content** (trace_dec.c `layout()` gives a Create request no value area) and holds
  **Set values only for the 14 classes `trc_attr_table` lays out** (2 7 11 47 84 130 131 171 256 257 262 268 309 329);
  ME 84's VLAN filter list prints vid/prio, never the CFI bit; Test / Synchronize time / Get next content is never
  printed; scrubbed values read `[masked: personal, no consent]`, `[blanked by pon_watch: credential]`, `[masked]`.
- **The second source: the tester's MIB snapshot**, `run-mib.scrubbed.txt` beside the recording — a pon_watch `meg` dump
  (9 recordings, r604-r621 + r605) or an omci-ng `mib.json` with every attribute's raw bytes (anime4000 x2, tr069 x2,
  fs_r647; multivlan holds two collections). The four r599 reports have none.
- `src/rules/test/replay` / `omci_rules replay` (E3) is a text -> bytes path with a per-BIT known mask
  (`src/trace/rec_parse.c rp_parse` — `src/rules/replay_parse.c` until TASKS #672 —, proved SOUND against the real renderers by `replay_parse_test.c`) — REUSED here,
  compiled read-only into the host helper `trace_bytes.c`; it does not build frames (it fills unknown bits three ways).

### The encoder (`omci_encode.py`; its docstring is the specification)

Per downstream record: rp_parse's bytes + known mask -> the request frame (baseline 48 bytes with trailer and MIC, or
extended), laid out by **omcid's own ME table** (`src/omcid/me_desc/omcid751_me.json`: sizes, formats, `S` = set-by-create):
Create = the set-by-create attributes in attribute order; Set = mask + values in mask order; Get / Get current data =
mask; Get next = the mask of the last Get on the ME + a counted sequence number; Test = select 0x07 (ONU-G / ANI-G /
circuit pack); Synchronize time = 7 zero bytes; MIB upload next / Get all alarms (next) as phase 1. Every byte range
carries its SOURCE — `TEXT` (the recording fixes it) · `G988` (the standard, given the session; INFERENCE) · `SNAP` (the
snapshot, VALID: taken after the record, no later write — Create, Set with that attribute, Delete, MIB reset, a lib_hook
write seen only as its injected answer — before it) · `STALE` (a later write intervenes) · `SUBST` (scrubbed: STR -> 'X'
x size, else zeros; listed per frame) · `ZERO` (no source; fed, its kind recorded) — and the frame's VERDICT is its worst
source; its TRUST also counts every earlier write to its ME. Snapshot positions: a `meg` dump by the pon_watch tick's
uptime vs the records' `t=` (+ the trace dumps' `written` counts as hard bounds); a `mib.json` by `built_s` (its START,
`src/mib/mib.uc build()`: the pipe dump is its first phase) to `built_s + build_ms - the later phases`, and its
`recording.last_seq`; a record inside the window is AMBIGUOUS and never makes a snapshot value valid.

### The proof (DATA, 2026-10-14)

- **decoder(encoder(line)) == line** for every encoded request of all 18 recordings (6818): each frame rendered by the
  REAL decoder (`trc_text`) gives the recording's header line and every printed attribute value (a scrubbed recorded
  value is a wildcard); and **every bit the text fixes equals the encoded bit** (rp_parse's mask, 0 differences).
  `omcid_exec_diff.py` re-proves it before every feed and stops rc 2 otherwise (`--selftest-rc2 bad-encoder`: rc 2).
- **encoder(decoder(frame)) == frame byte for byte** (`test_omci_encode.py`): 1124 synthetic requests — 392 Sets over all
  14 decoded classes (random masks and values) + the same 392 as EXTENDED messages, 99 Get / 99 Get current data / 99
  Delete over every class omcid defines, 42 Creates whose set-by-create values sit in a synthetic `meg` snapshot, a MIB
  reset — rendered by `trc_text` into a recording and encoded back: 1124 / 1124 identical. Mutation controls: a flipped
  text-fixed bit fails the bit check; a changed printed value fails the text check; a snapshot shifted by one attribute
  fails 24 / 24 multi-attribute Creates.
- **Phase 1's own builder**: its frames are byte-identical to the encoder's first N on every recording; `--feed prefix`
  on r604 PPTP reproduces phase 1 exactly (209 frames, 1313 fields, 65 values, 0 differ).
- **The snapshot's fidelity**, where the text ALSO prints a value the snapshot validly holds: 376 / 378 equal; the 2 are
  ONU-G attr 4 (Traffic management option) Sets in the two tester2 r604 runs — the OLT wrote a value omcid does not
  store (DATA: snapshot 2 vs Set), so a SNAP value is "what omcid stored", which `--readback` checks end to end.
- **`--readback`** (Gets of every SNAP-sourced value no later write touches, placed just before the MIB reset that would
  wipe it): stock2's stored value equals the tester's snapshot for **every value read: 2461 / 2461** over the 14
  recordings with a snapshot (fs_r647: 352, placed before its last MIB reset #12413); every Get that FAILED (result 5,
  26 of 645) reads an ME whose Create already failed here (cascade). Mutation control: omcid's table with a wrong `S`
  flag (ME 268 attr 6) — the Creates still succeed, the readback fails (result 9 on both GEM port CTPs).

### Encoder coverage (DATA, `omci_encode.py --corpus`, 2026-10-14)

| recording | snapshot | down | TEXT | G988 | SNAP | STALE | SUBST | ZERO (fed) | REFUSED | provisioning (Create/Set/Test/Sync/Get next): exact+snap / all | fidelity |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 2026-10-01_r599_tester2_pptp | none | 127 | 15 | 85 | 0 | 0 | 0 | 27 | 0 | 17 / 44 | 0/0 |
| 2026-10-01_r599_tester2_veip | none | 127 | 6 | 98 | 0 | 0 | 0 | 23 | 0 | 8 / 31 | 0/0 |
| 2026-10-01_r599_wacke_pptp | none | 149 | 16 | 114 | 0 | 0 | 0 | 19 | 0 | 5 / 24 | 0/0 |
| 2026-10-01_r599_wacke_veip | none | 145 | 13 | 111 | 0 | 0 | 0 | 21 | 0 | 5 / 26 | 0/0 |
| 2026-10-02_r604_tester2_pptp_2h | meg dump | 509 | 41 | 414 | 24 | 30 | 0 | 0 | 0 | 58 / 88 | 19/20 |
| 2026-10-02_r604_tester2_veip | meg dump | 247 | 16 | 208 | 20 | 2 | 0 | 1 | 0 | 28 / 31 | 13/14 |
| 2026-10-02_r604_wacke_pptp | meg dump | 243 | 16 | 211 | 10 | 0 | 3 | 3 | 0 | 17 / 23 | 5/5 |
| 2026-10-02_r604_wacke_veip | meg dump | 251 | 23 | 213 | 9 | 0 | 3 | 3 | 0 | 20 / 26 | 2/2 |
| 2026-10-03_r605_pedro-live | meg dump | 878 | 221 | 412 | 114 | 118 | 0 | 13 | 0 | 239 / 370 | 28/28 |
| 2026-10-05_r614_wacke_pptp | meg dump | 262 | 25 | 221 | 10 | 0 | 3 | 3 | 0 | 26 / 32 | 5/5 |
| 2026-10-05_r614_wacke_veip | meg dump | 253 | 24 | 214 | 9 | 0 | 3 | 3 | 0 | 21 / 27 | 2/2 |
| 2026-10-07_r621_wacke_pptp | meg dump | 242 | 15 | 211 | 10 | 0 | 3 | 3 | 0 | 16 / 22 | 5/5 |
| 2026-10-07_r621_wacke_veip | meg dump | 257 | 28 | 214 | 9 | 0 | 3 | 3 | 0 | 20 / 26 | 2/2 |
| 2026-10-11_anime4000_veip_2 | mib.json | 355 | 62 | 217 | 57 | 13 | 0 | 6 | 0 | 123 / 142 | 85/85 |
| 2026-10-11_wacke_tr069 | mib.json | 256 | 26 | 215 | 10 | 0 | 2 | 3 | 0 | 24 / 29 | 2/2 |
| 2026-10-11_wacke_tr069_run2 | mib.json | 252 | 24 | 213 | 10 | 0 | 2 | 3 | 0 | 22 / 27 | 2/2 |
| 2026-10-12_fs_r647 | mib.json | 1554 | 222 | 641 | 125 | 552 | 0 | 14 | 0 | 272 / 838 | 46/46 |
| 2026-10-13_anime4000_veip_multivlan | mib.json x2 | 711 | 126 | 433 | 114 | 24 | 0 | 14 | 0 | 246 / 284 | 160/160 |

REFUSED and not fed: none in the corpus (the 5 Creates of ME 292, a class omcid does not define, are fed ZERO — stock2
refuses the class; a Set of an undefined class, a truncated record, Reboot / software download would be refused). The
corpus holds NO Delete, no Set table request and no extended message. Refusal/zero kinds over the corpus: 83 x no
snapshot (r599), 31 x a Test's class-specific select byte (Test on class 247, answered "unknown instance" anyway), 29 x no
snapshot after the record holds the ME, 14 x a table row the text does not print, 5 x ME 292.

### stock2 vs the recording, the WHOLE session (DATA, `--readback`, 2026-10-14)

| recording | fed (+readback) | provisioning fed C/S/T/Sy/GN | replies differ: lib_hook / fill / cascade / environment / UNEXPLAINED (provisioning of them) | readback values equal / read (Gets failing) |
|---|---|---|---|---|
| 2026-10-01_r599_tester2_pptp | 127 (+0) | 26/16/2/0/0 | 0 (0) / 30 (30) / 0 (0) / 0 (0) / 83 (0) | - |
| 2026-10-01_r599_tester2_veip | 127 (+0) | 22/7/2/0/0 | 0 (0) / 20 (20) / 0 (0) / 0 (0) / 96 (0) | - |
| 2026-10-01_r599_wacke_pptp | 149 (+0) | 10/5/9/0/0 | 0 (0) / 10 (8) / 2 (0) / 4 (0) / 107 (0) | - |
| 2026-10-01_r599_wacke_veip | 145 (+0) | 9/9/8/0/0 | 0 (0) / 7 (7) / 1 (0) / 2 (0) / 105 (0) | - |
| 2026-10-02_r604_tester2_pptp_2h | 251 (+31) | 26/16/2/0/0 | 0 (0) / 0 (0) / 0 (0) / 3 (1) / 0 (0) | 118 / 118 (1) |
| 2026-10-02_r604_tester2_veip | 247 (+26) | 22/7/2/0/0 | 0 (0) / 0 (0) / 2 (2) / 16 (3) / 0 (0) | 112 / 112 (2) |
| 2026-10-02_r604_wacke_pptp | 243 (+11) | 10/5/8/0/0 | 0 (0) / 0 (0) / 0 (0) / 1 (0) / 0 (0) | 70 / 70 (0) |
| 2026-10-02_r604_wacke_veip | 251 (+10) | 9/9/8/0/0 | 0 (0) / 0 (0) / 0 (0) / 0 (0) / 0 (0) | 60 / 60 (0) |
| 2026-10-03_r605_pedro-live | 359 (+136) | 53/87/1/2/0 | 0 (0) / 1 (1) / 0 (0) / 6 (1) / 0 (0) | 308 / 308 (1) |
| 2026-10-05_r614_wacke_pptp | 262 (+11) | 10/5/17/0/0 | 0 (0) / 0 (0) / 0 (0) / 1 (0) / 0 (0) | 70 / 70 (0) |
| 2026-10-05_r614_wacke_veip | 253 (+10) | 9/9/9/0/0 | 0 (0) / 0 (0) / 0 (0) / 0 (0) / 0 (0) | 60 / 60 (0) |
| 2026-10-07_r621_wacke_pptp | 242 (+11) | 10/5/7/0/0 | 0 (0) / 0 (0) / 0 (0) / 1 (0) / 0 (0) | 70 / 70 (0) |
| 2026-10-07_r621_wacke_veip | 257 (+10) | 9/9/8/0/0 | 0 (0) / 0 (0) / 0 (0) / 0 (0) / 0 (0) | 60 / 60 (0) |
| 2026-10-11_anime4000_veip_2 | 355 (+72) | 64/70/0/1/7 | 4 (0) / 3 (3) / 0 (0) / 7 (5) / 0 (0) | 357 / 357 (5) |
| 2026-10-11_wacke_tr069 | 256 (+11) | 9/9/11/0/0 | 0 (0) / 0 (0) / 0 (0) / 0 (0) / 0 (0) | 61 / 61 (0) |
| 2026-10-11_wacke_tr069_run2 | 252 (+11) | 9/9/9/0/0 | 0 (0) / 0 (0) / 0 (0) / 0 (0) / 0 (0) | 61 / 61 (0) |
| 2026-10-12_fs_r647 | 1423 (+151) | 263/448/4/8/0 | 0 (0) / 76 (76) / 0 (0) / 223 (3) / 0 (0) | 352 / 352 (3) |
| 2026-10-13_anime4000_veip_multivlan | 711 (+144) | 128/140/0/2/14 | 6 (0) / 4 (4) / 21 (20) / 38 (18) / 0 (0) | 702 / 702 (14) |

(provisioning = Create / Set / Test / Synchronize time / Get next. The four r599 recordings are NOT session starts: their
rings wrapped (`--last 256`) and hold no MIB reset, so the feed starts mid-upload — every upload-next reply is off by the
counter, `UNEXPLAINED` by design, rc 2 "no attribute value compared"; their Creates have no snapshot (ZERO).)

Every difference of a usable recording (r604 onward) is classified; **0 UNEXPLAINED**:
- **environment, driver model** — stock2 logs `ME ERR: <cls>@<inst> DRV ERR(-1)`. With phase 3's STATELESS model that was
  Create ME 266 (GEM IW TP) result 1 where the unit had 0 (tester2 r604 x2, anime4000 x5, fs_r647, multivlan x10) —
  `FIO_GPE_GEM_PORT_GET 0xc01c0406` answered a zeroed entry for every id, so stock2's API logged `gem_port_id N already
  defined (gpix 0)` for the second GEM port. The PHASE 3b model keeps GEM ports: those are gone (DATA, 2026-10-15); what
  remains is Create ME 310 result 1 on r605 and the live end state (an ExtVLAN index get the model does not keep —
  `ExtVLAN index get failed`).
- **environment, fixtures / config** — PPTP UNI attr 7 Configuration ind 0 vs 3 (the LAN link); ME 7 versions / flags
  (the spare's U-Boot env); ONU-G vendor id (the zeroed GTC serial: "SPGA"); ONU2-G equipment id; and, only where the
  tester's syslog shows `Patching MIB:` lines (tester2 r604, anime4000, multivlan: pon_slot / veip_layout; fs_r647: ME
  158 removed), the uploaded MIB's shape, VEIP's TCP/UDP pointer, and instances present in one MIB only.
- **lib_hook** — replies the tester's rules rewrote (`[changed by a rule: as sent]`: ME 7 / ONU-G upload rows).
- **cascade** — Sets on an ME whose Create already failed here; MIB data sync after any failed write.
- **encoder fill** — frames whose trust is STALE / SUBST / ZERO (fs_r647: 76 — its 18 MIB-reset sessions re-provision
  from the LAST snapshot; r605: 1, a Set 281 table row; anime4000: 3, an ME 84 Set superseded later and two ZERO rows).
- On the 8 wacke recordings (r604 / r614 / r621 PPTP + VEIP, tr069 x2) stock2 matches the recording on **every provisioning reply** (Create /
  Set / Test), the only difference being PPTP UNI Configuration ind.

### Findings (DATA)

- **stock2 forks at the OLT-G Set and the CHILD drives the GPE**: at `Set OLT-G`, while its `fw_printenv olt_type`
  popen runs, two calls (`FIO_GPE_TOD_SYNC_GET 0x40140428`, `FIO_GPE_TOD_SYNC_SET 0x80140426`) are logged twice with the
  SAME seq numbers — the second copy from another pid. The driver model now tags a forked child's records ` CHILD`
  (`omcidev_core.h writeall`), so they are distinct keys; whether a real kernel sees the child's calls too is not
  settled here (qemu-user implements vfork as fork — INFERENCE, an open question).
- **A frame's ioctls were attributed by time and that was not deterministic** on the full session: stock2 answers some
  requests (ME 171 / 309 table Sets) FIRST and drives `FIO_GPE_TABLE_ENTRY_GET/SET` afterwards, so the same calls fell in
  frame k on one run and k+1 on the next (stock2 vs stock2, anime4000: 8 of 427 frames). Now: after each reply the feed
  waits until the driver traffic has been quiet `--frame-quiet` (0.3 s, capped at 3 s); two adjacent frames whose
  concatenated lists are identical count as equal (boundary shift); the PM threads' timer-driven counter reads leave the
  per-frame lists (`pm-poll-counter-reads`, run totals reported). What remains is stock2's OWN nondeterminism: its PE 67
  worker after Create ME 310 made one GET/SET pair in one run and two in the next (anime4000 k236; totals 48 / 49).
- **stock2's 48-byte table reads carry stack residue in bytes 32..47 on every table, not only PE 67** (PE 76 at Create ME
  45, r604 PPTP k217) — the cause is its table_read (VA 0x4440d0), so the ledger entry is the function's; and its
  32-byte PE 65 reads carry addresses in bytes 16..31 that differ run to run (r604 PPTP k222).
- **In 1 of the 104 stock2 sessions run 2026-10-14 the reply to the Set OLT-G never came** (r604 PPTP, ctlF's second
  stock2 run): the frame where stock2 forks. Every other session answered it (DATA; INFERENCE: qemu-user's fork of a
  multithreaded process).
- **The mutation controls are template-specific**: the LAN-port-0 mutant changes 0 replies of a VEIP session (anime4000:
  stock2 vs mutant 0 replies) — and the old check (`mutant replies differ from the recording > 0`) passed VACUOUSLY on anime4000 because the
  unmutated run already differed in 19. `capability` (GPE capability zeros) also changed nothing on VEIP, `portmap`
  (portmap zeros) stopped stock2's init. The check now asks for a CHANGE of the comparison (a reply the unmutated run
  matches now differs, or a differing field changes value), and `committed` (the U-Boot env's committed_image=1: ME 7's
  flags flip in every template's upload) is the template-independent mutant: tr069 4 replies change; anime4000, whose ME
  7 replies a lib_hook rule had rewritten, 2 differing fields change value.

### RAW recordings: fed verbatim (`omci_trace --raw`)

A recording whose lines are `seq clock up|down len 0xFLAGS <hex96>` (rp_parse's raw form) is detected by the helper and its
downstream frames are fed BYTE FOR BYTE (source `RAW`; a masked dump's zeroed credential bytes become `SUBST`; a record the
ring truncated is refused). Its text side is the real decoder's rendering of the same bytes (`trc_text`, written into the
work dir as `<recording>.rendered.txt`), so the comparison reads what omci_trace would have printed — and every reply is
also compared WHOLE with the recorded reply bytes (row `bytes`, outside volatile attributes). Proved: 1124 synthetic
frames as a raw recording come back verbatim (`test_omci_encode.py`).
**What a tester should run for a full raw session** (the ring holds 1024 records; the boot provisioning is in it only
shortly after the OLT provisions the unit): right after the unit reaches O5 and the OLT has finished (traffic up, a minute
or two after boot), `/opt/lantiq/bin/omci_trace --raw --mask > /tmp/omci_raw.txt` (`--mask` blanks the credentials the
secret rule marks — a raw dump keeps every other byte, so it holds the OLT's identity and the service configuration:
send it only with consent), and `omci_mib --json > /tmp/omci_mib.json` in the same minute (the snapshot of the end state).
On a unit up for hours the ring holds only PM polling (the live fixture below).

### `--from-mib`: aim both daemons at a provisioned MIB (`mib2rec.py`)

An omci-ng `mib.json` keeps, per ME, the HISTORY of the OLT's requests the ring held when it was built (seq, t, type,
result, mask, the decoder's attribute texts) and `refused` (requests on MEs that do not exist). `mib2rec.py` turns the last
session of that history (after `recording.reset_seq`) into a TEXT recording — a MIB reset, then every Create / Set / Get /
Synchronize time / Get all alarms in seq order with its recorded result — and the harness encodes it with THE SAME document
as the snapshot (set-by-create and undecoded Set values = the end state where no later write intervenes). `--mibcompare`
then Gets every readable non-table attribute of every ME the document holds: the daemon's whole MIB against the unit's
(reported, not failed — template defaults, ONU-owned state and counters are in it; stock2 vs ours compares those replies
byte for byte).

### The live unit's fixtures (DATA, 2026-10-14; `device_backup/live_baseline_r649_stock2omcid_20261014/`, gitignored, read-only — they hold the unit's identity: nothing of them is quoted here)

- `live_raw_nomask.txt` (`omci_trace --raw --no-mask`, 1024 records, the unit up 15 h): **511 downstream requests, all
  fed verbatim** (Get / Get current data of PM MEs); the proof holds for all 511. Fed ALONE they meet MEs the boot
  provisioning created before the ring began: stock2 answers "unknown ME instance" to all 511 — every one classified
  `environment: the ME was created before the recording begins`, and ours answers byte-identically.
- `live_mib.json` (`omci_mib --json`): its history holds the household OLT's last session (152 requests after the
  ring's MIB reset #2153: 53 Creates, 85 Sets, 10 Gets, …). `--from-mib` rebuilds it (verdicts: 114 SNAP, 29 TEXT, 3
  G988, 2 STALE, 4 ZERO — every Create's content from the unit's own MIB) and `--from-mib … --recording
  live_raw_nomask.txt` feeds it FIRST, then the raw PM polling: **1110 frames** (152 rebuilt + 511 raw + 136 readback +
  311 whole-MIB Gets). stock2 vs the unit: **0 UNEXPLAINED** — 395 PM replies whose counter values differ (the fake
  driver counts nothing; results and masks equal), 3 PPTP UNI Configuration ind, 3 replies a lib_hook rule rewrote on
  the unit, 2 identity fixtures, 1 ZERO-filled frame, 1 `DRV ERR` (Create ME 310: the ext-VLAN objects the model does not keep); readback 308 /
  308 values equal; whole MIB 1599 / 1821 values equal (the rest: counters, ONU-owned state, fixtures). Ours: PHASE 2.

### THE EXPECTED-DIFFERENCE LEDGER (`EXPECTED` in `omcid_exec_diff.py`)

Every KNOWN, reasoned difference, each naming its cause and matching NARROWLY (a request id + a byte range / count /
condition — never a whole request):

| id | kind | match | cause |
|---|---|---|---|
| `me-type-table-dup` | table — ASSERTED when the table is read | the replies to a Get of ME 287 inst 0 attr 1 (mask 0x8000) and its Get next chunks: equal iff stock2's WHOLE table minus ONE `0x009d` entry == ours's | OMCID-FIX(me type table dup) |
| `stock2-child-tod-sync` | child | stock2's ` CHILD`-tagged records of `0x40140428` / `0x80140426` (TOD_SYNC_GET / SET) dropped | stock2's fork at the OLT-G Set (Findings; open question) |
| `table-get-data-unread` | noise | onu `0xc0540501` FIO_GPE_TABLE_ENTRY_GET whose table id (word 0) is one the driver reads BY INDEX (every PE table 0x40..0x4f; the COP tables whose `cop_tbl_cfg` type is < 2: 0x0b 0x11 0x19 0x21 0x23 0x29 0x2b): bytes 12..47 masked | word 3 and the data area of such a GET never reach the hardware — gpe_table_entry_get 0x351c4 -> intresp 0x32d28 -> cop_read 0x4f624 / sce_pe_table_entry_read 0x31a88, each loading request words 0x0, 0x4, 0x8 only; the SEARCHED COP tables (type 2..4, cop_searchr 0x30ad4) are excluded. stock2 hands its uninitialised buffer (VA 0x4440d0, stack addresses run to run), ours zeros. Replaced `table-read-residue` + `pe65-table-read-residue` (2026-10-14) |
| `table-read-data-unread` | noise | onu `0xc0540504` FIO_GPE_TABLE_ENTRY_READ of a COP table (id < 0x40): bytes 12..47 masked | a READ (command 3) of a COP table reads BY INDEX whatever its type: gpe_table_entry_read 0x35180 -> intresp 0x32d28 -> 0x309d4 `beq a1,3` @0x30aac -> cop_read 0x4f624, which loads words 0x0, 0x4, 0x8 only. stock2's ME 50 walk (0x43bf38, table 10, length 32) re-uses its stack entry; ours clears it. W878 (the walk's length was 84 on ours until then — a real difference, fixed) |
| `table-set-nil-unread` | noise | onu `0x80540500` FIO_GPE_TABLE_ENTRY_SET of a PE table (id 0x40..0x4f) or a COP table of cop_tbl_cfg type < 2 (0x0b 0x11 0x19 0x21 0x23 0x29 0x2b): bytes 12..15 masked | the PE write 0x317d4 loads words 0x0, 0x4, 0x8 and 0x10..0x4f of the request (0x317e4..0x31890), never 0xc; the COP path copies word 3 into its local entry (0x3309c) but cop_write 0x4f614 -> 0x4f360 loads only 0x0, 0x4, 0x8 and the data; stock2 writes the ME id there in its bridge-port writes (r604 k220-k222: 0x0101 / 0x01ff / 0x2081) and stack words in COP 11 / 33 writes (anime4000 k244 / k260), ours 0 |
| `test-result-kept` | test-result | ours's Test result (MT 27) for a Test stock2 never answered, when stock2 DID answer a later Test on the same ME: exactly that result's reads dropped, once, from the frame its send is attributed to or the frame before it (upstream messages go by reply, ioctls by pop: the timer can fire between the two) (ANI-G: voltage, RX, TX x2, temperature, in order; ONU-G: none) | OMCID-FIX(test result kept): stock2 deletes a still-sleeping result thread on a new Test (0x410cc8-0x410cd0 / 0x420a06-0x420a0e) — only two Tests on one ME within 1 s (the harness's fast feed) |
| `pm-thr-at-create` | extra | a Create (action 4) of ME 24 / 52 / 89 / 267 / 276 / 296 / 312 / 321 / 322 / 341 / 343: ours's counter-THRESHOLD GET / SET calls (LAN, bridge, GEM, GTC) dropped — only when stock2 issued none and what is left equals stock2's list exactly | OMCID-FIX(pm thr at create): stock2 applies the TCA thresholds at Create only for 51 / 135 / 334 / 425 (their init's me_data_write -> pm_me_thr_set); the rest wait for a later Set |
| `pm-update-thr-uninit` | zero-words | a Create / Set whose two call lists match call for call and differ ONLY in 4-byte words of a counter-THRESHOLD SET payload (LAN, bridge, GEM, GTC) that are 0 on ours's side | OMCID-FIX(pm update thr uninit): default_me_update 0x42ab70 hands the class thr_set seven uninitialised stack words when Threshold data 1 is absent (r605 k241: 0x004a50a0); ours 0 |
| `ani-g-tx-level-no-power` | reply | a Get response of ANI-G whose ONLY differing bytes are attr 14, stock2 0x0000 and ours 0x8000 exactly | OMCID-FIX(tx level no power): the fake driver's BOSA TX power reads 0 |
| `swdl-store-resent-end` | action-reply | a reply to an End software download (ME 7, action 21) whose only difference is content byte 0, stock2 `01` / ours `00` | OMCID-FIX(swdl capture): the RE-SENT End of a CRC- and size-correct MIPS uImage — stock2's store thread fails in the harness (no `/proc/flashinfo`: callback 0x423670 result 0, state 0 @0x4234c4), ours "stores" at once (state 3 → 0 @0x4234c8, the vendor unit's answer) |
| `swdl-pretend-activate` | action-reply | Activate image (ME 7, action 22): content byte 0, stock2 `03` / ours `00` | OMCID-FIX(swdl pretend): stock2's RAM is_valid is 0 after its failed store (0x4232f4); ours takes stock2's success arm 0x423360 without the SRAM / env write |
| `swdl-pretend-commit` | action-reply | Commit image (ME 7, action 23): content byte 0, stock2 `03` / ours `00` | OMCID-FIX(swdl pretend): 0x42319e vs the success arm 0x423214, no `fw_setenv` |
| `swdl-pretend-me7-get` | action-reply | a Get of ME 7 (action 9) differing only in content bytes 0..19 (result, mask, values) | OMCID-FIX(swdl capture) / (swdl pretend): stock2 shows the instance invalid after its failed store, ours the stored image's version, valid, active / committed as the pretence says |
| `remote-debug-reply-table` | action-reply | a Get of ME 158 (action 9) differing only in content bytes 3..6 (the reply table's size) | OMCID-FIX(remote debug no exec): stock2's table holds what its me_update 0x42133d / tbl_copy 0x4211cc made of the OLT's command (for the harmless `echo omci-test` — in the harness no shell or CLI command of stock2's was seen in `stublog`), ours is always empty (D35) |
| `tpid-unset` | default-halves | a frame whose two call lists are the same calls in order, every difference a 2-byte half at bytes 8 / 10 of `FIO_GPE_EXT_VLAN_SET` (output / input TPID) or 14 of `FIO_GPE_PARSER_CFG_SET` (the fourth TPID), stock2 `0000` and ours `8100` exactly (`ledger_halves`; its cases in `teardown_ledger_selftest`) | OMCID-FIX(tpid unset) (W1439 part TP): an ME 171 TPID nobody set reaches the hardware as 0x8100 on ours, 0 on stock2 (a frame's tag type 0x0000 downstream, measured on the bench spare). Every recorded OLT Sets both right after the Create, so it is that Create's frame and the row writes before the Set |
| `pm-poll-counter-reads` | periodic | the 7 counter / status GETs (`FIO_GPE_TMU_COUNTER_GET`, `FIO_LAN_TOTAL_COUNTER_GET`, `FIO_GPE_SCE_COUNTER_GET`, `FIO_LAN_COUNTER_GET`, `FIO_GTC_COUNTER_GET`, `FIO_GPE_BRIDGE_PORT_COUNTER_GET`, `FIO_GTC_STATUS_GET`) out of the PER-FRAME lists; run totals reported | the PM threads' timer (INFERENCE) — they land in unrelated frames, differently each run |

`fix` / `table` entries are ASSERTED: if the difference does not occur as ledgered (stock2 lacks the call, ours makes it
too, the tables differ otherwise), "every ledgered FIX difference occurs exactly as ledgered" fails (no `fix` entry is in the
ledger since TASKS #622; the kind stays, proved on a synthetic entry by `test_omci_encode.py`). `child`, `reply`,
`extra`, `test-result` and `action-reply` (TASKS #622: the request's class + action, every differing byte inside the entry's
span, the span reading exactly the entry's stock2 / ours bytes when given — checked before the volatile-attribute masks)
apply to stock2 vs ours; `noise` and `periodic` to every comparison, the controls' too (stock2's own
nondeterminism / a timing artefact / bytes the driver never reads). The raw startup comparison is printed beside the
ledgered one. Further comparator rules (not entries): two adjacent frames whose ioctl lists differ but whose
CONCATENATIONS are identical count as equal ("boundary_shift", counted) — the same calls split at a different pop; its
second form (`timer_block_shift`): a Test result's ANI-G reads, made by a 1-s TIMER on both sides, may land before or after
the next request's own calls — the two frames count as equal when each side holds that block once and removing it leaves
identical sequences; the test-result entry's drop may take its reads from the frame BEFORE the result's send
(`drop_pending`: the timer fires during the previous frame's quiet wait); and an
onu request's header length PAST its 7.5.1 size_in is shown as size_in (mod_onu's dispatcher copies min(hdr.length,
size_in), copies a READ id's size_out back whatever the length, and no handler sees it — stock2 hands GEM_PORT_DELETE its
28-byte struct).
Unit-proved narrow (`test_omci_encode.py`): a table read differing in bytes 0..11 (id, instance, index) still
differs, a SEARCHED COP table's read (id 0x0a) and a TABLE_ENTRY_SET's data are never masked, a SEARCHED COP table's SET
word 3 is not masked (an indexed one's is); the extra entry drops nothing on another class, another action, a list that
still differs or a stock2 that made the call too; the zero-words entry matches nothing where ours's word is non-zero, the
call differs or a call is missing; the ANI-G reply entry fails on another attr-14 value, a differing attr 13, the sides swapped, another class;
the test-result entry drops nothing when stock2 answered that Test too, when no later Test exists, or when stock2 did
not answer the later one; a fix entry (a synthetic one since TASKS #622) fails when ours makes the call or stock2 does not;
an action-reply entry matches the re-sent End only as stock2 `01` / ours `00` (not swapped, not with a byte past its span,
not on another class), an Activate only as `03` / `00`, a Get of ME 7 only inside content 0..19, ME 158's only in its
table size; the child entry drops only
CHILD copies of the two TOD requests; a table whose Get next chunk differs by one byte is NOT ledgered (tabcheck on
anime4000's run).
**Mutants of OUR daemon's traffic** (`--ours-mutant`, `omcidev_wrap.c`, read from `/fix/ours_mutant`): `testmode` (ours
issues the test-mode call before its first onu call — since TASKS #622 a SECOND, out-of-place one: ours issues stock2's row
itself) and `drop:0x<req>` (ours's first call with that id swallowed). Since #622 (`hand_swdl.txt`, 2026-10-15): `testmode`
**rc 1** — raw startup 600 vs 601, "the startup GPON ioctl streams agree with the expected-difference ledger" FAILS, the
other 11 checks pass. Before #622 (the paragraph's numbers below) it was the ledgered fix entry's mutant: On r604 PPTP (`--feed
prefix`, master 9653bcda's daemon, the final code): unmutated **rc 0** (raw startup 608 vs 607, equal with the ledger; 18
table reads masked; 0 / 209 replies, 0 frames' ioctls, 1313 fields); `testmode` **rc 1** (the fix entry ABSENT: stock2 1
/ ours 1; the startup differs); `drop:0x80040478` (FIO_GPE_OMCI_MT_ENABLE_SET) **rc 1** (startup 607 vs 606: only in
stock2 `GPE_OMCI_MT_ENABLE_SET in=ffffffff`).

## PHASE 3b — OUR omcid made to behave like stock2's over the whole corpus (2026-10-14/15, the #375 parity branch)

The PHASE 2 table is the BEFORE (master 9653bcda's daemon). AFTER (DATA: the parity branch's final daemon, master 4db1249b
merged — the dynamic libuci/libubus omcid — every usable recording and the live end state, `--ours --readback --then-reset`,
each run inside `port_scoping/scripts/host_guard.sh`, guard log empty; 2026-10-15):

| recording | frames | replies differ | frames' ioctls differ | teardown stock2 / ours | state at last pop / after shutdown | stock2 vs recording: replies differ (UNEXPLAINED) | rc |
|---|---|---|---|---|---|---|---|
| 10-02_r604_tester2_pptp_2h | 284 | 0 | 0 | 235/235 equal | 82/82 equal · 82/82 equal | 2 (0) | 1 |
| 10-02_r604_tester2_veip | 275 | 0 | 0 | 235/235 equal | 18/18 equal · 18/18 equal | 18 (0) | 1 |
| 10-02_r604_wacke_pptp | 256 | 0 | 0 | 235/235 equal | 13/13 equal · 13/13 equal | 1 (0) | 1 |
| 10-02_r604_wacke_veip | 263 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 |
| 10-03_r605_pedro-live | 497 | 0 | 0 | 235/235 equal | 78/78 equal · 78/78 equal | 8 (0) | 1 |
| 10-05_r614_wacke_pptp | 275 | 0 | 0 | 235/235 equal | 13/13 equal · 13/13 equal | 1 (0) | 1 |
| 10-05_r614_wacke_veip | 265 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 |
| 10-07_r621_wacke_pptp | 255 | 0 | 0 | 235/235 equal | 13/13 equal · 13/13 equal | 1 (0) | 1 |
| 10-07_r621_wacke_veip | 269 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 |
| 10-11_anime4000_veip_2 | 429 | 0 | 0 | 235/235 equal | 185/185 equal · 185/185 equal | 9 (0) | 1 |
| 10-11_wacke_tr069 | 269 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 |
| 10-11_wacke_tr069_run2 | 265 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 |
| 10-12_fs_r647 | 1576 | 0 | 0 | 235/235 equal | 90/90 equal · 90/90 equal | 294 (0) | 1 |
| 10-13_anime4000_veip_multivlan | 857 | 0 | 0 | 235/235 equal | 121/121 equal · 121/121 equal | 63 (0) | 1 |
| live | 1112 | 0 | 0 | 235/235 equal | 78/78 equal · 78/78 equal | 406 (0) | 1 |

(frames = every fed request incl. the readback / mibcompare Gets and the `--then-reset` MIB reset + Get; "differ" after
the ledger. The stock2-vs-recording column is the environment — fixtures, the tester's MIB patches, lib_hook rewrites,
counters the fake driver does not count — and stays classified: 0 UNEXPLAINED. rc 1 on a recording = that column alone.)

**Re-run on master f2b4d9ee (2026-10-15; all four whole-binary coverage slices merged — 46 CLI commands, the rx FIFO behind `pe`, the PLOAM-state O7/O5 handling, ME 133 power shedding):** the same 15 runs, `--ours --readback --then-reset`, inside host_guard (guard log empty) — ours vs stock2 **0 of 7887 replies and 0 frames' ioctls differ on every session, teardown 235/235**; the stock2-vs-recording column is identical to the table above (0 UNEXPLAINED). Runner: a copy of the parity runner pointed at the main tree (session scratch `parity_master/run1.sh`).

**Every divergence the corpus, the differential fuzzer's reproducers and cli_xdiff showed, and its verdict** (FIXED = ours
now does what stock2 does, its VA cited at the site; EXPECTED = an OMCID-FIX row in `port_scoping/omcid_build/OMCID_FIXES.md`
+ a narrow ledger entry; HARNESS = the instrument was wrong — each model change shown to move stock2-vs-recording only the
right way, its UNEXPLAINED count 0 before and after):

| divergence | verdict | stock2 | unit test |
|---|---|---|---|
| Set T-CONT (262) → ours 1 (the stateless model: no T-CONT free / matching) | HARNESS — the driver model keeps T-CONTs, GEM ports, indexed tables (`omcidev_core.h`) | 0x441ca8 walk | t_qos_tcont |
| Create 272 drove GPE_CFG_GET + SET | FIXED — a Create runs the class init only (272's is trace-only) | 0x416f04, create worker 0x429c00 | t_gal |
| Set 272: ours applied the OLT's max GEM payload (GET + SET; anime4000's OLT sends 48) | FIXED — a successful GPE_CFG_GET ends it; the hardware keeps octrlg_init's 0xfff; OMCID-FIX(gal cfg get fail) for the failed-GET path | 0x43b050 / `beqz` 0x43b076; mod_onu 0x5a8a4 | t_gal, t_xp_set_unchanged |
| Create 268: the second validate's ONU-G / serial reads | FIXED | 0x429ca6 / 0x40b06a, 0x417998 | t_gemctp |
| Create 268 out-of-range port id / direction accepted | FIXED — stock2's default_me_validate generated (`gen_validate.py`) and run before the class's own | 0x42a980, 0x417948 | t_xp_validate_composite |
| ME 266 bridge direction; Create 266 on a missing CTP → ours 1 | FIXED (direction_set; 266's own validate: the CTP lookup → 3 + 0x8000) | 0x43b2dc, 0x41740c | t_xp_gemiwtp_bridge_direction, t_xp_validate_composite |
| Get 281 / VEIP 171 / the 277 getters / 267 + 341 gpix | FIXED | 0x41bed0, map 30, 0x422d00 / 0x440654, map 19 @0x43bb26 | omcid_test_mcast, t_qos_*, omcid_test_pm |
| Set with unchanged values drove the update | FIXED — is_data_updated false → 0, no driver call | 0x40b04c-0x40b056 | t_xp_set_unchanged |
| the 25-byte Get budget (ME 46 0xff00: ours 9, stock2 0 with the mask trimmed) | FIXED — the walk stops at the first misfit | 0x429b50 | t_xp_get_budget |
| teardown at MIB reset / SIGTERM (252 vs 275 calls on cli_xdiff's script) | FIXED — every class's teardown in its shutdown hook (one generic Delete); ME 310's ZTE clear | 0x42a928 / 0x40c188 / 0x40c2f0; 0x41f0b2 → 0x443d48 → 0x44650c | t_xp_generic_delete, t_mc_310 |
| the OLT's retransmission (same TCI): stock2 resends the cached answer | FIXED — the two-slot cache; OMCID-FIX(no busy drop) | 0x409dc8, 0x409a84, 0x40c704 | t_xp_retx |
| PM default-update thresholds (51 / 135 at Create, changed Sets) | FIXED + OMCID-FIX(pm update thr uninit) (ledger `pm-update-thr-uninit`) | 0x42ab70 | omcid_test_pm |
| PM thresholds applied at every PM Create | EXPECTED — OMCID-FIX(pm thr at create) (ledger `pm-thr-at-create`) | — | omcid_test_pm |
| Get of an OMCC-gated attribute (ONU-G 10 / 11) → ours 0 | FIXED — record+1624 invalid mask → 1 | 0x40c91a | t_eq_onu_g_get |
| 84 / 310 / 311 Create without the bridge port → ours 1 | FIXED — mib_me_find's -11 → 3 | 0x429d4a | t_mc_310 |
| ONU data's MIB data sync Set stored as sent | FIXED — stored, then counted (255 → 1) | 0x409a72 | t_xp_datasync_set |
| extended Get replies lacked the optional / execution masks | FIXED | 0x42a6a6-0x42a6c8 | t_xp_get_precheck |
| Set: absent / not-supported / read-only attribute → ours 3; short content → ours 3 | FIXED — the shared Set front: 9 + exec = mask + opt = ~mask & not-supported; the unpack's failure → 1; extended content < 2 → 1 / length 1 | 0x42a154, 0x429e5a-0x429efe, 0x40a9d4 @0x429f1e, 0x42a1ea | t_xp_set_front |
| Get: invalid attribute past the budget → ours 0; not-supported attributes (268 attrs 6 / 8, the live MIB) → ours 0; extended content < 2 | FIXED — the pre-check over every requested attribute; N → exec without the invalid mask → 9; → 1 / length 1 | 0x429630, 0x40ac94, 0x429ba2, 0x42a5bc | t_xp_get_precheck |
| Get of an OMCC-gated table attribute (310 attr 6 at -o 160) | FIXED → 1 | 0x429656 | t_xp_get_precheck |
| ME 46 / every class with getters: one whole-ME read per requested attribute | FIXED | 0x429aec → 0x40acc0 → 0x40ab28 | t_xp_mbcd_get_reads, omcid_test_pm (341 reads ×4) |
| Get all alarms mode 1: stock2 reads each ARC ME through its getters | FIXED | 0x41ffd8 → 0x40ad70 | (difffuzz `GetAllAlarms_s0_o0`) |
| AVC value read from the stored image | FIXED — through me_attr_get (getters first; its error → no AVC) | 0x40a1aa / 0x40a1f4 | (cli_xdiff `meads 11 257 12 01`) |
| Create 65528 instance ≠ 0 → ours 1; stock2 validates first, then SEGFAULTS in its shutdown | FIXED (validate first; the init's -12 → 3) + OMCID-FIX(loopdet create inst) | 0x427edc, 0x427dd4 | omcid_test_loopdet |
| Create 267 without its CTP: stock2's shutdown resets the GTC counters | FIXED; its GEM reset of index 0 stays OMCID-FIX(gem pmhd reset index) | 0x418084 → 0x43ba40 | t_xp_gem_pmhd_failed_create |
| a validate flag outside the set-by-create mask: stock2's init fails (-7 → 1) WITH the shutdown | FIXED | 0x42ae2c, 0x40b06e | t_xp_validate_* |
| ANI-G attr 14 0x8000 vs 0x0000 | EXPECTED — OMCID-FIX(tx level no power) (ledger) | — | — |
| an accepted extended Test: stock2's response unwritten (length 0 / residue) | EXPECTED — OMCID-FIX(test ext len) | 0x410cf8-0x410d2c | t_xp_test_ext_len |
| a failed `mec 310`: stock2 writes LAN-port rows at a never-set index | EXPECTED — OMCID-FIX(msc lan uninit) (cli_xdiff MSCLAN) | 0x41f11e-0x41f1e0 | — |
| the Test result's 1-s timer reads land in the neighbouring frame | HARNESS — `timer_block_shift`, `drop_pending`, TIMER_SETTLE | — | test_omci_encode.py |
| stock2's 900-ms action wait dropped answers under qemu (r605 k209 / k210) | HARNESS — `--action-timeout` (`ats 30000` to both daemons) | — | — |
| a table SET's nil word / an indexed COP table's | HARNESS — `table-set-nil-unread` widened (the driver never reads it) | PE 0x317d4, COP 0x3309c / 0x4f614 → 0x4f360 | test_omci_encode.py |

The live end state's whole-MIB comparison against the unit: ours 1598 / 1821 values equal, 3 Gets refused — stock2's
exactly the same (PHASE 2 had ours 1617 / 1839 against stock2's 1599 / 1821). The 38 differential-fuzzer reproducers
(`tools/omcid_fuzz/repro/difffuzz/`, 5 of them added as acceptance tests of these fixes) replay with rc 0, four classified
`fix:`. cli_xdiff, every script with `--ioctl --teardown`: 0 steps differ beyond its named classes (SIGTERM 235 = 235,
the teardown script's 275 = 275).

### Hand-written feeds (`--hand-file`): ME 53 PPTP POTS UNI and the ZTE ME 65282 (2026-10-15, the last DEFERRED groups)

No tester session creates ME 65282 and none touches ME 53 (DATA: `grep` over `port_scoping/tester_logs/*/run-omci_trace*`),
so `hand_zte_pots.txt` (38 frames with `--then-reset`) drives them on a voice template (`alu_voice_1g_8q.ini`: ME 53
0x0601 / 0x0602 beside UNI-G 0x0601 / 0x0602): Get / Set (ARC, lock, unlock, shutting down = 2, 3, the feed voltage, a
read-only attribute) / Test / Delete of ME 53, UNI-G lock + unlock; a MAC bridge + bridge port + ME 309 + ME 310, then ME
65282 Create (control 2, two rows) / Get / Sets (n 0, control 1, the same again, control 0, control 2 + n 1) / two refused
Creates / Delete / Create again, ME 310 Delete. A Create / Set of 65282 waits TIMER_SETTLE (its 1-s refresh of every ME 310).
Results (DATA, `--ours`, inside host_guard, guard log empty), each run 12 passed / 0 failed:

| run | replies differ | frames' ioctls differ | teardown | what it exercised (stock2's own replies / calls) |
|---|---|---|---|---|
| `--omcc 160` | 0 / 38 | 0 | 234 = 234 | Set admin 2 -> 3 / exec 0x8000 (no OMCC 0x300) |
| `--omcc 162` | 0 / 38 | 0 | 234 = 234 | Set admin 2 -> 0, then Get admin -> 1 (the pots_sd thread 0x4226d8); the ZTE leg with a stateless ext-VLAN: n 0 / control 1 SET, n > 0 -> "Too many VLAN translations" |
| `--omcc 162 --ext-vlan-state` (master's stateful ext-VLAN model, no fixture) | 0 / 38 | 0 | 234 = 234 | the same ZTE SET (idx 1, 4 rules) on both — after the merge of master df3bc474 |
| `--omcc 162 --ior … --in-cap 1044` | 0 / 38 | 0 | 234 = 234 | the ZTE DS translation 0x4438f0 SET in full: 2 rows x 2 entries -> rules 000c8002/01ffe002/000c9004/01fff004 80000000, treatments 00020c89 0600000f / 00022349 0600000f / … 0200000f, 4 valid rules — the values the unit test derived by hand |

### Hand-written feed: an OLT software download + ME 158 remote debug (`hand_swdl.txt`, TASKS #622, 2026-10-15)

`hand_swdl.txt` is GENERATED (`python3 tools/omcid_exec_diff/gen_hand_swdl.py > tools/omcid_exec_diff/hand_swdl.txt`): Gets
of ME 7 0 / 1, a Start of instance 1 (window 4, a 200-byte MIPS uImage: magic, arch 5, a name, the version at size − 142),
7 Download Sections in windows of 4 — AR CLEAR inside a window (`20-`: no reply expected, none may come), AR set on each
window's last —, End, the re-sent End, a Get, Activate, two Gets, Commit, a Get, then ME 158: a Set of a harmless command (`echo
omci-test`; never a harmful one: stock2 runs it, `tools/test_payload_check.py`), Gets of the format and of the reply table's size, a Set of the read-only format. 22 frames, the default
template. THE DOWNLOAD MODEL (`omcidev_core.h`, oracle-cited): `FIO_ONU_TEST_MODE_SET "omci_download_enable=1"` (both
daemons issue it at start: stock2's row 6, ours's PRETEND) switches the model's download test mode on; in it every AR = 0
Download Section popped from the FIFO is KEPT by the driver (7.5.1 `onu_gpe_omci_handle` @0x2a0b8: appended to the window
buffer and never queued for the daemon — the runner sees it consumed) and the AR = 1 section closes the window — the buffer
is published in `/proc/driver/onu/gpe_omci_dl_data` (the proc reader anon@0x4b834) and the section is queued; a Start
resets it and empties the file; a section out of order, too short or past 0x2010 bytes latches the window empty (W425 §1.1). Result (DATA, `--ours build/mips/omcid_xdiff --noreply-wait 2`,
inside host_guard, guard log empty; 2026-10-15): **12 passed / 0 failed** — startup 600 = 600 calls (the test-mode row on
both), every fed request answered except the AR-clear ones (22 / 22), 0 replies and 0 frames' ioctls differ WITH the
ledger, teardown 228 = 228, driver state equal; the ledger's hits: `swdl-store-resent-end` 1, `swdl-pretend-activate` 1,
`swdl-pretend-commit` 1, `remote-debug-reply-table` 1, `swdl-pretend-me7-get` 4. stock2's End logs "open flashinfo file
error" (its store fails on our kernel); ours's Activate logs that the re-registration could not be started (no config_onu
in the chroot) and its capture "NOT kept: MemAvailable unknown" (no /proc/meminfo in the chroot) — the download, the
check and the pretence run regardless.

**`hand_swdl_cramfs.txt`** (W850, 2026-10-22; `gen_hand_swdl.py --cramfs`): the same 21-frame download with the image a 156-byte
BIG-ENDIAN cramfs (`/etc/sys.cfg` `SWVER=HX-CRAM-000001`, one zlib block) — only reader 2 can give its version, and the chroot never
keeps a copy (no `/proc/meminfo`: "MemAvailable unknown"), so the feed is the memory rule's REFUSED case through the real daemon and
driver model. Result (DATA, `--ours` master c495181e `--ours-b` W850, `--rules shipped --a-inputs files --b-inputs files --b-ledger
n2.5 --uci iopmask=0`, inside host_guard): the start-up stream (608 = 608), every frame's ioctls, the teardown (236 = 236) and the
driver state EQUAL; **7 of 21 replies differ, every one the fix** — the re-sent End `01` → `00` (stored), Activate `03` → `00`, Commit
`03` → `00`, and the four Gets of ME 7 after the End: 7/1 invalid with no version → valid `HX-CRAM-000001`, active / committed as the
pretence says (7/0 loses `active`). The ring, the counters, the end MIB and the renderings differ by the same replies. Master's End
line: "the bytes are not kept in RAM, so a cramfs cannot be read"; W850's: `SWVER "HX-CRAM-000001" (read as it arrived) … not kept`.
The same two builds on everything else (same flags, inside host_guard, guard log empty): the 14 tester sessions × {shipped,
vendor-on} **28 / 28 rc 0, 19 / 19 checks each** (0 replies and 0 frames' ioctls differ on every one; 5,362 frames per rule set) and
`hand_swdl.txt` (the uImage push) × 2 **rc 0, 17 / 17** — W850 changes nothing outside a cramfs push's answers.

## PHASE 3c — the corpus on master with OUR recipe triggers off (2026-10-22, W875, TASKS #651)

**Why a new table.** W874's corpus run on master gave 30 replies / 81 frames different in 13 sessions, every list starting at
the OLT-G Set. The cause was this harness. Stock2 runs bare, while OUR omcid (TASKS #632 N2.3 on, first commit b2771b91) ran
its own VLAN recipe at that Set: the fixture's gpon has `iopmask '1'`, and with no rule file the recipe came from the
compiled-in table. The recipe's ME 171 then came before the OLT's own Create and Sets (anime4000: Create 171 0x0101 → ours 7,
stock2 3 / 0; the Sets → ours 0, stock2 5). From W875 until TASKS #672 phase 2 ran OUR side with `gpon.onu.iopmask 0` by default
and checked it; since #672 our omcid has no recipe to switch off (W1011). Every difference, and the bisect:
`port_scoping/a4_specs/W875_exec_diff_recipe_off.md`.

**Result** (DATA: master eb63f13d's `omcid_xdiff` md5 `833ab491…`, this branch's harness, `--ours --readback --then-reset`
for the recordings, each feed's own flags for the hand feeds (README Invocation), every run inside host_guard with its
guard log empty; 2026-10-22). Every recording and hand feed has **0 replies and 0 frames' ioctls differ** beyond the ledger,
with the teardown and the driver state equal. The ledger's new entry `msc-lan-uninit` (`OMCID-FIX(msc lan uninit)`) acted on
sudo's B alone: 4 stock2 calls at k16 and the model row they left, at the last pop and after the shutdown. The
stock2-vs-recording column is the environment: UNEXPLAINED only on recordings that were already UNEXPLAINED at W874, the
same counts (the four r599 reports and sudo's B / C are mid-session; daniil run2 1). The "W874" column is the same daemon
with the fixture's `iopmask 1`.

| recording / feed | frames | replies differ | frames' ioctls differ | teardown | state at last pop / after shutdown | stock2 vs recording: replies differ (UNEXPLAINED) | W874 (iopmask 1) | rc |
|---|---|---|---|---|---|---|---|---|
| 2026-10-01_r599_tester2_pptp | 129 | 0 | 0 | 235/235 equal | 3/3 equal · 3/3 equal | 113 (83) | 0 / 0 | 1 |
| 2026-10-01_r599_tester2_veip | 129 | 0 | 0 | 235/235 equal | 3/3 equal · 3/3 equal | 116 (96) | 0 / 0 | 1 |
| 2026-10-01_r599_wacke_pptp | 151 | 0 | 0 | 235/235 equal | 3/3 equal · 3/3 equal | 123 (107) | 0 / 0 | 1 |
| 2026-10-01_r599_wacke_veip | 147 | 0 | 0 | 235/235 equal | 3/3 equal · 3/3 equal | 115 (105) | 0 / 0 | 1 |
| 2026-10-02_r604_tester2_pptp_2h | 284 | 0 | 0 | 235/235 equal | 82/82 equal · 82/82 equal | 205 (0) | 0 / 0 | 1 |
| 2026-10-02_r604_tester2_veip | 275 | 0 | 0 | 235/235 equal | 18/18 equal · 18/18 equal | 18 (0) | 0 / 0 | 1 |
| 2026-10-02_r604_wacke_pptp | 256 | 0 | 0 | 235/235 equal | 13/13 equal · 13/13 equal | 1 (0) | 0 / 4 | 1 |
| 2026-10-02_r604_wacke_veip | 263 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 / 2 | 0 |
| 2026-10-03_r605_pedro-live | 497 | 0 | 0 | 235/235 equal | 78/78 equal · 78/78 equal | 8 (0) | 0 / 0 | 1 |
| 2026-10-05_r614_wacke_pptp | 275 | 0 | 0 | 235/235 equal | 13/13 equal · 13/13 equal | 1 (0) | 0 / 4 | 1 |
| 2026-10-05_r614_wacke_veip | 265 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 / 2 | 0 |
| 2026-10-07_r621_wacke_pptp | 255 | 0 | 0 | 235/235 equal | 13/13 equal · 13/13 equal | 1 (0) | 0 / 4 | 1 |
| 2026-10-07_r621_wacke_veip | 269 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 / 2 | 0 |
| 2026-10-11_anime4000_veip_2 | 429 | 0 | 0 | 235/235 equal | 185/185 equal · 185/185 equal | 9 (0) | 2 / 3 | 1 |
| 2026-10-11_wacke_tr069 | 269 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 / 2 | 0 |
| 2026-10-11_wacke_tr069_run2 | 265 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 / 2 | 0 |
| 2026-10-12_fs_r647 | 1576 | 0 | 0 | 235/235 equal | 90/90 equal · 90/90 equal | 294 (0) | 0 / 0 | 1 |
| 2026-10-13_anime4000_veip_multivlan | 857 | 0 | 0 | 235/235 equal | 121/121 equal · 121/121 equal | 63 (0) | 19 / 32 | 1 |
| 2026-10-15_daniil_run1 | 292 | 0 | 0 | 235/235 equal | 82/82 equal · 82/82 equal | 8 (0) | 0 / 0 | 1 |
| 2026-10-15_daniil_run2 | 534 | 0 | 0 | 235/235 equal | 18/18 equal · 18/18 equal | 237 (1) | 0 / 0 | 1 |
| 2026-10-16_anime4000_veip_voip | 429 | 0 | 0 | 235/235 equal | 121/121 equal · 121/121 equal | 28 (0) | 9 / 21 | 1 |
| 2026-10-16_wacke_tr069_omcid | 266 | 0 | 0 | 235/235 equal | 11/11 equal · 11/11 equal | 0 (0) | 0 / 2 | 0 |
| 2026-10-17_anime4000_oltstick | 2127 | 0 | 0 | 235/235 equal | 1/1 equal · 1/1 equal | 2125 (0) | 0 / 0 | 1 |
| 2026-10-22_sudo_cig_B | 1887 | 0 | 0 | 235/235 equal | 3/3 equal · 3/3 equal | 569 (64) | 0 / 1 | 1 |
| 2026-10-22_sudo_cig_C | 1593 | 0 | 0 | 235/235 equal | 1/1 equal · 1/1 equal | 78 (64) | 0 / 0 | 1 |
| h_w874 | 1157 | 0 | 0 | 235/235 equal | 76/76 equal · 76/76 equal | - |  | 0 |
| h_mop | 189 | 0 | 0 | 237/237 equal | 1/1 equal · 1/1 equal | - |  | 0 |
| h_table | 52 | 0 | 0 | 285/285 equal | 72/72 equal · 72/72 equal | - |  | 0 |
| h_zte160 | 38 | 0 | 0 | 234/234 equal | 4/4 equal · 4/4 equal | - |  | 0 |
| h_zte162 | 38 | 0 | 0 | 234/234 equal | 4/4 equal · 4/4 equal | - |  | 0 |
| h_later160 | 22 | 0 | 0 | 256/256 equal | 6/6 equal · 6/6 equal | - |  | 0 |
| h_later162 | 22 | 0 | 0 | 256/256 equal | 6/6 equal · 6/6 equal | - |  | 0 |
| h_onug160 | 12 | 0 | 0 | 235/235 equal | 1/1 equal · 1/1 equal | - |  | 0 |
| h_onug162 | 12 | 0 | 0 | 235/235 equal | 1/1 equal · 1/1 equal | - |  | 0 |
| h_swdl | 22 | 0 | 0 | 235/235 equal | 1/1 equal · 1/1 equal | - |  | 0 |
| h_swdlc | 21 | 0 | 0 | 235/235 equal | 1/1 equal · 1/1 equal | - |  | 0 |

## THE CONFIG-CHANGE STEP (`--reload`, TASKS #620, 2026-10-16)

**What it proves.** OUR omcid's in-process reload + re-registration (DEVIATIONS §G "A Save & Apply reaches OUR omcid
IN-PROCESS") against what r653 did for the same setting: stop omcid, cycle the PON line from config_onu, start a new omcid.
Three sessions of OUR omcid configuring itself (no argv; `gpon.onu.mib_file` = `--mib`), on one feed:
- `rl_old` — the configuration as it is; at its SIGTERM exit the driver model writes its state (`/fix/state/persist` →
  `/out/state_persist.bin`, `omcidev_core.h` THE DRIVER STATE ACROSS A PROCESS);
- `rl_new` — the changed configuration from its start, ON the driver state rl_old left (`persist_in.bin`: mod_onu keeps its
  tables when omcid exits) and with the PON line already on (`/fix/state/line` = 1): r653's restart;
- `rl` — the configuration as it is, the feed, then the UCI edit + `ubus call omcid reload '{"by":"exec_diff"}'` through
  stock2's `/bin/ubus` (or SIGHUP, `--reload-via sighup`), the feed AGAIN (the OLT's re-provisioning), then a reload that
  changes nothing. The line flag is modelled (7.5.1's ctrl+0x1FD79 byte: SET stores `word != 0`, GET answers it).

**Checked:** the reply (`result` ok, `reregistered`, the key as a reason, `line` cycled, `mib` rebuilt), omcid.json
(`reregistrations.count` 1, `last.result` ok, `line` cycled), ONE syslog line naming the SAME pid, LINE_ENABLE_SET 0 then 1
through omcid's fd; THE ORDER (2026-10-17, TASKS #620's bench bug): no FIO_LAN_PORT_ENABLE / _DISABLE / _CFG_SET between that
SET 0 and SET 1, and the rebuilt ME 11's FIO_LAN_PORT_ENABLE after the SET 1 (the control: an empty window with no enable at all
proves nothing) — mod_onu refreshes a port's cached link status only with the line flag set (W795), so a LAN-port call inside the
window can leave the host link dead (r654 on the spare); the re-registration's driver calls = rl_old's SIGTERM teardown + rl_new's start-up up to
`RELOAD_LEDGER` (`line-cycle`: GET / SET 0 / GET / SET 1 / GET through omcid's fd — r653 used config_onu's CLI;
`host-link-exit`: the old process's exit re-enables the host link's LAN port — OMCID-FIX `host link at exit`), every entry
occurring; then every reply, every frame's driver calls, the SIGTERM teardown and the driver state at the last pop and after
the shutdown = rl_new's; the no-change reload issues no driver call and no re-registration; the CONTROL (can FAIL): the
re-registered replies differ from rl_old's (`omcc_version=162` changes ONU2-G's OMCC version).

**Results (DATA, 2026-10-16, inside host_guard, guard log never created):**
| feed | via | checks | the re-registration's calls vs teardown + start-up | after it: replies / frames' calls / teardown / state | control: replies vs rl_old |
|---|---|---|---|---|---|
| `--hand` (8 frames) | ubus | 20 passed, 0 failed | 800 vs 796 calls, 0 unexplained (line-cycle 5, host-link-exit 1) | 0 / 0 differ · 234 = 234 · equal | 2 of 8 differ |
| `--hand` | SIGHUP | 19 passed, 0 failed (no reply to check) | the same | the same | 2 of 8 differ |
| r614 PPTP recording (262 frames, `--lct`) | ubus | 22 passed, 1 failed — the failure is phase 1's stock2-vs-recording column (1 reply, 0 UNEXPLAINED: the environment class, unchanged) | 845 vs 841 calls, 0 unexplained | 0 / 0 differ · 279 = 279 · 15 = 15 / 13 = 13 lines | 178 of 262 differ |

**THE ORDER check (DATA, 2026-10-17, inside host_guard):** r654's omcid (HEAD 3233b0cd's source, which rebuilds byte for byte
the spare's shipped `/opt/lantiq/bin/omcid`, md5 a0a00d27…) FAILS it on `--hand --reload gpon.onu.omcc_version=162` — the switch-off
at call 1, the switch-on at call 793, 7 LAN-port calls between (the teardown's CFG_SET, the build's CFG_SETs and ENABLEs), none after
— 20 passed, 1 failed. The fixed order passes: the teardown's CFG_SET at call 11, the switch-off at 236, the switch-on at 238, every
ENABLE after it — `--hand` ubus 21/0, SIGHUP 20/0; the r614 PPTP recording (`--lct`, ubus) 33 passed, 1 failed — the failure
phase 1's stock2-vs-recording column as in the table below (1 reply, 0 UNEXPLAINED) — with the switch-off at call 281, the
switch-on at 283, 0 LAN-port calls between, 841 vs 845 calls 0 unexplained, 0 of 262 replies and 0 frames' calls different.

Before the driver persistence (the same r614 run, a FRESH model for rl_new): 4 one-sided table-0x43 SETs, 2 frames' calls and
the driver state (14 vs 15 lines) differed — the reference, not the re-registration, was wrong (above).

**Found by it:** the multicast core's start-up step was SKIPPED after the in-process MIB rebuild — its io lived in the state
the MIB build's `omci_mcc_reset` clears, so `omci_mcc_reinit` saw "not inited" (the exception queue 23 → 176 and the SCE
VLAN-unaware row only in the restarted process). Fixed (`omcid_mcc.c`: the io kept apart), pinned by omcid_test
(`rereg: the multicast exception queue is set again …`) and cli_mutants `rereg_mcc_io_forgotten`. And the harness's own
blind spot: without the persisted driver state a restarted process met a FRESH model, while the in-process rebuild met the
tables the old session's teardown left (DATA, r614 PPTP: the LAN-port table 0x43 entry keeps two words after the teardown) —
which a real restart meets too (mod_onu keeps them).

**Limits:** the ORDER check is a property of the call stream: the model does not implement mod_onu's line-gated link-status
cache (W795), so the host link's own fate is the spare bench's to show; one `--reload` set per run; the line flag is the only PLOAM effect modelled (no O-state, no OLT; the second feed
IS the re-provisioning); the env and the EEPROM are fixtures, so an identity / credential / LOID change cannot be exercised
here (omcid_test `t_rereg_cred` / `t_rl_plan` are their proof); the persisted state is the model's (T-CONTs, GEM ports, the
indexed tables, ext-VLAN), not mod_onu's whole state; rl_new's MCC / ubus / pipe are a fresh process's, rl's the kept ones.

## THE MIB BUILD FALLBACK (`--fallback`, TASKS #666, 2026-10-28)

**What it proves.** OMCID-FIX `mib build fallback` (port_scoping/omcid_build/OMCID_FIXES.md): a MIB that cannot be built from the
configuration never costs the module its host link. stock2 (and ours until #666) ended at "OMCI daemon initialize failed" BEFORE
omci_api_start, the step that makes the host link carry traffic; procd gave up after five respawns (W945 Q2: OMCC 128, every boot).
Four sessions of OUR omcid configuring itself on one feed, with `fallback_bad.ini` = the `--mib` template whose ONU-G line sets
attribute 5 to 1 (limit 0..0: -7 at that line):
- `fb_ref` — every `gpon.onu` option deleted: the shipped defaults (the reference for the fallback's answers);
- `fb_start` — `gpon.onu.mib_file` = the bad template from the start; after the feed a reload of the same settings, the feed again, then
  a reload of the good template;
- `fb_reload` — the good template; after the feed a reload of the bad one; the feed again;
- `fb_profile` (W1334 part M34) — the owner's PROFILE whose template is the bad one: a local profile document in /etc/omci-ng/models,
  its template inline (`mib_text`), named by `gpon.onu.persona` — a value only the class's validator refuses at the build, which the
  loader cannot judge (what the loader can judge, it refuses by name at the load: omcid_library.c, e.g. a class stated by a model's
  text and by its rows).

**Checked:** the start reaches the loop; omcid.json `mib_fallback` {start, defaults, the line, -7, the loader's message, OMCC 160} and the
running template the defaults'; ONE plain syslog line naming the OMCC version, the file, the line and the message; the start-up enables the
host link's LAN port and then the PON line (omci_api_start ran); every reply = `fb_ref`'s; the same settings reloaded: `refused`, no
re-registration, NO driver call, the reason in `last_reload.refused`; the good template reloaded: `ok`, re-registered, `mib_fallback` null,
its template running. The reload of the bad template: `refused`, re-registered, `mib` rebuilt, the reason in the reply, omcid alive;
`mib_fallback` {reload, previous}; ONE plain line; the step's LAN-port calls end with an ENABLE after the line's SET 1 and none inside the
line-off window; the second feed answered as the first. The profile's start: the loop; `mib_fallback` {start, defaults,
persona:x_fbprof, -7}; ONE plain line naming `persona:x_fbprof`; every reply = `fb_ref`'s.

**Results (DATA, 2026-10-28, inside host_guard):** `--hand --mib data_1g_8q.ini`: 16 passed, 0 failed (the hand feed, `--mib`
data_1g_8q_us1280_ds512.ini: 16 / 0 too). `make test-omcid-fallback-mutants` (fallback_mutants.py): control passes, 6 of 6 mutants caught
(no start fallback · no reload fallback · the reload falls back to the defaults instead of the previous configuration · the same refused
settings rebuilt at every reload · the record never cleared · the start's line not said). The same run's `--reload gpon.onu.omcc_version=128
--reload-only` (OMCID-FIX `omcc 80 and 81` on the real daemon): 21 passed, 0 failed; on a build WITHOUT that fix 6 failed (the reload
`refused`, the replies after it the previous MIB's — the fallback at work).
W1334 part M34 (2026-11-24, inside host_guard): with `fb_profile` 19 passed, 0 failed; `make test-omcid-fallback-mutants` 7 of 7
caught (+ the fallback off judged on the profile's start, `no_start_fallback_profile`).

**Limits:** the harness's driver model (the line flag is the only PLOAM effect); one refused-line shape (a refused attribute — a missing
file and an init_seq failure take the same path, undriven); the env and the EEPROM are fixtures.

## Records (in `<work>/<tag>/out/` and `--json`; `<tag>` = vendor, controls, mutant, ours, vendor2; `--reload`: rl_old, rl_new, rl)

- `ioctl.log` (both fronts, one grammar): `<seq> <dev> req=0x<req> size=<IOC_SIZE> len=<hdr.length>[ in=<hex>][ FAULT
  p_data=0x…| FAULT header]` · `<seq> onu req=0x800402c9 size=4 len=<n> EINVAL hdr=<e>,<l>,<p> (…)` · `<seq> <dev>
  WEDGED req=0x…` · `<seq> onu EVENT pop=<k> elem=<size> frame=<hex>[ FAULT p_data=0x…]` · `<seq> onu EVENT empty[ (no
  FIFO …)]` · `<seq> onu SEND len=<word> xlen=<hdr.length> msg=<hex>[ FAULT …]` · `<seq> <dev> cli verb=… text=[…]` ·
  `<seq> OPEN fd=<n> dev=<d>[ nonblock]` · once `<seq> SELECT-WAIT fds=… tmo=…` · ours only: once `<seq> BACKEND
  omcidev_wrap: …`. `seq` is global over all threads. A record written by a FORKED CHILD of the daemon ends ` CHILD`
  (its seq is its copy of the parent's counter). A typed `in=` is the bytes the caller passed, `min(IOC_SIZE,
  hdr.length)`; the comparator cuts it to size_in.
- `omci_tx.log`: `<k> <hex>` per send. `stublog`: every shell command (omcid's popen AND the usock server's system()).
- In `<work>`: `<recording>.rendered.txt` (a raw / mixed recording's text, the real decoder's rendering),
  `from_mib.recording.txt` / `from_mib+recording.txt` (`--from-mib`'s rebuilt session; it holds the unit's identity
  values — the work dir only, never the repository).
- `--json`: per session per frame the request, its encoder VERDICT / TRUST / byte sources, the reply, its decode, the
  comparison rows and their cause (`why`), other upstream messages, the frame's GPON ioctls; `readback` / `mibcompare`
  frames with their expected values; the startup list; `encoder` (snapshots and their positions, verdict and refusal
  counts, the proof, the tester's MIB patches); `vendor_diff_classes`, `vendor_mibcompare` / `ours_mibcompare`; with
  `--ours` `xdiff` (+ `startup_raw`, `periodic_totals`, `xdiff_control_pass` / `xdiff_control_fail`) and `ledger` (each
  entry's hits, each fix entry's outcome).
- `<tag>.stdout` (the `[omcia]` API trace), `<tag>.syslog` (`/dev/log`), `<tmp>/log/omcid_debug` (stock2's own log,
  `-d 0` = everything; `classify()` reads its `DRV ERR` / `SBC validation` lines), `<tag>.ubusd.out`, `<tag>.usock.out`.

## LIMITATIONS

- **Phase 2 compares the two daemons BARE** (TASKS #651): stock2 runs without lib_hook or vlan_injector, OUR omcid answers per
  G.988 (TASKS #672 Part 2: no rules engine, no recipe executor). What the donor's hook and recipes did to an OLT session is not
  modelled here. And the harness's clock is qemu's: a daemon timer that waits for MIB quiet fires long before a real OLT's
  provisioning is over.
- **qemu-user is not the kernel and the fixtures are not the driver.** Every typed read answers zeros unless a fixture
  exists (capability, portmap, LAN port 0 config are fixtures; GTC config, serial number, BOSA/optic reads are zeros —
  so omcid's GTC_CFG_SET / BOSA sets write back zeros where a unit writes back its own config). The ONU-G vendor id reads
  "SPGA" on stock2 (a string compiled into omcid — INFERENCE: its fallback for an all-zero serial). An answer that
  depends on live driver state is compared only where the recording fixes it, and against a fixture, not the driver.
- **The driver model keeps only T-CONTs, GEM ports and the INDEXED GPE tables** (phase 3b): the SEARCHED COP tables
  (hash / list: `TABLE_ENTRY_ADD/DELETE/SEARCH`, the short / long forwarding tables), the ext-VLAN / exception / meter /
  scheduler / queue objects and every other typed read stay stateless (fixture or zeros); a modelled reply's bytes
  beyond the copied-in input are zeros, not the per-file buffer's residue of the previous call; the PLOAM-assigned
  Alloc-IDs are inferred from the feed (the ONU-ID's default Alloc-ID in slot 31 is not modelled); a table entry's
  hardware-maintained bits (learning, aging) are not. The typed arm also leaves `hdr.length` as the caller passed it (the
  driver sets size_out or 0, 0x4c168/0x4c174); it answers ids the 7.5.1 tables do not have (the driver: −5/−3, 0x4c6a4 —
  flagged, not refused); a faulting copy copies nothing; the event-enable mask gates only bit 4 (OMCI) per fd; the optic
  device has no FIFO model.
- **The recording is OUR image's**: up to r650, stock2's omcid WITH our lib_hook and our omcid.sh MIB patches; from r651
  (OUR omcid replaced stock2's) OUR omcid. The harness runs the bare daemon on
  the unpatched template; a tester's patches are attributed (from his syslog) but not applied.
- **The encoder's sources** (PHASE 3): a TEXT recording never holds a Create's content, the values of 85 of the 99
  classes omcid defines, a Test's select byte or Synchronize time's time — they come from the tester's snapshot (the
  value omcid STORED, end state: SNAP only when no later write intervenes; STALE otherwise, e.g. fs_r647's 18 sessions),
  the standard (G988, assumptions), or zeros (ZERO, recorded). A snapshot taken over a window that a record falls into
  makes that record's values AMBIGUOUS (never SNAP). The four r599 reports start mid-session (`--last 256`, no MIB
  reset) and have no snapshot: not usable for stock2 vs the recording. RAW recordings need none of this.
- **`--from-mib`** rebuilds a session from history the ring still held when the document was built; a busy ME's history
  is capped (`history_total`), and requests on MEs a later MIB reset destroyed are only in `refused` if they failed.
- **Timing/threads**: the OLT side is serialised (lock-step); after each reply the feed waits for the driver traffic
  to go quiet (`--frame-quiet` 0.3 s, at most 3 s) so a frame's ioctls are attributed deterministically; the PM threads'
  timer-driven counter reads are taken out of the per-frame lists (`pm-poll-counter-reads`, totals reported). The
  startup quiet window (`--quiet 4`) is a heuristic.
- **Only the first 512 in-bytes of a typed request are recorded and compared** (the driver model's record, `omcidev_core.h`)
  unless `--in-cap N` (<= 1100) or `--ext-vlan-state` (which records 1100) raises it: a gpe_ext_vlan SET (1042 B) is compared up to rule 62 only — its TREATMENTS
  (bytes 528..1039) and its rule count (1040) are invisible at the default, for every group (2026-10-15, found while
  porting ZTE ME 65282; the corpus runs above used the default). `--in-cap 1044` on the hand feed below compared them whole;
  re-run so on r605_pedro-live (41 ext-VLAN SETs in stock2's frames, all now compared whole) and anime4000_veip_multivlan
  (none): still 0 replies / 0 frames' ioctls differ (DATA, 2026-10-15).
- **Uninitialised bytes**: in-payloads are cut to size_in and string tails masked; bytes INSIDE size_in that the driver
  provably never reads are masked by an oracle-cited ledger entry (`table-get-data-unread`: a GET's data area for the
  tables read by index; `table-read-data-unread`: a COP table READ's; `table-set-nil-unread`: word 3 of a PE / indexed COP
  table SET); anything else uninitialised shows as a
  stock2-vs-stock2 difference.
- **The mutation controls are template-specific**: `lanport` changes a PPTP session (191-192 replies), NOT a VEIP one;
  `capability` changed nothing on VEIP, `portmap` stops stock2's init; `committed` (the U-Boot env) works on both. A
  control that cannot fail on a recording fails the run — it is never skipped.
- **stock2 is not perfectly deterministic under qemu**: its PE 67 worker after Create ME 310 (anime4000: 1 frame, one GET
  / SET pair more or less) and, once in 104 sessions, a lost OLT-G Set reply (the fork). The pass control reports them;
  nothing hides them.
- **The periodic counter reads are compared as run totals only**, so a Get current data's own counter reads are not
  compared per frame either (the live end state: stock2 14969 TMU counter reads vs ours 10764 — visible only as totals).
- **rc 2 for ours** conflates "the harness could not observe ours" with "ours stops before its loop" by design: read
  the startup diff printed before the exit — it is the finding.
- The usock server's `system()` and omcid's `popen()` share one stub log; the AF_UNIX helpers run in their own user
  namespaces (one per process), the netns is the daemon's alone.

## OPEN

1. **The rest of the driver's state** (phase 3b keeps T-CONTs, GEM ports and the indexed tables): the searched COP
   tables (the forwarding tables' ADD / DELETE / SEARCH), meters and queues — and the per-file buffer's residue in a reply.
   The ext-VLAN objects (`FIO_GPE_EXT_VLAN_GET/SET`) are kept OPT-IN since 2026-10-15 (`--ext-vlan-state`, also in
   cli_xdiff; `omcidev_core.h` "THE EXT-VLAN STATE": SET stored per index, GET answers it — the round trip is INFERENCE,
   gpe_ext_vlan_set 0x33584 / _get 0x31e00 not decoded field by field). Without it every entry reads free, so every ME 171
   gets index 0 and a session's SECOND ME 171 fails on the model ("Key 0 … already mapped for id type 39") — the #604
   decode needed it. Every result in this README was measured WITHOUT it; switching it on for the corpus is a re-baseline
   (one session measured with it, 2026-10-15: Wacke's run2 `--ours --then-reset` — 254 frames, 0 replies and 0 frames'
   ioctls differ, teardown 235 = 235, the state equal, rc 0).
   THE CHIP STATE (W961, TASKS #672; OPT-IN: only when `/fix/state/chip` exists in the chroot — the corpus runner
   `omci-utils-ng/tools/corpus/corpus_run.py` creates it, this harness's own runs never do, so every result here is unchanged):
   the COP rows `gpe_ext_vlan_set` and `gpe_vlan_tagging_filter_create` / `_delete` write, every TABLE_ENTRY_SET / WRITE row, the
   T-CONTs and GEM ports kept as the GPE tables a later `gpetr` / `gpevtfg` reads back (`omng vlan_hw`'s walk); a sentinel Get
   dumps them (`omcidev_core.h` "THE CHIP STATE", its oracle citations at the site).
2. **Reproduce the tester's MIB**: run the real `omcid.sh` MIB patch under the tester's `gpon` config before starting
   stock2's omcid (`port_scoping/scripts/mib_slot_check.py` already runs it under qemu); then the `the tester's MIB
   patches` classes become comparisons.
3. **Raw recordings from testers** (see "What a tester should run"): a raw dump taken right after provisioning holds
   every Create's content, which today only a snapshot supplies.
4. **More fixtures from STOCK captures**: GTC config/serial, the BOSA/optic reads, LAN ports 1-3, `onu_line_enable`.
5. **Whether a real kernel sees stock2's forked child's TOD-sync calls** (Findings): settle it from stock2's code (the
   fork site) — it decides whether `stock2-child-tod-sync` is noise or a call ours must make twice.
6. **Gate it** (a `make` target / bless clause): ours now passes every full session (PHASE 3b, 2026-10-15); `test-omcid-xdiff-encode` (host only) is
   the encoder's gate candidate (orchestrator's call; not in TOOL_TESTS).

## FINDINGS for other tools (both FIXED 2026-10-13 by the orchestrator)

- `tools/vendor_exec_diff/fakedev.c` `open()`/`close()` (and the non-GPON `ioctl()` passthrough) returned the raw
  `-errno` and never set `errno`; they now return -1 and set the caller's uClibc `errno`, as omcidev.c does.
- fakedev wrote its typed reply into `p_data` for `_IOW` requests too; it now replies only to a READ direction. This
  UNMASKED a vendor leak: `optic config_apply` sends uninitialised stack into `bosa_tx_cfg.current_threshold_high/low`
  (+0x1e/+0x20) — residue that was always 0 while fakedev zeroed every caller buffer — so `bosa_tx_cfg` joined
  `cases/optic.py` `DIRTY_STRUCTS` (DEVIATIONS §G). Full `make test-vendor-exec-diff`: 1493 passed before and after,
  verdict set identical.

## TOOLS.md entry

- `omci-utils-ng` omcid exec-diff (TASKS #375; phase 1 2026-10-13, phase 2 + 3 2026-10-14) — *does stock2's omcid answer a real OLT session the way the real unit did, and does OUR omcid answer and drive the driver the way stock2's does — over the WHOLE session, provisioning included?* `python3 omci-utils-ng/tools/omcid_exec_diff/omcid_exec_diff.py --stock2 unpacked/stock2/rootfs --cc <cross gcc> (--recording <tester run-omci_trace.scrubbed.txt | an omci_trace --raw dump> | --from-mib <mib.json> [--recording …] | --hand | --hand-file FRAMES.txt) --lct [--mib T] [--omcc N] [--ior REQ[.IDX]=HEX] [--in-cap N] [--readback] [--mibcompare] [--ours omci-utils-ng/build/mips/omcid_xdiff [--ours-mutant testmode|drop:0xREQ]] [--controls [--mutant lanport|committed]] [--feed all|prefix] [--then-reset] [--action-timeout MS] [--json OUT]` (ours built by `make -C omci-utils-ng omcid-xdiff-bin`; the encoder alone: `omci_encode.py --corpus port_scoping/tester_logs`; its proof `make -C omci-utils-ng test-omcid-xdiff-encode`) — both daemons in a qemu chroot on ONE oracle-cited fake driver (`omcidev_core.h`), stock2's via DT_NEEDED injection, ours via `--wrap`; lock-step feed of EVERY downstream request: a TEXT recording is ENCODED (`omci_encode.py`: rp_parse's per-bit known mask + omcid's own ME table; the bytes the text lacks — every Create's content, the values of 85 of 99 classes — from the tester's MIB snapshot when valid (no later write), else the standard / a recorded substitution / zeros, each byte's source and the frame's verdict kept; proved decoder(encoder(line)) == line on all 6818 corpus requests and encoder(decoder(frame)) == frame on 1124 synthetic ones, baseline and extended), a RAW one is fed verbatim, `--from-mib` rebuilds the provisioning from a mib.json's history; compared: every reply vs the recording (each difference CLASSIFIED: lib_hook / encoder fill / cascade / environment — 0 UNEXPLAINED on every usable recording and the live unit's), `--readback` the daemon's stored values vs the snapshot (2461 / 2461), `--mibcompare` the whole MIB, and ours vs stock2 — startup streams, replies, each frame's ioctls, the SIGTERM teardown's calls and the driver state the model holds at the last frame and after the shutdown (`--then-reset`: a MIB reset + Get after the feed, compared the same way; `--action-timeout`: `ats` to both daemons, stock2's 900-ms action wait drops answers under qemu) — through an EXPECTED-DIFFERENCE LEDGER (each entry an OMCID-FIX marker or a stock2 VA, matched by request id + byte range — or, `action-reply` (#622), by class + action + a reply byte span; `fix` entries asserted (none left since #622); `--ours-mutant` proves a NEW difference still fails). rc 0 / 1 / 2. Result 2026-10-15 (the #375 parity branch, master 4db1249b merged — the dynamic omcid; `--then-reset`, inside host_guard): on all 14 usable tester sessions AND the live unit's end state, ours vs stock2 — 0 replies and 0 frames' ioctls differ (ledgered), the SIGTERM teardown 235 = 235 calls, the driver state equal at the last frame and after the shutdown; the live whole-MIB comparison 1598 / 1821 on both; stock2 vs the recordings 0 UNEXPLAINED (README PHASE 3b; the BEFORE, master 9653bcda: Set T-CONT → ours 1 on 12 of 14 sessions, PHASE 2). `--hand-file` feeds frames written by hand (`TCI ACTION CLASS INSTANCE [HEX]`; a line `pause S` waits S s of real time after the frame before it (W878 + W879, one mechanism) — how a feed reaches a timeout: W878's `omci-utils-ng/tools/omcid_exec_diff/hand_w878_tblcopy.txt`, GENERATED by `omci-utils-ng/tools/omcid_exec_diff/gen_hand_w878.py`, holds table copies of misc and non-misc classes at once in the 5-slot store, then sleeps past the copies' 60 s): `omci-utils-ng/tools/omcid_exec_diff/hand_zte_pots.txt` drives ME 53 and the ZTE ME 65282, which no recording reaches — 0 / 38 replies and 0 frames' ioctls differ at OMCC 160, 162 and 162 with ext-VLAN fixtures + `--in-cap 1044` (2026-10-15). `omci-utils-ng/tools/omcid_exec_diff/hand_swdl.txt` (GENERATED by `gen_hand_swdl.py`; an ACTION ending in `-` = AR clear, no reply expected) drives an OLT software download of ME 7 through the fake driver's port of 7.5.1's download accumulator (`FIO_ONU_TEST_MODE_SET`, AR = 0 sections kept by the driver, the window in `/proc/driver/onu/gpe_omci_dl_data`) plus ME 158 remote-debug Sets / Gets — 12 passed, 0 / 22 replies and 0 frames' ioctls differ WITH the ledger's five `action-reply` entries (TASKS #622, 2026-10-15: the re-sent End, Activate, Commit and ME 7 Gets of our PRETEND mode; ME 158's empty reply table). **Limits:** only the first 512 in-bytes of a typed request are recorded and compared unless `--in-cap` (an ext-VLAN SET's treatments and rule count are invisible at the default); fixtures are not the driver — the model keeps T-CONTs, GEM ports and the indexed GPE tables only (searched COP tables, ext-VLAN objects, meters, queues stay stateless: stock2 logs one `DRV ERR`, Create ME 310 on r605 / live), typed reads zero unless captured; the recording is post-lib_hook and post-omcid.sh-patch (attributed from the tester's syslog, not applied); SNAP values are what the tester's omcid STORED, STALE ones a later session's; the four r599 reports are unusable (mid-session, no snapshot); stock2 itself is nondeterministic in one place (anime4000: a PE 67 worker, 1 frame) and lost the OLT-G Set reply in 1 of 104 sessions; the counter-read poll is compared as run totals only; ~1.5-2 min per daemon session of ~250 frames, fs_r647 ~12 min. NOT gated. **Reach for it when** you need to know what stock2's omcid answers or issues for an OLT session, or how far OUR omcid is from it on provisioning (#375).
