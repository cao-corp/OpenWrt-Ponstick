#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""agent_test.py — the agent API (`omng agent`, TASKS #669; design port_scoping/a4_specs/W947_agent_api_design.md) under qemu, in
the IMAGE's root (tools/image_box.py): our omng bound over the image's /usr/sbin/omng, the image's ucode / busybox / uci, the
write verbs' agent.uc and the assistant's fixes.uc from THIS tree.

    agent_test.py --omng build/mips/omng --rootfs <image root> [--only GROUP,…] [--stop-at-first] [-v]
    agent_test.py --omng build/mips/omng --rootfs <image root> --mutants --plan build/mips/omng.plan [--cost-file F] [--only GROUP,…]

Every case runs in a sandbox root /w inside the box (OMNG_AGENT_ROOT=/w): its /etc/config, /etc/omci-ng, /var/run/omci-ng, a
FAKE /proc (/w/proc/uptime the test's clock, /w/proc/<pid>/comm = "omcid" the test's omcid), the flash ID door, and fake
fw_printenv / fw_setenv / config_onu / init script that keep an env file and log every call. No ubusd runs: every write must
work with omcid, omci_ngd and ubus down — the timer's own independence is the point.

GROUPS
  read        help (text, topic, json, unknown topic rc 2; the guide's switch-off, ssh copy-off, status-while-off and HTTP
              password lines), status (off: rc 0, history listed; its text: HTTP off with the API), every other verb off ->
              rc 5, state on a fixture tree, get (uci with the key table's facts, key: — an option the registry lacks is
              effect none / unknown with its note, mgmt_vlan's declared side effect —, doc: with its monotonic age_s, file:,
              "(not set)" vs "" (set, empty), a clear-on-read file and a clear-on-read driver verb need --read-clears rc 3, a
              setter verb refused), history. W1098: pon.rx_dbm from the assistant's source (sfp_i2c DDM, else the monitor's
              RSSI; never the stale live_now.json) with rx_source; get doc:NAME by the help doc.NAME name (doc:events refused
              naming doc:ngd_events; a non-file document's source; an unknown name); doc:live's sample_age_s and why
  events      Micallan's r660 recording (2026-10-27, the MIB-reset loop): mib_reset + refused events, a refused burst coalesced;
              paging with --max / the cursor (no event twice, none skipped), a cursor of another boot -> boot_changed; --wait
              returns within 2 s of a new event and empty at its bound; trace. W1098 (TASKS #702, W1094's outside agent): trace
              pages below 400 KB (every held record once), --from-ms; every loss said from the sources' counters, --since 0 too
              (lost[]{kind,source,dropped,from_t_ms}: the rings, ploam_msg, the recording, an omcid's predecessors); ploam_msg =
              the PLOAM messages (Deactivate_ONU-ID from ploam_kept); each event / record's wall = the clock's wall - (now - t);
              omcid_start at omcid.json start.mono_ms whatever its rewrites; drop = a drops.json record's summary
  live        W1098 (item 9): `omng agent live`, the minute history through omci_ngd's `live` method (a ucode fake of its paging)
              with watch false: the last hour by default, --since 0 = every sample once across pages, --from-ms, --metrics, 24 h
              of 61 metrics paged below 400 KB, the text form, two starts / a bad moment rc 2, no omci_ngd rc 7
  readclears  the applet's read-effect lists (agent.c) == pon_watch.c's own refusals (PROC_NEVER, LATCH_ONLY, CLEAR_ON_READ,
              READ_EFFECT_RANGE): read from pon_watch.c, never a copy
  trial       try / dry-run / confirm / revert E<n> / extend / join / experiment-open / unchanged / changed-since / --force /
              a list change; the journal's states; agent.json validated against the schema (status_check.py) and stripped in
              both modes; an invented option = effect none, said, still applied, closed no-effect; mgmt_vlan's dry run shows
              network.mgmt; history while open (OPEN, its change) and after (old -> new, who closed it, verdict undecided)
  attempts    TASKS #679, the agent's calls of THE attempt rule (fixes.uc attempt_gate; one ledger with the assistant): the
              cool-down holds a try, a do and a person's revert while the previous attempt has no verdict, and lets the revert of
              a change the OLT refused go at once (the verdict read from events.json + omci_stats.json, stored); 4 accepted /
              2 refused -> rc 3 attempt-limit on try and do, 1 refused warns; a live change is no attempt
  ask         TASKS #678: every refusal needing the owner's consent (the four doors through try, its dry run and run; the three
              attempt limits through try, its dry run, do and revert) says: ask the owner, the door table's ASK sentence, then
              the flag — and every ASK row is reached
  credrevert  TASKS #679 (c): a credential trial reverts at the OLT's first refusal (the timer reads O2 after O3-O5), the
              verdict stored on its attempt; another option's trial does not; a refusal state found at the timer's start does not
  cooldown    TASKS #679 (b): the timer's deadline revert waits for the apply's verdict (held past the deadline, reverted at
              10 min; reverted at the deadline once the OLT accepted it)
  doors       env changes: an ordinary variable = a trial (the checker's findings its note); every boot-selecting variable and
              value refused in try and its run behind the slot door; goi_config -> door goi_config, the old value stored; `run`
              door scan vectors by EFFECT (positive and negative); `do` has no slot action and takes no door
  chipdoor    the chip door: chip_write switched on and each a0_* value while it is on (where sfp_i2c.json chip_write.supported)
              need --accept-one-way=chip, nothing set without it; supported false = ordinary settings; off / empty / the value in
              place = no door; no status = the door; run's scan; the safety topic lists it
  crash       the writer stopped at each journal step (OMNG_AGENT_TEST_STOP) then `omng agent boot` -> the old values, byte for
              byte; revert-failed resolved by the boot
  timer       W945's omcc 128 crash loop: try omcc_version=128, omcid dies (no ubus, no network) -> the timer reverts within its
              bound and omcid is started again; deadline; --keep-if-held (held -> kept); heartbeat; a killed timer's successor
              resumes from the journal
  timerterm   procd's SIGTERM ends the timer with its pid file (one box command: the box has its own PID namespace)
  timerloop   TASKS #712, the shapes of Laz's r674 E1 / E2 (a line ALREADY in a MIB-reset loop, the change that stops it): the
              loop's resets in the first 15 s and the re-registration's own burst of 4 never revert it (verdict settling; a person
              closing it then gets too-short), then better once the old rate would have brought 2 resets; a change that STARTS a
              loop on a quiet line is worse (reverted, why says so) after it settled, never for its own burst; a loop that goes
              on is `same`, never reverted early; the change's omcid restart moves the settle point (its burst is its own);
              TASKS #889 c: a recording that keeps only a loop's last 3 cycles gives a RATE over its span (the loop ended:
              better, kept by --keep-if-held at the deadline; the loop goes on: same, reverted there), and omcid's in-process
              re-registration moves the settle point past the O5 seen before it went down (its burst after the real first O5
              is its own: held)
  agentev    events: one `kind` per event (a ring's own is `type`); an agent event's t_ms the same on reads 2 s apart; the
              started event stays after the close, a cursor never re-delivers it, joined / closed / done each their own event;
              report: "the experiments are in it" only with pon_watch.json pack_agent 1 (0, absent, nothing recorded: said)
  boot        an unannounced reboot reverts; an announced one (--across-reboot + do reboot) is kept for ONE boot, the next reverts
  foreign     a journal (open and kept) of another module (its flash ID and its calibration) is moved aside, never applied, the
              env and config untouched; W1032 F7: no flash ID but the calibration (or the journal's own goi_config change) proves it
              this module's -> reverted; neither readable -> try warns, the boot moves it aside; a journal whose unit.salt is not
              hex (a..f written as ':'..'?') proves nothing -> moved aside (W1355: the old decoder read it as this module's)
  creds       no credential value (serial, PLOAM password, LOID pair, goi_config canaries) in history.jsonl or agent.json, with
              and without consent; the stripped report keeps none either
  rpcd        the rpcd object omci.agent run by the image's ucode: page (prompt with the address, ≤ 6 lines, the guide's path,
              history while off), `run` while off = code off, `run -- echo one two` gets exactly its argv (W1001 F1: --json
              was appended after the `--`), a caller word with shell syntax stays a word (no command runs), an argument list
              refused; W1098: an answer over 512 KiB = code too-large with its size (never the empty result [0])
  plan        config_onu boot's plan: step A first in `early`
  auth        W1007: the HTTP door's own login follows the switch (sandbox): off = none; on = a 32-hex token in a 0600 file, ONE
              rpcd login omci-agent (its SHA-512 crypt hash, checked with OpenSSL; ACL omci-agent-token), a stale empty-password
              login of the user removed, the user's old sessions ended (fake ubus); again = nothing changes; a lost token file = a
              new token; off = login, token and the user's sessions gone, root's kept
  login       W1007: the same against the IMAGE's real ubusd + rpcd (this tree's ACL + plugin bound over the image's): the token
              logs in; the session may call omci.agent's verbs and NOT page / luci.gpon / file exec / uci write; a wrong or empty
              password refused; switched off -> the session destroyed, the token refused
  idle        W1007: omci_agent.main.idle_off with no agent call switches the API off (an agent call restarts the count; status
              login.off_in_s counts down); the login removed, the service reloaded
  issue       W1007: `omng agent issue` — every part of the draft, no credential / identity value / note / run word / token in
              it, the report attached only from a no-consent logger, the issue page's new-issue URL, --kind feature, usage errors
  tokenleak   W1007: the token in no file of the sandbox, no verb's output, no stripped agent.json (positive control: the page's
              prompt carries it); pon_watch.c's `uci show` list names no rpcd / omci_agent
  reach       W1007 item 4 + W1037: status's "API reachable from" (text) / reach (json) off the LIVE firewall — rulesets of fw4's
              shape loaded into this host's nftables in a private network namespace and listed by nft (-j) itself: live, not
              loaded, a change not loaded (configuration_differs), a conditional accept (some sources), another table's input
              filter; the configuration's model only when no live ruleset is readable (said so)
  effects     W1032 F1-F3 (W1037): a door holds on every route to its EFFECT — bootdelay < 0 / malformed (the checker's
              finding codes, co_uboot.c's own), a checker that cannot judge, pp_reset, unit_env reset --go, the calibration import
              through gpon.goi.* (its derived goi_config change restored by the revert after config_onu's import), a pending
              import (any gpon commit, any run), config_onu update; omci_agent.* refused in try and run (the owner's switch)
  envfail     W1032 F4: a failed env read refuses run and try (nothing run, nothing written), get env: says unreadable, a revert
              over an unreadable env writes nothing (revert-failed; the kept record stays revertible)
  door        W1032 F5: the HTTP door — a write still running after its wait answers rc 8 running, goes on to its end (record,
              lock); a try signalled mid-write finishes (trial, timer, lock); the plugin's rc 143 = timeout
  join        W1032 F6 (probe 6): a failed --join leaves the trial with its timer running and started again
  privacy     W1032 F8: a person's revert --why / do --why only in the note: not in why, a log line, the reboot record, the
              stripped agent.json, the issue draft
  runlock     W1032 F9: run holds the lock (a try answers busy), keeps it fresh past the stale rule, releases it; two runs, two
              ids; the timer waits out four busy closes and reverts at the release
  bounds      W1032 F10-F12: a run's record over 32 KiB stays revertible; agent.json holds every journal entry within 60 KiB; a
              journal over 32 KiB is read by status, the timer and the boot step
  clock       W1032 F14: the heartbeat on the monotonic clock (a wall-clock jump reverts nothing; uptime with no call does)
  timero1     W1067 (TASKS #683): a trial whose line sits in O1 (no downstream sync) for 30 s reverts at once, its reason naming
              O1; 5 minutes in O2-O4 (a credential trial: the OLT's pace) do not; a trial applied in O1 that never synced is not
              reverted for it; a sync breaks the 30-s run; the safety topic says so
  (W1067 in read: state's services.list = one row per service of Wacke's and sudo's r674 Service Maps, derived here from the
   map — his tvlan 6<->47 on bp:0x0101 GEM 261 / Alloc-ID 517, not the multicast GEM 4095 —, stale / cut; the about topic
   says no rule file is read and that an older firmware's are removed at the upgrade (W1133: state's omcid.ignored_rules is
   gone with them — config_onu's migration table removes the files; its test is test-config_onu-migrate). In inspect: stdout_json =
   the whole output as strict JSON (17 near-misses null, the reply still JSON; 24 levels parsed, 25 not; over 192 KiB null;
   escaped bytes near the cap fit). In issue: the attachment's SHA-256 in the draft, attach.sha256 and the Attach line)
  ref         W1004 — a fresh reader of the reference (`omng agent help`, generated by src/agent/ref/gen_ref.py) answers from the TEXT
              alone: every verb's exit codes (== the code's, agent_ref_check.py; + rc 5 off / rc 2 bad option shown by the program),
              5 random options' effect class (== gpon_keys.h == the running `get key:`), 5 random documents' field unit (== the
              schema + its units), every member status / state / events / history / get / help reply (== the verb's out line);
              AGENT_REF_SEED picks the sample (default 1004)
  tracesel    TASKS #739 item 2: trace --class / --action (number or name) / --dir / --seq / --to-ms, --last N = the newest N
              matches, --raw (header + the decoder's own bytes, never masked), --summary (== the decoded records' counts), refusals
  wait        TASKS #739 item 3: wait --until O5 | provisioned | delivered[:S]: met at once, rc 9 at the timeout with the reading, the
              running omcid's Service Map only, WOKEN BY A UBUS EVENT (~1 s, before its 2-s poll), the poll as the fallback, the
              HTTP door's 25-s bound
  dryrun      TASKS #739 item 5: the dry run's diff and each change's effect class (== gpon_keys.h's effect, read here), nothing
              written; values in clear on the API, hidden in history
  profiletry  W1195 (W1189 §1.7), W1334 §5.6: try profile:NAME = gpon.onu.persona=NAME alone, every other option kept (NAME judged
              by the option validator: a name the library lacks refused naming its devices); the revert restores every option; the OLT
              before / after (Micallan's recording: the MIB resets of each window == the decoded records') in the revert's reply,
              history, agent.json (schema)
  profile     W1195 (W1189 §1.3, §1.7, §1.8): a row trial (a custom profile's policy / answer / fact lists) reverts to the EXACT old list;
              try profile:FILE = omng profile's check + the file installed + the base (the stand-in omng profile), the revert removes the file
              and restores every option, a crash mid-apply too (the boot step); the plan's refusal is the error, nothing written;
              a plan naming another package refused; a name installed already refused; the identity door as a VALUE rule on
              a custom profile's answer list (an ME 2 / 7 / 256 / 257 item added or removed: rc 3 without --accept-one-way=identity, its dry run
              needs it, a ME 350 row none); get profile: = persona.json persona verbatim + writer_running; the removed targets
              (persona: persona= answer:) rc 2 in try and get, and named by no agent source; EVERY `ex` line of help profile
              dry-run in the sandbox (rc 0, no flag missing)
  monitor     TASKS #739 item 7 (sandbox): telemetry answers while the API is off with no heartbeat (the documents' values, the
              newest minute sample); monitor_key on / token / rotate / off (a read-only rpcd login: no write list), refused through
              the HTTP door; status shows the switch, never the key; the monitor topic
  modelreport TASKS #871 (W1446 part RU): `model_report` answers while the API is off, no heartbeat; each field from its document
              (persona's model + fidelity, the OLT's maker / version, the hour in O5 from omci_ngd's ploam_state, the services,
              the requests summed by class and action); ready = an hour in O5 + internet delivered (and each why); a dead omcid's
              documents not taken; --original; NO planted identity value (serial, passwords, LOID, MAC, address, persona key,
              the OLT's version and equipment id) in the JSON or the text; validates, both strip modes keep it unchanged;
              --personal adds exactly the OLT's version and equipment id, which the strip without consent removes; members =
              the reference
  monitorlogin TASKS #739 item 7, the image's real rpcd: the monitoring session may call omci.monitor telemetry and NOT ONE other
              method of any object (every `ubus -v list` method through rpcd's own check), no uci, no file; off = destroyed
  safety766   W1264 (TASKS #766): pon_watch.main.collect_personal refused in try, its dry run and run (the owner's consent); try
              rebootdirect=1 refused naming do reboot; run -- omci_assist apply ID revertible (W1283: learnt from the assistant's
              ledger whatever the spelling; only the undo kept — revert runs omci_assist undo ID; an apply that recorded nothing:
              not); the start at boot (the /etc/rc.d links, any command: enable, rm), a local profile's removal and the
              OLT-image pretence's forget revertible; the reference's TV symptom names mc_vlan, start the undo and the action map
  runsave     W1024 + W1283 (TASKS #777 R4): run's rail by snapshot — config_onu factoryreset (every env variable it changed,
              /etc/config/gpon), uci commit, sed -i, a script writing U-Boot credentials: saved and restored byte for byte, a value
              changed since kept (partly); unit_env reset --go: its cancel only (the env marker = the program's record), with
              --other-slot the slot variables left (an erased slot never called valid again), a reset already pending: nothing;
              no credential value in history / agent.json (the saved change hidden, the command line's copy masked); echo: nothing
  runmask     W1433 part AU1: a credential typed in a command that did not land (a refused uci set, quoted in a shell line, an
              echo of fw_setenv NAME VALUE…, NAME=VALUE) is hidden in the history BY ITS KEY; a stored value typed in its other
              notation (the ASCII of the env's hex nPassword, the hex of a uci credential's ASCII, bare / upper / 0x,-separated)
              BY ITS TWIN; controls: a non-credential option (ploam_password_fmt) and goi_config (no credential: the
              'credential' filter) stay shown; the capture bounded (8 MiB printed: the run's directory never holds it, the last
              4096 bytes and the exit status as before); the command's own --timeout stops it; a boot word with an unclosed ${
              (a door for every name it could be, never a thrown regexp)
  inspect768  W1264 (TASKS #768 item 3): the plan forms through inspect accepted (flash_map copy / layout plan, backup --json --plan,
              flash_test plan, unit_env plan / calgate status / reset --plan / envtest --plan, slot_verify, profile import FILE --plan,
              omci_qos_prov, PROGRAM --help); the write forms, a plan without its plan word, a relative or ".." path refused rc 2
  profilestdin W1264 (TASKS #768 item 4): try profile:- = profile:FILE from standard input (installed, reverted, the scan's refusal,
              empty / over 480 KiB / twice refused, its private file removed), through rpcd's try method's stdin; stdin declared by
              the try method only
  tvtrial     W1264 (TASKS #766 item 2): a mc_vlan trial journals tv_side + TV at the apply; TV that stops while a channel is held
              reverts it at once (why, the olt report's tv sides); TV after the change = held, kept by --keep-if-held; no TV
              evidence = pending, reverted at the deadline despite --keep-if-held
  bounded     W1440 part TU: try --bounded — refusals before anything is written (over 120 s, under 30 s, --wait alone, with
              --keep-if-held / --across-reboot, a next-boot change, under 256 KiB of overlay; no timer = reverted at once); FIVE
              changes (set, unset, a list item out and one in, an absent option set) = ONE config change event; confirm / extend /
              join / do / run refused while open; the collector at deadline - 25 s, HUNG in the logger (TERM ignored): the deadline
              reverts all the same, its session killed, the archive CUT with the item in progress named; the settings after the
              revert equal to the saved ones by an independent parser of the file (list order, absent options); exactly one
              revert (a person's, a respawned timer, the boot step find nothing); a complete collection packed BEFORE the revert
              (eight items in order, the syslog from the trial's own line), --wait's verdict; the archive's 192 KiB bound cut
              from the bottom; a person's early revert = not-started; a boot inside the trial (before / after the collection)
              restores and marks the archive interrupted; the logger's plan through the allow rule (a poisoned plan, the image's
              real plan accepted by its own pon_watch); trial_collect.uc names no /proc/driver path; pon_watch.c no evidence path
--mutants --plan build/mips/omng.plan: each mutant of agent.uc / agent.c / ag_*.c / ag.h / lib/json/json.c (THE JSON reader, W1091)
/ omng_service.c / gpon_keys_facts.c / config_onu.c / cb_pure.c / rpcd/omci.agent / rpcd/omci-agent.json / GUIDE.md / the assistant's
fixes.uc and diagnose.uc must make a named check of its group fail. Through tools/mutlib.py (TASKS #834 part BLA): a C mutant is
omng's build with ONE changed file — mutlib.Plan re-runs, in a shadow of the tree, only the steps that file reaches (make's own
commands, from the plan make writes: build/mips/omng.plan), over the tree's own objects: no tree copy, no make in the row; the
others: a mutated copy handed to the sandboxes. Each mutant runs its group in a CHILD agent_test (--only GROUP --stop-at-first
and the mutated input: its own process, work dir and output), the mutants side by side in tools/test_slots.py's machine-wide pool;
a mutant's run ENDS at the first check that fails (mutlib.Decided: caught is decided there, the check is named), a mutant that is
not caught runs its whole group. One line per mutant in table order: `agent_mut: CAUGHT|SURVIVED|BROKEN|TIMEOUT NAME FILE NEW-TEXT …`.
A needle must occur exactly once in its file (BROKEN PROBE otherwise). --mutants --only GROUP,…: only the mutants those groups must
catch (a targeted run; make test-agent-mutants runs them all); MUTLIB_ONLY=NAME,… the named ones. The controls (mutlib):
MUTLIB_PLANT_SURVIVOR=1 (a no-op mutant, it must SURVIVE: rc 1) · =each (one no-op per group, every group run whole beside the
mutants: each must SURVIVE) · MUTLIB_PLANT_BROKEN=1 (a C mutant whose build fails: BROKEN, rc 2). --cost-file F: each mutant's
last run time (mutlib's cost_file: the dearest start first; the order alone, never a verdict; the recipe keeps it in build/scratch).
--only GROUP --stop-at-first: a group's run ends at its first failing check (a mutant's child run). The groups run CONCURRENTLY
through tools/test_slots.py's machine-wide pool (W1168), their output in GROUPS order; OMNG_TEST_SLOTS=1 runs them one by one
(the serial reference).
rc 0 PASS · 1 a check failed · 2 BROKEN PROBE (no image root, no qemu box, the omng given is not built, a group ran no check, the
host cannot list a ruleset in a private network namespace — group reach: unshare -rn + nft)
"""
import argparse, ctypes, hashlib, json, os, re, select, shlex, shutil, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
NG = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
TOP = os.path.dirname(NG)
sys.path.insert(0, os.path.join(NG, "tools"))
from image_box import ImageBox, BoxBroken, start_ubusd      # noqa: E402  (start_ubusd: THE ubusd start, W1286)
import test_slots                               # noqa: E402  (W1168: the groups run concurrently, in the machine-wide case pool)
import mutlib                                   # noqa: E402  (TASKS #834 part BLA: the mutants — plan rebuild, early stop, the pool)

AGENT = os.path.join(NG, "src/agent")
GUIDE = os.path.join(AGENT, "GUIDE.md")
SCHEMA = os.path.join(NG, "src/common/status_schema_v1.json")
STATUS_CHECK = os.path.join(NG, "src/common/status_check.py")
MICALLAN = os.path.join(TOP, "port_scoping/tester_logs/2026-10-27_r660_micallan/run-omci_trace.scrubbed.txt")
BOOT1 = "abcdef12-3456-7890-abcd-ef1234567890"
BOOT2 = "99887766-5544-3322-1100-ffeeddccbbaa"
UID = "0123456789abcdef"
CANARY = {"ploam": "CANPW12345", "serial": "CANA00C0FFEE", "loid": "CANARYLOID", "lpwd": "CANLPWD", "goi": "CANARYGOI"}


def big():
    try:
        cd = subprocess.run(["git", "-C", TOP, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                            capture_output=True, text=True, timeout=10).stdout.strip()
        return os.path.dirname(cd) if cd else TOP
    except (OSError, subprocess.SubprocessError):
        return TOP


PON_WATCH_C = os.path.join(big(), "openwrt-build/openwrt/package/gpon/gpon-pon-watch/src/pon_watch.c")


class Checks:
    """the checks of a run; out = a list: every line is kept there instead of printed (W1168: a group running beside others in
    the pool writes its lines in its own buffer, printed in GROUPS order when every group has ended)"""

    def __init__(self, verbose, out=None, stop=False):
        self.n = self.bad = 0
        self.fails = []
        self.groups = {}
        self.group = None
        self.v = verbose
        self.out = out
        self.stop = stop            # --stop-at-first (a mutant's run): the first failing check ends the group (mutlib.Decided)

    def say(self, line):
        if self.out is None:
            print(line)
        else:
            self.out.append(line)

    def __call__(self, ok, name, detail=""):
        self.n += 1
        self.groups[self.group] = self.groups.get(self.group, 0) + 1
        if not ok:
            self.bad += 1
            self.fails.append("%s:%s" % (self.group, name))
            self.say("  FAIL %s: %s %s" % (self.group, name, detail[:600]))
            if self.stop:
                raise mutlib.Decided(self.fails[-1])
        elif self.v:
            self.say("  ok   %s: %s" % (self.group, name))
        return ok


FAKE_FW_PRINTENV = r'''#!/bin/sh
E=/w/env.txt
echo "fw_printenv $*" >> /w/calls.log
[ -f $E ] || exit 1
if [ $# -eq 0 ]; then cat $E; exit 0; fi
for n in "$@"; do
	l=$(grep "^$n=" $E) || { echo "## Error: \"$n\" not defined" >&2; exit 1; }
	echo "$l"
done
'''
FAKE_FW_SETENV = r'''#!/bin/sh
E=/w/env.txt
echo "fw_setenv $*" >> /w/calls.log
n=$1; shift
touch $E
grep -v "^$n=" $E > $E.new
[ $# -gt 0 ] && echo "$n=$*" >> $E.new
mv $E.new $E
'''
# config_onu: uboot_check by /w/uboot_policy ("NAME ok|danger|refused|broken"), else co_uboot.c's bootdelay rule (cu_validate: an
# optional '-' and 1-6 digits, else error bootdelay_format; < 0 error bootdelay_negative; 0 danger bootdelay_zero; > 10 caution
# bootdelay_long — the codes and levels group effects checks against co_uboot.c), uboot_state, uboot_set (applies to env.txt),
# omcid_restart_process (omcid comes back: /w/proc/777)
FAKE_CONFIG_ONU = r'''#!/bin/sh
echo "config_onu $*" >> /w/calls.log
case "$1" in
uboot_check)
	l=$(head -n1 "$2"); n=${l%%=*}; val=; case "$l" in *=*) val=${l#*=};; esac
	v=$(grep "^$n " /w/uboot_policy 2>/dev/null | cut -d' ' -f2)
	case "$v" in danger) echo "finding danger boot_cmd"; echo danger; exit 4;; refused) echo "refused: $n is not a variable this page may write"; exit 2;;
	broken) exit 127;; esac
	if [ "$n" = bootdelay ] && [ -n "$val" ]; then
		d=${val#-}
		case "$d" in ''|*[!0-9]*) echo "finding error bootdelay_format"; echo "refused: the new values fail validation"; exit 2;; esac
		[ ${#d} -le 6 ] || { echo "finding error bootdelay_format"; echo "refused: the new values fail validation"; exit 2; }
		[ "$d" != "$val" ] && [ "$d" -ne 0 ] && { echo "finding error bootdelay_negative"; echo "refused: the new values fail validation"; exit 2; }
		[ "$d" -eq 0 ] && { echo "finding danger bootdelay_zero"; echo danger; exit 4; }
		[ "$d" -gt 10 ] && echo "finding caution bootdelay_long"
	fi
	echo ok; exit 0;;
uboot_state) echo '{"base":"0011aabb"}'; exit 0;;
uboot_set)
	[ "$3" = "0011aabb" ] || { echo "refused: base"; exit 2; }
	l=$(head -n1 "$2"); n=${l%%=*}
	E=/w/env.txt; touch $E; grep -v "^$n=" $E > $E.new
	case "$l" in *=*) echo "$l" >> $E.new;; esac
	mv $E.new $E; exit 0;;
omcid_restart_process)
	mkdir -p /w/proc/777; echo omcid > /w/proc/777/comm; exit 0;;
key_check)
	exec /usr/sbin/omng config_onu key_check;;
key_facts)
	# (W1334 part R4: the journal's option facts — the option table's own program, never the API's door)
	shift; exec /usr/sbin/omng config_onu key_facts "$@";;
service_state)
	# (W1334 part R4b: a service's state as procd sees it — the same reader, never the API's door)
	exec /usr/sbin/omng config_onu service_state "$2";;
factoryreset)
	# what config_onu.c cmd_factory_reset writes (W1024): the LCT address, the factory serial, a zero PLOAM password, the LOID
	# pair deleted, the EEPROM fields (sfp_i2c -s rewrites sfp_a0_low_128)
	E=/w/env.txt; grep -v -e '^ipaddr=' -e '^netmask=' -e '^gatewayip=' -e '^nSerial=' -e '^nPassword=' -e '^omci_loid=' \
		-e '^omci_lpwd=' -e '^sfp_a0_low_128=' $E > $E.new
	printf 'ipaddr=192.168.1.1\nnetmask=255.255.255.0\nnSerial=HWTC5EED1A2B\nnPassword=30303030303030303030\nsfp_a0_low_128=reset\n' >> $E.new
	mv $E.new $E
	# (W1036: the canonical store too — the identity options of /etc/config/gpon deleted)
	U="uci -c /w/etc/config -t /w/tmp/.uci"
	for o in nSerial ploam_password omci_loid omci_lpwd; do $U -q delete gpon.onu.$o; done; $U commit gpon; exit 0;;
esac
exit 0
'''
FAKE_INIT = r'''#!/bin/sh
echo "init $*" >> /w/calls.log
'''
GPON_CONFIG = """
config onu 'onu'
	option omcc_version '160'
	option nSerial 'HWTC12345678'
	option ploam_password '0000000000'
	option uvlan '10'
	list tvlan '2:41'

config ploam 'ploam'
"""


class TimerWatch:
    """TASKS #796: what the revert timer has OBSERVED, from its reads of the test's clock — inotify on the sandbox's /w/proc
    (IN_CLOSE_NOWRITE of `uptime`: a read ended) and /w/var/run/omci-ng (IN_CREATE / IN_DELETE of `assist.lock`: the shared
    lock every write takes, a close the timer runs included), one queue, in the order the kernel saw them. The timer reads the
    clock once per tick, before the line state (ag_timer.c: load, ag_uptime_ms, observe); a close it starts reads it too, inside
    the lock — those reads are not the timer's ticks and are not counted.
    WHY: the timer groups ordered their faked line states with bare sleeps (2 s for "the timer has seen this"). Under host load
    the timer's tick came after the next write: its first observation at the moved clock (--heartbeat: no time ever passed for it),
    or a state it never saw (W1337, W1341: a different check failed each run)."""
    IN_CLOSE_NOWRITE, IN_CREATE, IN_DELETE, IN_Q_OVERFLOW = 0x10, 0x100, 0x200, 0x4000
    _libc = ctypes.CDLL(None, use_errno=True)

    def __init__(self, w):
        self.fd = self._libc.inotify_init1(os.O_NONBLOCK | os.O_CLOEXEC)
        if self.fd < 0:
            raise OSError(ctypes.get_errno(), "inotify_init1")
        self.wd = {}
        for d, mask in (("proc", self.IN_CLOSE_NOWRITE), ("var/run/omci-ng", self.IN_CREATE | self.IN_DELETE)):
            wd = self._libc.inotify_add_watch(self.fd, os.path.join(w, d).encode(), mask)
            if wd < 0:
                raise OSError(ctypes.get_errno(), "inotify_add_watch " + d)
            self.wd[wd] = d
        self.locked = os.path.isdir(os.path.join(w, "var/run/omci-ng/assist.lock"))
        self.pidfile = os.path.join(w, "var/run/omci-ng/agent.timer.pid")
        self.overflow = False

    def _read(self, timeout):
        """the events that arrive within timeout s: the number of the timer's clock reads among them (lock state kept)"""
        if not select.select([self.fd], [], [], max(0.0, timeout))[0]:
            return 0
        try:
            b = os.read(self.fd, 65536)
        except BlockingIOError:
            return 0
        n, i = 0, 0
        while i + 16 <= len(b):
            wd, mask, _, ln = struct.unpack_from("iIII", b, i)
            name = b[i + 16:i + 16 + ln].split(b"\0", 1)[0]
            i += 16 + ln
            if mask & self.IN_Q_OVERFLOW:
                self.overflow = True
            elif self.wd.get(wd) == "proc" and name == b"uptime" and not self.locked:
                n += 1
            elif self.wd.get(wd) == "var/run/omci-ng" and name == b"assist.lock":
                self.locked = bool(mask & self.IN_CREATE)
        return n

    def ticks(self, n, timeout):
        """True once the timer has read its clock n times after this call, outside any close, and no close runs — or once it has
        ENDED (its pid file removed: it closed the trial; nothing is left to observe); False at the deadline (or when the event
        queue overflowed: nothing can be said then)"""
        while self._read(0):                    # (the reads before this call: their ticks may have begun before the write)
            pass
        got, end = 0, time.monotonic() + timeout
        while (got < n or self.locked) and not self.overflow:
            if not self.locked and not os.path.exists(self.pidfile):
                return True
            left = end - time.monotonic()
            if left <= 0:
                return False
            got += self._read(left)
        return not self.overflow

    def close(self):
        os.close(self.fd)


class Sbx:
    """one sandbox: an image box with our omng, and /w"""

    def __init__(self, a, enabled=True, assist_lib=None, agent_lib=None, binds=()):
        self.a = a
        # (config_onu is an applet of THIS omng: the sandbox's fake config_onu hands key_check — the option validator — to it. Never
        # bind a second file over the image's /usr/sbin/config_onu: it is a symlink to omng, and the bind would land on omng)
        self.box = ImageBox(a.rootfs, extra_binds=[(a.omng, "/usr/sbin/omng")] + list(binds), work=a.work)
        self.w = self.box.p("w")
        for d in ("etc/config", "etc/omci-ng", "etc/init.d", "var/run/omci-ng", "tmp", "usr/sbin", "usr/bin",
                  "usr/share/omci-ng/agent", "proc/sys/kernel/random",
                  "sys/kernel/debug/spi-falcon/flash_health", "agentlib", "assist"):
            os.makedirs(os.path.join(self.w, d), exist_ok=True)
        shutil.copy(getattr(a, "guide", None) or GUIDE, os.path.join(self.w, "usr/share/omci-ng/agent/GUIDE.md"))
        shutil.copy(agent_lib or a.agent_uc, os.path.join(self.w, "agentlib/agent.uc"))
        # (W1440 part TU: the bounded trial's collector, which agent.uc loads from beside itself)
        shutil.copy(getattr(a, "collect_uc", None) or os.path.join(AGENT, "trial_collect.uc"),
                    os.path.join(self.w, "agentlib/trial_collect.uc"))
        for f in assist_lib or a.assist_files:
            shutil.copy(f, os.path.join(self.w, "assist", os.path.basename(f)))
        self.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '%s'\n" % ("1" if enabled else "0"))
        self.put("etc/config/gpon", GPON_CONFIG)
        self.put("etc/config/pon_watch", "config pon_watch 'main'\n\toption collect_personal '0'\n")
        self.put("proc/uptime", "3000.00 100.00\n")
        self.put("proc/sys/kernel/random/boot_id", BOOT1 + "\n")
        self.put("sys/kernel/debug/spi-falcon/flash_health/unique_id", UID + "\n")
        self.put("env.txt", "bootdelay=3\ngoi_config=%s-old\nnSerial=HWTC12345678\n" % CANARY["goi"])
        self.put("calls.log", "")
        for n, t in (("usr/sbin/fw_printenv", FAKE_FW_PRINTENV), ("usr/sbin/fw_setenv", FAKE_FW_SETENV),
                     ("usr/sbin/reboot_unit_fake", "#!/bin/sh\necho \"reboot_unit $*\" >> /w/calls.log\n"),
                     ("usr/sbin/config_onu", FAKE_CONFIG_ONU), ("etc/init.d/omci_agent", FAKE_INIT)):
            self.put(n, t, 0o755)
        self.omcid(True)
        self.watch = None                   # (TimerWatch, made by the first observed(): only the timer groups need one)

    def put(self, rel, text, mode=None):
        """write a sandbox file ATOMICALLY (TASKS #796): a temporary file renamed over it, as /proc and the daemons' documents
        are written — a reader never sees it empty or half-written. (Truncated in place, /w/proc/uptime read empty: the timer's
        ag_uptime_ms then fell back to the host's monotonic clock, days ahead of the test's — a revert out of time.)
        The file's mode is kept unless one is given."""
        p = os.path.join(self.w, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if mode is None and os.path.exists(p):
            mode = os.stat(p).st_mode & 0o7777
        tmp = os.path.join(os.path.dirname(p), ".put.%s.%d" % (os.path.basename(p), os.getpid()))
        with open(tmp, "wb" if isinstance(text, bytes) else "w") as f:
            f.write(text)
        if mode is not None:
            os.chmod(tmp, mode)
        os.replace(tmp, p)
        return p

    def observed(self, ticks=1, timeout=None):
        """block until the revert timer has made `ticks` WHOLE observations after the test's last write — ticks + 2 reads of its
        clock (the first may be a tick that began before the write; the next ones run wholly after it; the last begins once the
        one before has ended, its close included) — and no close runs. False at the deadline (default 60 s, 5 s a tick beyond
        12): the timer stopped ticking. ticks=11: a tick that writes the verdict file (every 10th) has judged the new state"""
        if self.watch is None:
            self.watch = TimerWatch(self.w)
        return self.watch.ticks(ticks + 2, timeout or max(60, 5 * ticks))

    def get(self, rel):
        try:
            return open(os.path.join(self.w, rel), errors="replace").read()
        except OSError:
            return None

    def jget(self, rel):
        t = self.get(rel)
        try:
            return json.loads(t) if t else None
        except ValueError:
            return None

    def exists(self, rel):
        return os.path.exists(os.path.join(self.w, rel))

    def uptime(self, s):
        self.put("proc/uptime", "%.2f 100.00\n" % s)

    def omcid(self, on, pid=555):
        d = os.path.join(self.w, "proc/%d" % pid)
        if on:
            os.makedirs(d, exist_ok=True)
            self.put("proc/%d/comm" % pid, "omcid\n")
        else:
            shutil.rmtree(d, ignore_errors=True)
            shutil.rmtree(os.path.join(self.w, "proc/777"), ignore_errors=True)

    def env(self, extra=None):
        # OMNG_AGENT_REBOOT: never a real reboot from a sandbox (the fake only logs it)
        # OMNG_AGENT_STRICT_REPLY: a write verb's reply with a member its reference lacks is rc 6 internal (W1024, W1022 12)
        e = {"OMNG_AGENT_ROOT": "/w", "OMNG_AGENT_LIB": "/w/agentlib", "OMCI_ASSIST_LIB": "/w/assist",
             "OMNG_AGENT_SELF": "/usr/sbin/omng", "OMNG_AGENT_REBOOT": "/w/usr/sbin/reboot_unit_fake", "OMNG_AGENT_STRICT_REPLY": "1"}
        e.update(extra or {})
        return e

    def ag(self, *args, env=None, input=None, timeout=180):
        cmd = "/usr/sbin/omng agent " + " ".join(shlex.quote(x) for x in args)
        r = self.box.run(cmd, timeout=timeout, input=input, env=self.env(env))
        j = None
        try:
            j = json.loads(r.stdout) if "--json" in args and r.stdout.strip() else None
        except ValueError:
            j = None
        return r.returncode, r.stdout, r.stderr, j

    def sh(self, cmd, env=None, timeout=120):
        return self.box.run(cmd, timeout=timeout, env=self.env(env))

    def uci(self, key):
        r = self.sh("uci -c /w/etc/config -t /w/tmp/.uci -q get %s" % shlex.quote(key))
        return r.stdout.strip() if r.returncode == 0 else None

    def calls(self):
        return self.get("calls.log") or ""

    def close(self):
        if self.watch is not None:
            self.watch.close()
        self.box.close()


# W1288 (TASKS #702 item 6): the Connection assistant's OWN light stage on the sandbox (the tree's diagnose.uc, the image's ucode)
# — what state.pon.rx_dbm and telemetry's optic.rx_dbm must equal (W1094: state null while the assistant read -18.5 dBm)
ASSIST_LIGHT = r"""'use strict';
const D = loadfile(getenv('OMCI_ASSIST_LIB') + '/diagnose.uc')();
const d = D.run({ root: '/w' });
const l = filter(d.stages ?? [], (s) => s.id == 'light')[0];
print(sprintf('%J\n', l ? { rx_dbm: l.facts.rx_dbm, rx_source: l.facts.rx_source } : { error: d.error ?? 'no light stage' }));
"""


def rx_three(s):
    """(state's pon, telemetry's optic, the assistant's light facts) on the sandbox as it is"""
    _, _, _, js = s.ag("state", "--json")
    _, _, _, jt = s.ag("telemetry", "--json")
    s.put("assist_light.uc", ASSIST_LIGHT)
    r = s.sh("ucode /w/assist_light.uc")
    try:
        al = json.loads(r.stdout)
    except ValueError:
        al = {"error": (r.stdout + r.stderr)[:200]}
    st = ((js or {}).get("pon") or {})
    te = ((jt or {}).get("optic") or {})
    return ({"rx_dbm": st.get("rx_dbm"), "rx_source": st.get("rx_source")},
            {"rx_dbm": te.get("rx_dbm"), "rx_source": te.get("rx_source")}, al)


# ===================================================================================================================== groups
def g_read(a, C):
    s = Sbx(a, enabled=False)
    try:
        # W1004: the reference is index-first — `help` prints the preamble + one "topic bytes scope" line per topic, nothing else
        rc, out, err, _ = s.ag("help")
        C(rc == 0 and "Index (L: topic bytes scope)" in out and re.search(r"^verbs \d+ ", out, re.M) and "\n[" not in out,
          "help default: rc 0, the index only (preamble + topic lines)", "rc=%s %r" % (rc, out[:300]))
        idx = {m.group(1): int(m.group(2)) for m in re.finditer(r"^([a-z]\w*) (\d+) ", out, re.M)}
        rc, out, err, _ = s.ag("help", "safety")
        C(rc == 0 and out.startswith("[safety] ") and "goi_config" in out and "Index (L:" not in out and
          len(out.encode()) == idx.get("safety"), "help safety: that topic only, its size the index's", "%d vs %s" % (
              len(out.encode()), idx.get("safety")))
        rc, out, err, _ = s.ag("help", "exit,start")
        C(rc == 0 and out.startswith("[exit] ") and "\n[start] " in out, "help exit,start: both topics, in the order asked")
        rc, out, err, j = s.ag("help", "--json")
        rc_t, out_t, _, _ = s.ag("help")
        names = set(re.findall(r"^([a-z][\w.]*) \d+ ", (j or {}).get("text", ""), re.M))
        C(rc == 0 and j and j["ok"] and {"start", "verbs", "safety", "keys", "docs", "events", "assist", "diagnose", "http",
                                          "inspect"} <= names and j["enabled"] is False and "verbs" not in j and
          j.get("text") == out_t, "help --json: the index is the text (every topic, with its size), enabled false", out[:300])
        # W1024 (W1022 10): the index ONCE — no reply carries a topics[] copy of it; a topic fetch carries only its topic
        rc2, out2, _, j2 = s.ag("help", "verbs", "--json")
        rc3, out3, _, _ = s.ag("help", "verbs")
        C(rc2 == 0 and j2 and j2.get("text") == out3, "help TOPIC --json: text == the plain form, byte for byte")
        C(j and "topics" not in j and j2 and "topics" not in j2 and "Index (L:" not in j2.get("text", "") and
          len(json.dumps(j2)) - len(json.dumps(j2.get("text", ""))) < 300, "help --json: no topics[] copy of the index, in the "
          "index call or a topic fetch (a topic fetch = its text + an envelope under 300 bytes)",
          "%d vs %d" % (len(json.dumps(j2 or {})), len(json.dumps((j2 or {}).get("text", "")))))
        # W1024 (W1022 14, 15, 27, 33, 89, 03): the keys topic names who applies an option and its format, no source path; the
        # http topic gives the error codes an agent meets and lists only the methods its login may call
        T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
        krow = next((l for l in T.get("keys", []) if l.startswith("uci:gpon.onu.uvlan ")), "")
        C(krow.split()[1:] == ["live", "omcid", "DL", "uvlan", "router"] and not any(" ng/" in l or " pkg/" in l for l in T.get("keys", []))
          and any(l.startswith("uci:gpon.onu.uvlan The VLAN") for l in T.get("keys.meaning", [])),
          "reference: keys = target (as try takes it) effect owner flags form side (no source path; W1265: side), keys.meaning = "
          "what it means", krow)
        http = T.get("http", [])
        C(any(l.startswith("codes JSON-RPC error") and "-32700" in l and "-32002" in l for l in http) and
          any(l.startswith("codes result [N]") and "2 invalid argument" in l for l in http) and
          any(l.startswith("list |") for l in http) and
          not any(l.startswith("methods") and "page" in l.split(":", 1)[1].split() for l in http),
          "reference: the http topic's codes (JSON-RPC errors, ubus statuses), list, and no page among the methods", "\n".join(http)[-600:])
        rc, out, err, _ = s.ag("help", "nosuchtopic")
        C(rc == 2 and "no topic 'nosuchtopic'" in err and "doc.NAME" in err, "help: an unknown topic rc 2 naming the topics")
        rc, out, err, _ = s.ag("help", "--all", "verbs")
        C(rc == 2, "help: --all with a topic rc 2")
        rc, out, err, j = s.ag("status", "--json")
        C(rc == 0 and j and j["enabled"] is False and j["open"] is None and isinstance(j["history"], list), "status off: rc 0",
          out[:300])
        # W1002 (W1001 F10): the text while off — HTTP is not "yes" while the API is off, the way on names its package
        s.put("usr/share/rpcd/ucode/omci.agent", "// installed\n")
        rc, out, err, _ = s.ag("status")
        C(rc == 0 and "over HTTP: off with the API" in out and "over HTTP: yes" not in out and "uci commit omci_agent" in out,
          "status off (text): HTTP off with the API, the switch-on names uci commit omci_agent", out[:400])
        # W1002 (W1001 F8, F10): the guide says how to switch off, how to copy the report off over ssh, that status answers
        # while off (exit 0), and that the HTTP password is the root password
        rc, out, err, _ = s.ag("help", "--all")
        C(rc == 0 and "uci set omci_agent.main.enabled=0; uci commit omci_agent; /etc/init.d/omci_agent reload" in out and
          "ssh root@MODULE cat /tmp/pon_report.tgz > pon_report.tgz" in out, "guide: how to switch the API off; the report "
          "copied off over ssh", out[-600:])
        C("Switched off (exit 5)" not in out and "Answers while OFF (rc 0" in out and "root password" in out,
          "guide: status answers while off (exit 0); the HTTP password is the module's root password")
        for v in (["state"], ["events"], ["get", "uci:gpon"], ["history"], ["try", "uci:gpon.onu.uvlan=11"], ["revert"]):
            rc, out, err, _ = s.ag(*v)
            C(rc == 5 and "switched off" in err, "off: %s -> rc 5 with the way on" % v[0], "rc=%s %r" % (rc, err))
        rc, out, err, _ = s.ag("bogus")
        C(rc == 2 and "unknown verb" in err, "unknown verb rc 2")
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n")
        # a fixture tree: monitor (O5), omcid's document (pid alive), its Service Map
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}, "optic": {"los": False}}, "uptime_s": 1, "updated_s": 1}))
        s.put("var/run/omci-ng/omcid.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "omcid": {
            "start": {"kind": "boot"}, "omcc_version": {"value": 160}, "mib": {"template": "data_1g_8q.ini", "loaded": True,
                                                                                  "error": None},
            "mib_state": {"gen": 7, "me_count": 120, "resets": {"olt": 3}, "last_reset": {"mono_ms": 2000000, "by": "olt"}},
            "olt": {"vendor_id": "48575443", "known": True}, "reregistrations": {"count": 0}}, "uptime_s": 100, "updated_s": 2900}))
        rc, out, err, j = s.ag("state", "--json")
        ok = rc == 0 and j and j["pon"]["ploam"] == 5 and j["omcid"]["running"] and j["omcid"]["mib"]["resets_olt"] == 3 \
            and j["omcid"]["olt"]["vendor"] == "48575443" and j["unit"]["boot"] == BOOT1[:8] and j["agent"]["open"] is None
        C(ok, "state: ploam, omcid, its MIB and OLT from the documents", out[:600])
        C(rc == 0 and j and j["services"]["list"] is None and j["services"]["document"] is None,
          "state: no Service Map -> services.list null",
          json.dumps((j or {}).get("services")))
        rc, out, err, _ = s.ag("state")
        C(rc == 0 and "pon: ploam=5" in out, "state: the human form", out[:300])
        g_state_services(s, C)
        g_proc(s, C)
        # TASKS #702 item 6 (W1094: state.pon.rx_dbm null while the assistant read -18.5 dBm): ONE source, the assistant's —
        # sfp_i2c's DDM word (0.1 uW) from its running daemon, else the monitor's raw RSSI (mW = raw / 2^17); never live_now.json,
        # whose sample is a page session's last one when no page watches (here 16 h old, 21362 nW: it must not be read)
        s.put("proc/303/comm", "omci_ngd\n")
        s.put("var/run/omci-ng/live_now.json", json.dumps({"schema": "omci-ng/1", "tool": "live", "pid": 303, "uptime_s": 1,
              "updated_s": 2990, "live": {"seq": 2, "t": [1000, 2000], "m": {"optic.rx_nw": [10000, 21362]}}}))
        sfp = {"schema": "omci-ng/1", "tool": "sfp_i2c", "pid": 303, "uptime_s": 1, "updated_s": 2999,
               "sfp_i2c": {"ddm": {"raw": [9000, 33000, 6000, 3000, 141], "rx_mw": 0.0141}}}
        s.put("var/run/omci-ng/sfp_i2c.json", json.dumps(sfp))
        rc, out, err, j = s.ag("state", "--json")
        C(rc == 0 and j and j["pon"]["rx_dbm"] == -18.5 and j["pon"]["rx_source"] == "sfp_i2c",
          "state: pon.rx_dbm from sfp_i2c's DDM word (141 x 0.1 uW -> -18.5 dBm), the assistant's source", out[:600])
        three = [rx_three(s)]
        mon = json.loads(s.get("var/run/omci-ng/monitor.json"))
        mon["monitor"]["optic"]["rx_power_raw"] = 1854          # (W1094's monitor word: 1854 / 2^17 mW = -18.5 dBm)
        s.put("var/run/omci-ng/monitor.json", json.dumps(mon))
        for d4, want, src, why in ((1, -18.5, "monitor", "a DDM floor word (1): the monitor's RSSI"),
                                   (None, -18.5, "monitor", "no sfp_i2c document: the monitor's RSSI")):
            if d4 is None:
                os.unlink(os.path.join(s.w, "var/run/omci-ng/sfp_i2c.json"))
            else:
                sfp["sfp_i2c"]["ddm"]["raw"][4] = d4
                s.put("var/run/omci-ng/sfp_i2c.json", json.dumps(sfp))
            rc, out, err, j = s.ag("state", "--json")
            C(rc == 0 and j and j["pon"]["rx_dbm"] == want and j["pon"]["rx_source"] == src, "state: rx_dbm with %s" % why,
              json.dumps((j or {}).get("pon")))
            three.append(rx_three(s))
        mon["monitor"]["optic"]["rx_power_raw"] = 0
        s.put("var/run/omci-ng/monitor.json", json.dumps(mon))
        rc, out, err, j = s.ag("state", "--json")
        C(rc == 0 and j and j["pon"]["rx_dbm"] is None and j["pon"]["rx_source"] is None,
          "state: rx_dbm null when neither source measured (a raw 0 is no reading; live_now.json is never read)", out[:600])
        three.append(rx_three(s))
        # W1288: ONE rule — state, telemetry and the Connection assistant's own light stage answer the same in all four cases
        # (sfp_i2c's word, its floor word -> the monitor, no sfp_i2c -> the monitor, neither: null)
        C(len(three) == 4 and all(st == te == al for st, te, al in three) and three[0][2].get("rx_source") == "sfp_i2c" and
          three[3][2].get("rx_dbm", 0) is None,
          "state pon.rx_dbm == telemetry optic.rx_dbm == the assistant's light facts, in each of the 4 cases", json.dumps(three))
        del mon["monitor"]["optic"]["rx_power_raw"]
        s.put("var/run/omci-ng/monitor.json", json.dumps(mon))
        # TASKS #702 item 8: doc:live tells its SAMPLE's age (live.t, 1000 s ago here) beside age_s (10 s: re-published) and why
        rc, out, err, j = s.ag("get", "doc:live", "--json")
        lr = (j or {}).get("values", [{}])[0]
        C(rc == 0 and lr.get("age_s") == 10 and lr.get("sample_age_s") == 2998 and lr.get("writer_running") is True and
          "only while a LuCI page" in (lr.get("note") or "") and "omng agent live" in lr["note"],
          "get doc:live: sample_age_s (its newest sample, 2998 s) beside age_s 10, and the note says why and where the minutes are",
          json.dumps({k: lr.get(k) for k in ("age_s", "sample_age_s", "note")}))
        os.unlink(os.path.join(s.w, "var/run/omci-ng/live_now.json"))
        shutil.rmtree(os.path.join(s.w, "proc/303"))
        # TASKS #702 item 1: ONE name per document — the help doc.NAME topic's; a file name that is another's is refused naming it
        s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 1, "uptime_s": 1,
                                                        "updated_s": 1, "ngd_events": {"timeline": []}}))
        rc, out, err, j = s.ag("get", "doc:ngd_events", "--json")
        C(rc == 0 and j["values"][0].get("exists") is True and j["values"][0]["value"]["tool"] == "ngd_events",
          "get doc:ngd_events reads events.json (the topic's name is the document's name)", out[:300])
        rc, out, err, j = s.ag("get", "doc:events", "--json")
        C(rc == 2 and j and "doc:ngd_events" in (j["values"][0].get("error") or ""),
          "get doc:events: refused, naming doc:ngd_events", out[:300])
        rc, out, err, j = s.ag("get", "doc:qos_hw", "doc:live_slow", "doc:nosuchdoc", "--json")
        rows = {r["target"]: r for r in (j or {}).get("values", [])}
        C(rc == 0 and "omng qos_hw --json" in (rows.get("doc:qos_hw", {}).get("note") or "") and
          "omng agent live" in (rows.get("doc:live_slow", {}).get("note") or "") and
          "help docs" in (rows.get("doc:nosuchdoc", {}).get("note") or ""),
          "get doc: a document that is no file says where it comes from; an unknown name says so", json.dumps(rows)[:600])
        T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
        names = {l.split()[0] for l in T.get("docs", []) if l and not l.startswith(("L:", "units", "fields", "retired"))}
        topics = {k[4:] for k in T if k.startswith("doc.") and k != "doc.defs"}
        C(names and names == topics and {"ngd_events", "omci_ngd", "live"} <= names,
          "reference: the docs index names == the doc.NAME topics == get's names", "%s vs %s" % (sorted(names - topics),
                                                                                              sorted(topics - names)))
        # W1288 (item 1 held): every document the reference sends an agent to — doc:NAME or doc.NAME anywhere in it, the keys'
        # guide rows included — is one of those names (W1094's agent was sent to doc.ngd_events / doc.ngd by name)
        gtext = open(getattr(a, "guide", None) or GUIDE).read()
        said = set(re.findall(r"\bdoc[:.]([a-z][a-z_0-9]*)", gtext)) - {"defs"}
        C(said and not (said - names), "reference: every doc:NAME / doc.NAME it names is a document get reads",
          str(sorted(said - names)))
        # W1288 (item 2 held): a line that names a PLOAM MESSAGE and sends the agent to events names the kind that carries it
        # (ploam_msg; ploam is the O-states: W1094's agent read --kinds ploam for a Deactivate_ONU-ID and found none)
        msgs = set()      # (the compound names only: POPUP / REI / PST / Password are also a state's, a counter's, a word's)
        for l in T.get("terms", []):
            if l.startswith(("ploam.down ", "ploam.up ")):
                msgs |= {m for m in re.findall(r"\d+=([A-Za-z][A-Za-z_\-/]*)", l) if re.search(r"[_\-]", m)}
        bad = [l[:120] for l in gtext.splitlines() if "events --kinds" in l and "ploam_msg" not in l and
               any(re.search(r"(?<![A-Za-z_])%s(?![A-Za-z_])" % re.escape(m), l) for m in msgs)]
        C(len(msgs) >= 15 and not bad, "reference: every line naming a PLOAM message with events --kinds names ploam_msg (%d "
          "message names)" % len(msgs), json.dumps(bad[:3]))
        os.unlink(os.path.join(s.w, "var/run/omci-ng/events.json"))
        # W993 (W988 F3): the report's age is on the MONOTONIC clock (pon_watch.json pack_up vs /proc/uptime 3000), not the wall
        # clock — the file's mtime says 22,382 s ago (the unit's NTP step after the pack); the pack was 670 s ago
        s.put("proc/202/comm", "pon_watch\n")
        s.put("var/run/pon_watch.json", json.dumps({"pid": 202, "started_up": 30.0, "now_up": 2995.0, "pack_up": 2330.4,
                                                     "pack_seq": 3, "pack_kb": 40, "pack_fail": 0}))
        rp = s.put("tmp/pon_report.tgz", b"\x1f\x8b")
        os.utime(rp, (time.time() - 22382, time.time() - 22382))
        rc, out, err, j = s.ag("state", "--json")
        C(rc == 0 and j and j["logger"]["running"] is True and j["logger"]["pack_age_s"] == 670,
          "state: logger pack_age_s on the monotonic clock (670), not the wall clock's jump (22382)", out[:600])
        s.put("var/run/pon_watch.json", json.dumps({"pid": 202, "started_up": 2990.0, "now_up": 2995.0, "pack_up": -1.0,
                                                     "pack_seq": 0, "pack_kb": 0, "pack_fail": 0}))
        rc, out, err, j = s.ag("state", "--json")
        C(rc == 0 and j and j["logger"]["pack_age_s"] is None,
          "state: pack_age_s null while the running logger has not packed yet (an older file's age is unknown)", out[:600])
        os.unlink(rp)
        os.unlink(os.path.join(s.w, "var/run/pon_watch.json"))
        shutil.rmtree(os.path.join(s.w, "proc/202"))
        rc, out, err, j = s.ag("get", "uci:gpon.onu.omcc_version", "uci:gpon.onu.ploam_password", "key:gpon.onu.omcc_version",
                               "uci:gpon.onu.tvlan", "doc:omcid", "--json")
        vals = {v["target"]: v for v in (j or {}).get("values", [])}
        C(rc == 0 and vals.get("uci:gpon.onu.omcc_version", {}).get("value") == "160" and
          vals["uci:gpon.onu.omcc_version"]["key"]["effect"] == "reregister", "get uci: value + key facts", out[:500])
        C(vals.get("uci:gpon.onu.ploam_password", {}).get("value") == "0000000000" and
          vals["uci:gpon.onu.ploam_password"]["secret"] is True, "get uci: a credential in clear, marked secret (Q3)")
        C(vals.get("key:gpon.onu.omcc_version", {}).get("value", {}).get("owner") == "omcid", "get key: the owner")
        C(vals.get("uci:gpon.onu.tvlan", {}).get("value") == "2:41", "get uci: a list joined like uci get")
        C(vals.get("doc:omcid", {}).get("value", {}).get("tool") == "omcid", "get doc: the document")
        rc, out, err, j = s.ag("get", "file:/proc/driver/onu/gtc", "--json")
        C(rc == 3 and j and j["values"][0].get("needs") == "--read-clears", "get file: a clear-on-read file needs --read-clears",
          out[:300])
        rc, out, err, j = s.ag("get", "file:/proc/driver/onu/gtc", "--read-clears", "--json")
        C(rc == 0 and j["values"][0]["exists"] is False, "get file: with --read-clears it is read (absent here)", out[:300])
        rc, out, err, j = s.ag("get", "driver:onu", "gtcag", "--json")
        C(rc == 3 and j["values"][0].get("needs") == "--read-clears", "get driver: gtcag needs --read-clears", out[:300])
        rc, out, err, j = s.ag("get", "driver:onu", "onurg", "32", "0xBDC0010C", "--json")
        C(rc == 3, "get driver: a clear-on-read register read needs --read-clears", out[:300])
        rc, out, err, j = s.ag("get", "driver:onu", "gtccs", "--json")
        C(rc == 6 and "getter" in out, "get driver: a setter verb is refused", out[:300])
        rc, out, err, j = s.ag("get", "bogus:x", "--json")
        C(rc == 2, "get: an unknown target kind rc 2")
        rc, out, err, j = s.ag("history", "--json")
        C(rc == 0 and j["entries"] == [] and j.get("open") is None, "history: empty (and nothing open)")
        # W1002 (W1001 F3): an option the registry does not know is SAID — effect none (gpon: no program reads it) or unknown
        # (a package outside the registry) — never a guess; mgmt_vlan's declared side effect; get tells "not set" from ""
        rc, out, err, j = s.ag("get", "key:gpon.onu.untag_vlan", "key:network.wan.proto", "key:gpon.onu.mgmt_vlan", "--json")
        kv = {v["target"]: v for v in (j or {}).get("values", [])}
        u = kv.get("key:gpon.onu.untag_vlan", {})
        C(rc == 0 and u.get("known") is False and u.get("value", {}).get("effect") == "none" and
          "no program reads this option" in (u.get("note") or ""), "get key: an option of gpon the registry lacks -> effect "
          "none, said in its note", out[:500])
        n = kv.get("key:network.wan.proto", {})
        C(n.get("known") is False and n.get("value", {}).get("effect") == "unknown" and
          "not in the module's option registry" in (n.get("note") or ""), "get key: a package outside the registry -> unknown",
          json.dumps(n)[:300])
        m = kv.get("key:gpon.onu.mgmt_vlan", {})
        C(m.get("known") is True and any("network interface mgmt" in x for x in m.get("value", {}).get("also", [])),
          "get key: mgmt_vlan carries its declared side effect (config_onu creates network.mgmt)", json.dumps(m)[:400])
        rc, out, err, _ = s.ag("get", "key:gpon.onu.untag_vlan")
        C(rc == 0 and "no program reads this option" in out and "null" not in out, "get key (text): the note, not a bare null",
          out[:300])
        # (UCI has no empty value — an empty set deletes, in uci and in our reader alike — so the case is the env's)
        env0 = s.get("env.txt")
        s.put("env.txt", env0 + "emptyvar=\n")
        rc, out, err, _ = s.ag("get", "env:emptyvar", "env:nosuchvar", "uci:gpon.onu.nosuch")
        C(rc == 0 and 'env:emptyvar: "" (set, empty)' in out and "env:nosuchvar: (not set)" in out and
          "uci:gpon.onu.nosuch: (not set)" in out, "get (text): a value set empty and an absent one read differently", out[:400])
        s.put("env.txt", env0)
        # W1002 (W1001 F10): a document's age on the monotonic clock — omcid.json says updated_s 2900, the uptime is 3000
        rc, out, err, j = s.ag("get", "doc:omcid", "--json")
        dv = (j or {}).get("values", [{}])[0]
        C(rc == 0 and dv.get("age_s") == 100 and dv.get("writer_running") is True, "get doc: age_s 100 (updated_s vs the "
          "uptime) and its writer running", json.dumps({k: dv.get(k) for k in ("age_s", "writer_running")}))
        rc, out, err, _ = s.ag("get", "doc:omcid")
        C(rc == 0 and out.startswith("doc:omcid (written 100 s ago): "), "get doc (text): says how old the document is", out[:120])
    finally:
        s.close()


WACKE_MAP = os.path.join(TOP, "port_scoping/tester_logs/2026-11-03_r674_wacke/service_map.scrubbed.json")
SUDO_MAP = os.path.join(TOP, "port_scoping/tester_logs/2026-11-03_r674_sudo/service_map.scrubbed.json")
# (TASKS #729: a map of the firmware that writes services[].delivery — r678 on; the r674 maps above have none, so their rows read null)
NOTJONES_MAP = os.path.join(TOP, "port_scoping/tester_logs/2026-11-09_r679_notjones_ptin/service_map.scrubbed.json")


def g_state_services(s, C):
    """W1067: state.services.list — one row per service of omcid's Service Map, its VLAN pairs and GEM ports together, so a VLAN
    is tied to a GEM port through its own row. Wacke's r674 map (scrubbed: the tester log): his agent put tvlan 6<->47 on GEM 4095
    / Alloc-ID 517, the multicast port; the map carries it on bp:0x0101, GEM 261. Expected rows derived here from the map itself.
    And (W1067 item 3) the rule files an older firmware left: listed, not read, never touched."""
    for path, who in ((WACKE_MAP, "Wacke r674"), (SUDO_MAP, "sudo r674"), (NOTJONES_MAP, "notjones r679")):
        sm = json.load(open(path))
        sm["pid"] = 555                                   # (the sandbox's running omcid)
        s.put("var/run/omci-ng/service_map.json", json.dumps(sm))
        rc, out, err, j = s.ag("state", "--json")
        rows = ((j or {}).get("services") or {}).get("list")
        want = []
        for v in sm["services"]:
            pairs = []
            for d, lst in (("up", v.get("us") or []), ("down", v.get("ds") or [])):
                for e in lst:
                    k = (json.dumps(e.get("router_vid")), json.dumps(e.get("olt_vid")))
                    m = next((x for x in pairs if x[0] == k), None)
                    if m is None:
                        pairs.append([k, set()])
                        m = pairs[-1]
                    m[1].add(d)
            dl = v.get("delivery")
            want.append({"id": v["id"], "role": v["role"], "purpose": v.get("purpose"), "delivered": v["delivered"],
                         "traffic": (v.get("traffic") or {}).get("state"), "why": v["why"],   # (TASKS #727)
                         # TASKS #729 (W1210): what the service is for, why it is not delivered, how the router receives it
                         "reason": v.get("reason"),
                         "delivery": {k: dl.get(k) for k in ("choice", "by", "olt_vid")} if isinstance(dl, dict) else None,
                         "vlans": [{"router": json.loads(k[0]), "olt": json.loads(k[1]),
                                    "dir": "both" if len(ds) == 2 else ds.copy().pop()} for k, ds in pairs],
                         # W1457 UC: each GEM port's upload limit as the OLT sent it and as programmed (null: no descriptor)
                         "gems": [{"gem": g["id"], "alloc_id": (g.get("tcont") or {}).get("alloc_id"), "dir": g["direction"],
                                   "up_limit": (g.get("rate_up") or {}).get("pir"), "up_limit_kbps": (g.get("rate_up") or {}).get("pir_kbps")}
                                  for g in v.get("gem_ports") or []]})
        C(rc == 0 and j["services"].get("td_unit", "absent") == sm.get("td_unit"),
          "state: services.td_unit = the map's (the unit the OLT's limits are read in, who chose it; W1457 UC)",
          json.dumps(j["services"].get("td_unit", "absent"))[:300])
        C(rc == 0 and rows == want and j["services"]["document"] == "current" and j["services"]["cut"] is False,
          "state: services.list = one row per service of %s's map (VLAN pairs, GEM ports + Alloc-IDs, purpose, delivered, why, "
          "reason, delivery)" % who, json.dumps(rows)[:800] + " | want " + json.dumps(want)[:400])
        if who.startswith("notjones"):
            r0 = (rows or [{}])[0]
            C(r0.get("delivery") == {"choice": "vlan", "by": "engine", "olt_vid": 800} and r0.get("purpose") == "unknown" and
              r0.get("reason") is None and all(set(r) == {"id", "role", "purpose", "delivered", "traffic", "why", "reason",
                                                           "delivery", "vlans", "gems"} for r in rows or [{}]),
              "state: a row says how the router receives the service (delivery choice vlan, by engine, the operator VLAN 800), "
              "what it is for and, delivered, no reason — without the whole map", json.dumps(r0)[:400])
            nd = dict(sm, services=[dict(sm["services"][0], delivered="no", reason="needs_uni", purpose="voice",
                                         delivery={"choice": "none", "by": "engine", "olt_vid": None, "later": 1})])
            s.put("var/run/omci-ng/service_map.json", json.dumps(nd))
            rc2, _, _, j2 = s.ag("state", "--json")
            r1 = (((j2 or {}).get("services") or {}).get("list") or [{}])[0]
            C(rc2 == 0 and r1.get("reason") == "needs_uni" and r1.get("purpose") == "voice" and
              r1.get("delivery") == {"choice": "none", "by": "engine", "olt_vid": None},
              "state: a service not delivered carries its reason code; delivery = its three members (a member the map gains "
              "later stays in the map)", json.dumps(r1)[:300])
            s.put("var/run/omci-ng/service_map.json", json.dumps(sm))
        if who.startswith("Wacke"):
            r6 = [r for r in rows or [] if any(p["router"] == 6 and p["olt"] == 47 for p in r["vlans"])]
            C(len(r6) == 1 and r6[0]["id"] == "bp:0x0101" and [g["gem"] for g in r6[0]["gems"]] == [261] and
              r6[0]["gems"][0]["alloc_id"] == 517 and r6[0]["delivered"] == "yes",
              "state: Wacke's tvlan 6<->47 sits on ONE row, bp:0x0101, GEM 261 / Alloc-ID 517 (not the multicast GEM 4095)",
              json.dumps(r6))
        rc, out, err, _ = s.ag("state")
        C(rc == 0 and out.count("\n  service {") == len(sm["services"]), "state (text): one line per service", out[-600:])
    # a map of another omcid (dead): stale; a map larger than the bounds: cut, never an overflow
    sm = json.load(open(WACKE_MAP))
    sm["pid"] = 999
    sm["services"] = [dict(sm["services"][0], us=[{"router_vid": i, "olt_vid": i + 1000, "pcp": None} for i in range(20)])
                      for _ in range(20)]
    s.put("var/run/omci-ng/service_map.json", json.dumps(sm))
    rc, out, err, j = s.ag("state", "--json")
    C(rc == 0 and j and j["services"]["document"] == "stale" and j["services"]["cut"] is True and
      len(j["services"]["list"]) == 16 and all(len(r["vlans"]) == 16 for r in j["services"]["list"]),
      "state: an omcid's map that is not the running one's -> stale; over the bounds -> 16 rows x 16 pairs, cut true",
      json.dumps((j or {}).get("services"))[:300])
    # W1133: no ignored_rules any more (the migration table removes an older firmware's rule files at the upgrade)
    rc, out, err, j = s.ag("state", "--json")
    C(rc == 0 and j and "ignored_rules" not in j["omcid"], "state: omcid carries no ignored_rules list",
      json.dumps((j or {}).get("omcid")))
    T = ref_parse(open(getattr(s.a, "guide", None) or GUIDE).read())
    rl = next((l for l in T.get("about", []) if l.startswith("rules ")), "")
    C("no rules engine" in rl and "removed at the first start after the upgrade" in rl and "ignored_rules" not in rl,
      "reference: the about topic says there is no rules engine and an older firmware's rule files are removed", rl)
    os.unlink(os.path.join(s.w, "var/run/omci-ng/service_map.json"))


def trace_all(s):
    """every record of the recording through trace's pages (--since next_seq while more): (records, pages, reply sizes)"""
    allr, cur, pages, sizes = [], 0, 0, []
    while pages < 50:
        rc, out, _, j = s.ag("trace", "--since", str(cur), "--json")
        if rc != 0 or not j:
            break
        pages += 1
        sizes.append(len(out))
        allr += j["records"]
        cur = j["next_seq"]
        if not j["more"]:
            break
    return allr, pages, sizes


def no_wall(evs):
    """events without their wall member: the wall is this call's clock mapping (a sandbox pins the uptime while the wall clock
    runs, so it moves between two calls there), no part of an event's identity"""
    return [{k: v for k, v in e.items() if k != "wall"} for e in evs or []]


def wall_ms(w):
    """a wall time the agent prints ("2026-11-04T00:53:12.345Z") as epoch ms"""
    import calendar
    t = time.strptime(w[:19], "%Y-%m-%dT%H:%M:%S")
    return calendar.timegm(t) * 1000 + int(w[20:23])


def g_events(a, C):
    s = Sbx(a)
    try:
        if not os.path.exists(MICALLAN):
            C(False, "the Micallan recording exists", MICALLAN)
            return
        os.makedirs(os.path.join(s.w, "rec"), exist_ok=True)
        shutil.copy(MICALLAN, os.path.join(s.w, "rec/trace.txt"))
        mk = os.path.join(os.path.dirname(a.omng), "trace_mkring")
        r = subprocess.run(["qemu-mips-static", mk, os.path.join(s.w, "var/run/omci-ng/omci.log"), "text",
                            os.path.join(s.w, "rec/trace.txt"), "00"], env=dict(os.environ, QEMU_CPU="34Kf"),
                           capture_output=True, text=True, timeout=120)
        if not C(r.returncode == 0, "trace_mkring rebuilt the recording", r.stderr):
            return
        rc, out, err, j = s.ag("events", "--since", "0", "--kinds", "mib_reset,refused", "--max", "1000", "--json")
        ev = (j or {}).get("events", [])
        resets = [e for e in ev if e["kind"] == "mib_reset"]
        refused = [e for e in ev if e["kind"] == "refused"]
        rr, tout, terr, tj = s.ag("trace", "--since", "0", "--json")      # what the rebuilt recording holds (its ring keeps the newest)
        allr, pages, sizes = trace_all(s)                                 # (every page: a reply is bounded)
        n_text = len([r for r in allr if r["dir"] == "down" and r["type"] == 15 and r["ar"]])
        C(rc == 0 and len(resets) == n_text and n_text >= 3, "events: every OLT MIB reset of the recording (%d)" % n_text,
          "got %d" % len(resets))
        C(any(e["class"] == 373 and e["result_name"] == "unknown ME" for e in refused) and any(e["class"] == 65456 for e in refused),
          "events: the refused answers before the resets (373, 65456)", json.dumps(refused[:3]))
        C(any(e.get("count", 0) >= 2 for e in refused), "events: a burst of the same refusal coalesced (count)")
        # W1024 (W1022 11): every member trace replies is in its out line (mono_ms and origin were missing)
        rv = ref_verb_rcs(ref_parse(open(getattr(a, "guide", None) or GUIDE).read()))
        tm = set()
        for r_ in (tj or {}).get("records", []):
            tm |= set(r_)
        tm |= set(tj or {}) | set((tj or {}).get("recording") or {})
        tm -= {"ok", "code", "error", "rc", "clock"}       # (clock: the envelope's, the exit topic's clock line)
        C(tm and not (tm - rv["trace"].get("out", set())), "trace: every member it replies is in the reference's out line",
          "missing %s" % sorted(tm - rv["trace"].get("out", set())))
        # TASKS #702 item 4: a reply is BOUNDED (below the HTTP door's limit) and pages: every record once through --since next_seq
        seqs = [r_["seq"] for r_ in allr]
        held = ((tj or {}).get("recording") or {}).get("held", -1)
        C(pages >= 2 and max(sizes) < 400 * 1024 and seqs == sorted(set(seqs)) and len(seqs) == held,
          "trace: pages below 400 KB (more + next_seq), every held record once (%d pages, %d records)" % (pages, len(seqs)),
          "sizes %s, %d records vs held %s" % (sizes[:5], len(seqs), held))
        mid = allr[len(allr) // 2] if allr else {}
        rr2, _, _, tj2 = s.ag("trace", "--from-ms", str(mid.get("mono_ms", 0)), "--json")
        first = ((tj2 or {}).get("records") or [{}])[0]
        before = [r_ for r_ in allr if r_["mono_ms"] < mid.get("mono_ms", 0)]
        C(rr2 == 0 and first.get("mono_ms", -1) >= mid.get("mono_ms", 0) and before and first.get("seq") == before[-1]["seq"] + 1,
          "trace --from-ms T: from the first record at or after the moment T", json.dumps(first)[:200])
        rr2, _, e2, _ = s.ag("trace", "--from-ms", "12x")
        rr3, _, e3, _ = s.ag("trace", "--from-ms", "5", "--last", "3")
        C(rr2 == 2 and rr3 == 2, "trace: --from-ms not a number rc 2; with --last rc 2 (one start)", e2 + e3)
        # item 5: each record's wall = the clock's wall - (its mono_ms - now)
        ck = (tj2 or {}).get("clock") or {}
        C(first.get("wall") and ck.get("wall") and wall_ms(ck["wall"]) - (ck["mono_ms"] - first["mono_ms"]) == wall_ms(first["wall"]),
          "trace: a record's wall time = the reply clock's wall - (now - its mono_ms)", json.dumps([ck, first.get("wall")]))
        # item 3: the recording keeps its newest records: what it overwrote is a loss of the kinds read from it
        rec = (tj or {}).get("recording") or {}
        rc, out, err, jl = s.ag("events", "--since", "0", "--kinds", "mib_reset,refused", "--max", "1", "--json")
        lr = {r_["kind"]: r_ for r_ in (jl or {}).get("lost", [])}
        want = rec.get("written", 0) - rec.get("held", 0)
        C(rc == 0 and (lr.get("mib_reset", {}).get("dropped") == want and lr.get("refused", {}).get("source") == "recording"
                       if want > 0 else not lr), "events: the recording's overwritten records (%d) are a loss of mib_reset and "
          "refused" % want, json.dumps(jl.get("lost") if jl else None))
        # W1024 (W1022 11): a PLOAM event carries no raw driver clock (it wraps: 2^32 - 300000 + uptime in the first 300 s); its
        # moment is driver_mono_ms, on t_ms's own axis
        s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 1, "ngd_events": {
            "timeline": [{"mono_ms": 20698, "state": 1, "previous": 0, "elapsed_ms": 4294687992, "source": "event",
                          "driver_ms": 4294687992, "driver_mono_ms": 20696}], "alarms": [], "link": [], "optic_states": []},
            "uptime_s": 1, "updated_s": 1}))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "ploam", "--json")
        pe = [e for e in (jj or {}).get("events", []) if e["kind"] == "ploam"]
        C(rc == 0 and pe and all("driver_ms" not in e and "elapsed_ms" not in e for e in pe) and pe[0].get("driver_mono_ms") == 20696,
          "events: a ploam event has driver_mono_ms, never the raw wrapping driver_ms", json.dumps(pe[:1]))
        # TASKS #702 item 2 (W1094: the drop's Deactivate_ONU-ID was only in events.json): the PLOAM MESSAGES are kind ploam_msg —
        # the ring and the entries it kept near a state change, in time order; ploam stays the O-states
        def pmsg(t, name, mid, onu=7, d="ds"):
            return {"mono_ms": t, "last_ms": t, "count": 1, "dir": d, "id": mid, "name": name, "onu_id": onu,
                    "secret": False, "info": "", "ident": None, "credential": None}
        s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 1, "ngd_events": {
            "timeline": [{"mono_ms": 107716292, "state": 2, "previous": 5, "source": "event", "elapsed_ms": 1, "driver_ms": 1,
                          "driver_mono_ms": 107716292}],
            "ploam": [pmsg(107727076, "Assign_ONU-ID", 3), pmsg(107727278, "Ranging_Time", 4)],
            "ploam_kept": [pmsg(107713912, "Upstream_Overhead", 1, None), pmsg(107716292, "Deactivate_ONU-ID", 5)],
            "alarms": [], "link": [], "optic_states": [],
            "lost": {"timeline": 0, "ploam": 30, "alarms": 0, "link": 0, "optic_states": 0, "ploam_kept": 27}},
            "uptime_s": 1, "updated_s": 1}))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "ploam_msg", "--json")
        pm = [e for e in (jj or {}).get("events", []) if e["kind"] == "ploam_msg"]
        C(rc == 0 and [e["name"] for e in pm] == ["Upstream_Overhead", "Deactivate_ONU-ID", "Assign_ONU-ID", "Ranging_Time"] and
          pm[1]["t_ms"] == 107716292 and pm[1]["onu_id"] == 7 and "mono_ms" not in pm[1],
          "events --kinds ploam_msg: the PLOAM messages (kept + ring) in time order: Deactivate_ONU-ID at the O5 exit",
          json.dumps(pm)[:400])
        lp = [r_ for r_ in (jj or {}).get("lost", []) if r_["kind"] == "ploam_msg"]
        C(lp == [{"kind": "ploam_msg", "source": "ploam", "dropped": 28, "from_t_ms": 107727076}],
          "events: ploam_msg's loss = pushed out of the ring (30) minus what ploam_kept holds (2)", json.dumps(lp))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "ploam", "--json")
        C(rc == 0 and [e["kind"] for e in jj["events"]] == ["ploam"], "events --kinds ploam: the O-states only")
        # item 5: every event's wall = the reply clock's wall - (now - t_ms)
        ck = (jj or {}).get("clock") or {}
        e0 = (jj or {}).get("events", [{}])[0]
        C(ck.get("wall") and e0.get("wall") and wall_ms(ck["wall"]) - (ck["mono_ms"] - e0["t_ms"]) == wall_ms(e0["wall"]),
          "events: an event's wall time = the reply clock's wall - (now - its t_ms)", json.dumps([ck, e0]))
        # item 7 (W1094: omcid_start's t_ms 27000 then 26000): the moment omcid stored once (start.mono_ms), whatever its rewrites say
        od = {"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "uptime_s": 1, "updated_s": 27,
              "omcid": {"start": {"kind": "boot", "line_cycled": False, "mono_ms": 26431}, "mib": {"loaded": True, "error": None}}}
        ts = []
        for upd, own in ((27, 1), (2900, 2873), (2950, 2924)):            # (updated_s - uptime_s = 26, 27, 26: the old source)
            od["updated_s"], od["uptime_s"] = upd, own
            s.put("var/run/omci-ng/omcid.json", json.dumps(od))
            rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "omcid_start", "--json")
            ts += [e["t_ms"] for e in (jj or {}).get("events", []) if e["kind"] == "omcid_start"]
        C(ts == [26431, 26431, 26431], "events: omcid_start at start.mono_ms on every read (the document rewritten between)", str(ts))
        od["omcid"]["start"]["kind"] = "respawn"
        s.put("var/run/omci-ng/omcid.json", json.dumps(od))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "omcid_start", "--json")
        C(rc == 0 and {"kind": "omcid_start", "source": "omcid.json", "dropped": None, "from_t_ms": 26431} in jj["lost"],
          "events: an omcid that started again (respawn): its predecessors' starts are a loss, not counted", json.dumps(jj["lost"]))
        os.unlink(os.path.join(s.w, "var/run/omci-ng/omcid.json"))
        # TASKS #702 coordination with #701 (W1097's drops.json): one `drop` event per frozen record at its mono_ms, the record's
        # scalars only (its lists are get doc:drops), the event's own wall (not the writer's)
        s.put("var/run/omci-ng/drops.json", json.dumps({"schema": "omci-ng/1", "tool": "drops", "pid": 1, "uptime_s": 1,
              "updated_s": 1, "drops": {"kept": 1, "recorded": 1, "records": [
                  {"id": 1, "state": "closed", "trigger": "o5_exit", "mono_ms": 107705454, "wall": "2001-01-01T00:00:00.000Z",
                   "from": 5, "to": 2, "exits": 2, "start_ms": 107645454, "end_ms": 107847278,
                   "ploam": [{"mono_ms": 107716292, "name": "Deactivate_ONU-ID"}], "samples_5s": {"mono_ms": [1], "m": {}}}]}}))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "drop", "--json")
        dr = [e for e in (jj or {}).get("events", []) if e["kind"] == "drop"]
        C(rc == 0 and len(dr) == 1 and dr[0]["t_ms"] == 107705454 and dr[0]["to"] == 2 and dr[0]["trigger"] == "o5_exit" and
          "ploam" not in dr[0] and "samples_5s" not in dr[0] and "mono_ms" not in dr[0] and dr[0]["wall"] != "2001-01-01T00:00:00.000Z",
          "events --kinds drop: one event per drop record at its mono_ms, its summary (no lists), the reply's own wall",
          json.dumps(dr)[:400])
        # W1288 (item 3): the drop store keeps its newest records — the ones it replaced are a loss of kind drop; and an omci_ngd
        # restart of this boot (the store's restarts) takes every ring's earlier entries, counted nowhere: complete only from the
        # running daemon's subscription (onu / optic since_ms; alarm: the later of the two)
        ev_before = s.get("var/run/omci-ng/events.json")
        s.put("var/run/omci-ng/drops.json", json.dumps({"schema": "omci-ng/1", "tool": "drops", "pid": 1, "uptime_s": 1,
              "updated_s": 1, "drops": {"kept": 1, "recorded": 7, "replaced": 3, "restarts": 1, "records": [
                  {"id": 7, "state": "closed", "trigger": "o5_exit", "mono_ms": 2000000, "from": 5, "to": 6}]}}))
        s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 1, "ngd_events": {
            "onu": {"subscribed": True, "since_ms": 1500000}, "optic": {"subscribed": True, "since_ms": 1500300},
            "timeline": [{"mono_ms": 1500000, "state": 5, "previous": 0, "source": "initial"}], "ploam": [], "ploam_kept": [],
            "alarms": [], "link": [], "optic_states": [],
            "lost": {"timeline": 0, "ploam": 0, "alarms": 0, "link": 0, "optic_states": 0, "ploam_kept": 0}},
            "uptime_s": 1, "updated_s": 1}))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "drop,ploam,ploam_msg,alarm,link,optic", "--json")
        lr = sorted(((r_["kind"], r_["source"], r_["dropped"], r_["from_t_ms"]) for r_ in (jj or {}).get("lost", [])))
        C(rc == 0 and lr == [("alarm", "omci_ngd restart", None, 1500300), ("drop", "drops", 3, 2000000),
                             ("link", "omci_ngd restart", None, 1500000), ("optic", "omci_ngd restart", None, 1500300),
                             ("ploam", "omci_ngd restart", None, 1500000), ("ploam_msg", "omci_ngd restart", None, 1500000)],
          "events: the drops the store replaced (3) and every ring's entries before an omci_ngd restart are said in lost[]",
          json.dumps(jj.get("lost") if jj else None))
        rc, out, err, jj = s.ag("events", "--since", "%s.1600000.0" % BOOT1[:8], "--kinds", "drop,ploam", "--json")
        C(rc == 0 and [(r_["kind"], r_["source"]) for r_ in jj["lost"]] == [("drop", "drops")] and jj.get("boot") == BOOT1[:8],
          "events: a window from after the restart's subscription loses nothing of the rings (the drops before it still); the "
          "reply's boot is the BOOT8 of a moment cursor", json.dumps(jj.get("lost") if jj else None))
        jd = json.loads(s.get("var/run/omci-ng/drops.json"))
        jd["drops"]["restarts"], jd["drops"]["replaced"] = 0, 0
        s.put("var/run/omci-ng/drops.json", json.dumps(jd))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "drop,ploam,link", "--json")
        C(rc == 0 and jj["lost"] == [], "events: no restart and nothing replaced -> no loss row (a subscription moment alone "
          "is no loss)", json.dumps(jj.get("lost") if jj else None))
        # W1288 (the coordinator's (a) + (b)): omci_ngd's gaps[] — windows it did not read a device (the driver's overflow flag,
        # a handle down) — are a row per kind that device feeds, with the window; an open one has to_ms / from_t_ms null
        je = json.loads(s.get("var/run/omci-ng/events.json"))
        je["ngd_events"]["gaps"] = [{"device": "optic", "cause": "unsubscribed", "from_ms": 1700000, "to_ms": None},
                                    {"device": "onu", "cause": "overflow", "from_ms": 1600000, "to_ms": 1601500}]
        je["ngd_events"]["lost"]["gaps"] = 0
        s.put("var/run/omci-ng/events.json", json.dumps(je))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "ploam_msg,link,optic,alarm", "--json")
        lr = sorted((r_["kind"], r_["source"], r_["from_t_ms"], json.dumps(r_.get("gap"), sort_keys=True))
                    for r_ in (jj or {}).get("lost", []))
        ov = json.dumps({"from_ms": 1600000, "to_ms": 1601500}, sort_keys=True)
        un = json.dumps({"from_ms": 1700000, "to_ms": None}, sort_keys=True)
        C(rc == 0 and lr == sorted([("alarm", "onu overflow", 1601500, ov), ("alarm", "optic unsubscribed", None, un),
                                   ("link", "onu overflow", 1601500, ov), ("optic", "optic unsubscribed", None, un),
                                   ("ploam_msg", "onu overflow", 1601500, ov)]) and
          all(r_["dropped"] is None for r_ in jj["lost"]),
          "events: omci_ngd's gaps are lost rows with their window (onu: its kinds; optic: its kinds; open = null)",
          json.dumps(jj.get("lost") if jj else None))
        rc, out, err, jj = s.ag("events", "--since", "%s.1650000.0" % BOOT1[:8], "--kinds", "link,optic", "--json")
        C(rc == 0 and [(r_["kind"], r_["source"]) for r_ in jj["lost"]] == [("optic", "optic unsubscribed")],
          "events: a window ended before the cursor is not said again; the open one is",
          json.dumps(jj.get("lost") if jj else None))
        os.unlink(os.path.join(s.w, "var/run/omci-ng/drops.json"))
        if ev_before is None:
            os.unlink(os.path.join(s.w, "var/run/omci-ng/events.json"))
        else:
            s.put("var/run/omci-ng/events.json", ev_before)
        # W1288 (item 7): a refused burst whose head the recording may have overwritten is no event — its t_ms would be the oldest
        # record still held and move as the ring overwrites more (a cursor re-delivers it). Two recordings, the second 500
        # records longer: the first burst (373) straddles both rings' oldest edge, the second (350, 5 answers) is whole in both
        def ref_rec(fill):
            L, seq = [], 1

            def put(t, line):
                nonlocal seq
                L.append("#%d t=%ds %s" % (seq, t, line % (seq & 0xffff)))
                seq += 1
            for i in range(3000):
                put(100 + i // 10, "up ONU>OLT tci=0x%04x Get response class 373 inst 0x0000 result 4 (unknown ME) mask 0x0000")
            tb = 100 + 300 + 10
            for i in range(5):
                put(tb, "up ONU>OLT tci=0x%04x Get response class 350 inst 0x0000 result 4 (unknown ME) mask 0x0000")
            for i in range(fill):
                put(tb + 5 + i // 10, "up ONU>OLT tci=0x%04x Set response class 45 (MAC bridge service profile) inst 0x0000 "
                    "result 0 (success)")
            return "\n".join(L) + "\n", tb * 1000
        got7 = []
        shutil.copy(os.path.join(s.w, "var/run/omci-ng/omci.log"), os.path.join(s.w, "rec/micallan.log"))   # (back after)
        for fill in (20, 520):
            text, tb_ms = ref_rec(fill)
            s.put("rec/edge.txt", text)
            r = subprocess.run(["qemu-mips-static", mk, os.path.join(s.w, "var/run/omci-ng/omci.log"), "text",
                                os.path.join(s.w, "rec/edge.txt"), "00"], env=dict(os.environ, QEMU_CPU="34Kf"),
                               capture_output=True, text=True, timeout=120)
            _, _, _, tj7 = s.ag("trace", "--last", "1", "--json")
            rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "refused", "--json")
            got7.append((r.returncode, (tj7 or {}).get("recording") or {}, [(e["t_ms"], e["class"], e.get("count")) for e in
                                                                              (jj or {}).get("events", [])],
                         [r_ for r_ in (jj or {}).get("lost", []) if r_["kind"] == "refused"]))
        (rc1, rec1, ev1, lo1), (rc2, rec2, ev2, lo2) = got7
        C(rc1 == 0 and rc2 == 0 and rec1.get("written", 0) > rec1.get("held", 0) > 0 and
          rec2.get("written", 0) - rec1.get("written", 0) == 500,
          "trace_mkring made two wrapped recordings, the second 500 records longer", json.dumps([rec1, rec2]))
        C(ev1 == ev2 == [(tb_ms, 350, 5)],
          "events: the burst at the recording's edge is no event (its t_ms would move: the oldest record held); the whole burst "
          "is the same event in both", json.dumps([ev1, ev2]))
        C(len(lo1) == 1 and len(lo2) == 1 and lo1[0]["from_t_ms"] < lo2[0]["from_t_ms"] < tb_ms and lo2[0]["dropped"] ==
          rec2["written"] - rec2["held"],
          "events: refused's lost[] row says from when the refusals are complete (the edge + 2 s), and the records overwritten",
          json.dumps([lo1, lo2]))
        shutil.move(os.path.join(s.w, "rec/micallan.log"), os.path.join(s.w, "var/run/omci-ng/omci.log"))
        # paging: every event exactly once
        rc, out, err, j = s.ag("events", "--since", "0", "--max", "1000", "--json")
        allev = j["events"]
        got, cur = [], "0"
        for _ in range(200):
            rc, out, err, jj = s.ag("events", "--since", cur, "--max", "7", "--json")
            got += jj["events"]
            cur = jj["cursor"]
            if not jj["more"]:
                break
        # (wall: each call's own clock mapping, no part of an event's identity)
        nowall = lambda evs: [json.dumps({k: v for k, v in e.items() if k != "wall"}, sort_keys=True) for e in evs]   # noqa: E731
        C(nowall(got) == nowall(allev), "events: paging with --max 7 and the cursor = one read (none twice, none skipped)",
          "%d vs %d" % (len(got), len(allev)))
        rc, out, err, jj = s.ag("events", "--since", cur, "--json")
        C(rc == 0 and jj["events"] == [] and jj["cursor"] == cur, "events: the last cursor gives nothing new, the same cursor")
        rc, out, err, jj = s.ag("events", "--since", "deadbeef.5.0", "--max", "1", "--json")
        C(jj["boot_changed"] is True and jj["events"][0]["kind"] == "boot", "events: another boot's cursor -> boot_changed")
        rc, out, err, jj = s.ag("events", "--since", "garbage", "--json")
        C(rc == 2, "events: a malformed cursor rc 2")
        # TASKS #702 item 3 (W1094: lost [] while the link ring had dropped 1864): every loss, from the rings' own counters
        # (events.json lost{}), WITH --since 0 too; a row per asked kind: {kind, source, dropped, from_t_ms}
        tl = [{"mono_ms": 2900000 + i * 10, "state": 5 if i % 2 else 4, "previous": 4 if i % 2 else 5, "source": "event"}
              for i in range(32)]
        lk = [{"mono_ms": 2950000 + i, "kind": "gtc_tca", "port": None, "index": None, "old": None, "new": None, "speed": None,
               "duplex": None} for i in range(32)]
        s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 1,
              "ngd_events": {"timeline": tl[::-1], "alarms": [], "link": lk, "optic_states": [], "ploam": [], "ploam_kept": [],
                             "lost": {"timeline": 7, "ploam": 0, "alarms": 0, "link": 1864, "optic_states": 0, "ploam_kept": 0}},
              "uptime_s": 1, "updated_s": 1}))
        rc, out, err, jj = s.ag("events", "--since", "0", "--kinds", "ploam,link,alarm", "--max", "1000", "--json")
        rows = {r["kind"]: r for r in (jj or {}).get("lost", [])}
        C(rc == 0 and set(rows) == {"ploam", "link"} and rows["link"] == {"kind": "link", "source": "link", "dropped": 1864,
                                                                       "from_t_ms": 2950000} and
          rows["ploam"]["dropped"] == 7 and rows["ploam"]["from_t_ms"] == 2900000,
          "events --since 0: lost names every ring that dropped entries, with the count and its oldest held moment (the alarm "
          "ring lost none: no row)", json.dumps(jj.get("lost")))
        rc, out, err, jj = s.ag("events", "--since", "%s.2500000.0" % BOOT1[:8], "--kinds", "ploam", "--max", "1000", "--json")
        C([r["kind"] for r in jj["lost"]] == ["ploam"] and len(jj["events"]) == 32,
          "events: a cursor before the ring's oldest entry -> lost [ploam] (only the asked kind)", json.dumps(jj["lost"]))
        rc, out, err, jj = s.ag("events", "--since", "%s.2900100.0" % BOOT1[:8], "--kinds", "ploam", "--json")
        C(jj["lost"] == [] and all(e["t_ms"] > 2900100 for e in jj["events"]), "events: a cursor inside the ring loses nothing")
        rc, out, err, _ = s.ag("events", "--since", "0", "--kinds", "link", "--max", "1")
        C(rc == 0 and '# lost: {"kind":"link","source":"link","dropped":1864' in out, "events (text): the loss is said", out[:300])
        # --wait: empty at the bound; a new event within ~2 s
        last = jj["cursor"]
        t0 = time.time()
        rc, out, err, jj = s.ag("events", "--since", last, "--kinds", "ploam", "--wait", "2", "--json")
        C(rc == 0 and jj["events"] == [] and 1.5 <= time.time() - t0 < 15, "events --wait 2: empty after ~2 s",
          "%.1f s" % (time.time() - t0))
        p = s.box.popen("/usr/sbin/omng agent events --since %s --kinds ploam --wait 20 --json" % last, env=s.env(), stdout=subprocess.PIPE,
                        stderr=subprocess.PIPE, text=True)
        time.sleep(3)
        tl2 = [{"mono_ms": 2999000, "state": 5, "previous": 4, "source": "event"}] + tl[::-1]
        t1 = time.time()
        s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 1,
              "ngd_events": {"timeline": tl2, "alarms": [], "link": [], "optic_states": []}, "uptime_s": 2, "updated_s": 2}))
        so, se = p.communicate(timeout=60)
        dt = time.time() - t1
        jj = json.loads(so) if so.strip() else {}
        C(jj.get("events") and jj["events"][0]["t_ms"] == 2999000 and dt < 4, "events --wait: the new event within ~2 s",
          "%.1f s %r" % (dt, so[:200]))
        rc, out, err, jj = s.ag("trace", "--last", "3", "--json")
        C(rc == 0 and len(jj["records"]) == 3 and jj["next_seq"] == jj["records"][-1]["seq"], "trace: the last 3 + next_seq")
        rc, out, err, jj2 = s.ag("trace", "--since", str(jj["next_seq"]), "--json")
        C(rc == 0 and jj2["records"] == [], "trace: nothing after next_seq")
    finally:
        s.close()


def g_readclears(a, C):
    if not os.path.exists(PON_WATCH_C):
        C(False, "pon_watch.c exists", PON_WATCH_C)
        return
    pw = open(PON_WATCH_C).read()
    ag = open(os.path.join(AGENT, "agent.c")).read()
    def span(text, a_, b_):              # from the first a_ to the first b_ AFTER it (both names also occur in comments)
        i = text.index(a_)
        return text[i:text.index(b_, i)]
    pn = set(re.findall(r'\{ "([a-z_]+)", "[^"]*" \}', span(pw, "PROC_NEVER[][2]", "PROC_CONSENT")))
    pn.discard("gpe_omci_dl_data")            # (a size refusal, not a read effect: the OLT-pushed image)
    agp = set(re.findall(r'\{ "([a-z_]+)", "', span(ag, "READ_CLEARS_PROC[][2]", "READ_CLEARS_VERB")))
    C(pn == agp and pn, "read-clears /proc files == pon_watch.c PROC_NEVER (but the image file)", "%s vs %s" % (pn, agp))
    lo = set(re.findall(r'"([a-z]+)"', span(pw, "LATCH_ONLY[]", "NEVER_VERBS").split("\n")[0]))
    agv = set(re.findall(r'\{ "([a-z]+)", "', span(ag, "READ_CLEARS_VERB[][2]", "READ_CLEARS_REG")))
    C(lo == agv and lo, "read-clears verbs == pon_watch.c LATCH_ONLY", "%s vs %s" % (lo, agv))
    cor = set(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{8})", pw[pw.index("CLEAR_ON_READ[]"):].split("\n")[0]))
    rng = set((int(a_, 16), int(b, 16)) for a_, b in
              re.findall(r"\{ 0x([0-9A-Fa-f]+), 0x([0-9A-Fa-f]+), \"", span(pw, "READ_EFFECT_RANGE[]", "NEVER_REGS")))
    agr = set((int(a_, 16), int(b, 16)) for a_, b in
              re.findall(r"\{ 0x([0-9A-Fa-f]+), 0x([0-9A-Fa-f]+), \"", span(ag, "READ_CLEARS_REG[]", "bool ag_read_clears_proc")))
    want = rng | set((x, x + 4) for x in cor)
    C(want == agr and want, "read-clears registers == CLEAR_ON_READ + READ_EFFECT_RANGE", "%s" % sorted(want ^ agr))


def journal_ok(s):
    return s.jget("etc/omci-ng/agent/open.json")


def g_trial(a, C):
    s = Sbx(a)
    try:
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--dry-run", "--json")
        C(rc == 0 and j["code"] == "dry-run" and j["changes"][0]["from"] == "10" and j["changes"][0]["to"] == "11"
          and j["changes"][0]["effect"] == "live", "try --dry-run: the plan", out[:400])
        C(s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json"), "dry-run: nothing written")
        # W1024 (W1022 50, 51): the dry run asks THE option validator (W1023's gk_check, config_onu key_check) — a value omcid
        # would refuse is refused before anything is written
        for bad_v in ("99999", "banana", "-1"):
            rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=" + bad_v, "--dry-run", "--json")
            c0 = (j or {}).get("changes", [{}])[0]
            C(rc == 6 and j["code"] == "refused" and "not accepted" in j["error"] and "not accepted" in (c0.get("note") or ""),
              "try --dry-run uvlan=%s: refused by the option validator" % bad_v, out[:300])
            rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=" + bad_v, "--json")
            C(rc == 6 and s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json"),
              "try uvlan=%s: refused, nothing written" % bad_v, out[:300])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.tvlan=2:41,3:u", "uci:gpon.onu.uvlan=u", "--dry-run", "--json")
        C(rc == 0, "try --dry-run tvlan=2:41,3:u uvlan=u: accepted", out[:300])
        rc, out, err, j = s.ag("get", "key:gpon.onu.uvlan", "--json")
        kv = ((j or {}).get("values") or [{}])[0].get("value") or {}
        C(rc == 0 and "4094" in (kv.get("format") or "") and "untagged" in (kv.get("meaning") or ""),
          "get key:gpon.onu.uvlan: its format and meaning from the registry", out[:400])
        # W1265 (TASKS #767): the description table — where a change shows, the text LuCI shows (its parts one per line), the agent's
        # when / verify / risk, and each bit of a bit option (the option table's row and its bit rows, gpon_keys.h)
        C(kv.get("side") == "router" and "\f" not in (kv.get("detail") or "\f") and kv.get("when") and kv.get("bits") == [],
          "get key:gpon.onu.uvlan: side router, LuCI's text, when, no bits", out[:400])
        # (W1334 step 6: the IOP mask is an item `iop_mask=N` of a custom profile's `list policy`; that list's key carries its bits)
        rc, out, err, j = s.ag("get", "key:gpon.@profile.policy", "--json")
        kv = ((j or {}).get("values") or [{}])[0].get("value") or {}
        bits = kv.get("bits") or []
        C(rc == 0 and kv.get("side") == "olt" and [b.get("bit") for b in bits] == [1, 2, 4, 8, 16, 32] and
          [b.get("bit") for b in bits if not b.get("known")] == [32] and all(b.get("does") and b.get("label") for b in bits),
          "get key:gpon.@profile.policy: side olt, the IOP mask's six bits with what each does, 0x20 the one not decoded", out[:600])
        # W1002 (W1001 F3, F9): an invented option is effect none, said plainly; mgmt_vlan's dry run shows the interface it creates
        rc, out, err, j = s.ag("try", "uci:gpon.onu.untag_vlan=10", "--dry-run", "--json")
        c0 = (j or {}).get("changes", [{}])[0]
        C(rc == 0 and c0.get("effect") == "none" and "no program reads this option" in (c0.get("note") or ""),
          "dry-run: an option nothing reads -> effect none with the note (a rail: still rc 0)", out[:400])
        rc, out, err, _ = s.ag("try", "uci:gpon.onu.untag_vlan=10", "--dry-run")
        C(rc == 0 and "[none: none]" in out and "[live" not in out and "no program reads this option" in out,
          "dry-run (text): [none: none] (class: effect) and the sentence, never live", out[:400])
        rc, out, err, _ = s.ag("try", "uci:gpon.onu.mgmt_vlan=100", "--dry-run")
        C(rc == 0 and "also: config_onu creates the network interface mgmt" in out, "dry-run (text): mgmt_vlan's side effect "
          "(network.mgmt)", out[:500])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "120", "--note", "test one", "--json")
        e = journal_ok(s)
        C(rc == 0 and j["code"] == "applied" and j["id"] == "E1" and j["trial"]["revert_in_s"] == 120, "try: applied, E1, 120 s",
          out[:400])
        C(s.uci("gpon.onu.uvlan") == "11" and e and e["state"] == "trial" and e["changes"][0]["old"] == "10" and
          e["unit"]["uid"], "try: the value written, the journal on trial with the old value and the fingerprint")
        C("init start" in s.calls(), "try: the timer's service started")
        # W1002 (W1001 F7): the open experiment is in its history
        rc, out, err, _ = s.ag("history", "--id", "E1")
        C(rc == 0 and "E1 experiment OPEN (trial: reverts by itself in 120 s unless confirmed) started by person" in out and
          "uci:gpon.onu.uvlan: 10 -> 11" in out and "no experiments recorded" not in out, "history --id E1 while it is open: "
          "OPEN, its time, its change", out[:400])
        rc, out, err, j = s.ag("history", "--id", "E1", "--json")
        C(rc == 0 and j["entries"] == [] and j["open"] and j["open"]["id"] == "E1" and j["open"]["changes"][0]["old"] == "10",
          "history --id E1 --json while open: entries [] + open", out[:400])
        rc, out, err, j = s.ag("status", "--json")
        C(j["open"] and j["open"]["id"] == "E1" and j["open"]["revert_in_s"] == 120 and "engine" not in j,
          "status: the open experiment, its time (no engine object: TASKS #672)", out[:400])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=12", "--json")
        C(rc == 6 and j["code"] == "experiment-open" and "--join E1" in j["error"], "try: one experiment at a time")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.tvlan+=3:42", "--join", "E1", "--json")
        e = journal_ok(s)
        C(rc == 0 and len(e["changes"]) == 2 and s.uci("gpon.onu.tvlan") == "2:41 3:42", "try --join: a list item added",
          out[:300])
        rc, out, err, j = s.ag("extend", "--by", "60", "--json")
        C(rc == 0 and j["revert_in_s"] == 180, "extend: +60 s", out[:200])
        doc = s.jget("var/run/omci-ng/agent.json")
        C(doc and doc["tool"] == "agent" and doc["agent"]["open"]["id"] == "E1", "agent.json: the open experiment")
        r = subprocess.run([sys.executable, STATUS_CHECK, "--tool", "agent", "--canary", CANARY["ploam"],
                            os.path.join(s.w, "var/run/omci-ng/agent.json")], capture_output=True, text=True)
        C(r.returncode == 0, "agent.json validates against the schema (status_check.py)", r.stdout[-400:] + r.stderr[-400:])
        rc, out, err, j = s.ag("revert", "--json")
        C(rc == 0 and j["code"] == "reverted" and s.uci("gpon.onu.uvlan") == "10" and s.uci("gpon.onu.tvlan") == "2:41"
          and not s.exists("etc/omci-ng/agent/open.json"), "revert: both changes back, reverse order, journal closed", out[:400])
        C("init stop" in s.calls(), "revert: the timer's service stopped")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(len(h) == 1 and h[0]["id"] == "E1" and h[0]["outcome"] == "reverted" and h[0]["note"] == "test one", "history: E1 reverted")
        # W1024 (W1022 59, 60): an id that was never made and one closed already are two answers
        rc, out, err, j = s.ag("revert", "E999", "--json")
        rc2, out2, err2, j2 = s.ag("revert", "E1", "--json")
        C(rc == 7 and j["code"] == "no-such-experiment" and "no experiment E999" in j["error"] and "newest is E1" in j["error"],
          "revert E999: no such experiment (the newest named)", out[:300])
        C(rc2 == 7 and j2["code"] == "not-revertible" and "closed already: reverted by person" in j2["error"],
          "revert E1 (reverted already): closed already, how and by whom", out2[:300])
        # W1002 (W1001 F5, F10): the text shows old -> new (the data's names), who closed it; a closed trial's verdict is final
        rc, out, err, _ = s.ag("history", "--id", "E1")
        C(rc == 0 and "E1 experiment reverted by person" in out and "uci:gpon.onu.uvlan: 10 -> 11  (restored)" in out and
          "- -> -" not in out and "verdict undecided" in out, "history (text): old -> new, closed by, the final verdict", out[:500])
        C(h[0].get("verdict") == "undecided", "history: a reverted trial that showed no result is undecided, never pending",
          json.dumps(h[0].get("verdict")))
        # confirm, then revert the kept experiment later
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=20", "--json")
        rc2, out2, err2, j2 = s.ag("confirm", "--json")
        C(rc2 == 0 and j2["code"] == "kept" and s.exists("etc/omci-ng/agent/old/E2.json") and s.uci("gpon.onu.uvlan") == "20",
          "confirm: kept, its record in old/", out2[:300])
        rc, out, err, j = s.ag("confirm", "--json")
        C(rc == 7, "confirm with nothing open: rc 7")
        s.sh("uci -c /w/etc/config -t /w/tmp/.uci set gpon.onu.uvlan=21 && uci -c /w/etc/config -t /w/tmp/.uci commit gpon")
        rc, out, err, j = s.ag("revert", "E2", "--json")
        C(rc == 0 and j["code"] == "partly" and s.uci("gpon.onu.uvlan") == "21" and "changed-since" in out,
          "revert E2: a value the user changed since is kept (changed-since)", out[:400])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=30", "--permanent", "--json")
        s.sh("uci -c /w/etc/config -t /w/tmp/.uci set gpon.onu.uvlan=31 && uci -c /w/etc/config -t /w/tmp/.uci commit gpon")
        rc, out, err, j = s.ag("revert", "E3", "--force", "--json")
        C(rc == 0 and s.uci("gpon.onu.uvlan") == "21", "revert --force: restored although changed since", out[:300])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=21", "--json")
        C(rc == 0 and j["code"] == "unchanged" and not s.exists("etc/omci-ng/agent/open.json"), "try: the same value = unchanged")
        rc, out, err, j = s.ag("try", "uci:gpon.nosuch.x=1", "--json")
        C(rc == 6 and "no section" in j["error"], "try: an absent section refused, nothing written")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.tvlan-=9:99", "--json")
        C(rc == 6, "try: removing a list item that is not there refused")
        rc, out, err, j = s.ag("try", "rules:50-x.rules=@/w/rules_x.txt", "--json")
        C(rc == 2 and "uci:, env:, service: or profile:" in j["error"], "try rules: no such target any more (TASKS #672) -> usage",
          out[:300])
        rc, out, err, j = s.ag("try", "service:omci_agent=stopped", "--json")
        C(rc == 6, "try: stopping the timer's own service refused")
        rc, out, err, j = s.ag("history", "--json")
        C(rc == 0 and [x["id"] for x in j["entries"]] == ["E1", "E2", "E2", "E3", "E3"], "history: every closed entry",
          json.dumps([x["id"] for x in j["entries"]]))
        # W1002 (W1001 F3): a trial of an option nothing reads is made (a rail, not a refusal) and closes no-effect
        rc, out, err, j = s.ag("try", "uci:gpon.onu.untag_vlan=10", "--json")
        C(rc == 0 and j["code"] == "applied" and j["changes"][0]["effect"] == "none" and s.uci("gpon.onu.untag_vlan") == "10",
          "try: an option nothing reads is still written, effect none", out[:300])
        s.ag("revert")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(h and h[-1]["id"] == j.get("id") and h[-1]["verdict"] == "no-effect" and s.uci("gpon.onu.untag_vlan") is None,
          "history: that trial's verdict is no-effect; the revert removed the option", json.dumps(h[-1] if h else None)[:300])
        rc, out, err, j = s.ag("extend", "--by", "60", "--json")
        C(rc == 7, "extend with nothing open: rc 7")
    finally:
        s.close()


def ledger_put(s, recs):
    """the shared attempt ledger (/etc/omci-ng/assistant.state, the assistant's and the agent's)"""
    s.put("etc/omci-ng/assistant.state", json.dumps({"version": 1, "fixes": {}, "attempts": recs}))


def arec(age, outcome=None, rid="reg.x", what="apply", up=3000.0):
    """an attempt `age` s before the sandbox's clock (proc/uptime 3000 s, this boot), with its stored verdict or none"""
    r = {"time_s": int(time.time()) - age, "id": rid, "what": what, "up_ms": int(up * 1000) - age * 1000, "boot": BOOT1}
    if outcome:
        r["outcome"] = outcome
    return r


def ev_put(s, entries, ploam=()):
    """omci_ngd's events.json with this PLOAM timeline [(t_s, state, previous), ...] and PLOAM ring [(t_s, dir, name, onu_id), ...]
    (its writer alive: /w/proc/201)"""
    s.put("proc/201/comm", "omci_ngd\n")
    s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 201, "ngd_events": {
        "timeline": [{"mono_ms": int(t * 1000), "state": st, "previous": pv, "source": "event"} for t, st, pv in
                     sorted(entries, key=lambda x: -x[0])],
        "ploam": [{"mono_ms": int(t * 1000), "last_ms": int(t * 1000), "count": 1, "dir": d, "name": n, "onu_id": o, "info": ""}
                  for t, d, n, o in sorted(ploam, key=lambda x: -x[0])]}, "uptime_s": 1, "updated_s": 1}))


def os_put(s, last_s):
    """omcid's omci_stats.json (the sandbox's omcid, pid 555): its last downstream OMCI message at last_s"""
    s.put("var/run/omci-ng/omci_stats.json", json.dumps({"schema": "omci-ng/1", "tool": "omci_stats", "pid": 555, "omci_stats": {
        "down": {"messages": 9, "last_s": int(last_s)}}, "uptime_s": 1, "updated_s": 1}))


def ledger(s):
    return (s.jget("etc/omci-ng/assistant.state") or {}).get("attempts", [])


def g_attempts(a, C):
    """TASKS #679: the agent's calls of THE attempt rule (fixes.uc attempt_gate — one ledger with the assistant; the rule's own
    clauses are assist_test.py's "rule:" checks): (b) the cool-down holds a try, a do and a person's revert while the previous
    attempt's outcome is not known (accepted, or 10 min), and lets the revert of a change the OLT REFUSED go at once; (a) the
    accepted / refused limits on try and do; the verdict read from the line after the apply and stored; a live change is no
    attempt"""
    s = Sbx(a)
    try:
        ledger_put(s, [arec(50)])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        C(rc == 3 and j["code"] == "attempt-limit" and j.get("limit") == "cooldown" and j.get("retry_in_s") == 550 and
          s.uci("gpon.onu.omcc_version") == "160", "cool-down: an assistant attempt 50 s ago with no verdict holds the trial (rc 3, "
          "550 s left), nothing written", out[:400])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--i-understand", "--json")
        C(rc == 0 and [x["id"] for x in ledger(s)] == ["reg.x", "agent:E1"] and "acknowledged" in str(j.get("warning")),
          "cool-down: passed with --i-understand, counted in the assistant's ledger", out[:400])
        rc, out, err, j = s.ag("revert", "--json")
        C(rc == 3 and j.get("limit") == "cooldown" and s.uci("gpon.onu.omcc_version") == "161" and s.exists("etc/omci-ng/agent/open.json"),
          "cool-down: the revert waits for the apply's outcome (rc 3), the trial stays", out[:400])
        # the OLT's verdict refused (stored: the window's end, or the timer's REJECT_K consecutive rejections) — the revert of
        # that change goes at once
        L0 = ledger(s)
        L0[-1]["outcome"] = "refused"
        ledger_put(s, L0)
        s.uptime(3010)
        rc, out, err, j = s.ag("revert", "--json")
        L = ledger(s)
        C(rc == 0 and s.uci("gpon.onu.omcc_version") == "160" and [(x["id"], x["what"], x.get("outcome")) for x in L][1:] ==
          [("agent:E1", "apply", "refused"), ("agent:E1", "undo", None)], "cool-down: the change the OLT refused is reverted at "
          "once; its verdict stored, the undo counted", json.dumps(L)[:500])
        rc, out, err, j = s.ag("status", "--json")
        C(j["attempts_24h"] == 3, "status: attempts_24h from the shared ledger")
        # (the ledger now holds 2 refused — reg.x's verdict is the same refusal — so the refused limit would answer first)
        ledger_put(s, [arec(20)])
        rc, out, err, j = s.ag("do", "reregister", "--json")
        C(rc == 3 and j.get("limit") == "cooldown", "cool-down: do reregister held 10 min after a refused attempt", out[:300])
        # (a) the limits
        ledger_put(s, [arec(5000 + i, "accepted") for i in range(4)])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        C(rc == 3 and j.get("limit") == "accepted" and s.uci("gpon.onu.omcc_version") == "160", "limit: 4 accepted in 24 h -> the "
          "5th needs --i-understand", out[:400])
        ledger_put(s, [arec(5000 + i, "accepted") for i in range(3)])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        C(rc == 0 and not j.get("warning"), "limit: 3 accepted -> the 4th is free", out[:400])
        s.ag("revert", "--i-understand")
        ledger_put(s, [arec(5001, "refused"), arec(5000, "refused")])
        rc, out, err, j = s.ag("do", "reregister", "--json")
        C(rc == 3 and j.get("limit") == "refused", "limit: 2 refused -> do reregister needs --i-understand", out[:300])
        ledger_put(s, [arec(5000, "refused")])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        C(rc == 0 and "refused 1 re-registration" in str(j.get("warning")), "limit: 1 refused -> applied, warned", out[:400])
        s.ag("revert", "--i-understand")
        # the verdict accepted, from the line: an O5 held 60 s with the OLT's OMCI in it -> stored, and no cool-down after it
        ledger_put(s, [arec(100, up=3010.0)])
        ev_put(s, [(2910.5, 1, 5), (2912, 2, 1), (2915, 3, 2), (2915.1, 4, 3), (2915.3, 5, 4)])
        os_put(s, 3005)
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        C(rc == 0 and ledger(s)[0].get("outcome") == "accepted", "verdict: O5 held with OMCI after the apply = accepted, stored; "
          "no cool-down after it", json.dumps(ledger(s))[:400])
        s.ag("revert", "--i-understand")
        ledger_put(s, [arec(10)])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--json")
        C(rc == 0, "attempts: a live change is no attempt (no gate)", out[:300])
    finally:
        s.close()


# the github door's sentence is gh_issue's (`gh_issue consent`, TASKS #777 R2): a sandbox's fake gh_issue answers this one
GH_CONSENT = "this posts a public issue (the sentence of the fake gh_issue)"
GH_CONSENT_FAKE = "#!/bin/sh\n[ \"$1\" = consent ] || exit 2\necho '{\"ok\":true,\"code\":\"consent\",\"text\":\"%s\"}'\n" % GH_CONSENT


def ask_rows(a):
    """the door table's ASK rows (agent.uc: what the owner is told), read from the copy the sandboxes run, + the github door's
    sentence (gh_issue's own, from the sandbox's fake)"""
    src = open(a.agent_uc).read()
    blk = src[src.index("const ASK = {"):src.index("// </door table>")]
    rows = {m.group(1): re.sub(r"\\(.)", r"\1", m.group(2)) for m in re.finditer(r"^\t(\w+): '((?:[^'\\]|\\.)*)',?$", blk, re.M)}
    rows["github"] = GH_CONSENT
    return rows


def g_ask(a, C):
    """TASKS #678: EVERY refusal that needs the owner's consent — the four doors through try, its dry run and run, and the attempt
    rule's three limits through try, its dry run, do and revert — says, in this order: ask the owner, the owner's sentence (the
    door table's ASK row), and only then the flag; every ASK row is reached by a refusal"""
    rows = ask_rows(a)
    seen = set()

    def chk(key, text, flag, what):
        seen.add(key)
        t = text or ""
        i, w, f = t.find("Ask the owner"), t.find(rows.get(key, "\0")), t.find(flag)
        C(0 <= i < w < f, "ask %s via %s: the owner, the owner's sentence, then %s" % (key, what, flag), t[:500])
    s = Sbx(a)
    try:
        s.put("env.txt", BOOT_ENV + "goi_config=%s-old\nnSerial=HWTC12345678\n" % CANARY["goi"])
        s.put("usr/libexec/omci-ng/gh_issue", GH_CONSENT_FAKE, 0o755)
        rc, out, err, j = s.ag("try", "env:goi_config=X", "--json")
        C(rc == 3 and j["code"] == "needs-ack", "try env:goi_config: rc 3 needs-ack", out[:300])
        chk("goi_config", j.get("error"), "--accept-one-way=goi_config", "try")
        rc, out, err, j = s.ag("try", "env:goi_config=X", "--dry-run", "--json")
        C(rc == 0 and j["needs"] == ["--accept-one-way=goi_config"], "dry run: needs the door", out[:300])
        chk("goi_config", j.get("ask"), "--accept-one-way=goi_config", "try --dry-run")
        rc, out, err, j = s.ag("try", "env:bootcmd=x", "--json")
        C(rc == 6, "try env:bootcmd: refused (not a trial)", out[:300])
        chk("slot", j.get("error"), "omng agent run --accept-one-way=slot", "try (not a trial)")
        rc, out, err, j = s.ag("try", "env:pp_reset=1", "--json")
        chk("wipe", j.get("error"), "omng agent run --accept-one-way=wipe", "try (not a trial)")
        for argv, key in ((["fw_setenv", "goi_config", "x"], "goi_config"), (["mtd", "erase", "uboot"], "uboot"),
                          (["sysupgrade", "/tmp/x.bin"], "slot"), (["echo", "firstboot"], "wipe"),
                          (["/usr/libexec/omci-ng/gh_issue", "submit", "--input", "/tmp/x.json"], "github")):
            rc, out, err, j = s.ag("run", "--json", "--", *argv)
            C(rc == 3 and j["code"] == "needs-ack", "run %s: rc 3 needs-ack" % " ".join(argv), out[:300])
            chk(key, j.get("error"), "--accept-one-way=" + key, "run " + " ".join(argv))
        # W1195: an answer row of the module's own identity entities (W1334 step 6: a custom profile's `list answer`,
        # gpon.u_NAME.answer, judged by its type key gpon.@profile.answer — the door's item rule); the journal makes no section
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        s.sh(U + " set gpon.u_t=profile && " + U + " commit gpon")
        rc, out, err, j = s.ag("try", "uci:gpon.u_t.answer+=256.get=6", "--json")
        C(rc == 3 and j["code"] == "needs-ack" and s.uci("gpon.u_t.answer") is None,
          "try gpon.u_t.answer+=256.get=6: rc 3 needs-ack, nothing written", out[:300])
        chk("identity", j.get("error"), "--accept-one-way=identity", "try gpon.u_t.answer+=256.get=6")
        rc, out, err, j = s.ag("try", "uci:gpon.u_t.answer+=7.get.0=0", "--dry-run", "--json")
        C(rc == 0 and j["needs"] == ["--accept-one-way=identity"], "dry run gpon.u_t.answer+=7.get.0=0: needs the identity door",
          out[:300])
        chk("identity", j.get("ask"), "--accept-one-way=identity", "try gpon.u_t.answer+=7.get.0=0 --dry-run")
        rc, out, err, j = s.ag("try", "uci:gpon.u_t.answer+=350.create=0", "--dry-run", "--json")
        C(rc == 0 and "--accept-one-way=identity" not in j["needs"], "dry run gpon.u_t.answer+=350.create=0: no identity door "
          "(not an identity class)", out[:300])
        rc, out, err, j = s.ag("run", "--json", "--", "uci", "add_list", "gpon.u_t.answer=257.get=0")
        C(rc == 3 and j["code"] == "needs-ack", "run naming gpon.u_t.answer: rc 3 needs-ack", out[:300])
        chk("identity", j.get("error"), "--accept-one-way=identity", "run uci add_list … gpon.u_t.answer")
        # the chip door (the board's own EEPROM chip)
        s.put("etc/config/sfp_eeprom", "config sfp_eeprom 'default'\n")
        s.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"sfp_i2c": {"chip_write": {"supported": True}}}))
        rc, out, err, j = s.ag("try", "uci:sfp_eeprom.default.chip_write=1", "--json")
        chk("chip", j.get("error") if j else None, "--accept-one-way=chip", "try chip_write=1")
        rc, out, err, j = s.ag("run", "--json", "--", "echo", "uci", "set", "sfp_eeprom.default.chip_write=1")
        chk("chip", j.get("error") if j else None, "--accept-one-way=chip", "run … chip_write=1")
        # the attempt rule's limits
        ledger_put(s, [arec(5000 + i, "accepted") for i in range(4)])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        chk("accepted", j.get("error"), "--i-understand", "try")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--dry-run", "--json")
        C(rc == 0 and "--i-understand" in j["needs"], "dry run: needs --i-understand", out[:300])
        chk("accepted", j.get("ask"), "--i-understand", "try --dry-run")
        ledger_put(s, [arec(5001, "refused"), arec(5000, "refused")])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        chk("refused", j.get("error"), "--i-understand", "try")
        rc, out, err, j = s.ag("do", "reregister", "--json")
        chk("refused", j.get("error"), "--i-understand", "do")
        ledger_put(s, [arec(30)])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", "--json")
        chk("cooldown", j.get("error"), "--i-understand", "try")
        rc, out, err, j = s.ag("do", "restart:omcid", "--json")
        chk("cooldown", j.get("error"), "--i-understand", "do")
        ledger_put(s, [])
        s.ag("try", "uci:gpon.onu.omcc_version=161")
        rc, out, err, j = s.ag("revert", "--json")
        chk("cooldown", j.get("error"), "--i-understand", "revert")
        C(seen == set(rows) and len(rows) == 10, "ask: every row of the door table's ASK was reached by a refusal (%s)" %
          sorted(set(rows) ^ seen))
    finally:
        s.close()


def mon_line(s, ploam, prev):
    """the monitor's document (its writer alive): PLOAM state and the state before it — what the revert timer reads in a sandbox"""
    s.put("proc/101/comm", "monitor\n")
    s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101, "monitor": {
        "ploam": {"state": ploam, "previous": prev}, "optic": {"los": False}}, "uptime_s": 1, "updated_s": 1}))


def seen(s, C, what, ticks=1):
    """the check that the revert timer made `ticks` whole observations of the state just written (Sbx.observed — TASKS #796:
    the timer groups wait on that, never on a sleep); a timer that stops ticking fails here"""
    return C(s.observed(ticks), "%s: the timer observed it" % what)


def step(s, C, what, *writes):
    """ONE step of a timer group's scene, made of several writes the revert timer reads (a clock and a document), each
    observed WHOLE before the next is made (TASKS #834 part BLA2): the check `what: the timer observed it`, as seen().
    WHY: a tick of the timer reads /proc/uptime, then the line's documents (ag_timer.c: now = ag_uptime_ms(), then observe()), and
    nothing makes those reads one snapshot. Two writes made between one tick's two reads are seen as a pair that never existed —
    the new document at the OLD clock — whatever order they are written in (BLA's clock-first walk() still left it: a tick that
    read the clock before both writes read the counter after them; the omcid-restart mutant survived it on master under load,
    2026-11-29). Observed one by one, no such pair can be seen: Sbx.observed returns after ticks + 2 reads of the clock made
    after the write, and the timer is ONE loop, so the tick that read the clock before the write had ended before the first of
    them — every tick that can read the next write started after this one. Write in the order the scene means: the clock first
    when the document's change happens AT the new second (resets at an uptime), the document first when it changed at the old
    second and the clock then moves on (a state held for a time)."""
    ok = True
    for w in writes:
        w()
        ok = s.observed() and ok
    return C(ok, "%s: the timer observed it" % what)


def verdict_after(s, C, what):
    """the verdict file once a tick that writes it (every 10th) has judged the state just written (TASKS #796: no wall-clock
    wait for it)"""
    seen(s, C, what + " (a verdict tick)", ticks=11)
    return (s.get("var/run/omci-ng/agent.verdict") or "").strip()


def rej_window(s, k, gap, admit=False, then=0):
    """the line after a credential trial's apply (uptime 3000): the module's own leave, then k windows `gap` s apart, each O5 then
    the OLT's Deactivate 80 ms after our Password (a real rejection), then (admit) O5 for good with the OLT's OMCI; the monitor
    walks the last window (3 -> 5 -> 2, or 5), the timer observing each state (TASKS #796: Sbx.observed, never a sleep); the
    timer's clock steps through its asks (4 steps 6 s apart, one observation each). True = the timer observed every step"""
    tl, pr = [(3000.5, 1, 5), (3001, 2, 1)], []
    for i in range(k):
        w = 3002 + gap * i
        tl += [(w, 3, 2), (w + 0.1, 4, 3), (w + 0.3, 5, 4), (w + 1, 2, 5)]
        pr += [(w + 0.5, "us", "Password", 7), (w + 0.58, "ds", "Deactivate_ONU-ID", 7)]
    end = 3002 + gap * k
    if admit:
        tl += [(end, 3, 2), (end + 0.1, 4, 3), (end + 0.3, 5, 4)]
        os_put(s, end + 2)
        for i in range(then):                       # (then: rejected again after that accepted session, held 70 s)
            w = end + 71 + gap * i
            tl += [(w - 1, 2, 5), (w, 3, 2), (w + 0.1, 4, 3), (w + 0.3, 5, 4), (w + 1, 2, 5)]
            pr += [(w + 0.5, "us", "Password", 7), (w + 0.58, "ds", "Deactivate_ONU-ID", 7)]
        if then:
            end = w + 2
    ev_put(s, tl, pr)
    obs = []
    mon_line(s, 3, 2)
    obs.append(s.observed())
    mon_line(s, 5, 4)
    obs.append(s.observed())
    if not admit or then:
        mon_line(s, 2, 5)
        obs.append(s.observed())            # (its own event before the clock moves: step()'s rule)
    up = end + 1
    for _ in range(4):
        up += 6
        s.uptime(up)
        obs.append(s.observed())
    return all(obs)


def g_credrevert(a, C):
    """TASKS #679 (c), the orchestrator's decision (W1053): a CREDENTIAL trial reverts only after REJECT_K (4) CONSECUTIVE real
    rejections with no acceptance between them — the timer's falls to O2 counted by THE attempt rule (fixes.uc
    attempt_rejections): CTC-shaped (a wrong password rejected every ~10 s) not after 3, reverted after the 4th, the verdict
    stored; Nokia-shaped correct (3 rejected windows of 121 s, then O5 with OMCI) never; Nokia-shaped wrong (4 windows) reverted;
    a refusal state the timer finds at its start is not taken for one; a trial of another option has no such trigger"""
    for label, gap, k_hold, admit in (("CTC-shaped", 10, 3, False), ("Nokia-shaped, correct", 121, 3, True),
                                      ("Nokia-shaped, wrong", 121, 3, False)):
        s = Sbx(a)
        try:
            mon_line(s, 5, 4)
            # (--revert-after 3600: the Nokia windows span ~8 min of the test's clock, past the default deadline)
            rc, out, err, j = s.ag("try", "uci:gpon.onu.ploam_password=NEWPW12345", "--revert-after", "3600", "--json")
            C(rc == 0 and "credential" in (journal_ok(s).get("judge") or []), "%s: applied, the journal's judge says credential" % label,
              out[:300])
            tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
            C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "%s: the timer started" % label)
            seen(s, C, "%s: O5 at the start" % label)
            mon_line(s, 1, 5)               # the module's own leave
            seen(s, C, "%s: the module's own leave" % label)
            for k in range(1, k_hold + 1):
                C(rej_window(s, k, gap), "%s: rejected window %d: the timer observed every step" % (label, k))
            if admit:
                s.uptime(3000 + gap * k_hold + 75)      # (out of O5 for over 60 s: a credential trial's grace is 10 min)
                seen(s, C, "%s: out of O5 for over 60 s" % label)
            C(s.uci("gpon.onu.ploam_password") == "NEWPW12345" and s.exists("etc/omci-ng/agent/open.json"),
              "%s: %d consecutive rejections -> no revert (an OLT may still admit it)" % (label, k_hold))
            if admit:
                C(rej_window(s, k_hold, gap, admit=True), "%s: the admitting window: the timer observed every step" % label)
                C(s.uci("gpon.onu.ploam_password") == "NEWPW12345" and s.exists("etc/omci-ng/agent/open.json"),
                  "%s: then admitted (O5 with OMCI): never reverted" % label)
                C(rej_window(s, k_hold, gap, admit=True, then=1), "%s: the rejection after it: the timer observed every step" %
                  label)
                C(s.uci("gpon.onu.ploam_password") == "NEWPW12345" and s.exists("etc/omci-ng/agent/open.json"),
                  "%s: one rejection after that acceptance: the count started again (1), no revert" % label)
            else:
                C(rej_window(s, k_hold + 1, gap), "%s: rejected window %d: the timer observed every step" % (label, k_hold + 1))
                ok = timer_until(s, lambda: s.uci("gpon.onu.ploam_password") == "0000000000" and
                                 not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s), 30)
                h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
                C(ok and h and h[-1]["by_close"] == "timer" and "refused the new credentials" in (h[-1]["why"] or ""),
                  "%s: reverted after the 4th consecutive rejection, by the timer, why said" % label, json.dumps(h[-1:])[:400])
                C([(x["id"], x["what"], x.get("outcome")) for x in ledger(s)] ==
                  [("agent:E1", "apply", "refused"), ("agent:E1", "undo", None)],
                  "%s: the refusal stored on the apply's attempt, the revert counted" % label, json.dumps(ledger(s))[:400])
            s.box.stop(tp)
        finally:
            s.close()
    s = Sbx(a)
    try:
        # the backstop: a credential trial out of O5 (its own leave, then O2 waiting for a window) for over 60 s — no revert; the
        # 10-min grace is what reverts it
        mon_line(s, 5, 4)
        s.ag("try", "uci:gpon.onu.nSerial=HWTC87654321", "--revert-after", "3600")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "grace: the timer started")
        seen(s, C, "grace: O5 at the start")
        mon_line(s, 1, 5)
        seen(s, C, "grace: the module's own leave")
        mon_line(s, 2, 1)
        seen(s, C, "grace: O2")
        s.uptime(3090)
        seen(s, C, "grace: 90 s later")
        C(s.uci("gpon.onu.nSerial") == "HWTC87654321", "grace: 90 s out of O5, not admitted yet -> no revert (10-min grace)",
          (s.get("etc/omci-ng/agent/history.jsonl") or "")[-400:])
        s.uptime(3605)
        C(timer_until(s, lambda: s.uci("gpon.onu.nSerial") == "HWTC12345678", 30), "grace: reverted once out of O5 for 10 min")
        s.box.stop(tp)
    finally:
        s.close()
    s = Sbx(a)
    try:
        mon_line(s, 5, 4)
        s.ag("try", "uci:gpon.onu.omcc_version=161")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "another option: the timer started")
        seen(s, C, "another option: O5 at the start")
        mon_line(s, 1, 5)
        seen(s, C, "another option: the module's own leave")
        ev_put(s, [(3000.5, 1, 5), (3001, 2, 1), (3002, 3, 2), (3002.1, 4, 3), (3002.3, 5, 4), (3003.5, 2, 5)],
               [(3003.01, "us", "Password", 7), (3003.09, "ds", "Deactivate_ONU-ID", 7)])
        mon_line(s, 2, 5)
        seen(s, C, "another option: the rejection")
        C(s.uci("gpon.onu.omcc_version") == "161" and s.exists("etc/omci-ng/agent/open.json"),
          "another option: no revert on a rejection (only a credential trial has this trigger)")
        s.box.stop(tp)
    finally:
        s.close()
    s = Sbx(a)
    try:
        mon_line(s, 2, 3)                   # the old credential's cycle, already there: 4 rejections BEFORE the apply
        ev_put(s, [(2950 + 10 * i, 2, 3) for i in range(5)],
               [x for i in range(4) for x in ((2958.9 + 10 * i, "us", "Password", 7), (2959 + 10 * i, "ds", "Deactivate_ONU-ID", 7))])
        s.ag("try", "uci:gpon.onu.nSerial=HWTC87654321")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "found at the start: the timer started")
        seen(s, C, "found at the start: the old cycle")
        C(s.uci("gpon.onu.nSerial") == "HWTC87654321", "found at the start: the refusal state the timer found first is not one")
        old_pr = [x for i in range(4) for x in ((2958.9 + 10 * i, "us", "Password", 7), (2959 + 10 * i, "ds", "Deactivate_ONU-ID", 7))]
        ev_put(s, [(2950 + 10 * i, 2, 3) for i in range(5)] + [(3000.5, 1, 2), (3001, 2, 1), (3002, 3, 2), (3002.1, 4, 3),
                                                              (3002.3, 5, 4), (3003, 2, 5)], old_pr)
        mon_line(s, 1, 2)
        seen(s, C, "found at the start: the module's own leave")
        mon_line(s, 5, 4)
        seen(s, C, "found at the start: O5")
        for t in (3010, 3016, 3022, 3028):         # (the first: a fall after the apply with no rejection of its own, then the clock)
            step(s, C, "found at the start: the clock at %d" % t, *(([lambda: mon_line(s, 2, 5)] if t == 3010 else []) +
                                                                     [lambda: s.uptime(t)]))
        C(s.uci("gpon.onu.nSerial") == "HWTC87654321", "found at the start: the old credential's 4 rejections before the apply "
          "never count")
        for k in range(1, 5):
            C(rej_window(s, k, 10), "found at the start: rejected window %d: the timer observed every step" % k)
        C(timer_until(s, lambda: s.uci("gpon.onu.nSerial") == "HWTC12345678", 30), "found at the start: 4 rejections after the "
          "apply revert it")
        s.box.stop(tp)
    finally:
        s.close()


def g_cooldown(a, C):
    """TASKS #679 (b): the revert timer's DEADLINE revert is an automated re-registration: it waits for the apply's outcome — held
    past the deadline while there is no verdict, reverted once 10 min have passed; with the OLT's verdict accepted (an O5 held
    with OMCI) it reverts at the deadline"""
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.omcc_version=161", "--revert-after", "60")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "deadline: the timer started")
        seen(s, C, "deadline: before it")
        s.uptime(3061)
        seen(s, C, "deadline: at it")                      # (its close ran and was held: observed() waits for the lock)
        C(s.uci("gpon.onu.omcc_version") == "161" and s.exists("etc/omci-ng/agent/open.json"),
          "deadline: no verdict on the apply yet -> the revert waits (the cool-down)")
        for t in (3080, 3120, 3190, 3260):    # (past a failed revert's 10 / 30 / 60 s back-off: a hold is no failure)
            s.uptime(t)
            seen(s, C, "deadline: the clock at %d" % t)
        C(tp.poll() is None and s.uci("gpon.onu.omcc_version") == "161", "deadline: still held 200 s later, the timer still "
          "running (the cool-down's answer is no failed revert)")
        s.uptime(3601)
        C(timer_until(s, lambda: s.uci("gpon.onu.omcc_version") == "160" and not s.exists("etc/omci-ng/agent/open.json"), 45),
          "deadline: reverted once 10 min passed since the apply")
        s.box.stop(tp)
    finally:
        s.close()
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.omcc_version=161", "--revert-after", "60")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "deadline (accepted): the timer started")
        ev_put(s, [(3000.5, 1, 5), (3001, 2, 1), (3002, 3, 2), (3002.1, 4, 3), (3002.3, 5, 4)])
        os_put(s, 3065)
        seen(s, C, "deadline (accepted): the OLT's verdict")
        s.uptime(3070)
        C(timer_until(s, lambda: s.uci("gpon.onu.omcc_version") == "160", 30), "deadline (accepted): the OLT's verdict known -> "
          "reverted at the deadline")
        s.box.stop(tp)
    finally:
        s.close()


UE_STUB = r"""#!/bin/sh
# `omng unit_env`'s stand-in (called as `ue_stub unit_env reset …` by a run, as `ue_stub reset --cancel` by the revert — the
# agent's OMNG_AGENT_UNIT_ENV): reset --go writes the reset's env marker pp_reset (--other-slot also retires image1, as unit_env.c
# TX_SLOT does), --cancel deletes the marker
echo "ue_stub $*" >> /w/calls.log
[ "$1" = unit_env ] && shift
[ "$1" = reset ] || exit 2
case " $* " in
*" --cancel "*) /w/usr/sbin/fw_setenv pp_reset; exit 0;;
*" --go "*)
	case " $* " in *" --other-slot "*) /w/usr/sbin/fw_setenv image1_is_valid 0; /w/usr/sbin/fw_setenv committed_image 0;; esac
	/w/usr/sbin/fw_setenv pp_reset 0; exit 0;;
esac
exit 2
"""


def g_runsave(a, C):
    """W1024, W1283: the rail for `run` — every run reads the boot loader settings, the configuration, the profiles, the pretence
    and the rc.d links before and after its command, whatever its spelling, and revert E<n> gives back what it changed
    (config_onu factoryreset, uci commit, sed -i, a script); unit_env reset --go's undo is the program's own cancel"""
    s = Sbx(a)
    try:
        env0 = ("bootdelay=3\ngoi_config=%s-old\nipaddr=192.168.1.10\nnetmask=255.255.255.0\ngatewayip=192.168.1.254\n"
                "nSerial=%s\nnPassword=%s\nomci_loid=%s\nomci_lpwd=%s\nsfp_a0_low_128=orig\n" %
                (CANARY["goi"], CANARY["serial"], CANARY["ploam"], CANARY["loid"], CANARY["lpwd"]))
        s.put("env.txt", env0)
        gpon_fr = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/sbin/config_onu", "factoryreset")
        C(rc == 0 and j["revertible"] is True and {"env:ipaddr", "env:nPassword", "env:omci_loid", "env:omci_lpwd", "env:nSerial",
          "env:gatewayip", "env:sfp_a0_low_128", "file:/etc/config/gpon"} <= set(j["saved"]) and "env:goi_config" not in j["saved"]
          and "192.168.1.1\n" in s.get("env.txt") and s.uci("gpon.onu.nSerial") is None, "run factoryreset: run, every boot loader "
          "variable it changed and /etc/config/gpon saved (W1036: it resets the canonical store too)", out[:500])
        eid = j["id"]
        texts = (s.get("etc/omci-ng/agent/history.jsonl") or "") + (s.get("var/run/omci-ng/agent.json") or "") + out
        C(not [k for k, v in CANARY.items() if v in texts], "run factoryreset: no credential value in history / agent.json / reply")
        rc, out, err, j = s.ag("revert", eid, "--json")
        C(rc == 0 and j["code"] == "reverted" and sorted(s.get("env.txt").splitlines()) == sorted(env0.splitlines()) and
          s.get("etc/config/gpon") == gpon_fr, "revert of the factoryreset: the boot loader settings back, every variable, and "
          "/etc/config/gpon byte for byte", out[:400] + s.get("env.txt"))
        rc, out, err, j = s.ag("revert", eid, "--json")
        C(rc == 7 and "closed already: reverted" in j["error"], "revert it again: closed already", out[:300])
        # a value changed again since is kept (the trial's rule)
        s.ag("run", "--", "/w/usr/sbin/config_onu", "factoryreset")
        s.sh("/w/usr/sbin/fw_setenv ipaddr 10.0.0.5")
        # (E2 restores credentials: a re-registration right after E1's — the cool-down, passed)
        rc, out, err, j = s.ag("revert", "--json", "E2", "--i-understand")
        env = dict(l.split("=", 1) for l in s.get("env.txt").splitlines() if "=" in l)
        C(rc == 0 and j["code"] == "partly" and env["ipaddr"] == "10.0.0.5" and env["nPassword"] == CANARY["ploam"],
          "revert after a later change: that value kept (partly), the rest restored", out[:400])
        # the configuration: a uci commit, a file it creates
        gpon0 = s.get("etc/config/gpon")
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        rc, out, err, j = s.ag("run", "--json", "--", "sh", "-c", "%s set gpon.onu.uvlan=77 && touch /w/etc/config/newpkg && "
                               "%s set newpkg.x=thing && %s commit" % (U, U, U))
        C(rc == 0 and j["revertible"] and {"file:/etc/config/gpon", "file:/etc/config/newpkg"} <= set(j["saved"]) and
          s.uci("gpon.onu.uvlan") == "77", "run uci commit: the configuration files it changed saved", out[:400])
        h = (s.get("etc/omci-ng/agent/history.jsonl") or "") + (s.get("var/run/omci-ng/agent.json") or "")
        C("option uvlan" not in h and "(%d bytes)" % len(gpon0) in h, "run uci commit: history shows a file's size, never its "
          "text (/etc/config/gpon holds credentials)")
        rc, out, err, j = s.ag("revert", j["id"], "--json")
        C(rc == 0 and s.get("etc/config/gpon") == gpon0 and not s.exists("etc/config/newpkg"),
          "revert of the uci commit: /etc/config/gpon byte for byte, the new file removed", out[:300])
        # unit_env reset --go waits for the next start: the wipe door (a restart before the revert commits it — W1032 F2), and with
        # the acknowledgement its revert is the same program's reset --cancel, learnt from the program's own record (the env marker
        # pp_reset, W1283) — the stand-in is what the agent runs as `omng unit_env` (OMNG_AGENT_UNIT_ENV)
        s.put("usr/bin/ue_stub", UE_STUB, 0o755)
        ue = {"OMNG_AGENT_UNIT_ENV": "/w/usr/bin/ue_stub"}
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/ue_stub", "unit_env", "reset", "--go", env=ue)
        C(rc == 3 and j["needs"] == ["--accept-one-way=wipe"] and "ue_stub" not in s.calls(), "run unit_env reset --go: the wipe door, "
          "nothing run", out[:300])
        rc, out, err, j = s.ag("run", "--accept-one-way=wipe", "--json", "--", "/w/usr/bin/ue_stub", "unit_env", "reset", "--go", env=ue)
        C(rc == 0 and j["revertible"] and j["saved"] == ["cmd:/w/usr/bin/ue_stub reset --cancel"] and j["doors"] == ["wipe"] and
          "pp_reset=0" in s.get("env.txt"), "run unit_env reset --go (acknowledged): its cancel kept (and only it)", out[:300])
        s.ag("revert", j["id"], env=ue)
        C("ue_stub reset --cancel" in s.calls() and "pp_reset" not in s.get("env.txt"), "revert of unit_env reset --go: reset "
          "--cancel run")
        # --other-slot: the other slot erased and marked invalid — the revert cancels the reset and leaves the slot's variables (an
        # env restore would call an erased slot valid)
        rc, out, err, j = s.ag("run", "--accept-one-way=wipe,slot", "--json", "--", "/w/usr/bin/ue_stub", "unit_env", "reset", "--go",
                               "--other-slot", env=ue)
        C(rc == 0 and j["saved"] == ["cmd:/w/usr/bin/ue_stub reset --cancel"] and "image1_is_valid=0" in s.get("env.txt"),
          "run unit_env reset --go --other-slot: only the cancel kept, not the slot variables", out[:300])
        s.ag("revert", j["id"], env=ue)
        C("pp_reset" not in s.get("env.txt") and "image1_is_valid=0" in s.get("env.txt"), "revert of reset --other-slot: the "
          "marker gone, the erased slot still invalid")
        # a reset already pending before the command: not this run's (nothing to cancel for it)
        s.sh("/w/usr/sbin/fw_setenv pp_reset 0")
        rc, out, err, j = s.ag("run", "--accept-one-way=wipe", "--json", "--", "/w/usr/bin/ue_stub", "unit_env", "reset", "--go", env=ue)
        C(rc == 0 and j["revertible"] is False, "run unit_env reset --go over a pending reset: nothing of this run's to cancel",
          out[:300])
        # the cancel itself (no door: it erases nothing) removes the program's record: not revertible — a restore of the env would
        # re-arm a reset to defaults no one acknowledged (the wipe door)
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/ue_stub", "unit_env", "reset", "--cancel", env=ue)
        C(rc == 0 and j["revertible"] is False and j["saved"] == [] and "pp_reset" not in s.get("env.txt") and
          "pending reset to defaults was taken back" in (j["warning"] or ""), "run unit_env reset --cancel: not revertible (the "
          "reset is never re-armed by a revert), said", out[:400])
        rc, out, err, j = s.ag("revert", j["id"], "--json")
        C(rc == 7 and "pp_reset" not in s.get("env.txt"), "revert of the cancel: nothing to undo, the reset stays cancelled", out[:300])
        # W1283: ANY spelling of a writer is saved — a script, sed -i, an editor; a credential it writes stays out of the history
        gpon1 = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("run", "--json", "--", "sed", "-i", "s/omcc_version '160'/omcc_version '128'/", "/w/etc/config/gpon")
        C(rc == 0 and j["saved"] == ["file:/etc/config/gpon"] and "'128'" in s.get("etc/config/gpon"), "run sed -i on a "
          "configuration file: saved (no table names sed)", out[:300])
        s.ag("revert", j["id"])
        C(s.get("etc/config/gpon") == gpon1, "revert of the sed -i: the file byte for byte")
        s.put("usr/bin/credset", "#!/bin/sh\n/w/usr/sbin/fw_setenv nPassword %s\n/w/usr/sbin/fw_setenv omci_lpwd %s\n" %
              (CANARY["ploam"] + "X", CANARY["lpwd"] + "X"), 0o755)
        env2 = s.get("env.txt")
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/credset")
        C(rc == 0 and set(j["saved"]) == {"env:nPassword", "env:omci_lpwd"}, "run of a script writing U-Boot credentials: both "
          "saved", out[:300])
        eid = j["id"]
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/sbin/fw_setenv", "omci_loid", CANARY["loid"] + "Y")
        texts = (s.get("etc/omci-ng/agent/history.jsonl") or "") + (s.get("var/run/omci-ng/agent.json") or "")
        C(rc == 0 and j["saved"] == ["env:omci_loid"] and not [k for k, v in CANARY.items() if v in texts] and
          "fw_setenv omci_loid (hidden)" in texts, "a credential a run changes: its value in neither the history nor agent.json "
          "(the saved change hidden, the command line's copy masked)", texts[-600:])
        # (each revert re-registers with the old credentials: the cool-down of the attempt rule, passed)
        r1 = s.ag("revert", j["id"], "--i-understand", "--json")
        r2 = s.ag("revert", eid, "--i-understand", "--json")
        C(r1[0] == 0 and r2[0] == 0 and sorted(s.get("env.txt").splitlines()) == sorted(env2.splitlines()),
          "revert of the credential runs: the env as it was", r1[1][:300] + r2[1][:300])
        # a credential's value never reaches the history, CHANGED OR NOT: the U-Boot one rewritten with its current value, the
        # option table's one (gpon.onu.nSerial) merely named on a command line
        ser = s.uci("gpon.onu.nSerial")
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/sbin/fw_setenv", "nPassword", CANARY["ploam"])
        rc2, out2, err2, j2 = s.ag("run", "--json", "--", "echo", "serial", ser or "HWTC12345678")
        texts = (s.get("etc/omci-ng/agent/history.jsonl") or "") + (s.get("var/run/omci-ng/agent.json") or "")
        C(rc == 0 and j["saved"] == [] and rc2 == 0 and ser and CANARY["ploam"] not in texts and ser not in texts and
          "fw_setenv nPassword (hidden)" in texts and "echo serial (hidden)" in texts, "a credential's value an unchanged run "
          "names (fw_setenv nPassword <its value>, a uci credential's value): in neither the history nor agent.json",
          texts[-600:])
        # a command that rewrites nothing the API keeps: nothing saved, nothing to revert (said so)
        rc, out, err, j = s.ag("run", "--json", "--", "echo", "x")
        C(rc == 0 and j["revertible"] is False and j["saved"] == [], "run echo: nothing saved", out[:300])
        rc, out, err, j = s.ag("revert", j["id"], "--json")
        C(rc == 7 and "changed nothing the API keeps" in j["error"], "revert of it: nothing to undo, said", out[:300])
    finally:
        s.close()


# W1024 (W1022 81-86): the boot loader settings a stock FALC ON env boots through (device_backup/mtd1_uboot_env.bin, DATA) + a
# custom script the boot command runs (mypre) — the door table must find the scripts in the module's OWN settings
BOOT_ENV = """bootcmd=run flash_flash
preboot=run mypre
mypre=gpio set 3
flash_flash=run select_image boot_image
select_image=setenv activate_image -1;if itest *${magic_addr} == ${magic_val} ; then setenv c_img 0;fi
boot_image=run boot_image${c_img};
boot_image0=run kernel0_from_sf flashargs addip addmtdparts0 addmisc && bootm ${ram_addr}
boot_image1=run kernel1_from_sf flashargs addip addmtdparts1 addmisc && bootm ${ram_addr}
kernel0_from_sf=sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}
kernel1_from_sf=sf probe 0;sf read ${ram_addr} ${kernel1_offs} ${max_kernel_size}
addip=setenv bootargs ${bootargs} ip=${ipaddr}:${serverip}:${gatewayip}:${netmask}:${hostname}:${netdev}:off
addmisc=setenv bootargs ${bootargs} ethaddr=${ethaddr} ${mtdparts}
addmtdparts0=setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)
addmtdparts1=setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)
flashargs=setenv bootargs rootfstype=squashfs,jffs2
committed_image=0
image0_is_valid=1
image1_is_valid=1
max_kernel_size=180000
ram_addr=80F00000
kernel0_offs=0xC0000
kernel1_offs=0x800000
magic_addr=0xBF200038
magic_val=0xDEADBEEF
act_img_addr=0xBF20003C
ipaddr=192.168.1.10
netmask=255.255.255.0
bootdelay=3
"""
# every boot-selecting change, with the values that must ALL be refused as trials (W1022 81: committed_image=1 escaped)
BOOT_CHANGES = ["committed_image=0", "committed_image=1", "committed_image=5", "committed_image=", "image0_is_valid=0",
                "image0_is_valid=1", "image1_is_valid=0", "image1_is_valid=", "bootcmd=run flash_flash", "bootcmd=", "bootcmd=reset",
                "preboot=", "altbootcmd=run x", "bootargs=init=/bin/sh", "select_image=", "flash_flash=run boot_image1",
                "boot_image=run boot_image1", "boot_image0=", "boot_image1=run kernel0_from_sf", "kernel0_from_sf=",
                "kernel1_from_sf=sf probe 0", "kernel0_from_sf_std=x", "kernel0_offs=0x800000", "kernel1_offs=0", "max_kernel_size=1",
                "ram_addr=0", "flashargs=", "addmisc=", "addmtdparts0=", "addmtdparts1=x", "mtdparts=", "magic_addr=0",
                "magic_val=0", "act_img_addr=0", "addip=", "mypre=reset", "image0_addr=0", "bootcount=9", "bootlimit=1",
                "upgrade_available=1"]
PLAIN_ENV = ["ipaddr=192.168.1.20", "netmask=255.255.0.0", "bootdelay=5", "bootdelay=0", "agent_test_var=1", "ethaddr=02:00:00:00:00:01"]


def g_runmask(a, C):
    """W1433 part AU1: what a run keeps of its command line and of its output"""
    s = Sbx(a)
    try:
        pw_hex = " ".join("0x%02x" % b for b in CANARY["ploam"].encode())
        s.put("env.txt", "bootdelay=3\nnSerial=%s\nnPassword=%s\ngoi_config=%s-old\n" % (CANARY["serial"], pw_hex, CANARY["goi"]))
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        s.sh(U + " set gpon.onu.omci_lpwd=%s && %s commit gpon" % (CANARY["lpwd"] + "99", U))

        def hist():
            return (s.get("etc/omci-ng/agent/history.jsonl") or "") + (s.get("var/run/omci-ng/agent.json") or "")
        # (1) BY THE KEY: typed values no setting holds, in commands that did not land
        for what, argv, typed in (
                ("a refused uci set", ["uci", "-c", "/w/nonexistent", "set", "gpon.onu.ploam_password=ZQTYPED7701"], ["ZQTYPED7701"]),
                ("a shell line, quoted, with a blank", ["sh", "-c", "uci -c /w/nonexistent set gpon.onu.omci_loid='ZQTYPED 7702'; exit 1"],
                 ["ZQTYPED", "7702"]),
                ("fw_setenv NAME VALUE... (echoed)", ["echo", "fw_setenv", "nPassword", "0x5a", "0x51", "0x37", "0x37", "0x30", "0x33"],
                 ["0x37 0x37 0x30 0x33"]),
                ("NAME=VALUE of a U-Boot credential", ["echo", "omci_lpwd=ZQTYPED7704"], ["ZQTYPED7704"])):
            rc, out, err, j = s.ag("run", "--json", "--", *argv)
            h = hist()
            C(rc == 0 and j and j.get("ok") and h and not [x for x in typed if x in h] and "(hidden)" in h,
              "runmask key: %s — the typed value hidden in the history" % what, (out[:200], [x for x in typed if x in h]))
        # (2) BY THE TWIN: a stored value typed in its other notation
        lp = CANARY["lpwd"] + "99"
        for what, argv, gone in (
                ("the ASCII of the env's hex nPassword", ["echo", "pw", CANARY["ploam"]], CANARY["ploam"]),
                ("the hex of a uci credential's ASCII", ["echo", lp.encode().hex()], lp.encode().hex()),
                ("... in capitals", ["echo", lp.encode().hex().upper()], lp.encode().hex().upper()),
                ("... as 0x items, comma-separated", ["echo", ",".join("0x%02X" % b for b in lp.encode())], "0x%02X" % lp.encode()[2])):
            rc, out, err, j = s.ag("run", "--json", "--", *argv)
            C(rc == 0 and gone not in hist(), "runmask twin: %s — hidden" % what, out[:200])
        # controls: what is no credential stays shown
        rc, out, err, j = s.ag("run", "--json", "--", "echo", "gpon.onu.ploam_password_fmt=hex", "uvlan=77")
        C(rc == 0 and "ploam_password_fmt=hex uvlan=77" in hist(), "runmask control: a non-credential option's value shown")
        rc, out, err, j = s.ag("run", "--json", "--", "echo", "cal", CANARY["goi"] + "-old")
        C(rc == 0 and "echo cal %s-old" % CANARY["goi"] in hist(), "runmask control: goi_config's value is no credential (the "
          "'credential' filter): shown")
        # the capture: 8 MiB printed — the run's directory never holds it; the last 4096 bytes and the exit status as before
        n = 8 << 20
        rc, out, err, j = s.ag("run", "--json", "--", "sh", "-c", "yes 0123456789abcdef | head -c %d; du -sk /w/tmp/agent_run.* "
                               "> /w/du.txt; echo E1 >&2; exit 5" % n, timeout=600)
        du = (s.get("du.txt") or "").split()
        want = (("0123456789abcdef\n" * (n // 17 + 1))[:n])[-4096:]
        C(rc == 0 and j and j.get("exit") == 5 and j.get("stdout_tail") == want and j.get("stderr_tail") == "E1\n" and du and
          int(du[0]) <= 16, "runmask capture: 8 MiB printed, the run's directory held %s KiB (<= 16), the tails and the exit "
          "status as before" % (du[0] if du else "?"), (out[:300], du))
        t0 = time.time()
        rc, out, err, j = s.ag("run", "--json", "--timeout", "2", "--", "sleep", "60", timeout=120)
        el = time.time() - t0
        C(rc == 0 and j and j.get("exit") not in (0, None) and el < 10, "runmask capture: the command's own --timeout stops it "
          "(%.1f s)" % el, out[:300])
        # a boot word with an unclosed ${: every name it could be is a script — never a thrown regexp
        s.put("env.txt", "bootdelay=3\nbootcmd=run flash_flash a${b\nflash_flash=run boot_image\nboot_image=bootm 0\naXb=1\n"
              "ipaddr=192.168.1.10\n")
        rc, out, err, j = s.ag("try", "env:ipaddr=192.168.1.20", "--dry-run", "--json")
        c0 = ((j or {}).get("changes") or [{}])[0]
        C(rc == 0 and j and j.get("code") == "dry-run" and c0.get("door") is None, "runmask boot word a${b: an ordinary variable "
          "stays an ordinary trial", (out + err)[-300:])
        rc, out, err, j = s.ag("try", "env:aXb=2", "--dry-run", "--json")
        c0 = ((j or {}).get("changes") or [{}])[0]
        C(rc == 6 and c0.get("door") == "slot", "runmask boot word a${b: a variable it could name is a script the boot command "
          "runs (door slot)", (out + err)[-300:])
    finally:
        s.close()


def g_doors(a, C):
    s = Sbx(a)
    try:
        s.put("env.txt", BOOT_ENV + "goi_config=%s-old\nnSerial=HWTC12345678\n" % CANARY["goi"])
        # every other U-Boot variable is an ORDINARY trial (the user's three doors; W1022 74, 76, 83): old value saved, reverted
        for ch in PLAIN_ENV:
            name, val = ch.split("=", 1)
            before = s.get("env.txt")
            rc, out, err, j = s.ag("try", "env:" + ch, "--dry-run", "--json")
            c0 = (j or {}).get("changes", [{}])[0]
            C(rc == 0 and j["code"] == "dry-run" and c0.get("door") is None and c0.get("effect") == "uboot",
              "env %s: dry run = an ordinary trial (no door)" % ch, out[:300])
            rc, out, err, j = s.ag("try", "env:" + ch, "--json")
            C(rc == 0 and j["code"] == "applied" and ("%s=%s" % (name, val)) in s.get("env.txt") and
              ("fw_setenv %s %s" % (name, val)) in s.calls(), "env %s: applied as a trial, through fw_setenv" % ch, out[:300])
            s.ag("revert")
            C(sorted(s.get("env.txt").splitlines()) == sorted(before.splitlines()), "env %s: the revert puts every setting back "
              "(the fake writer appends: compared as a set of lines)" % ch)
        # the boot loader page's checker on a variable it knows: a NOTE, never a door or a refusal
        s.put("uboot_policy", "bootdelay danger\n")
        rc, out, err, j = s.ag("try", "env:bootdelay=0", "--dry-run", "--json")
        c0 = (j or {}).get("changes", [{}])[0]
        C(rc == 0 and c0.get("door") is None and "checker" in (c0.get("note") or ""), "env bootdelay=0: the checker's finding "
          "is the change's note (a rail)", out[:300])
        s.put("uboot_policy", "")
        # WHAT BOOTS IS NEVER A TRIAL — every boot-selecting variable and value, in try, its dry run and run (one table)
        env0 = s.get("env.txt")
        for ch in BOOT_CHANGES:
            name, val = ch.split("=", 1)
            rc, out, err, j = s.ag("try", "env:" + ch, "--dry-run", "--json")
            c0 = (j or {}).get("changes", [{}])[0]
            C(rc == 6 and j and j["code"] == "refused" and c0.get("door") == "slot" and "run --accept-one-way=slot" in j["error"]
              and set(c0) >= {"target", "from", "to", "effect", "door", "note"},
              "boot %s: dry run refused (door slot, the run command named, the change's from / to / effect shown)" % ch, out[:300])
            rc, out, err, j = s.ag("try", "env:" + ch, "--json")
            C(rc == 6 and j["code"] == "refused" and s.get("env.txt") == env0 and not s.exists("etc/omci-ng/agent/open.json"),
              "boot %s: try refused, nothing written, no journal" % ch, out[:300])
            argv = ["fw_setenv", name] + ([val] if val else [])
            rc, out, err, j = s.ag("run", "--json", "--", *argv)
            C(rc == 3 and j and j.get("needs") == ["--accept-one-way=slot"], "boot %s: run -- fw_setenv needs the slot door "
              "(the same table)" % ch, out[:300])
        rc, out, err, j = s.ag("try", "env:committed_image=1", "--accept-one-way=slot", "--json")
        C(rc == 2 and j["code"] == "usage" and s.get("env.txt") == env0, "try has no slot door to pass (rc 2)", out[:300])
        rc, out, err, j = s.ag("try", "env:foo=1", "--accept-one-way=uboot", "--json")
        C(rc == 2 and j["code"] == "usage", "try has no uboot door to pass (rc 2)", out[:300])
        for ch in PLAIN_ENV:
            rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/sbin/fw_setenv", *ch.split("=", 1))
            C(rc == 0, "run -- fw_setenv %s: no door (an ordinary variable)" % ch, out[:300])
        s.put("env.txt", env0)
        old = s.get("env.txt")
        rc, out, err, j = s.ag("try", "env:goi_config=%s-new" % CANARY["goi"], "--json")
        C(rc == 3 and "goi_config" in j["error"] and s.get("env.txt") == old and j["changes"][0]["door"] == "goi_config",
          "goi_config: door goi_config, nothing written, the change shown", out[:300])
        rc, out, err, j = s.ag("try", "env:goi_config=%s-new" % CANARY["goi"], "--accept-one-way=goi_config", "--json")
        e = journal_ok(s)
        C(rc == 0 and e["changes"][0]["old"] == CANARY["goi"] + "-old" and ("goi_config=%s-new" % CANARY["goi"]) in s.get("env.txt"),
          "goi_config: the old value in the journal, then written", out[:300])
        s.ag("revert")
        C(("goi_config=%s-old" % CANARY["goi"]) in s.get("env.txt"), "goi_config: reverted to the stored copy")
        vec = [(["mtd", "write", "/tmp/x", "uboot_env"], {"goi_config"}), (["dd", "if=/tmp/x", "of=/dev/mtd1"], {"goi_config"}),
               (["mtd", "erase", "uboot"], {"uboot"}), (["dd", "if=/tmp/x", "of=/dev/mtd0"], {"uboot"}),
               (["fw_setenv", "bootcmd", "x"], {"slot"}), (["fw_setenv", "goi_config", "x"], {"goi_config"}),
               (["fw_setenv", "-s", "/tmp/f"], {"slot", "goi_config", "wipe"}),
               (["sysupgrade", "/tmp/x.bin"], {"slot"}), (["dd", "if=/tmp/x", "of=/dev/mtd3"], {"slot"}),
               (["omng", "flash_test", "run"], {"slot"}), (["config_onu", "switch"], {"slot"}),
               (["config_onu", "uboot_set", "/tmp/b", "0011aabb"], {"slot"}), (["omng", "unit_env", "rebuild", "--go"], {"goi_config"}),
               (["omng", "unit_env", "reset", "--go", "--other-slot"], {"slot", "wipe"}),
               # (the negatives RUN: echo stands in front of a command the box must never execute)
               (["echo", "omng", "unit_env", "rebuild", "--plan"], set()), (["echo", "omng", "unit_env", "reset", "--plan"], set()),
               (["echo", "config_onu", "factoryreset"], set()), (["echo", "fw_setenv", "ipaddr", "192.168.1.30"], set()),
               (["cat", "/proc/mtd"], set()), (["ls", "/tmp"], set()), (["dd", "if=/dev/mtd1", "of=/tmp/x"], set()),
               # (the follow-up: the overlay wiped = this journal gone, nothing to revert from: door wipe)
               (["firstboot", "-y"], {"wipe"}), (["/sbin/jffs2reset", "-y", "-r"], {"wipe"}), (["jffs2mark", "-y"], {"wipe"}),
               (["echo", "firstboots"], set()),
               # W1037 (W1032 F1-F3): BY EFFECT — every route to a door's effect, whatever its name
               (["echo", "omng", "unit_env", "reset", "--go"], {"wipe"}), (["echo", "omng", "unit_env", "reset", "--go", "--reboot"], {"wipe"}),
               (["fw_setenv", "pp_reset", "1"], {"wipe"}), (["echo", "fw_setenv", "pp_reset", "1"], {"wipe"}),
               (["fw_setenv", "bootdelay", "-1"], {"slot"}), (["sh", "-c", "fw_setenv bootdelay -1"], {"slot"}),
               (["fw_setenv", "bootdelay", "x9"], {"slot"}), (["echo", "fw_setenv", "bootdelay", "5"], set()),
               (["echo", "config_onu", "update"], {"goi_config"}), (["echo", "uci", "set", "gpon.goi.overwrite=1"], {"goi_config"}),
               (["echo", "ubus", "call", "rpc-sys", "factory"], {"wipe"}), (["echo", "ubus", "call", "luci.gpon", "unit_env_reset"], {"wipe"}),
               (["echo", "ubus", "call", "luci.gpon", "unit_env_reset_plan"], set()),
               (["echo", "ubus", "call", "luci.gpon", "slot_switch"], {"slot"}), (["echo", "omng", "flash_map", "copy", "run"], {"slot"}),
               (["echo", "omng", "flash_map", "copy", "plan"], set()), (["echo", "mtd", "erase", "rootfs_data"], {"wipe"}),
               (["echo", "ubus", "call", "luci.gpon", "goi_store"], {"goi_config"}), (["echo", "ubus", "call", "rpc-sys", "upgrade_start"], {"slot"})]
        for argv, want in vec:
            rc, out, err, j = s.ag("run", "--json", "--", *argv)
            if want:
                C(rc == 3 and set(j.get("needs") or []) == {"--accept-one-way=" + d for d in want}, "run door scan: %s -> %s" %
                  (" ".join(argv), sorted(want)), out[:300])
            else:
                C(rc == 0, "run door scan: %s -> none (runs)" % " ".join(argv), out[:300])
        rc, out, err, j = s.ag("run", "--accept-one-way=wipe", "--json", "--", "echo", "firstboot")
        C(rc == 0 and j["doors"] == ["wipe"], "run: the wipe door passed with its acknowledgement", out[:300])
        T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
        C(any(l.startswith("door wipe ") and "no revert can undo it" in l for l in T.get("safety", [])) and
          any(l.startswith("door.wipe.run ") and "firstboot" in l for l in T.get("safety", [])),
          "safety topic: the wipe door, why it is one-way, what run looks for")
        rc, out, err, j = s.ag("run", "--accept-one-way=slot", "--json", "--", "echo", "hello")
        C(rc == 0 and j["stdout_tail"] == "hello\n", "run: output captured, recorded")
        # TASKS #670: no slot action in `do` (a slot write is `run` behind the slot door, above)
        rc, out, err, j = s.ag("do", "boot-slot:1", "--json")
        C(rc == 2 and j and j["code"] == "usage" and "unknown action" in j["error"], "do boot-slot: no such action", out[:300])
        rc, out, err, j = s.ag("do", "--json", "reregister", "--accept-one-way=slot")
        C(rc == 2 and j and j["code"] == "usage", "do: takes no door", out[:300])
    finally:
        s.close()


def g_chipdoor(a, C):
    """the chip door (agent.uc DOORS.chip, its write route): through the API, switching sfp_eeprom.default.chip_write on, and an
    a0_* value while it is on, write the board's own EEPROM chip, which a revert never takes back — a one-way door asked like the
    others, nothing set without it; on a board whose chip cannot be written (sfp_i2c.json chip_write.supported false) the six
    values and the switch are ordinary settings; switching it off, emptying a field or a value already in place is no door; an
    unreadable status counts as the door; run's scan finds a command setting the switch, one writing chip_a0, and a field set
    while the switch is on"""
    rows = ask_rows(a)
    s = Sbx(a)
    CFG = "etc/config/sfp_eeprom"

    def doc(sup):
        if sup is None:
            p = os.path.join(s.w, "var/run/omci-ng/sfp_i2c.json")
            if os.path.exists(p):
                os.unlink(p)
            return
        s.put("var/run/omci-ng/sfp_i2c.json", json.dumps({"schema": "omci-ng/1", "tool": "sfp_i2c", "sfp_i2c": {"chip_write": {
            "supported": sup, "why_not": None if sup else "engine", "armed": False, "state": "never", "reason": None,
            "journal": "none"}}}))

    def cfg(on):
        s.put(CFG, "config sfp_eeprom 'default'\n\toption a0_vendor_name 'OLDVEND'\n" + ("\toption chip_write '%s'\n" % on if on else ""))

    def asked(rc, j, what):
        e = (j or {}).get("error") or ""
        i, w, f = e.find("Ask the owner"), e.find(rows.get("chip", "\0")), e.find("--accept-one-way=chip")
        C(rc == 3 and j and j["code"] == "needs-ack" and 0 <= i < w < f, "chip door, %s: rc 3 needs-ack; the owner, the owner's "
          "sentence, then --accept-one-way=chip" % what, (e or "")[:400])

    def door_of(j, target):
        return next((c.get("door") for c in (j or {}).get("changes", []) if c.get("target") == target), "absent")
    try:
        GATE, NAME = "uci:sfp_eeprom.default.chip_write", "uci:sfp_eeprom.default.a0_vendor_name"
        C("chip" in rows and "chip_a0.original" in rows["chip"] and "does not take the chip back" in rows["chip"],
          "chip door: its ASK row is the coordinator's sentence")
        # (1) switching on, on a board whose chip can be written
        doc(True); cfg(None)
        before = s.get(CFG)
        rc, out, err, j = s.ag("try", GATE + "=1", "--json")
        asked(rc, j, "switching chip_write on")
        C(door_of(j, GATE) == "chip" and s.get(CFG) == before and s.uci("sfp_eeprom.default.chip_write") is None and
          not s.exists("etc/omci-ng/agent/open.json"), "chip door, switching on: nothing set, no trial opened", out[:300])
        rc, out, err, j = s.ag("try", GATE + "=1", "--dry-run", "--json")
        C(rc == 0 and j["needs"] == ["--accept-one-way=chip"] and door_of(j, GATE) == "chip",
          "chip door, switching on: the dry run needs --accept-one-way=chip", out[:300])
        rc, out, err, j = s.ag("try", GATE + "=1", "--accept-one-way=chip", "--json")
        C(rc == 0 and j["code"] == "applied" and s.uci("sfp_eeprom.default.chip_write") == "1",
          "chip door, switching on with the door: applied", out[:300])
        s.ag("revert")
        C(s.uci("sfp_eeprom.default.chip_write") is None, "chip door: the revert takes the setting back (never the chip)")
        # switching on together with a value: the door, nothing set
        rc, out, err, j = s.ag("try", GATE + "=1", NAME + "=NEWVEND", "--json")
        asked(rc, j, "switching on with a value")
        C(s.uci("sfp_eeprom.default.a0_vendor_name") == "OLDVEND" and s.uci("sfp_eeprom.default.chip_write") is None,
          "chip door, switching on with a value: nothing set", out[:300])
        # a value while the switch is off: no door
        rc, out, err, j = s.ag("try", NAME + "=NEWVEND", "--dry-run", "--json")
        C(rc == 0 and "--accept-one-way=chip" not in j["needs"] and door_of(j, NAME) is None,
          "chip door: a value while the switch is off is an ordinary setting", out[:300])
        # (2) each of the six values while it is on
        cfg("1")
        for opt in ("a0_vendor_name", "a0_vendor_oui", "a0_vendor_pn", "a0_vendor_rev", "a0_vendor_sn", "a0_date_code"):
            val = {"a0_vendor_oui": "00:E0:4C", "a0_date_code": "260101"}.get(opt, "NEWV")
            rc, out, err, j = s.ag("try", "uci:sfp_eeprom.default.%s=%s" % (opt, val), "--json")
            asked(rc, j, "%s while on" % opt)
            C(s.uci("sfp_eeprom.default." + opt) == ("OLDVEND" if opt == "a0_vendor_name" else None),
              "chip door, %s while on: nothing set" % opt, out[:300])
        rc, out, err, j = s.ag("try", NAME + "=NEWVEND", "--accept-one-way=chip", "--json")
        C(rc == 0 and s.uci("sfp_eeprom.default.a0_vendor_name") == "NEWVEND", "chip door, a value with the door: applied", out[:300])
        s.ag("revert")
        C(s.uci("sfp_eeprom.default.a0_vendor_name") == "OLDVEND", "chip door, a value: the revert restores the setting")
        for ch, what in ((NAME + "=OLDVEND", "the value already in place"), (NAME + "=", "emptying a field"),
                         (GATE + "=0", "switching it off"), (GATE + "=", "removing the switch")):
            rc, out, err, j = s.ag("try", ch, "--dry-run", "--json")
            C(rc == 0 and "--accept-one-way=chip" not in j["needs"], "chip door: %s is no door" % what, out[:300])
        rc, out, err, j = s.ag("try", GATE + "=0", "--json")
        C(rc == 0 and j["code"] == "applied" and s.uci("sfp_eeprom.default.chip_write") == "0", "chip door: switching off applies "
          "without the door", out[:300])
        s.ag("revert")
        # (3) a board whose chip cannot be written: ordinary settings
        doc(False)
        rc, out, err, j = s.ag("try", NAME + "=NEWVEND", "--json")
        C(rc == 0 and j["code"] == "applied" and door_of(j, NAME) is None and s.uci("sfp_eeprom.default.a0_vendor_name") == "NEWVEND",
          "chip door: supported false -> a value while on is an ordinary setting", out[:300])
        s.ag("revert")
        cfg(None)
        rc, out, err, j = s.ag("try", GATE + "=1", "--dry-run", "--json")
        C(rc == 0 and "--accept-one-way=chip" not in j["needs"], "chip door: supported false -> switching on is ordinary", out[:300])
        # (4) the status unreadable: the door
        doc(None)
        rc, out, err, j = s.ag("try", GATE + "=1", "--dry-run", "--json")
        C(rc == 0 and j["needs"] == ["--accept-one-way=chip"] and "could not be read" in json.dumps(j),
          "chip door: no status document -> the door (unknown is never safe)", out[:300])
        # (5) run's scan
        doc(True); cfg(None)
        vec = [(["echo", "uci", "set", "sfp_eeprom.default.chip_write=1"], {"chip"}),
               (["echo", "dd", "if=/tmp/x", "of=/proc/driver/sfp_i2c/chip_a0"], {"chip"}),
               (["echo", "uci", "set", "sfp_eeprom.default.chip_write=0"], set()),
               (["echo", "uci", "set", "sfp_eeprom.default.a0_vendor_pn=X"], set()),
               (["cat", "/proc/driver/sfp_i2c/stats"], set())]
        cfg("1")
        vec.append((["echo", "uci", "set", "sfp_eeprom.default.a0_vendor_pn=X"], {"chip"}))
        for i, (argv, want) in enumerate(vec):
            if i == len(vec) - 1:
                cfg("1")
            elif i == 3:
                cfg(None)
            rc, out, err, j = s.ag("run", "--json", "--", *argv)
            if want:
                C(rc == 3 and set(j.get("needs") or []) == {"--accept-one-way=chip"}, "chip door, run scan: %s -> chip" %
                  " ".join(argv), out[:300])
            else:
                C(rc == 0, "chip door, run scan: %s -> none (runs)" % " ".join(argv), out[:300])
            cfg(None)
        T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
        C(any(l.startswith("door chip ") for l in T.get("safety", [])) and any(l.startswith("door.chip.write ") and
          "chip_write" in l for l in T.get("safety", [])), "safety topic: the chip door and its write route")
    finally:
        s.close()


def g_crash(a, C):
    stop_hooks_check(C)
    for stop in ("after-applying", "after-change-1", "after-change-2", "after-trial", "after-reverting"):
        s = Sbx(a)
        try:
            before = (s.uci("gpon.onu.uvlan"), s.uci("gpon.onu.omcc_version"))
            if stop == "after-reverting":
                s.ag("try", "uci:gpon.onu.uvlan=11", "uci:gpon.onu.omcc_version=161", "--i-understand")
                rc, out, err, _ = s.ag("revert", "--i-understand", env={"OMNG_AGENT_TEST_STOP": stop})
            else:
                rc, out, err, _ = s.ag("try", "uci:gpon.onu.uvlan=11", "uci:gpon.onu.omcc_version=161", "--i-understand",
                                       env={"OMNG_AGENT_TEST_STOP": stop})
            e = journal_ok(s)
            C(rc == 99 and e is not None, "crash %s: the writer stopped there, a journal left" % stop, "rc=%s %s" % (rc, err[-200:]))
            rc, out, err, _ = s.ag("boot")
            after = (s.uci("gpon.onu.uvlan"), s.uci("gpon.onu.omcc_version"))
            C(rc == 0 and after == before and not s.exists("etc/omci-ng/agent/open.json"),
              "crash %s: boot step A -> the old values, journal closed" % stop, "%s vs %s %s" % (after, before, err[-300:]))
        finally:
            s.close()
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=11")
        e = journal_ok(s)
        e["state"] = "revert-failed"
        s.put("etc/omci-ng/agent/open.json", json.dumps(e))
        s.ag("boot")
        C(s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json"), "crash: revert-failed resolved by the boot")
    finally:
        s.close()


def timer_until(s, cond, timeout=40):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if cond():
            return True
        time.sleep(0.5)
    return False


def timer_ended(s):
    """the revert timer has ENDED (its pid file removed — the last thing it does, after its close returned): a close it ran has
    written everything (TASKS #796: the option's old value is in uci before the close writes its history and its ledger)"""
    return not s.exists("var/run/omci-ng/agent.timer.pid")


def g_timer(a, C):
    # W945: omcc_version 128 makes omcid exit at its start; procd gives up after 6 starts — the module is off the LAN
    s = Sbx(a)
    try:
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=128", "--i-understand", "--json")
        C(rc == 0, "W945: try omcc_version=128", out[:300])
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env(), log=os.path.join(s.w, "timer.log"))
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "timer: started (its pid file)")
        s.omcid(False)                      # omcid crash-loops and procd gives up: no omcid; no ubusd in this box either
        seen(s, C, "timer: omcid gone")
        s.uptime(3020)
        seen(s, C, "timer: 20 s later")
        C(s.uci("gpon.onu.omcc_version") == "128", "timer: no revert while omcid has been gone < 30 s",
          (s.get("etc/omci-ng/agent/history.jsonl") or "")[-400:])
        s.uptime(3040)
        ok = timer_until(s, lambda: s.uci("gpon.onu.omcc_version") == "160" and not s.exists("etc/omci-ng/agent/open.json") and
                         timer_ended(s))
        C(ok, "W945: the timer reverted omcc_version with omcid dead and no ubus", s.get("timer.log") or "")
        C("config_onu omcid_restart_process agent" in s.calls() and s.exists("proc/777/comm"), "W945: omcid started again")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(h and h[-1]["by_close"] == "timer" and "omcid" in (h[-1]["why"] or ""), "W945: history says the timer reverted, why")
        C(timer_until(s, lambda: tp.poll() is not None, 20), "timer: it ends when the experiment closes")
    finally:
        s.close()
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "60")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "deadline: the timer started")
        seen(s, C, "deadline: before it")
        C(s.uci("gpon.onu.uvlan") == "11", "deadline: kept before it")
        s.box.stop(tp)                      # killed: procd starts it again; the successor reads the journal
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        s.uptime(3061)
        C(timer_until(s, lambda: s.uci("gpon.onu.uvlan") == "10"), "deadline: reverted at it, by a successor of a killed timer")
        # W1002 (W1001 F5): the text says the TIMER closed it (by_close), and who started it
        C(timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s)), "deadline: the journal closed")
        rc, out, err, _ = s.ag("history")
        C("E1 experiment reverted by timer: the trial's time ran out without a confirm (started by person; verdict" in out,
          "history (text): reverted by timer, started by person", out[:400])
    finally:
        s.close()
    s = Sbx(a)
    try:
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "120", "--keep-if-held")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "--keep-if-held: the timer started")
        seen(s, C, "--keep-if-held: O5 at the apply")    # (its settle window starts at the first O5 it sees)
        s.uptime(3070)                      # O5 throughout, past the settle window
        seen(s, C, "--keep-if-held: settled")            # (the verdict is judged on every tick: held)
        s.uptime(3121)
        ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s))
        C(ok and s.uci("gpon.onu.uvlan") == "11" and s.exists("etc/omci-ng/agent/old/E1.json"), "--keep-if-held: held -> kept "
          "at the deadline")
    finally:
        s.close()
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=11", "--heartbeat", "3")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env(), log=os.path.join(s.w, "timer.log"))
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "--heartbeat: the timer started")
        seen(s, C, "--heartbeat: the last call")          # (its first observation starts the heartbeat's count)
        s.uptime(3005)                      # (the heartbeat is on the monotonic clock: the test's uptime — W1037, W1032 F14)
        ok = timer_until(s, lambda: s.uci("gpon.onu.uvlan") == "10" and timer_ended(s), 30)
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(ok and h and "heartbeat" in (h[-1]["why"] or ""), "--heartbeat: reverted when the agent stopped calling",
          "uvlan %s, open %s, history %s, timer log %s" % (s.uci("gpon.onu.uvlan"), (s.get("etc/omci-ng/agent/open.json") or "")[:160],
                                                           json.dumps(h[-1:])[:200], (s.get("timer.log") or "")[-300:]))
    finally:
        s.close()


def g_timer_svc(a, C):
    """W1090 (TASKS #692): a ROUTER-SIDE trial (uvlan / tvlan / mgmt_vlan) is judged by the service too — omcid's service-level
    check of the change (service_map.json service_check): `unanswered` reverts at once, `answered` makes the verdict better (kept
    with --keep-if-held); a check armed BEFORE the apply is not this trial's; a trial of another option ignores the check."""
    def hist(s):
        return [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]

    def svcmap(s, state, since):
        s.put("var/run/omci-ng/service_map.json", json.dumps({"tool": "service_map", "v": 1, "pid": 555, "services": [],
              "service_check": {"state": state, "proto": "pppoe", "vid": None, "requests": 3, "answers": 0, "since_s": since,
                                "watch_on": False,
                                "reason": "observer_unavailable" if state == "unavailable" else None}}))

    def o5(s):
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))
    s = Sbx(a)
    try:
        o5(s)
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "600", "--json")
        e = journal_ok(s)
        C(e.get("judge") == ["router"], "svccheck: a uvlan trial's journal judges it router (only)", str(e)[:300])
        svcmap(s, "unanswered", 3005)
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        ok = timer_until(s, lambda: s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json") and
                         timer_ended(s), 30)
        h = hist(s)
        C(ok and h and "DHCP / PPPoE" in (h[-1]["why"] or ""), "svccheck: unanswered -> reverted at once, why said",
          (h[-1]["why"] if h else "") or "")
        C(timer_until(s, lambda: tp.poll() is not None, 20), "svccheck: the timer ended")
    finally:
        s.close()
    s = Sbx(a)
    try:
        o5(s)
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "600")
        svcmap(s, "unanswered", 2)          # armed long before this apply: an earlier change's
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "svccheck (earlier check): the timer started")
        seen(s, C, "svccheck: an earlier change's check")
        C(s.uci("gpon.onu.uvlan") == "11" and s.exists("etc/omci-ng/agent/open.json"), "svccheck: an earlier change's check is not this trial's")
        svcmap(s, "answered", 3005)
        seen(s, C, "svccheck: answered")
        s.uptime(3070)
        v = verdict_after(s, C, "svccheck: settled")
        C(v == "better", "svccheck: answered + O5 settled -> better", v)
        s.box.stop(tp)
    finally:
        s.close()
    # W1112: omcid could not watch (the observer's precondition): no service verdict either way — not reverted, never better
    s = Sbx(a)
    try:
        o5(s)
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "600")
        svcmap(s, "unavailable", 3005)
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "svccheck (unavailable): the timer started")
        seen(s, C, "svccheck: O5 at the start")            # (the timer sees O5 first: its settle window starts there)
        s.uptime(3070)
        v = verdict_after(s, C, "svccheck: unavailable, settled")
        C(v == "held" and s.uci("gpon.onu.uvlan") == "11" and s.exists("etc/omci-ng/agent/open.json"),
          "svccheck: unavailable -> not reverted, O5 settled -> held (never better)", v)
        s.box.stop(tp)
    finally:
        s.close()
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.omcc_version=161", "--i-understand", "--revert-after", "600")
        e = journal_ok(s)
        C("router" not in (e.get("judge") or []), "svccheck: a trial of another option is not judged router")
        svcmap(s, "unanswered", 3005)
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "svccheck (another option): the timer started")
        seen(s, C, "svccheck: another option's trial")
        C(s.exists("etc/omci-ng/agent/open.json"), "svccheck: ... and the check does not revert it")
        s.box.stop(tp)
    finally:
        s.close()


# W1264 (TASKS #766, #768): the owner's consent, the reboot option, the run undo rows, profile:- over the HTTP door, the inspect forms
FAKE_ASSIST = r"""#!/bin/sh
# omci_assist's stand-in: apply ID sets the fix's option and records the fix in the assistant's state (as fixes.uc apply_uci
# does), undo ID restores the option and removes the record; apply same.id changes nothing (an unchanged ask fix)
echo "omci_assist $*" >> /w/calls.log
S=/w/etc/omci-ng/assistant.state
U="uci -c /w/etc/config -t /w/tmp/.uci"
case "$1" in
apply)
	[ "$2" = same.id ] && exit 0
	$U set gpon.onu.uvlan=12 && $U commit gpon
	printf '{"version":1,"fixes":{"%s":{"kind":"uci","uci":[["gpon","onu","uvlan","10","12"]]}},"attempts":[]}\n' "$2" > $S
	exit 0;;
undo)
	$U set gpon.onu.uvlan=10 && $U commit gpon
	printf '{"version":1,"fixes":{},"attempts":[]}\n' > $S; exit 0;;
esac
exit 2
"""
FAKE_PW_INIT = r"""#!/bin/sh
echo "pon_watch_init $*" >> /w/calls.log
case "$1" in
enable) mkdir -p /w/etc/rc.d && ln -sf ../init.d/pon_watch /w/etc/rc.d/S99pon_watch && ln -sf ../init.d/pon_watch /w/etc/rc.d/K01pon_watch;;
disable) rm -f /w/etc/rc.d/S??pon_watch /w/etc/rc.d/K??pon_watch;;
esac
exit 0
"""
FAKE_PROF_RM = r"""#!/bin/sh
# omng profile remove NAME's stand-in for run (the real applet deletes the pair)
echo "fakeprof $*" >> /w/calls.log
[ "$1" = profile ] && [ "$2" = remove ] && rm -f /w/etc/omci-ng/models/$3.json /w/etc/omci-ng/models/$3.ini
exit 0
"""


def g_safety766(a, C):
    """W1264 (TASKS #766): the personal-data consent is the owner's (try, dry run, run refused, the file untouched); rebootdirect
    is no trial (refused naming do reboot); run -- omci_assist apply ID is revertible (revert runs omci_assist undo ID), an apply
    that changed nothing is not; the start at boot, a local profile's removal and the OLT-image pretence's forget are revertible;
    the diagnose topic's TV row names mc_vlan, the start topic names the assistant's undo and the action map"""
    s = Sbx(a)
    try:
        pw0 = s.get("etc/config/pon_watch")
        for args in (("try", "uci:pon_watch.main.collect_personal=1", "--json"),
                     ("try", "uci:pon_watch.main.collect_personal=1", "--dry-run", "--json"),
                     ("try", "uci:pon_watch.main.collect_personal=", "--json")):
            rc, out, err, j = s.ag(*args)
            C(rc == 6 and j and j["code"] == "refused" and "consent" in j["error"] and s.get("etc/config/pon_watch") == pw0,
              "consent: %s refused (the owner's consent), nothing written" % " ".join(args[1:-1]), out[:300])
        rc, out, err, j = s.ag("run", "--json", "--", "uci", "-c", "/w/etc/config", "set", "pon_watch.main.collect_personal=1")
        C(rc == 6 and j["code"] == "refused" and "consent" in j["error"] and s.get("etc/config/pon_watch") == pw0,
          "consent: run -- uci set pon_watch.main.collect_personal refused, nothing run", out[:300])
        rc, out, err, j = s.ag("try", "uci:pon_watch.main.enabled=1", "--dry-run", "--json")
        C(rc == 0 and j["code"] == "dry-run", "consent: the logger's other options stay ordinary trials", out[:300])
        # rebootdirect: no trial — the verb reboots announced
        for v in ("1", "yes"):
            rc, out, err, j = s.ag("try", "uci:gpon.onu.rebootdirect=%s" % v, "--dry-run", "--json")
            C(rc == 6 and j["code"] == "refused" and "omng agent do reboot" in j["error"],
              "rebootdirect=%s: refused, naming omng agent do reboot" % v, out[:300])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.rebootdirect=0", "--dry-run", "--json")
        C(rc == 0 and j["code"] == "dry-run", "rebootdirect=0: an ordinary dry run (it reboots nothing)", out[:300])
        # run -- omci_assist apply ID: revertible through the assistant's own undo — learnt from the assistant's ledger, not from
        # the command's words (W1283), and the run is the assistant's: its configuration change is the undo's to take back
        s.put("usr/bin/omci_assist", FAKE_ASSIST, 0o755)
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/omci_assist", "apply", "id.serial")
        C(rc == 0 and j["revertible"] is True and j["saved"] == ["cmd:/w/usr/bin/omci_assist undo id.serial"] and
          s.uci("gpon.onu.uvlan") == "12", "assist: run -- omci_assist apply ID is revertible, its undo kept (and only it: the "
          "/etc/config/gpon change is the assistant's)", out[:400])
        rc, out, err, j = s.ag("revert", j["id"], "--json")
        C(rc == 0 and j["code"] == "reverted" and "omci_assist undo id.serial" in s.calls() and
          '"fixes":{}' in (s.get("etc/omci-ng/assistant.state") or "") and s.uci("gpon.onu.uvlan") == "10",
          "assist: revert EID ran omci_assist undo ID", out[:300])
        rc, out, err, j = s.ag("run", "--json", "--", "sh", "-c", "cd /w/usr/bin && ./omci_assist apply id.two")
        C(rc == 0 and j["saved"] == ["cmd:/w/usr/bin/omci_assist undo id.two"], "assist: an apply by another spelling (a shell, a "
          "relative path) gets the same undo", out[:400])
        s.ag("revert", j["id"])
        # an undo by run (the fix applied from the page, i.e. outside the agent): the assistant's own record lost — not revertible
        # (a restore of /etc/config would put the fix back behind the assistant's record), said
        s.sh("/w/usr/bin/omci_assist apply id.page")
        rc, out, err, j = s.ag("run", "--json", "--", "echo", "x")
        C(rc == 0 and j["revertible"] is False and j["saved"] == [], "assist: a fix applied BEFORE the command is not the "
          "command's (no undo kept for it)", out[:300])
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/omci_assist", "undo", "id.page")
        C(rc == 0 and j["revertible"] is False and j["saved"] == [] and s.uci("gpon.onu.uvlan") == "10" and
          "fix id.page was taken back" in (j["warning"] or ""), "assist: run -- omci_assist undo ID: not revertible, said", out[:400])
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/omci_assist", "apply", "same.id")
        C(rc == 0 and j["revertible"] is False, "assist: an apply that recorded no fix has nothing to undo", out[:300])
        # the start at boot: the /etc/rc.d links, saved by every run (W1283: no undo word of its own)
        s.put("etc/init.d/pon_watch", FAKE_PW_INIT, 0o755)
        rc, out, err, j = s.ag("run", "--json", "--", "/w/etc/init.d/pon_watch", "enable")
        C(rc == 0 and j["revertible"] is True and j["saved"] == ["link:/etc/rc.d/K01pon_watch", "link:/etc/rc.d/S99pon_watch"] and
          s.exists("etc/rc.d/S99pon_watch"), "start at boot: run -- /etc/init.d/pon_watch enable is revertible (its links)", out[:300])
        rc, out, err, j = s.ag("revert", j["id"], "--json")
        C(rc == 0 and not os.path.lexists(os.path.join(s.w, "etc/rc.d/S99pon_watch")) and
          not os.path.lexists(os.path.join(s.w, "etc/rc.d/K01pon_watch")), "start at boot: revert removed the links", out[:300])
        rc, out, err, j = s.ag("run", "--json", "--", "/w/etc/init.d/pon_watch", "disable")
        C(rc == 0 and j["revertible"] is False, "start at boot: disabling a service not started at boot changed nothing", out[:300])
        s.sh("/w/etc/init.d/pon_watch enable")
        rc, out, err, j = s.ag("run", "--json", "--", "rm", "/w/etc/rc.d/S99pon_watch")
        s.ag("revert", j["id"])
        C(os.path.islink(os.path.join(s.w, "etc/rc.d/S99pon_watch")) and
          os.readlink(os.path.join(s.w, "etc/rc.d/S99pon_watch")) == "../init.d/pon_watch",
          "start at boot: a link removed by any command (rm) is made again by the revert, its target as it was", out[:300])
        # a local profile's removal: its files saved, the revert puts them back byte for byte
        s.put("etc/omci-ng/models/x_home.json", '{"name": "x_home"}\n', 0o600)
        s.put("etc/omci-ng/models/x_home.ini", "256 0 HWTC\n", 0o600)
        s.put("usr/bin/fakeprof", FAKE_PROF_RM, 0o755)
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/fakeprof", "profile", "remove", "x_home")
        C(rc == 0 and j["revertible"] and set(j["saved"]) == {"file:/etc/omci-ng/models/x_home.json",
          "file:/etc/omci-ng/models/x_home.ini"} and not s.exists("etc/omci-ng/models/x_home.json"),
          "profile remove: both files saved, removed", out[:400])
        rc, out, err, j = s.ag("revert", j["id"], "--json")
        C(rc == 0 and s.get("etc/omci-ng/models/x_home.json") == '{"name": "x_home"}\n' and
          s.get("etc/omci-ng/models/x_home.ini") == "256 0 HWTC\n" and
          oct(os.stat(os.path.join(s.w, "etc/omci-ng/models/x_home.json")).st_mode & 0o777) == "0o600",
          "profile remove: revert put both files back (text and mode)", out[:300])
        # the OLT software-image pretence: forgetting it is revertible
        s.put("etc/omci-ng/olt_fw.state", "pretend 3FE49A\n")
        rc, out, err, j = s.ag("run", "--json", "--", "rm", "/w/etc/omci-ng/olt_fw.state")
        C(rc == 0 and j["saved"] == ["file:/etc/omci-ng/olt_fw.state"] and not s.exists("etc/omci-ng/olt_fw.state"),
          "OLT pretence: run -- rm olt_fw.state saved it", out[:300])
        s.ag("revert", j["id"])
        C(s.get("etc/omci-ng/olt_fw.state") == "pretend 3FE49A\n", "OLT pretence: revert put it back")
    finally:
        s.close()
    T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
    tv = [l for l in T.get("diagnose", []) if l.startswith("sym TV does not play")]
    C(tv and "try uci:gpon.onu.mc_vlan=" in tv[0], "reference: the TV symptom names the TV delivery choice", (tv or [""])[0][:200])
    st = " ".join(T.get("start", []))
    C("omci_assist undo ID" in st and "[actions]" in st, "reference: start names the assistant's undo and the action map")
    acts = T.get("actions", [])
    C(len(acts) > 30 and any(l.startswith("luci.gpon.clock_sync |") for l in acts) and
      any(l.startswith("luci.gpon.profile_remove |") and "revert EID" in l for l in acts),
      "reference: the actions topic, a row per LuCI write method (clock sync, profile remove revertible)", str(acts[:2]))


def g_inspect768(a, C):
    """W1264 (TASKS #768 item 3): the read-only plans through inspect — a plan form accepted, the same program's write forms and a
    plan without its plan word refused (rc 2, nothing run), --help of every program, a path argument checked"""
    s = Sbx(a)
    try:
        for args in (["flash_map", "copy", "plan", "--json"], ["flash_map", "layout", "plan", "--boundary", "4096", "--json"],
                     ["flash_map", "backup", "--json", "--plan"], ["flash_test", "plan", "--slot", "free", "--json"],
                     ["unit_env", "plan", "--json"], ["unit_env", "calgate", "status", "--json"],
                     ["unit_env", "reset", "--plan", "--json"], ["unit_env", "envtest", "--plan", "--json"],
                     ["slot_verify", "--slot", "free", "--no-ecc", "--timeout-ms", "2000", "--json"],
                     ["profile", "import", "/w/tmp/none.json", "--plan", "--json"], ["profile", "list", "--json"],
                     ["omci_qos_prov", "--json", "--no-hw"], ["flash_map", "--help"], ["omci_assist", "--help"],
                     ["profile", "--help"]):
            rc, out, err, j = s.ag("inspect", "--timeout", "10", "--json", "--", *args)
            C(rc == 0 and j and j["code"] == "inspect", "inspect accepts %s" % " ".join(args), (out + err)[:300])
        for args in (["flash_map", "copy", "run", "--go"], ["flash_map", "layout", "run", "--go", "--factory"],
                     ["flash_map", "copy"], ["flash_map", "backup"], ["flash_map", "backup", "--part", "all"],
                     ["flash_test", "run", "--go"], ["unit_env", "reset", "--go"], ["unit_env", "reset"],
                     ["unit_env", "envtest", "--go"], ["unit_env", "calgate", "download"], ["unit_env", "restore", "--archive", "/tmp/x"],
                     ["profile", "import", "/w/tmp/none.json"], ["profile", "import", "/w/tmp/none.json", "--install-only"],
                     ["profile", "remove", "x_home"], ["profile", "import", "../etc/x.json", "--plan"],
                     ["profile", "import", "/w/../etc/shadow", "--plan"], ["omci_qos_prov", "--omng", "/bin/sh"],
                     ["slot_verify", "--compare", "relative.bin"], ["omci_assist", "apply", "x"], ["flash_map", "--help", "copy"]):
            rc, out, err, j = s.ag("inspect", "--json", "--", *args)
            C(rc == 2 and j and j["code"] == "usage", "inspect refuses %s" % " ".join(args), (out + err)[:300])
        text = open(getattr(a, "guide", None) or GUIDE).read()
        ins = text[text.index("\n[inspect] "):text.index("\n[verbs] ")]
        C("\nflash_map <e:copy> <e:plan>" in ins and "\nomci_qos_prov " in ins and "PROGRAM --help alone" in ins,
          "reference: the inspect topic lists the plan forms and --help (its legend)")
    finally:
        s.close()


def g_profilestdin(a, C):
    """W1264 (TASKS #768 item 4): try profile:- takes the export's text on standard input, exactly as profile:FILE (the plan, the
    installation, the revert), through the HTTP door's stdin too; empty / oversized / two refused; the private file is gone after;
    stdin is the try method's only (rpcd declares it nowhere else)"""
    s, env = profile_sbx(a)
    try:
        rc, out, err, j = s.ag("try", "--i-understand", "profile:-", "--json", env=env, input=PROFILE_FILE)
        C(rc == 0 and j["code"] == "applied" and s.exists("etc/omci-ng/models/x_fgw5.json") and
          s.uci("gpon.onu.persona") == "x_fgw5" and any(c["target"] == "profile:x_fgw5" for c in j["changes"]),
          "profile:-: the text tried as profile:FILE is (installed, the base set)", (out + err)[:400])
        C(not [f for f in os.listdir(os.path.join(s.w, "tmp")) if f.startswith("agent_profile.")],
          "profile:-: its private temporary file removed after the try")
        rc, out, err, j = s.ag("revert", "--json", "--i-understand", env=env)
        C(rc == 0 and not s.exists("etc/omci-ng/models/x_fgw5.json"), "profile:-: the revert removed the profile", out[:300])
        rc, out, err, j = s.ag("try", "profile:-", "--json", env=env, input="")
        C(rc == 2 and "no profile text" in (j or {}).get("error", ""), "profile:-: no text = usage", out[:300])
        rc, out, err, j = s.ag("try", "profile:-", "--json", env=env, input=PROFILE_FILE + " " * (481 * 1024))
        C(rc == 2 and "over" in (j or {}).get("error", ""), "profile:-: over 480 KiB (PF_FILE_MAX) refused", out[:300])
        rc, out, err, j = s.ag("try", "profile:-", "profile:-", "--json", env=env, input=PROFILE_FILE)
        C(rc == 2, "profile:-: twice in one call refused", out[:300])
        rc, out, err, j = s.ag("try", "profile:-", "--json", env=env, input=PROFILE_FILE.replace("r681", "SCAN_REFUSE"))
        C(rc == 6 and "credential scan" in (j or {}).get("error", "") and not s.exists("etc/omci-ng/models/x_fgw5.json"),
          "profile:-: the credential scan's refusal is the error, nothing installed", out[:300])
        # the HTTP door: rpcd's object with the call's stdin
        shutil.copy(getattr(a, "rpcd", None) or os.path.join(AGENT, "rpcd/omci.agent"), os.path.join(s.w, "omci.agent"))
        prog = ("const uloop = require('uloop'); uloop.init(); const M = loadfile('/w/omci.agent')()['omci.agent']; let out = null; "
                "const DEF = { deferred: true }; const req = { args: json(ARGV[1]), defer: function() { return DEF; }, "
                "reply: function(d) { out = d; uloop.end(); } }; const r = M[ARGV[0]].call(req); "
                "if (r === DEF) uloop.run(); else out = r; print(sprintf('%J\\n', out));")
        r = s.sh("ucode -e %s try %s" % (shlex.quote(prog), shlex.quote(json.dumps({"args": ["--i-understand", "profile:-"],
                                                                                  "stdin": PROFILE_FILE}))), env=env)
        try:
            d = json.loads(r.stdout)
        except ValueError:
            d = {"_raw": r.stdout + r.stderr}
        C(d.get("rc") == 0 and d.get("code") == "applied" and s.exists("etc/omci-ng/models/x_fgw5.json"),
          "profile:- over the HTTP door: the try method's stdin is the profile", json.dumps(d)[:400])
        s.ag("revert", "--i-understand", env=env)
        r = s.sh("ucode -e %s" % shlex.quote("const M = loadfile('/w/omci.agent')()['omci.agent']; print(sprintf('%J\\n', "
                                             "map(sort(keys(M)), (k) => [ k, sort(keys(M[k].args ?? {})) ])));"))
        decl = dict(json.loads(r.stdout)) if r.returncode == 0 else {}
        C(decl.get("try") == ["args", "stdin"] and all(v == ["args"] for k, v in decl.items() if k not in ("try", "page")),
          "rpcd: stdin declared by the try method only (every other method: args alone)", json.dumps(decl)[:400])
    finally:
        s.close()


def tv_doc(s, pk, read_s, pps, channels=1, pid=555):
    """omcid's tv.json: the router port's multicast frame total (one TV service), its read time and rate, the channels held"""
    s.put("var/run/omci-ng/tv.json", json.dumps({"tool": "tv", "v": 1, "pid": pid, "present": True, "services": [
        {"service": "tv", "traffic": {"source": "measured", "to_router_packets": pk, "to_router_pps": pps, "read_s": read_s,
                                      "window_s": 60, "lan": 0}}], "watching": {"channels": channels, "total": channels}}))


def g_tvtrial(a, C):
    """W1264 (TASKS #766 item 2): a TV delivery trial (gpon.onu.mc_vlan) is judged by TV reaching the router — the journal records
    it at the apply; TV that stops while the router holds a channel reverts it (why says so); TV frames after the change make it
    held and --keep-if-held keeps it; without TV evidence it stays pending and --keep-if-held reverts it at the deadline"""
    def o5(s):
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))

    def hist(s):
        return [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
    s = Sbx(a)
    try:
        o5(s)
        tv_doc(s, 1000, 2990, 40)
        rc, out, err, j = s.ag("try", "uci:gpon.onu.mc_vlan=u", "--revert-after", "600", "--json")
        e = journal_ok(s) or {}
        C(rc == 0 and e.get("judge") == ["tv"] and (e.get("before") or {}).get("tv", {}).get("reached_router") is True,
          "tv: the journal judges it tv (only) and says TV reached the router at the apply", (out + str(e))[:400])
        C(any("TV" in w for w in (j or {}).get("costs", {}).get("why", [])), "tv: the trial's costs say it is judged by TV",
          out[:400])
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        tv_doc(s, 1000, 3010, 40)           # the first counter read after the apply
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "tv: the timer started")
        seen(s, C, "tv: the first read after the change")
        C(s.uci("gpon.onu.mc_vlan") == "u", "tv: not reverted on the first read after the change")
        tv_doc(s, 1000, 3070, 0)            # 60 s later: no TV frame reached the router, a channel still held
        ok = timer_until(s, lambda: s.uci("gpon.onu.mc_vlan") is None and not s.exists("etc/omci-ng/agent/open.json") and
                         timer_ended(s), 30)
        h = hist(s)
        C(ok and h and "TV stopped" in (h[-1]["why"] or ""), "tv: TV stopped -> reverted at once, why said",
          (h[-1]["why"] if h else "") or "")
        C(h and (h[-1].get("olt") or {}).get("after", {}).get("tv") is not None and "TV reaching the router" in
          ((h[-1].get("olt") or {}).get("says") or ""), "tv: the close's olt report carries TV before / after",
          json.dumps(h[-1].get("olt") if h else None)[:400])
        C(timer_until(s, lambda: tp.poll() is not None, 20), "tv: the timer ended")
    finally:
        s.close()
    s = Sbx(a)
    try:
        o5(s)
        tv_doc(s, 1000, 2990, 40)
        s.ag("try", "uci:gpon.onu.mc_vlan=u", "--revert-after", "120", "--keep-if-held")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        tv_doc(s, 1000, 3010, 40)
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "tv (held): the timer started")
        seen(s, C, "tv (held): the first read after the change")
        tv_doc(s, 1600, 3020, 60)           # TV frames reached the router after the change
        seen(s, C, "tv (held): TV frames at the router")
        s.uptime(3070)                      # O5 throughout, past the settle window
        v = verdict_after(s, C, "tv (held): settled")
        C(v == "held", "tv: TV frames after the change + O5 settled -> held", v)
        s.uptime(3121)
        ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s))
        C(ok and s.uci("gpon.onu.mc_vlan") == "u", "tv: --keep-if-held kept the held TV trial at the deadline")
    finally:
        s.close()
    s = Sbx(a)
    try:
        o5(s)                               # no tv.json at all: nothing says TV reaches the router
        s.ag("try", "uci:gpon.onu.mc_vlan=u", "--revert-after", "120", "--keep-if-held")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "tv (no evidence): the timer started")
        seen(s, C, "tv (no evidence): O5 at the start")
        s.uptime(3070)
        v = verdict_after(s, C, "tv (no evidence): settled")
        C(v == "pending", "tv: O5 settled but no TV evidence -> pending, never held", v)
        s.uptime(3121)
        ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s))
        h = hist(s)
        C(ok and s.uci("gpon.onu.mc_vlan") is None and h and h[-1]["outcome"] == "reverted",
          "tv: --keep-if-held did not keep a TV trial no TV frame confirmed (reverted at the deadline)", json.dumps(h[-1:])[:300])
    finally:
        s.close()


def loop_rec(s, a, times, fill=0):
    """omcid's recording (format 3, trace_mkring) holding an OLT MIB reset request at each uptime second of times, each followed
    by `fill` Get requests at the same second (the set-up the OLT sends after it: TASKS #889 c — ~600 of them per cycle make the
    128 KiB ring keep only the last 3 cycles, as a tester's loop left it)"""
    os.makedirs(os.path.join(s.w, "rec"), exist_ok=True)
    lines = []
    for t in times:
        lines.append("#%d t=%ds down OLT>ONU tci=0x%04x MIB reset request class 2 (ONU data) inst 0x0000" %
                     (len(lines) + 1, t, (0x100 + len(lines)) & 0xffff))
        for _ in range(fill):
            lines.append("#%d t=%ds down OLT>ONU tci=0x%04x Get request class 256 (ONU-G) inst 0x0000 mask 0x8000" %
                         (len(lines) + 1, t, (0x100 + len(lines)) & 0xffff))
    s.put("rec/trace.txt", "\n".join(lines) + "\n")
    mk = os.path.join(os.path.dirname(a.omng), "trace_mkring")
    r = subprocess.run(["qemu-mips-static", mk, os.path.join(s.w, "var/run/omci-ng/omci.log"), "text",
                        os.path.join(s.w, "rec/trace.txt"), "00"], env=dict(os.environ, QEMU_CPU="34Kf"),
                       capture_output=True, text=True, timeout=120)
    return r.returncode == 0


def omcid_resets(s, n, pid=555, rr=None):
    """omcid's document (its process alive): the OLT's MIB resets since it started; rr = (count, active): its in-process
    re-registrations (TASKS #889 c)"""
    o = {"mib_state": {"resets": {"olt": n}}}
    if rr is not None:
        o["reregistrations"] = {"count": rr[0], "active": rr[1]}
    s.put("var/run/omci-ng/omcid.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": pid, "omcid": o,
                                                    "uptime_s": 1, "updated_s": 1}))


def g_timer_loop(a, C):
    """TASKS #712 (W1113): the revert timer judges a change by the OLT MIB resets AFTER its re-registration settled, against the
    rate BEFORE it (omcid's recording) — the shapes of Laz's r674 E1 / E2 records (agent.json: closed by the timer 15 / 20 s after
    the apply, verdict worse, "the operator reset the MIB 3 times within 10 minutes", on a line already looping at ~6 s)"""
    LOOP = list(range(2406, 3000, 6))       # the line before the apply (uptime 3000): a reset every 6 s, 99 in 10 minutes

    def hist(s):
        return [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]

    def start(s, rec, note, fill=0, after="1800", rr=None):
        mon_line(s, 5, 4)
        omcid_resets(s, len(rec), rr=rr)
        if not C(loop_rec(s, a, rec, fill), "%s: the recording built" % note):
            return None
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=130", "--i-understand", "--revert-after", after,
                               "--keep-if-held", "--json")
        if not C(rc == 0, "%s: try omcc_version=130" % note, out[:300] + err[-300:]):
            return None
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env(), log=os.path.join(s.w, "timer.log"))
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "%s: the timer started" % note)
        seen(s, C, "%s: O5 at the apply" % note)
        return tp

    def walk(s, steps, n0, pid=555, rr=None):
        """[(uptime, resets in this step)]: the resets happen AT the step's second — the clock, then the omcid counter, each
        observed whole (step(): a tick of the timer must never pair the step's resets with the previous second, which is before
        the settle point and drops them uncounted — BLA's write order alone still let one tick straddle both writes)"""
        n = n0
        for up, k in steps:
            n += k
            step(s, C, "timerloop: the clock at %d" % up, lambda: s.uptime(up), lambda: omcid_resets(s, n, pid, rr))
        return n

    def is_open(s):
        return s.exists("etc/omci-ng/agent/open.json") and s.uci("gpon.onu.omcc_version") == "130"

    # E2's 15 s, then the person closes it: too short to judge, never worse
    s = Sbx(a)
    try:
        tp = start(s, LOOP, "E2 closed early")
        if tp:
            n = walk(s, [(3003, 1), (3009, 1), (3015, 1)], len(LOOP))
            C(is_open(s), "E2 shape: the loop's 3 resets in the first 15 s do not revert the change", s.get("timer.log") or "")
            v = verdict_after(s, C, "E2 shape: settling")
            C(v == "settling", "E2 shape: the verdict is settling", v)
            rc, out, err, j = s.ag("revert", "--i-understand", "--json")
            h = hist(s)
            C(rc == 0 and h and h[-1].get("verdict") == "too-short" and h[-1].get("by_close") == "person",
              "E2 shape: a trial closed while settling is too-short", json.dumps(h[-1:])[:300])
            s.box.stop(tp)
    finally:
        s.close()
    # E2 run on: the re-registration's own burst (4 resets within 5 s of O5, Laz's 0x82 boot), then quiet -> better, kept
    s = Sbx(a)
    try:
        tp = start(s, LOOP, "E2 stops the loop")
        if tp:
            n = walk(s, [(3003, 1), (3009, 1), (3015, 1), (3016, 1), (3018, 2), (3020, 1)], len(LOOP))
            C(is_open(s), "E2 shape: the re-registration's burst inside the settle time does not revert it", s.get("timer.log") or "")
            n = walk(s, [(3061, 0), (3075, 0), (3090, 0)], n)
            v = verdict_after(s, C, "E2 shape: 30 s after settling")
            C(v == "settling", "E2 shape: 30 s after settling, not judged yet (the old rate's 2 resets need 60 s)", v)
            walk(s, [(3125, 0)], n)
            v = verdict_after(s, C, "E2 shape: 65 s after settling")
            C(v == "better", "E2 shape: the loop stopped after the change -> better", v)
            s.box.stop(tp)
    finally:
        s.close()
    # a change that STARTS a loop on a quiet line: worse once settled, never for the re-registration's burst
    s = Sbx(a)
    try:
        tp = start(s, [2500], "a loop started")
        if tp:
            n = walk(s, [(3005, 2), (3010, 2), (3050, 0)], 1)
            C(is_open(s), "loop started: the re-registration's burst of 4 does not revert it", s.get("timer.log") or "")
            n = walk(s, [(3070, 1), (3076, 1)], n)
            C(is_open(s), "loop started: 2 resets after settling, not yet", s.get("timer.log") or "")
            walk(s, [(3082, 1)], n)
            ok = timer_until(s, lambda: s.uci("gpon.onu.omcc_version") == "160" and not s.exists("etc/omci-ng/agent/open.json") and
                             timer_ended(s), 30)
            h = hist(s)
            C(ok and h and h[-1].get("verdict") == "worse" and "did not have before" in (h[-1].get("why") or ""),
              "loop started: 3 resets after settling on a quiet line -> worse, reverted, why says so", json.dumps(h[-1:])[:400])
            s.box.stop(tp)
    finally:
        s.close()
    # a loop that goes on: same, never reverted early
    s = Sbx(a)
    try:
        tp = start(s, LOOP, "the loop goes on")
        if tp:
            walk(s, [(3006, 1), (3012, 1), (3061, 8), (3067, 1), (3073, 1), (3079, 1), (3085, 1), (3091, 1), (3097, 1),
                     (3103, 1), (3109, 1), (3115, 1), (3121, 1), (3127, 1)], len(LOOP))
            C(is_open(s), "loop goes on: never reverted early for the loop it already had", s.get("timer.log") or "")
            v = verdict_after(s, C, "loop goes on")
            C(v == "same", "loop goes on: the verdict is same", v)
            s.box.stop(tp)
    finally:
        s.close()
    # the change restarts omcid: the new omcid's re-registration settles from ITS first O5 (its burst is its own)
    s = Sbx(a)
    try:
        tp = start(s, [2500], "omcid restarted")
        if tp:
            walk(s, [(3030, 0)], 1)
            s.omcid(False)
            s.put("proc/777/comm", "omcid\n")
            walk(s, [(3050, 0), (3070, 2), (3074, 2), (3080, 0)], 0, pid=777)
            C(is_open(s), "omcid restarted: the new omcid's burst after its restart does not revert it", s.get("timer.log") or "")
            s.box.stop(tp)
    finally:
        s.close()
    # TASKS #889 c — a tester's E2 (a Huawei OLT, a ~6-s loop): omcid's recording, a 128 KiB ring, kept only the loop's last 3
    # cycles (~24 s; each cycle's set-up fills it). Its 3 resets are a RATE over that span, never 3 per 600 s (which made the old
    # rate's 2 resets need 400 s: the trial that had ended the loop ran out settling and was reverted into it)
    WRAP = list(range(2964, 3000, 6))       # 6 cycles of 1 reset + 600 Get requests: the ring keeps 2982, 2988, 2994 (oldest 2976)
    BURST = [(3003, 1), (3009, 1), (3015, 1), (3016, 1), (3018, 2), (3020, 1)]   # the re-registration's own, before 3060
    s = Sbx(a)
    try:
        tp = start(s, WRAP, "E2 #889 held", fill=600, after="300")
        if tp:
            n = walk(s, BURST, len(WRAP))
            n = walk(s, [(3061, 0), (3125, 0), (3200, 0)], n)
            v = verdict_after(s, C, "#889 E2: O5 held since it settled")
            C(v == "better", "#889 E2: a recording that holds only the loop's last 3 resets -> its rate over ~24 s, the loop "
              "ended -> better (not settling for 400 s)", v)
            walk(s, [(3301, 0)], n)
            ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s))
            h = hist(s)
            C(ok and s.uci("gpon.onu.omcc_version") == "130" and h and h[-1].get("outcome") == "kept" and
              h[-1].get("verdict") == "better",
              "#889 E2: --keep-if-held kept the trial that ended the loop at its deadline, verdict better",
              json.dumps(h[-1:])[:400] + (s.get("timer.log") or "")[-300:])
            s.box.stop(tp)
    finally:
        s.close()
    # the same line, the loop going on after the change settled at more than half that rate -> same, reverted at the deadline
    s = Sbx(a)
    try:
        tp = start(s, WRAP, "E2 #889 loop on", fill=600, after="300")
        if tp:
            n = walk(s, BURST, len(WRAP))
            n = walk(s, [(3090, 5), (3120, 5), (3150, 5), (3180, 5), (3210, 5)], n)
            C(is_open(s), "#889 loop on: never reverted early for the loop it already had", s.get("timer.log") or "")
            v = verdict_after(s, C, "#889 loop on")
            C(v == "same", "#889 loop on: 5 resets every 30 s after settling against ~3 in 24 s before -> same", v)
            walk(s, [(3301, 0)], n)
            ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s), 20)
            if not ok:                      # (the deadline's revert may wait for the attempt's outcome: at most 10 min after it)
                walk(s, [(3610, 0)], n)
                ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s))
            h = hist(s)
            C(ok and s.uci("gpon.onu.omcc_version") == "160" and h and h[-1].get("outcome") == "reverted" and
              h[-1].get("verdict") == "same",
              "#889 loop on: --keep-if-held did not keep a trial whose loop went on (reverted at the deadline, verdict same)",
              json.dumps(h[-1:])[:400])
            s.box.stop(tp)
    finally:
        s.close()
    # TASKS #889 c — an IN-PROCESS re-registration (omcid keeps its pid): the O5 the timer saw at the apply is the old line's, the
    # settle point is the first O5 after the re-registration took the line down; the OLT's burst after that O5 stays inside it
    s = Sbx(a)
    try:
        tp = start(s, [2500], "in-process re-registration", rr=(0, False))
        if tp:
            step(s, C, "rereg: begins", lambda: s.uptime(3008), lambda: omcid_resets(s, 1, rr=(0, True)))
            step(s, C, "rereg: the line down", lambda: mon_line(s, 1, 5), lambda: s.uptime(3009))
            step(s, C, "rereg: ended", lambda: s.uptime(3014), lambda: omcid_resets(s, 1, rr=(1, False)),
                 lambda: mon_line(s, 2, 1))
            step(s, C, "rereg: the first O5 after it", lambda: s.uptime(3020), lambda: mon_line(s, 5, 4))
            n = walk(s, [(3065, 1), (3070, 1), (3075, 1)], 1, rr=(1, False))
            C(is_open(s), "rereg: the OLT's burst 45-55 s after the first O5 after the re-registration is the re-registration's "
              "own (the O5 seen at the apply is no settle point: 3 resets after it +60 s would have reverted it as a loop)",
              json.dumps(hist(s)[-1:])[:300] + (s.get("timer.log") or "")[-300:])
            walk(s, [(3085, 0), (3100, 0)], n, rr=(1, False))
            v = verdict_after(s, C, "rereg: settled")
            C(v == "held", "rereg: in O5 at the apply and now, no reset since the real settle point -> held", v)
            s.box.stop(tp)
    finally:
        s.close()
    T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
    C(any(l.startswith("revert.reset_loop ") and "after the change settled" in l and "never" in l for l in T.get("safety", [])) and
      any(l.startswith("verdict too-short ") for l in T.get("safety", [])),
      "reference: the safety topic says resets count after the change settled, a loop before is never reverted early, too-short")


def g_timer_o1(a, C):
    """W1067 (TASKS #683, Micallan's r674 agent): a trial during which the line sits in O1 — no downstream sync, the module's own
    end — for 30 s reverts at once, not at its deadline; O2-O4 for minutes do not (the OLT's pace: MEO's Nokia, 1-3 discovery
    windows of ~2 min); a trial applied in O1 (the line never synced) is not reverted for it; neither is one whose O1 is broken
    by a sync."""
    def hist(s):
        return [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
    # (a) applied in O5, the line falls to O1: reverted 30 s later, long before the 600-s deadline
    s = Sbx(a)
    try:
        mon_line(s, 5, 4)
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "600")
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env(), log=os.path.join(s.w, "timer.log"))
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "o1: the timer started")
        seen(s, C, "o1: O5 at the start")
        mon_line(s, 1, 5)
        seen(s, C, "o1: O1")
        s.uptime(3020)
        seen(s, C, "o1: 20 s in O1")
        C(s.uci("gpon.onu.uvlan") == "11", "o1: not reverted after 20 s in O1")
        s.uptime(3032)
        ok = timer_until(s, lambda: s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json") and
                         timer_ended(s))
        h = hist(s)
        C(ok and h and h[-1]["by_close"] == "timer" and "O1" in (h[-1]["why"] or ""),
          "o1: 30 s in O1 -> reverted at once by the timer, the reason names O1", (s.get("timer.log") or "") + json.dumps(h[-1:]))
        C(timer_until(s, lambda: tp.poll() is not None, 20), "o1: the timer ends with the experiment")
    finally:
        s.close()
    # (b) a credential trial in O2-O4 for 5 minutes (the OLT's pace): no revert; then O1 30 s: reverted
    s = Sbx(a)
    try:
        mon_line(s, 5, 4)
        s.ag("try", "uci:gpon.onu.ploam_password=NEWPW12345", "--revert-after", "3000", "--i-understand")
        s.box.spawn("/usr/sbin/omng agent timer", env=s.env(), log=os.path.join(s.w, "timer.log"))
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "o1 (O2-O4): the timer started")
        seen(s, C, "o1 (O2-O4): O5 at the start")
        t = 3000
        for st, prev in ((3, 2), (4, 3), (2, 4), (3, 2), (4, 3)):
            t += 60
            step(s, C, "o1 (O2-O4): O%d at %d" % (st, t), lambda: mon_line(s, st, prev), lambda: s.uptime(t))
        C(s.exists("etc/omci-ng/agent/open.json") and s.uci("gpon.onu.ploam_password") == "NEWPW12345",
          "o1: 5 minutes in O2-O4 -> no revert (the OLT's pace)", s.get("timer.log") or "")
        mon_line(s, 1, 4)
        seen(s, C, "o1 (O2-O4): O1")
        s.uptime(t + 31)
        ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s))
        h = hist(s)
        C(ok and h and "O1" in (h[-1]["why"] or ""), "o1: then 30 s in O1 -> reverted (a credential trial too)",
          (s.get("timer.log") or "")[-400:] + json.dumps(h[-1:]))
    finally:
        s.close()
    # (c) applied in O1 (no light: the line never synced) -> not reverted for O1; (d) O1 broken by a sync restarts the count
    s = Sbx(a)
    try:
        mon_line(s, 1, 0)
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "600")
        s.box.spawn("/usr/sbin/omng agent timer", env=s.env(), log=os.path.join(s.w, "timer.log"))
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "o1 (applied in O1): the timer started")
        seen(s, C, "o1 (applied in O1): O1 at the start")
        s.uptime(3100)
        seen(s, C, "o1 (applied in O1): 100 s later")
        C(s.exists("etc/omci-ng/agent/open.json") and s.uci("gpon.onu.uvlan") == "11",
          "o1: a trial applied in O1 that never synced -> not reverted after 100 s in O1", s.get("timer.log") or "")
        mon_line(s, 2, 1)                   # it syncs: armed, the O1 run broken
        seen(s, C, "o1 (applied in O1): the sync")
        mon_line(s, 1, 2)
        seen(s, C, "o1 (applied in O1): O1 again")
        s.uptime(3120)
        seen(s, C, "o1 (applied in O1): 20 s in O1")
        C(s.exists("etc/omci-ng/agent/open.json"), "o1: after a sync, 20 s in O1 -> not yet", s.get("timer.log") or "")
        s.uptime(3131)
        ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s))
        C(ok and "O1" in (hist(s)[-1]["why"] or ""), "o1: after a sync, 30 s in O1 -> reverted", s.get("timer.log") or "")
    finally:
        s.close()
    T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
    C(any(l.startswith("revert.o1 ") and "30 s" in l and "O2-O4 never" in l for l in T.get("safety", [])),
      "reference: the safety topic names the O1 revert, its 30 s and that O2-O4 never trigger it")


def g_timer_term(a, C):
    """W1002 (W1001 F10): procd's SIGTERM (a person's revert / confirm stops the instance) takes the pid file with the timer.
    One box command: the timer in the background, its pid read from the file, TERM sent, then what is left listed."""
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "600")
        pf = "/w/var/run/omci-ng/agent.timer.pid"
        r = s.sh("/usr/sbin/omng agent timer & p=$!; i=0; while [ ! -s %s ] && [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done; "
                 "[ -s %s ] && echo have-pid; kill -TERM $(cat %s); wait $p; echo rc=$?; sleep 1; "
                 "[ -e %s ] && echo pid-file-left || echo pid-file-gone" % (pf, pf, pf, pf), timeout=180)
        C("have-pid" in r.stdout and "rc=0" in r.stdout and "pid-file-gone" in r.stdout,
          "timer: SIGTERM ends it with exit 0 and removes its pid file", r.stdout[-300:] + r.stderr[-300:])
        rc, out, err, j = s.ag("status", "--json")
        C(rc == 0 and j["timer"] == "stopped", "timer: status says stopped after it")
    finally:
        s.close()


def g_agentev(a, C):
    """W1002 (W1001 F6, F2): events are stable records — one kind, a fixed time, a started event that stays after the close;
    the report says the experiments are in it only when the logger's last pack holds agent.json"""
    s = Sbx(a)
    try:
        s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 1, "ngd_events": {
            "timeline": [], "alarms": [{"mono_ms": 2000000, "source": "optic", "kind": "alarm", "code": 3, "name": "LOS", "set": True}],
            "link": [{"mono_ms": 2100000, "kind": "lan_tca", "port": 0}], "optic_states": []}, "uptime_s": 1, "updated_s": 1}))
        rc, out, err, j = s.ag("events", "--since", "0", "--json")
        lines = [l for l in out.split("\n") if l.startswith("{\"t_ms\"")]
        C(rc == 0 and lines and all(l.count('"kind":') == 1 for l in lines), "events: every event has ONE kind member",
          "\n".join(l for l in lines if l.count('"kind":') != 1)[:300])
        ev = (j or {}).get("events", [])
        C(any(e["kind"] == "alarm" and e.get("type") == "alarm" for e in ev) and
          any(e["kind"] == "link" and e.get("type") == "lan_tca" for e in ev), "events: a ring's own kind is `type`",
          json.dumps(ev)[:300])
        s.ag("try", "uci:gpon.onu.uvlan=11", "--note", "ev test")                  # uptime 3000: started at 3000000
        rc, out, err, j1 = s.ag("events", "--since", "0", "--kinds", "agent", "--json")
        time.sleep(2.2)
        rc2, out2, err2, j2 = s.ag("events", "--since", "0", "--kinds", "agent", "--json")
        e1 = (j1 or {}).get("events", [])
        C(rc == 0 and e1 and no_wall(e1) == no_wall((j2 or {}).get("events")), "events: an agent event is the same on two reads 2 s apart (its "
          "t_ms never moves)", json.dumps(e1)[:200] + " / " + json.dumps((j2 or {}).get("events"))[:200])
        C(len(e1) == 1 and e1[0].get("phase") == "started" and e1[0].get("record") == "experiment" and e1[0]["t_ms"] == 3000000
          and e1[0].get("changes_n") == 1, "events: the open experiment is one `started` event at its start (3000000 ms)",
          json.dumps(e1)[:300])
        cur = j1["cursor"]
        s.uptime(3010)
        s.ag("try", "uci:gpon.onu.tvlan+=3:42", "--join", "E1")
        s.uptime(3020)
        s.ag("revert")
        rc, out, err, j3 = s.ag("events", "--since", cur, "--kinds", "agent", "--json")
        e3 = (j3 or {}).get("events", [])
        C([e.get("phase") for e in e3] == ["joined", "closed"] and e3[0]["t_ms"] == 3010000 and e3[1]["t_ms"] == 3020000 and
          e3[1].get("by_close") == "person" and e3[1].get("outcome") == "reverted" and e3[1].get("changes_n") == 2,
          "events --since the cursor: joined then closed, the started event NOT delivered again", json.dumps(e3)[:400])
        rc, out, err, j4 = s.ag("events", "--since", "0", "--kinds", "agent", "--json")
        e4 = (j4 or {}).get("events", [])
        C([e.get("phase") for e in e4] == ["started", "joined", "closed"] and no_wall(e4[:1]) == no_wall(e1[:1]), "events: after the close the "
          "started event is still there, unchanged", json.dumps(e4)[:400])
        s.uptime(3030)
        s.ag("run", "--why", "ev", "--", "echo", "hi")
        rc, out, err, j5 = s.ag("events", "--since", "0", "--kinds", "agent", "--json")
        e5 = (j5 or {}).get("events", [])
        C(e5 and e5[-1].get("record") == "run" and e5[-1].get("phase") == "done" and e5[-1]["t_ms"] == 3030000,
          "events: a command is one `done` event at its time", json.dumps(e5[-1:])[:300])
        # the report: "the experiments are in it" only when the logger's last pack holds agent.json (pon_watch.json pack_agent)
        s.put("proc/202/comm", "pon_watch\n")
        s.put("tmp/pon_report.tgz", b"\x1f\x8b")
        for pa, want, code in ((1, "the experiments are in it (agent.json", "in-report"),
                               (0, "the experiments are NOT in it (the logger packed no agent.json", "not-in-report"),
                               (None, "the experiments are NOT in it (this logger does not pack them)", "not-in-report")):
            doc = {"pid": 202, "pack_seq": 3, "pack_up": 2990.0}
            if pa is not None:
                doc["pack_agent"] = pa
            s.put("var/run/pon_watch.json", json.dumps(doc))
            rc, out, err, _ = s.ag("report", "--wait", "0")
            rcj, outj, errj, jr = s.ag("report", "--wait", "0", "--json")
            C(rc == 0 and want in out and "ssh root@MODULE cat /tmp/pon_report.tgz > pon_report.tgz" in out and jr and
              jr.get("experiments") == code and jr.get("experiments_in_report") is (pa == 1),
              "report: pack_agent %s -> %s" % (pa, code), out[:400] + outj[:200])
    finally:
        s.close()
    s = Sbx(a)
    try:
        s.put("proc/202/comm", "pon_watch\n")
        s.put("tmp/pon_report.tgz", b"\x1f\x8b")
        s.put("var/run/pon_watch.json", json.dumps({"pid": 202, "pack_seq": 1, "pack_agent": 0}))
        rc, out, err, _ = s.ag("report", "--wait", "0")
        C(rc == 0 and "no experiment is recorded on this module" in out and "experiments are" not in out,
          "report: nothing recorded -> says so, claims nothing", out[:300])
    finally:
        s.close()


def g_reportpd(a, C):
    """r684 part RV1b: what `report` and `state` say of the report's personal data is the RUNNING logger's mode (pon_watch.json
    personal — every report on disk was made in it since RV1), never the UCI option; no live logger: unknown (taken as included);
    the path is the document's pack_file"""
    s = Sbx(a)
    try:
        s.put("proc/202/comm", "pon_watch\n")
        s.put("tmp/pon_report.tgz", b"\x1f\x8b")
        uci = "config pon_watch 'main'\n\toption enabled '1'\n\toption collect_personal '%s'\n"
        for setting, personal, want, said in (("1", 0, "masked", "personal data: masked"),
                                              ("0", 1, "included", "personal data: INCLUDED")):
            s.put("etc/config/pon_watch", uci % setting)     # the setting says the opposite: changed, not applied yet
            s.put("var/run/pon_watch.json", json.dumps({"pid": 202, "pack_seq": 3, "pack_up": 2990.0, "personal": personal}))
            rc, out, err, _ = s.ag("report", "--wait", "0")
            rcj, outj, errj, jr = s.ag("report", "--wait", "0", "--json")
            rcs, outs, errs, js = s.ag("state", "--json")
            C(rc == 0 and said in out and (personal == 0 or "never in a public issue" in out) and jr and
              jr.get("personal_data") == want and "consent" not in jr and js and js["logger"].get("personal_data") == want and
              "consent" not in js["logger"],
              "report/state: the running logger's personal %d -> %s, whatever the setting (%s) says" % (personal, want, setting),
              out[:300] + outj[:200] + json.dumps((js or {}).get("logger")))
        # a document without the member (an older logger): not known, taken as included
        s.put("var/run/pon_watch.json", json.dumps({"pid": 202, "pack_seq": 3, "pack_up": 2990.0}))
        rcj, outj, errj, jr = s.ag("report", "--wait", "0", "--json")
        rc, out, err, _ = s.ag("report", "--wait", "0")
        C(jr and jr.get("personal_data") == "unknown" and "personal data: not known" in out,
          "report: a document without personal -> unknown, treated as included", outj[:300] + out[:300])
        # no live logger: its document's value is not taken (state says unknown)
        s.put("var/run/pon_watch.json", json.dumps({"pid": 999999, "pack_seq": 3, "pack_up": 2990.0, "personal": 0}))
        rcs, outs, errs, js = s.ag("state", "--json")
        C(js and js["logger"].get("running") is False and js["logger"].get("personal_data") == "unknown",
          "state: no live logger -> personal_data unknown (its last document's 0 is not taken)", json.dumps((js or {}).get("logger")))
        # the path is the document's pack_file
        s.put("tmp/other_report.tgz", b"\x1f\x8b\x08")
        s.put("var/run/pon_watch.json", json.dumps({"pid": 202, "pack_seq": 3, "pack_up": 2990.0, "personal": 0,
                                                    "pack_file": "/tmp/other_report.tgz"}))
        rc, out, err, _ = s.ag("report", "--wait", "0")
        rcj, outj, errj, jr = s.ag("report", "--wait", "0", "--json")
        C(rc == 0 and jr and jr.get("path") == "/tmp/other_report.tgz" and jr.get("bytes") == 3 and
          "cat /tmp/other_report.tgz > pon_report.tgz" in out,
          "report: the path is pon_watch.json's pack_file", outj[:300] + out[:300])
    finally:
        s.close()


def g_boot(a, C):
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=11")
        s.put("proc/sys/kernel/random/boot_id", BOOT2 + "\n")
        s.uptime(20)
        rc, out, err, _ = s.ag("boot")
        C(rc == 0 and s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json"),
          "boot: an unannounced reboot reverts before omcid starts")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(h[-1]["by_close"] == "boot" and h[-1]["outcome"] == "reverted", "boot: history says so")
        C("service" not in s.calls() and "omcid_restart" not in s.calls(), "boot: no omcid restart at boot")
    finally:
        s.close()
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=11", "--across-reboot")
        rc, out, err, j = s.ag("do", "reboot", "--i-understand", "--json")
        e = journal_ok(s)
        C(e and e["reboot_announced"] is True and "reboot_unit reboot_unit --why" in s.calls(),
          "do reboot: announced in the journal, the ONE reboot mechanism called", out[:300] + s.calls()[-300:])
        s.put("proc/sys/kernel/random/boot_id", BOOT2 + "\n")
        s.uptime(20)
        s.ag("boot")
        e = journal_ok(s)
        C(e and e["state"] == "trial" and e["boot"] == BOOT2 and s.uci("gpon.onu.uvlan") == "11",
          "boot: an announced reboot keeps the trial for that boot")
        s.put("proc/sys/kernel/random/boot_id", BOOT1 + "\n")
        s.ag("boot")
        C(s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json"), "boot: the next reboot reverts it")
    finally:
        s.close()


def g_foreign(a, C):
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=20")
        s.ag("confirm")
        s.ag("try", "uci:gpon.onu.uvlan=11")
        # another module: its flash part and its calibration (a configuration archive of it restored here)
        s.put("env.txt", (s.get("env.txt") or "").replace("goi_config=%s-old" % CANARY["goi"], "goi_config=OTHERMODULE"))
        env0, cfg0 = s.get("env.txt"), s.get("etc/config/gpon")
        s.put("sys/kernel/debug/spi-falcon/flash_health/unique_id", "fedcba9876543210\n")     # another module's flash
        rc, out, err, _ = s.ag("boot")
        C(not s.exists("etc/omci-ng/agent/open.json") and not s.exists("etc/omci-ng/agent/old/E1.json") and
          len(os.listdir(os.path.join(s.w, "etc/omci-ng/agent/foreign"))) == 2, "foreign: the open and the kept journal moved aside")
        C(s.get("env.txt") == env0 and s.get("etc/config/gpon") == cfg0, "foreign: never applied (config and env untouched)")
        rc, out, err, j = s.ag("revert", "E1", "--json")
        C(rc == 7, "foreign: its kept experiment cannot be reverted here")
        # W1032 F7 (probe 4): a part with no readable unique ID (kernel patch 918 serves two parts) — the calibration proves the
        # journal this module's, so an unannounced reboot REVERTS it (it was moved aside, the change kept)
        s.put("sys/kernel/debug/spi-falcon/flash_health/unique_id", "zz\n")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=128", "--i-understand", "--json")
        C(rc == 0 and journal_ok(s)["unit"]["uid"] is None and journal_ok(s)["unit"]["calibration"] and not j.get("warning"),
          "F7 no flash ID: the journal stamped with the calibration's fingerprint, no warning", out[:300])
        s.put("proc/sys/kernel/random/boot_id", BOOT2 + "\n")                                # (the boot step runs once per boot)
        s.ag("boot")
        C(s.uci("gpon.onu.omcc_version") == "160" and not s.exists("etc/omci-ng/agent/open.json") and
          len(os.listdir(os.path.join(s.w, "etc/omci-ng/agent/foreign"))) == 2, "F7 no flash ID: the unannounced reboot reverts it")
        # a goi_config trial: the calibration then reads as the journal's own new value — still this module
        rc, out, err, j = s.ag("try", "env:goi_config=%s-trial" % CANARY["goi"], "--accept-one-way=goi_config", "--json")
        s.put("proc/sys/kernel/random/boot_id", BOOT1 + "\n")
        s.ag("boot")
        C(rc == 0 and "goi_config=OTHERMODULE" in s.get("env.txt") and not s.exists("etc/omci-ng/agent/open.json") and
          len(os.listdir(os.path.join(s.w, "etc/omci-ng/agent/foreign"))) == 2, "F7 no flash ID, the calibration's own trial: reverted",
          out[:300])
        # neither a flash ID nor a calibration: fail closed (moved aside), and try SAYS so
        s.put("env.txt", "\n".join(l for l in (s.get("env.txt") or "").splitlines() if not l.startswith("goi_config=")) + "\n")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=12", "--json")
        C(rc == 0 and "moves this trial aside" in (j.get("warning") or ""), "F7 neither readable: try warns", out[:300])
        s.put("proc/sys/kernel/random/boot_id", BOOT2 + "\n")
        s.ag("boot")
        C(s.uci("gpon.onu.uvlan") == "12" and not s.exists("etc/omci-ng/agent/open.json"), "foreign: neither readable -> moved aside")
    finally:
        s.close()
    # W1355 (TASKS #792): the journal's unit.salt must be hex — /etc/omci-ng rides in every configuration backup, so a restored
    # archive brings any text. A salt with its a..f written as ':'..'?' decoded to the same bytes under the old decoder and proved
    # the journal this module's (an unannounced reboot then reverted it); now it proves nothing: moved aside, the change kept
    s = Sbx(a)
    try:
        v0 = s.uci("gpon.onu.uvlan")
        s.ag("try", "uci:gpon.onu.uvlan=11")
        j = s.jget("etc/omci-ng/agent/open.json")
        salt = (j or {}).get("unit", {}).get("salt") or ""
        bad = salt.translate(str.maketrans("abcdef", ":;<=>?"))
        C(j and bad != salt and len(bad) == len(salt), "foreign: BROKEN PROBE — no a..f digit in the salt to rewrite", salt)
        j["unit"]["salt"] = bad
        s.put("etc/omci-ng/agent/open.json", json.dumps(j))
        s.put("proc/sys/kernel/random/boot_id", BOOT2 + "\n")
        s.ag("boot")
        C(s.uci("gpon.onu.uvlan") == "11" and v0 != "11" and not s.exists("etc/omci-ng/agent/open.json") and
          len(os.listdir(os.path.join(s.w, "etc/omci-ng/agent/foreign"))) == 1,
          "foreign: a journal whose unit.salt is not hex proves nothing (moved aside, not reverted as this module's)", s.uci("gpon.onu.uvlan"))
    finally:
        s.close()


def g_creds(a, C):
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.ploam_password=%s" % CANARY["ploam"], "uci:gpon.onu.nSerial=%s" % CANARY["serial"],
             "--i-understand")
        e = journal_ok(s)
        C(e and any(c["new"] == CANARY["ploam"] for c in e["changes"]), "creds: the journal holds the value (it must be restorable)")
        s.ag("revert")
        s.ag("try", "env:goi_config=%s-x" % CANARY["goi"], "--accept-one-way=goi_config")
        s.ag("confirm")
        s.ag("try", "uci:gpon.onu.uvlan=11")
        rc, out, err, j = s.ag("status", "--json")
        texts = {"history.jsonl": s.get("etc/omci-ng/agent/history.jsonl") or "", "agent.json": s.get("var/run/omci-ng/agent.json") or "",
                 "status": out}
        rc, out, err, j = s.ag("history", "--json")
        texts["history verb"] = out
        rc, out, err, j = s.ag("events", "--since", "0", "--kinds", "agent", "--json")
        texts["events verb"] = out
        for name, t in texts.items():
            leaks = [k for k, v in CANARY.items() if v in t]
            C(not leaks and t, "creds: no credential value in %s" % name, "%s" % leaks)
        doc = os.path.join(s.w, "var/run/omci-ng/agent.json")
        for mode in ("--strip-personal", "--keep-personal"):
            r = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal"] + (["--keep-personal"] if mode == "--keep-personal"
                               else []) + ["--tool", "agent", doc], capture_output=True, text=True)
            leaks = [k for k, v in CANARY.items() if v in r.stdout]
            C(r.returncode == 0 and not leaks and '"agent"' in r.stdout, "creds: agent.json stripped %s keeps no credential" % mode,
              r.stdout[-300:] + r.stderr[-300:])
    finally:
        s.close()


def g_rpcd(a, C):
    s = Sbx(a, enabled=False)
    try:
        shutil.copy(getattr(a, "rpcd", None) or os.path.join(AGENT, "rpcd/omci.agent"), os.path.join(s.w, "omci.agent"))
        # (rpcd's request object: args, defer() and reply() — every method defers and replies from uloop when its program exits,
        # W1042 F3; a method that answers at once returns its object)
        prog = ("const uloop = require('uloop'); uloop.init(); const M = loadfile('/w/omci.agent')()['omci.agent']; let out = null; "
                "const DEF = { deferred: true }; const req = { args: json(ARGV[1]), defer: function() { return DEF; }, "
                "reply: function(d) { out = d; uloop.end(); } }; const r = M[ARGV[0]].call(req); "
                "if (r === DEF) uloop.run(); else out = r; print(sprintf('%J\\n', out));")
        def call(m, args):
            r = s.sh("ucode -e %s %s %s" % (shlex.quote(prog), shlex.quote(m), shlex.quote(json.dumps(args))))
            try:
                return json.loads(r.stdout)
            except ValueError:
                return {"_raw": r.stdout + r.stderr}
        p = call("page", {"address": "192.168.1.10"})
        lines = p.get("prompt", "").strip().split("\n")
        C(p.get("enabled") is False and len(lines) <= 6 and "ssh root@192.168.1.10" in p["prompt"] and
          "omng agent help" in p["prompt"] and p.get("guide_path") == "/usr/share/omci-ng/agent/GUIDE.md",
          "rpcd page: the prompt (<= 6 lines, the address), the guide, while off", json.dumps(p)[:500])
        # W1004: the prompt says the reference is an index read by topic, the HTTP door, the report, and switching access off;
        # W1007: never the root password — while off no login at all (the agent's own one appears once access is on)
        pr = p.get("prompt", "")
        C("omng agent help TOPIC" in pr and "http://192.168.1.10/ubus" in pr and "password" not in pr and
          "omng agent try" in pr and "omng agent report" in pr and "switch agent access off" in pr and
          "omng agent issue" in pr and p.get("guide_method") == 'omci.agent help {"args":["--all"]}',
          "rpcd page: the prompt's index-first reading, no root password, report, issue, switch-off", pr)
        # TASKS #678: the prompt names the API only and states no rule — the API's refusals ask the owner, with a plain why
        C(not re.search(r"one-way|re-?regist|twice|in a day|--i-understand|--accept-one-way|ask me before", pr, re.I),
          "rpcd page: the prompt states no rule (doors, re-registrations: the API's refusals say them)", pr)
        r = call("state", {"args": []})
        C(r.get("rc") == 5 and r.get("code") == "off", "rpcd state while off: rc 5", json.dumps(r)[:300])
        # W1002 (W1001 F1): `run` while off is refused as off (its --json now precedes the caller's `--`)
        r = call("run", {"args": ["--", "echo", "x"]})
        C(r.get("rc") == 5 and r.get("code") == "off", "rpcd run while off: rc 5, code off (not 'gave no answer')",
          json.dumps(r)[:300])
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n")
        # W1007: on — the agent's own login made (auth), then the prompt carries user + token on its second line, <= 6 lines
        s.put("etc/config/rpcd", RPCD_CONFIG)
        s.ag("auth")
        tok = (s.get("etc/omci_agent.token") or "").split("\n")[0]
        p = call("page", {"address": "192.168.1.10"})
        pl = p.get("prompt", "").strip().split("\n")
        C(re.fullmatch(r"[0-9a-f]{32}", tok) and len(pl) <= 6 and len(pl) > 1 and 'login user "omci-agent" password "%s"' % tok
          in pl[1] and "root password" not in p["prompt"] and p.get("login", {}).get("ready") is True and
          p["login"].get("user") == "omci-agent" and tok not in json.dumps(p.get("login")),
          "rpcd page (on): the prompt's line 2 = the agent's own login (user + token), <= 6 lines; login{} carries no token",
          json.dumps(p)[:600])
        r = call("get", {"args": ["uci:gpon.onu.uvlan"]})
        C(r.get("ok") and r["values"][0]["value"] == "10", "rpcd get: the CLI's --json answer", json.dumps(r)[:300])
        # TASKS #702 item 4 (W1094: a ~1 MB trace came back as result [0] with no object): an answer over one HTTP reply's room is
        # code too-large with its size and what to ask instead, never an empty success; one just below passes whole
        for kb, want in ((600, "too-large"), (300, "get")):
            s.put("var/run/omci-ng/big.json", json.dumps({"schema": "omci-ng/1", "tool": "big", "pid": 1, "uptime_s": 1,
                                                          "updated_s": 1, "big": {"x": "y" * (kb * 1024)}}))
            r = call("get", {"args": ["doc:big"]})
            C(r.get("code") == want and (r.get("rc") == 6 and r.get("bytes", 0) > 600 * 1024 and "trace --last" in r.get("error", "")
                                         if want == "too-large" else r.get("ok") is True),
              "rpcd: a %d KB answer -> %s" % (kb, want), json.dumps(r)[:300])
        os.unlink(os.path.join(s.w, "var/run/omci-ng/big.json"))
        r = call("get", {"args": ["uci:gpon.onu.uvlan; touch /w/pwned", "$(touch /w/pwned2)"]})
        C(not s.exists("pwned") and not s.exists("pwned2") and r.get("rc") in (2, 6), "rpcd: a caller's shell syntax stays a word",
          json.dumps(r)[:300])
        r = call("get", {"args": "uci:gpon"})
        C(r.get("ok") is False and r.get("code") == "usage", "rpcd: args that are no list refused")
        # W1002 (W1001 F1): a command through the rpcd method gets exactly its argv — no `--json` appended after the `--`
        r = call("run", {"args": ["--why", "rpcd argv", "--", "echo", "one", "two"]})
        C(r.get("ok") and r.get("exit") == 0 and r.get("stdout_tail") == "one two\n", "rpcd run: the command's own argv "
          "(echo one two -> 'one two')", json.dumps(r)[:300])
        r = call("help", {"args": ["safety"]})
        C(r.get("ok") and (r.get("text") or "").startswith("[safety] "), "rpcd help TOPIC: --json before the topic still "
          "answers that topic", json.dumps(r)[:200])
        r = call("try", {"args": ["uci:gpon.onu.uvlan=11"]})
        C(r.get("ok") and r.get("code") == "applied" and s.uci("gpon.onu.uvlan") == "11", "rpcd try: applied over the object")
        p = call("page", {})
        C(p.get("open") and p["open"]["id"] == "E2", "rpcd page: the open experiment", json.dumps(p)[:300])
        acls = json.load(open(os.path.join(AGENT, "rpcd/omci-agent.json")))
        acl, tk = acls["omci-agent"], acls["omci-agent-token"]
        # (the object's methods: the plugin's own READ + WRITE lists and page — TASKS #739 added wait and telemetry)
        ptxt = open(getattr(a, "rpcd", None) or os.path.join(AGENT, "rpcd/omci.agent")).read()
        every = set(re.findall(r"'(\w+)'", re.search(r"const READ = \[([^\]]*)\]", ptxt).group(1))) | \
            set(re.findall(r"'(\w+)'", re.search(r"const WRITE = \[([^\]]*)\]", ptxt).group(1))) | {"page"}
        C({"wait", "telemetry", "state", "try", "run"} <= every, "rpcd: the object's methods read from the plugin", str(sorted(every)))
        C(set(acl["read"]["ubus"]["omci.agent"]) | set(acl["write"]["ubus"]["omci.agent"]) == every and
          not set(acl["read"]["ubus"]["omci.agent"]) & set(acl["write"]["ubus"]["omci.agent"]),
          "acl: every method in exactly the read or the write group")
        # W1007: the agent's own login's group: the object's methods but page, nothing else (no uci, no file, no other object)
        C(set(tk) == {"description", "read", "write"} and set(tk["read"]) == {"ubus"} and set(tk["write"]) == {"ubus"} and
          set(tk["read"]["ubus"]) == {"omci.agent"} and set(tk["write"]["ubus"]) == {"omci.agent"} and
          set(tk["read"]["ubus"]["omci.agent"]) | set(tk["write"]["ubus"]["omci.agent"]) == every - {"page"},
          "acl omci-agent-token: the omci.agent object only (every method but page)", json.dumps(tk))
    finally:
        s.close()


def g_plan(a, C):
    s = Sbx(a)
    try:
        r = s.box.run("/usr/sbin/omng config_onu boot --plan", env={})
        first = [l for l in r.stdout.splitlines() if l.strip()][:2]
        C(r.returncode == 0 and first and first[0].split()[:3] == ["early", "A", "agent"], "plan: step A first in `early`",
          r.stdout[:300] + r.stderr[:200])
    finally:
        s.close()


# ============================================================================== ref: a fresh reader of the reference (W1004)
PROC_STAT = "%d (%s) %s %d 0 0 0 -1 %d 100 0 0 0 %d %d 0 0 20 -5 %d 0 %d 9000000 300 4294967295 1 1 0 0 0 0 0 0 0 0 0 0 17 0\n"
PF_USER, PF_KTHREAD_WORKER = 0x400100, 0x4208060          # (stat's flags: a user process; a kworker — PF_KTHREAD 0x200000 set)


def g_proc(s, C):
    """TASKS #729 (W1210): `get proc:` — the process list from /proc alone (the sandbox's: every number below is the fixture's).
    A kernel thread (stat's flags: PF_KTHREAD) is counted, not listed; a process that ended and is not reaped (state Z, no
    memory map) stays a process with rss_kb 0; a name with blanks and parentheses is read whole (stat's fields start after the
    LAST ')'); the order is rss_kb, largest first; age_s on the uptime clock (3000 s here); proc:NAME filters; a pid directory
    without stat (the sandbox's own comm-only omcid) and a cut stat line are no row."""
    made = []

    def proc(pid, name, st, ppid, utime, stime, threads, start, rss, vsz, cmd, flags=PF_USER):
        s.put("proc/%d/stat" % pid, PROC_STAT % (pid, name, st, ppid, flags, utime, stime, threads, start))
        s.put("proc/%d/status" % pid, "Name:\t%s\nState:\t%s\n%sThreads:\t%d\n" % (
            name, st, "" if vsz is None else "VmSize:\t%8d kB\nVmRSS:\t%8d kB\n" % (vsz, rss), threads))
        s.put("proc/%d/cmdline" % pid, cmd)
        made.append(pid)
    proc(600, "uhttpd", "S", 1, 40, 10, 1, 9000, 2000, 5200, b"/usr/sbin/uhttpd\0-f\0-h\0/www\0")
    proc(601, "my (odd) name", "R", 600, 1, 2, 2, 299000, 100, 900, b"sh\0-c\0sleep 1\0")
    proc(602, "omci_assist", "S", 1, 250, 50, 3, 12000, 4800, 9000, b"ucode\0" + b"x" * 400)
    proc(7, "kworker/0:1", "I", 2, 0, 5, 1, 5, 0, None, b"", PF_KTHREAD_WORKER)
    proc(603, "sh", "Z", 600, 0, 1, 1, 299500, 0, None, b"")             # ended, not reaped: no Vm lines, no command line
    s.put("proc/604/stat", "604 (cut) ")                                  # a line cut after the name: no row, no crash
    made.append(604)
    try:
        rc, out, err, j = s.ag("get", "proc:", "--json")
        v = ((j or {}).get("values") or [{}])[0]
        val = v.get("value") or {}
        rows = val.get("list") or []
        C(rc == 0 and v.get("ok") is True and v.get("exists") is True and val.get("processes") == 4 and
          val.get("kernel_threads") == 1 and val.get("cut") is False and [r["pid"] for r in rows] == [602, 600, 601, 603],
          "get proc: every user process, largest rss_kb first; the kernel thread counted, not listed; a pid without stat or "
          "with a cut one no row", json.dumps(v)[:500])
        z = next((x for x in rows if x["pid"] == 603), {})
        C(z.get("state") == "Z" and z.get("rss_kb") == 0 and z.get("vsz_kb") == 0 and z.get("cmd") == "" and z.get("ppid") == 600,
          "get proc: a process that ended and is not reaped (state Z, no memory map) is a process still, rss_kb 0",
          json.dumps(z))
        # (the order is the sort's, not the directory's: with another process the largest, the list turns over)
        proc(600, "uhttpd", "S", 1, 40, 10, 1, 9000, 9999, 12000, b"/usr/sbin/uhttpd\0-f\0-h\0/www\0")
        rc2, _, _, j2 = s.ag("get", "proc:", "--json")
        o2 = [x["pid"] for x in ((((j2 or {}).get("values") or [{}])[0].get("value") or {}).get("list") or [])]
        C(rc2 == 0 and o2 == [600, 602, 601, 603], "get proc: the order follows rss_kb when it changes", str(o2))
        proc(600, "uhttpd", "S", 1, 40, 10, 1, 9000, 2000, 5200, b"/usr/sbin/uhttpd\0-f\0-h\0/www\0")
        r = rows[0] if rows else {}
        C(r == {"pid": 602, "ppid": 1, "name": "omci_assist", "state": "S", "threads": 3, "rss_kb": 4800, "vsz_kb": 9000,
                "cpu_ms": 3000, "age_s": 2880, "cmd": "ucode " + "x" * 154},
          "get proc: a row = pid ppid name state threads rss_kb vsz_kb cpu_ms (user + system) age_s (uptime 3000 s - start "
          "120 s) cmd (cut at 160 bytes)", json.dumps(r))
        odd = next((x for x in rows if x["pid"] == 601), {})
        C(odd.get("name") == "my (odd) name" and odd.get("state") == "R" and odd.get("ppid") == 600 and odd.get("threads") == 2 and
          odd.get("cmd") == "sh -c sleep 1" and odd.get("age_s") == 10,
          "get proc: a name with blanks and parentheses read whole, its fields after the last ')'; the command line's words "
          "joined by blanks", json.dumps(odd))
        rc, out, err, j = s.ag("get", "proc:uhttpd", "proc:nosuch", "--json")
        vs = (j or {}).get("values") or [{}, {}]
        C(rc == 0 and [x["pid"] for x in vs[0]["value"]["list"]] == [600] and vs[0]["value"]["processes"] == 4 and
          vs[1].get("exists") is False and vs[1]["value"]["list"] == [],
          "get proc:NAME: only the processes of that name; none = exists false, an empty list", json.dumps(vs)[:400])
        rc, out, err, j = s.ag("get", "proc:bad/name", "--json")
        C(rc == 2 and j and j["code"] == "usage" and "process name" in j["values"][0]["error"], "get proc: a malformed name is rc 2",
          json.dumps(j)[:300])
        rc, out, err, _ = s.ag("get", "proc:uhttpd")
        C(rc == 0 and out.startswith('proc:uhttpd: {"processes":4,') and '"cmd":"/usr/sbin/uhttpd -f -h /www"' in out,
          "get proc (text): the value as JSON on its line", out[:300])
        # the reference names the target, its members and the symptom row that sends a reader to it
        T = ref_parse(open(getattr(s.a, "guide", None) or GUIDE).read())
        tl = next((l for l in T.get("targets", []) if l.startswith("proc:")), "")
        C(all(m in tl for m in ("processes", "kernel_threads", "cut", "pid", "ppid", "name", "state", "threads", "rss_kb", "vsz_kb",
                                "cpu_ms", "age_s", "cmd")) and any("get proc:" in l for l in T.get("diagnose", [])),
          "reference: the targets topic names proc: with every member of its value, and a diagnose row reads it", tl[:200])
    finally:
        for pid in made:
            shutil.rmtree(os.path.join(s.w, "proc/%d" % pid), ignore_errors=True)


def ref_parse(text):
    """a reader that knows ONLY the reference's own conventions (each topic "[name] scope", its L: legend, one record per line):
    -> {topic: [lines]}"""
    topics, cur = {}, None
    for line in text.splitlines():
        m = re.match(r"\[([^\]]+)\] ", line)
        if m:
            cur = topics.setdefault(m.group(1), [])
        elif cur is not None and line.strip() and not line.startswith("L:"):
            cur.append(line)
    return topics


def ref_verb_rcs(topics):
    out, v = {}, None
    for line in topics["verbs"]:
        m = re.match(r"v (\S+) ([rwso]) ", line)
        if m:
            v = m.group(1)
            out[v] = {"kind": m.group(2)}
        elif v and line.startswith(" rc "):
            out[v]["rc"] = {int(x) for x in line.split()[1:]}
        elif v and line.startswith(" out "):
            out[v]["out"] = set(re.findall(r"(?:^| |,|\{)([a-z_0-9]+)", line[5:]))
    return out


def ref_key_effect(topics, key):
    for line in topics["keys"]:
        p = line.split()
        if p and p[0] == key:
            return p[1]
    return None


def ref_doc_unit(topic_lines, path, defs_lines=(), units=None):
    """a field's unit from a doc topic, as its legend says to read it (W1210): the row's u=, else — a number row — the unit its
    name's suffix names in the docs topic's units line (units: that line, parsed); a row "PREFIX ->NAME" sends the reader to
    doc.defs' "NAME.REST" rows"""
    def alts(q):                         # (a folded row a.<x|y>.b stands for a.x.b and a.y.b: the legend says so)
        m = re.search(r"<([^<>]*)>", q)
        return [q] if not m else [r for a_ in m.group(1).split("|") for r in alts(q[:m.start()] + a_ + q[m.end():])]
    for line in topic_lines:
        p = line.split()
        if p and path in alts(p[0]):
            m = re.search(r" u=(\S+)", line)
            if m:
                return m.group(1)
            if len(p) >= 2 and p[1].rstrip("?") in ("i", "n", "x"):
                m_ = re.search(r'(?:\["([^"]+)"\]|([^.\[\]{}"]+))(?:\[\d*\]|\{\})*$', path)
                last = ((m_.group(1) or m_.group(2)) if m_ else path).rsplit(".", 1)[-1]
                return next((u for suf, u in (units or {}).items() if last.endswith("_" + suf)), None)
            return None
    for line in topic_lines:
        p = line.split()
        if len(p) >= 2 and p[1].startswith("->"):
            for q in alts(p[0]):
                if path.startswith(q + "."):
                    return ref_doc_unit(defs_lines, p[1][2:] + "." + path[len(q) + 1:], (), units)
    return "ABSENT"


def g_ref(a, C):
    """W1004: given ONLY the reference text (as the applet prints it), answer mechanically — each verb's exit codes, 5 random
    options' effect class, 5 random documents' field unit, each reply's members — and compare with the CODE's truth: the exit
    codes agent_ref_check.py derives from the sources (+ two the program SHOWS here: rc 5 while off, rc 2 on a bad option),
    the effect the running program answers for `get key:` (its compiled gpon_keys.h), the schema + its units table read here,
    the members the running verbs reply"""
    import random
    sys.path.insert(0, os.path.join(TOP, "port_scoping/scripts"))
    import agent_ref_check as arc                                    # noqa: E402
    seed = int(os.environ.get("AGENT_REF_SEED", "1004"))
    rnd = random.Random(seed)
    s = Sbx(a, enabled=True)
    off = Sbx(a, enabled=False)
    try:
        rc, idx, err, _ = s.ag("help")
        C(rc == 0 and "Index" in idx, "ref: the index", err[:200])
        names = re.findall(r"^([a-z][\w.]*) \d+ ", idx, re.M)
        docs = [d for d in re.findall(r"(doc\.[a-z_]+)\(\d+\)", idx) if d != "doc.defs"]     # (doc.defs: the shared objects)
        rc, text, err, _ = s.ag("help", "verbs,exit,keys")
        T = ref_parse(text)
        C(rc == 0 and {"verbs", "exit", "keys"} <= set(T) and len(names) >= 10 and len(docs) >= 20,
          "ref: the reader finds topics, verbs, keys and the doc topics in the index", "names=%d docs=%d" % (len(names), len(docs)))
        # (1) every verb's exit codes: the reader's answer == the code's (agent_ref_check, from the sources)
        rv = ref_verb_rcs(T)
        exits = {int(l.split()[0]) for l in T["exit"] if re.match(r"\d+ ", l)}
        ng = os.path.join(TOP, "omci-utils-ng")
        ag = os.path.join(ng, "src/agent")
        cf = {f: arc.c_functions(open(os.path.join(ag, f)).read()) for f in ("agent.c", "ag_state.c", "ag_events.c",
                                                                                "ag_issue.c", "ag_auth.c", "ag_inspect.c",
                                                                                "ag_wait.c", "ag_monitor.c", "ag_model.c")}
        off_ok = arc.answers_off(cf["agent.c"].get("main", ""))
        ucf = arc.uc_functions(open(os.path.join(ag, "agent.uc")).read())
        rcs = arc.enum_rc(open(os.path.join(ag, "ag.h")).read())
        for v, x in sorted(rv.items()):
            if x["kind"] == "s":
                continue
            if v in arc.C_VERB_FN:
                f, fn = arc.C_VERB_FN[v]
                want = set().union(*[arc.c_codes(cf[f][n], rcs)[0] for n in arc.closure(cf[f], fn)]) | arc.COMMON["c"]["rc"]
            else:
                want = arc.uc_codes(ucf, arc.closure(ucf, "cmd_" + v))[0] | arc.COMMON["u"]["rc"]
            if v not in off_ok:
                want.add(5)
            C(x.get("rc") == want and x["rc"] <= exits, "ref: verb %s's exit codes from the text == the code's" % v,
              "text %s code %s" % (sorted(x.get("rc", [])), sorted(want)))
            # the program itself: off -> 5, a bad option -> 2, both answered from the text
            if v not in off_ok:
                r5 = off.ag(v, *(["--", "true"] if v == "run" else []))[0]
                C(r5 == 5 and 5 in x["rc"], "ref: verb %s while off exits 5, and the text says it can" % v, "rc=%s" % r5)
            r2 = s.ag(v, "--zzz-not-an-option")[0]
            C(r2 == 2 and 2 in x["rc"], "ref: verb %s with a bad option exits 2, and the text says it can" % v, "rc=%s" % r2)
        # (1b) an option's range read from the text, and the program refusing a value outside it
        m = re.search(r"^ o --wait u:(\d+)-(\d+) ", "\n".join(T["verbs"][T["verbs"].index(next(l for l in T["verbs"] if l.startswith("v events "))):]),
                      re.M)
        hi = int(m.group(2)) if m else None
        C(hi == 25 and s.ag("events", "--wait", str(hi + 1))[0] == 2 and s.ag("events", "--wait", "0")[0] == 0,
          "ref: events --wait's range from the text (0-%s); the program refuses %s, takes 0" % (hi, (hi or 0) + 1))
        # (2) 5 random options: their effect class from the text == gpon_keys.h (read here) == the running program's answer
        rows = sorted(keys_effects().items())
        for key, eff in rnd.sample(rows, 5):
            ans = ref_key_effect(T, "uci:" + key)                     # (W1116: the topic names each option as try takes it)
            rc, out, err, j = s.ag("get", "key:" + key, "--json")
            live = ((j or {}).get("values") or [{}])[0].get("value", {}).get("effect")
            C(ans == eff == live, "ref: option %s's effect from the text (%s) == gpon_keys.h (%s) == get key: (%s)" % (key, ans, eff, live))
        # (3) 5 random documents: a field with a unit, from the text == the schema leaf's suffix / its note (read here)
        S = json.load(open(os.path.join(ng, "src/common/status_schema_v1.json")))
        DOC = json.load(open(os.path.join(ng, "src/common/status_schema_v1_doc.json")))
        picked = 0
        for d in rnd.sample(docs, len(docs)):
            tool = d[4:]
            leaves = [p for p in arc.schema_paths(S["tools"][tool], S)]
            truth = {}
            notes = DOC["tools"][tool].get("fields", {})
            for p in leaves:
                spec = arc_leaf(S, S["tools"][tool], p)
                if not isinstance(spec, str) or spec.split("|")[0].rstrip("?") not in ("int", "num", "scalar"):
                    continue
                m_ = re.search(r'(?:\["([^"]+)"\]|([^.\[\]{}"]+))(?:\[\d*\]|\{\})*$', p)
                last = ((m_.group(1) or m_.group(2)) if m_ else p).rsplit(".", 1)[-1]
                u = (notes.get(p) or {}).get("u") or next((v for k, v in DOC["units"].items() if last.endswith("_" + k)), None)
                if u:
                    truth[p] = u
            if not truth:
                continue
            p = rnd.choice(sorted(truth))
            rc, tt, err, _ = s.ag("help", d + ",doc.defs,docs")
            R = ref_parse(tt)
            # the units line of the docs topic, as text: "units by name suffix (...): _kbps=kbit/s _pps=packets/s ..."
            ul = next((l for l in R.get("docs", []) if l.startswith("units by name suffix")), "")
            utab = dict(re.findall(r" _([a-z0-9]+)=(\S+)", ul))
            ans = ref_doc_unit(R.get(d, []), p, R.get("doc.defs", []), utab)
            C(rc == 0 and ans == truth[p], "ref: %s field %s's unit from the text (%s) == the schema's (%s)" % (d, p, ans, truth[p]))
            picked += 1
            if picked == 5:
                break
        C(picked == 5, "ref: 5 documents with a unit-bearing field were found", "picked %d" % picked)
        # (4) every member a verb replies is named by its `out` line (status, state --full, events, history, get, help)
        s.put("var/run/omci-ng/x.json", json.dumps({"schema": "omci-ng/1", "tool": "x", "pid": 1, "uptime_s": 1, "updated_s": 1}))
        for args in (["status"], ["state", "--full"], ["events", "--since", "0"], ["history"], ["get", "doc:x", "uci:gpon.onu.uvlan"],
                     ["help", "exit"]):
            rc, out, err, j = s.ag(*args, "--json")
            if not C(rc == 0 and isinstance(j, dict), "ref: %s --json answers" % args[0], err[:200]):
                continue
            # TASKS #702 item 5: the clock is an envelope member of every read verb with a time in it (the exit topic's clock line)
            if args[0] != "help":
                ck = j.pop("clock", None)
                C(isinstance(ck, dict) and set(ck) == {"mono_ms", "wall", "synced", "tz"} and isinstance(ck["mono_ms"], int) and
                  re.match(r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z$", ck.get("wall") or ""),
                  "ref: %s carries the clock (mono_ms, wall UTC, synced, tz)" % args[0], json.dumps(ck))
            members = set()

            def walk(o):
                if isinstance(o, dict):
                    for k, v in o.items():
                        members.add(k)
                        if k not in ("value", "events", "entries", "history", "open", "key"):   # (their own topics: docs, events, keys)
                            walk(v)
                elif isinstance(o, list):
                    for v in o:
                        walk(v)
            walk(j)
            members -= {"ok", "code", "error", "rc"}
            missing = members - rv[args[0]].get("out", set())
            C(not missing, "ref: every member %s replies is in its out line" % args[0], "missing %s" % sorted(missing))
    finally:
        s.close()
        off.close()


def arc_leaf(S, spec, path):
    """the schema spec at a leaf path (the reference's notation)"""
    for part in re.findall(r'\["([^"]+)"\]|([^.\[\]{}"]+)|(\[\d*\]|\{\})', path):
        part = part[0] or part[1] or part[2]
        while isinstance(spec, str) and spec.startswith("$"):
            spec = S["defs"][spec[1:]]
        if part == "{}" or re.match(r"^\[\d*\]$", part):
            spec = spec[1]
        else:
            spec = spec[part]
    while isinstance(spec, str) and spec.startswith("$"):
        spec = S["defs"][spec[1:]]
    return spec



# W1007: rpcd's shipped config (package/system/rpcd/files/rpcd.config) and a fake ubus CLI for the sandbox: `-S call session list`
# prints /w/sessions.jsonl, `call session destroy {…}` logs the call and drops that session
RPCD_CONFIG = """config rpcd
	option socket /var/run/ubus/ubus.sock
	option timeout 30

config login
	option username 'root'
	option password '$p$root'
	list read '*'
	list write '*'
"""
FAKE_UBUS = r"""#!/bin/sh
echo "ubus $*" >> /w/calls.log
[ "$1" = "-S" ] && shift
case "$1 $2 $3" in
"call session list") cat /w/sessions.jsonl 2>/dev/null; exit 0;;
"call session destroy")
	sid=$(echo "$4" | sed 's/.*"ubus_rpc_session":"\([0-9a-fA-F]*\)".*/\1/')
	grep -v "\"$sid\"" /w/sessions.jsonl > /w/sessions.new; mv /w/sessions.new /w/sessions.jsonl; exit 0;;
esac
exit 4
"""
SID_ROOT = "a" * 32
SID_AGENT = "b" * 32


def sessions_line(sid, user):
    return json.dumps({"ubus_rpc_session": sid, "timeout": 300, "expires": 299, "acls": {"ubus": {"omci.agent": ["state"]}},
                       "data": {"username": user}}) + "\n"


def rpcd_logins(text):
    """[(name, {option: value or [list]})] of the login sections of an rpcd config text"""
    out, cur = [], None
    for line in text.splitlines():
        m = re.match(r"\s*config\s+(\S+)(?:\s+'?([^'\s]+)'?)?", line)
        if m:
            cur = {"_type": m.group(1)}
            out.append((m.group(2), cur))
            continue
        m = re.match(r"\s*(option|list)\s+(\S+)\s+'?(.*?)'?\s*$", line)
        if m and cur is not None:
            if m.group(1) == "list":
                cur.setdefault(m.group(2), []).append(m.group(3))
            else:
                cur[m.group(2)] = m.group(3)
    return [(n, d) for n, d in out if d["_type"] == "login"]


def openssl_crypt(token, setting):
    """an independent SHA-512 crypt (OpenSSL's) of the token with the stored hash's salt — what rpcd's crypt() compares"""
    salt = setting.split("$")[2]
    r = subprocess.run(["openssl", "passwd", "-6", "-salt", salt, token], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def g_keystry(a, C):
    """W1116 (TASKS #702 item 10, Laz's agent on r674): the keys topic lists each option AS try TAKES IT — every target the topic
    names (read from the running applet's own `help keys`, never from gpon_keys.h) is accepted VERBATIM by `try --dry-run` with a
    value of its own form; the O rows (the agent's own settings) are the ones try refuses, with the owner's sentence. The sandbox
    gets every section the topic names (an empty one), so a refusal can only be the target's or the value's"""
    s = Sbx(a, enabled=True)
    try:
        rc, text, err, _ = s.ag("help", "keys,keys.meaning")
        T = ref_parse(text)
        rows = [l.split() for l in T.get("keys", [])]
        defs = {}
        for l in T.get("keys.meaning", []):
            m = re.search(r" default=(\S+)$", l)
            if m:
                defs[l.split()[0]] = m.group(1)
        C(rc == 0 and len(rows) >= 50 and all(len(p) >= 5 for p in rows), "keys: the topic read from the applet (%d rows)" % len(rows),
          err[:200])
        # W1334 §5.6: a custom profile's options are listed under their TYPE key gpon.@profile.OPTION — the row of every section
        # u_NAME, no section itself: try takes them as gpon.u_NAME.OPTION, so here as the profile section u_keystry
        for p in rows:
            p[0] = p[0].replace("uci:gpon.@profile.", "uci:gpon.u_keystry.", 1)
        secs = {}
        for p in rows:
            t = p[0].split(":", 1)[-1].split(".")
            if len(t) == 3:
                secs.setdefault(t[0], set()).add(t[1])
        for cfg, ss in secs.items():
            old = s.get("etc/config/" + cfg) or ""
            have = set(re.findall(r"^config \S+ '([^']+)'", old, re.M))
            s.put("etc/config/" + cfg, old + "".join("\nconfig %s '%s'\n" % (x, x) for x in sorted(ss - have)))

        def value(t, form):
            if form.startswith("u:"):
                return form[2:].split("-")[0]
            if form.startswith("e:"):
                return form[2:].split("|")[0]
            return {"ipv4": "192.168.1.10", "mac": "02:00:00:00:00:01"}.get(form, defs.get(t, ""))
        bad, owner, n = [], [], 0
        for p in rows:
            t, flags, form = p[0], p[3], p[4]
            rc, out, err, j = s.ag("try", "%s=%s" % (t, value(t, form)), "--dry-run", "--json")
            if "O" in flags:
                owner.append(t)
                if not (rc == 6 and (j or {}).get("code") == "refused" and ("owner's to change" in (j or {}).get("error", "") or
                                                                           "owner's consent" in (j or {}).get("error", ""))):
                    bad.append("%s (O) rc %s %s" % (t, rc, ((j or {}).get("error") or err)[:120]))
            elif rc == 0 and (j or {}).get("code") == "dry-run" and ((j or {}).get("changes") or [{}])[0].get("target") == t:
                n += 1
            else:
                bad.append("%s rc %s %s" % (t, rc, ((j or {}).get("error") or err)[:120]))
        C(not bad and n + len(owner) == len(rows) and n >= 50, "keys: every target the topic lists is accepted by try --dry-run "
          "verbatim (%d), the O rows refused as the owner's (%d)" % (n, len(owner)), "; ".join(bad[:6]))
        # (W1264: and the report's personal-data consent — W1280: the option table's GK_OWNER rows)
        C(owner and all(t.startswith("uci:omci_agent.") or t == "uci:pon_watch.main.collect_personal" for t in owner) and
          "uci:pon_watch.main.collect_personal" in owner, "keys: flag O = the agent's own settings and the report's consent only",
          str(owner))
        # the reader's mistake the topic used to invite (Laz's agent): the bare name is not a target
        bare = next((p[0][4:] for p in rows if p[0].startswith("uci:gpon.onu.uvlan")), "gpon.onu.uvlan")
        rc, out, err, j = s.ag("try", bare + "=11", "--dry-run", "--json")
        C(rc != 0 and s.uci("gpon.onu.uvlan") == "10", "keys: a bare option name (%s) is not a target try takes" % bare,
          "rc %s %s" % (rc, out[:200]))
    finally:
        s.close()


def g_auth(a, C):
    """W1007: the HTTP door's own login follows the switch (sandbox: the rpcd config file, a fake ubus for the sessions)"""
    s = Sbx(a, enabled=False)
    try:
        s.put("etc/config/rpcd", RPCD_CONFIG)
        s.put("bin/ubus", FAKE_UBUS, 0o755)
        s.put("sessions.jsonl", sessions_line(SID_ROOT, "root") + sessions_line(SID_AGENT, "omci-agent"))
        rc, out, err, j = s.ag("auth", "--json")
        C(rc == 0 and j and j["code"] == "off" and not s.exists("etc/omci_agent.token") and
          not [n for n, d in rpcd_logins(s.get("etc/config/rpcd")) if d.get("username") == "omci-agent"],
          "auth while off: no token, no login", out[:300])
        C("ubus" not in s.calls() and j["sessions_ended"] == 0, "auth while off with nothing to remove: no ubus call (every boot)",
          s.calls()[-200:])
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n")
        # a stale login of the user with an EMPTY password (rpcd accepts any password for it) must go
        s.put("etc/config/rpcd", RPCD_CONFIG + "\nconfig login\n\toption username 'omci-agent'\n\tlist read '*'\n")
        rc, out, err, j = s.ag("auth", "--json")
        tf = s.get("etc/omci_agent.token") or ""
        tok, hsh = (tf.split("\n") + ["", ""])[:2]
        mode = os.stat(os.path.join(s.w, "etc/omci_agent.token")).st_mode & 0o777 if tf else None
        logins = rpcd_logins(s.get("etc/config/rpcd"))
        mine = [d for n, d in logins if d.get("username") == "omci-agent"]
        C(rc == 0 and j and j["code"] == "on" and j["new_token"] is True and re.fullmatch(r"[0-9a-f]{32}", tok) and mode == 0o600,
          "auth on: a 32-hex token (128 bits) in a 0600 file", "%s %r mode=%s" % (out[:200], tok, oct(mode or 0)))
        C(len(mine) == 1 and [n for n, d in logins if d is mine[0]] == ["omci_agent"] and mine[0].get("password") == hsh and
          hsh.startswith("$6$") and mine[0].get("read") == ["omci-agent-token"] and mine[0].get("write") == ["omci-agent-token"] and
          [d.get("username") for n, d in logins] == ["root", "omci-agent"],
          "auth on: ONE login of omci-agent (section omci_agent: the hash, ACL omci-agent-token), the stale empty-password one "
          "gone, root's untouched", s.get("etc/config/rpcd"))
        C(openssl_crypt(tok, hsh) == hsh and tok not in s.get("etc/config/rpcd"),
          "auth on: the stored password is SHA-512 crypt of the token (OpenSSL agrees: rpcd's crypt() accepts it); no clear token "
          "in /etc/config/rpcd")
        C("session destroy" in s.calls() and SID_AGENT in s.calls() and SID_ROOT not in (s.calls().split("session destroy", 1)[1]
          if "session destroy" in s.calls() else SID_ROOT) and SID_ROOT in (s.get("sessions.jsonl") or ""),
          "auth on with a new token: the user's old sessions ended, root's kept", s.calls()[-400:])
        st0 = os.stat(os.path.join(s.w, "etc/config/rpcd"))
        rc, out, err, j = s.ag("auth", "--json")
        st1 = os.stat(os.path.join(s.w, "etc/config/rpcd"))
        C(rc == 0 and j["new_token"] is False and j["changed"] is False and (s.get("etc/omci_agent.token") or "").startswith(tok)
          and st0.st_ino == st1.st_ino and st0.st_mtime_ns == st1.st_mtime_ns,
          "auth on again: nothing changes (same token, rpcd config not rewritten)", out[:200])
        rc, out, err, j = s.ag("status", "--json")
        C(rc == 0 and j["login"] == {"user": "omci-agent", "ready": True, "idle_off_s": 86400, "off_in_s": None} and tok not in out,
          "status: login ready, idle_off 86400 (the default), no token in it", out[:400])
        # a sysupgrade / restored backup brings the rpcd config but not the token file: a new token, the old hash replaced
        os.unlink(os.path.join(s.w, "etc/omci_agent.token"))
        rc, out, err, j = s.ag("status", "--json")
        C(j["login"]["ready"] is False, "status: login not ready once the token file is gone")
        rc, out, err, j = s.ag("auth", "--json")
        tok2 = (s.get("etc/omci_agent.token") or "").split("\n")[0]
        C(rc == 0 and j["new_token"] and tok2 and tok2 != tok and hsh not in s.get("etc/config/rpcd"),
          "auth: a missing token file = a new token, the old hash replaced")
        s.put("sessions.jsonl", sessions_line(SID_ROOT, "root") + sessions_line(SID_AGENT, "omci-agent"))
        s.put("calls.log", "")
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        rc, out, err, j = s.ag("auth", "--json")
        logins = rpcd_logins(s.get("etc/config/rpcd"))
        C(rc == 0 and j["code"] == "off" and j["sessions_ended"] == 1 and not s.exists("etc/omci_agent.token") and
          [d.get("username") for n, d in logins] == ["root"] and SID_AGENT not in (s.get("sessions.jsonl") or "") and
          SID_ROOT in (s.get("sessions.jsonl") or ""), "auth off: the login and the token removed, its session ended, root's kept",
          out[:300] + s.calls()[-300:])
    finally:
        s.close()


def g_login(a, C):
    """W1007: the login against the IMAGE's real rpcd + ubusd (this tree's ACL + plugin bound over the image's): the token logs in,
    the session reaches omci.agent only, a wrong / empty password is refused; off = the session destroyed and the login refused"""
    acl = getattr(a, "acl", None) or os.path.join(AGENT, "rpcd/omci-agent.json")
    box = ImageBox(a.rootfs, extra_binds=[(a.omng, "/usr/sbin/omng"), (acl, "/usr/share/rpcd/acl.d/omci-agent.json"),
                                          (os.path.join(AGENT, "rpcd/omci.agent"), "/usr/share/rpcd/ucode/omci.agent")],
                   work=a.work)
    try:
        for rel, text in (("etc/config/rpcd", RPCD_CONFIG), ("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n")):
            p = box.p(rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w").write(text)
        start_ubusd(box)
        acc = ("ubus call session access \"{\\\"ubus_rpc_session\\\":\\\"$SID\\\",\\\"scope\\\":\\\"%s\\\",\\\"object\\\":"
               "\\\"%s\\\",\\\"function\\\":\\\"%s\\\"}\" | jsonfilter -e @.access; ")
        script = (
            "/sbin/rpcd -s /var/run/ubus/ubus.sock -t 30 & i=0; while ! ubus -t 1 list session >/dev/null 2>&1 "
            "&& [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done; "
            "/usr/sbin/omng agent auth --json; echo \"AUTH1=$?\"; T=$(head -n1 /etc/omci_agent.token); "
            "ubus call session login \"{\\\"username\\\":\\\"omci-agent\\\",\\\"password\\\":\\\"$T\\\"}\" > /tmp/l1; "
            "echo \"LOGIN1=$?\"; SID=$(jsonfilter -i /tmp/l1 -e @.ubus_rpc_session); echo \"SID=$SID\"; "
            "echo \"A_STATE=$(" + (acc % ("ubus", "omci.agent", "state")).rstrip("; ") + ")\"; "
            "echo \"A_TRY=$(" + (acc % ("ubus", "omci.agent", "try")).rstrip("; ") + ")\"; "
            "echo \"A_ISSUE=$(" + (acc % ("ubus", "omci.agent", "issue")).rstrip("; ") + ")\"; "
            "echo \"A_PAGE=$(" + (acc % ("ubus", "omci.agent", "page")).rstrip("; ") + ")\"; "
            "echo \"A_LUCI=$(" + (acc % ("ubus", "luci.gpon", "status")).rstrip("; ") + ")\"; "
            "echo \"A_FILE=$(" + (acc % ("ubus", "file", "exec")).rstrip("; ") + ")\"; "
            "echo \"A_UCI=$(" + (acc % ("uci", "gpon", "write")).rstrip("; ") + ")\"; "
            "ubus call session login '{\"username\":\"omci-agent\",\"password\":\"0123456789abcdef0123456789abcdef\"}' >/dev/null 2>&1; "
            "echo \"BAD=$?\"; ubus call session login '{\"username\":\"omci-agent\",\"password\":\"\"}' >/dev/null 2>&1; "
            "echo \"EMPTY=$?\"; uci set omci_agent.main.enabled=0; uci commit omci_agent; "
            "/usr/sbin/omng agent auth --json; echo \"AUTH2=$?\"; "
            "echo \"LEFT=$(ubus call session list | grep -c omci-agent)\"; "
            "ubus call session login \"{\\\"username\\\":\\\"omci-agent\\\",\\\"password\\\":\\\"$T\\\"}\" >/dev/null 2>&1; "
            "echo \"LOGIN2=$?\"; [ -e /etc/omci_agent.token ] && echo TOKEN_LEFT || echo TOKEN_GONE")
        r = box.run(script, timeout=300)
        o = r.stdout
        kv = dict(l.split("=", 1) for l in o.splitlines() if re.match(r"^[A-Z_0-9]+=", l))
        C(kv.get("AUTH1") == "0" and kv.get("LOGIN1") == "0" and re.fullmatch(r"[0-9a-f]{32}", kv.get("SID", "")),
          "real rpcd: the token logs in as omci-agent", o[-1500:] + r.stderr[-600:])
        C(kv.get("A_STATE") == "true" and kv.get("A_TRY") == "true" and kv.get("A_ISSUE") == "true",
          "real rpcd: the session may call omci.agent's read and write methods", o[-800:])
        C(kv.get("A_PAGE") == "false" and kv.get("A_LUCI") == "false" and kv.get("A_FILE") == "false" and kv.get("A_UCI") == "false",
          "real rpcd: and nothing else (not page, not luci.gpon, not file exec, no uci write)", o[-800:])
        C(kv.get("BAD") not in (None, "0") and kv.get("EMPTY") not in (None, "0"), "real rpcd: a wrong or an empty password refused")
        C(kv.get("AUTH2") == "0" and kv.get("LEFT") == "0" and kv.get("LOGIN2") not in (None, "0") and "TOKEN_GONE" in o,
          "real rpcd: switched off -> the session destroyed, the token refused, the token file gone", o[-800:])
    finally:
        box.close()


# a box's boot loader settings for g_rpcdlive (no mtd1 there): the whole env, `-n NAME` and `NAME…` as uboot-tools answer them
RPCDLIVE_FW_PRINTENV = """#!/bin/sh
E='bootdelay=3
committed_image=0
image0_is_valid=1'
if [ $# -eq 0 ]; then printf '%s\\n' "$E"; exit 0; fi
if [ "$1" = -n ]; then v=$(printf '%s\\n' "$E" | sed -n "s/^$2=//p"); [ -n "$v" ] && { echo "$v"; exit 0; }
    echo "## Error: \\"$2\\" not defined" >&2; exit 1; fi
for k; do printf '%s\\n' "$E" | grep "^$k=" || { echo "## Error: \\"$k\\" not defined" >&2; exit 1; }; done
"""


def g_rpcdlive(a, C):
    """W1042 F3: RPCD IS NEVER BLOCKED — the image's real ubusd + rpcd with this tree's plugin, ACL, agent.uc and omng: while
    `omci.agent run -- sleep 8` runs (a deferred request), rpcd's own `uci configs` and a second omci.agent call answer at once;
    the run's own answer still comes when it ends (exit 0, not stopped)"""
    acl = getattr(a, "acl", None) or os.path.join(AGENT, "rpcd/omci-agent.json")
    plugin = getattr(a, "rpcd", None) or os.path.join(AGENT, "rpcd/omci.agent")
    binds = [(a.omng, "/usr/sbin/omng"), (acl, "/usr/share/rpcd/acl.d/omci-agent.json"), (plugin, "/usr/share/rpcd/ucode/omci.agent"),
             (a.agent_uc, "/usr/share/omci-ng/agent/agent.uc")]
    for f in a.assist_files:
        if os.path.exists(os.path.join(a.rootfs, "usr/share/omci-ng/assist", os.path.basename(f))):
            binds.append((f, "/usr/share/omci-ng/assist/" + os.path.basename(f)))
    fpe = tempfile.NamedTemporaryFile("w", prefix="rpcdlive_fw_printenv.", delete=False)
    fpe.write(RPCDLIVE_FW_PRINTENV)
    fpe.close()
    os.chmod(fpe.name, 0o755)
    binds.append((fpe.name, "/usr/sbin/fw_printenv"))
    box = ImageBox(a.rootfs, extra_binds=binds, work=a.work)
    try:
        for rel, text in (("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n"),):
            p = box.p(rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w").write(text)
        start_ubusd(box)
        up = "cut -d' ' -f1 /proc/uptime"
        script = (
            "/sbin/rpcd -s /var/run/ubus/ubus.sock -t 30 & i=0; while ! ubus -t 1 list omci.agent >/dev/null 2>&1 "
            "&& [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done; "
            "t0=$(%s); ubus -t 60 call omci.agent run '{\"args\":[\"--\",\"sleep\",\"8\"]}' > /tmp/run.out 2>&1 & rp=$!; sleep 2; "
            "t1=$(%s); ubus -t 30 call uci configs > /tmp/uci.out 2>&1; echo \"UCI_RC=$?\"; t2=$(%s); "
            "ubus -t 30 call omci.agent help '{\"args\":[\"exit\"]}' > /tmp/help.out 2>&1; echo \"HELP_RC=$?\"; t3=$(%s); "
            "wait $rp; echo \"RUN_RC=$?\"; t4=$(%s); "
            "echo \"UCI_S=$(awk -v a=$t1 -v b=$t2 'BEGIN{print b-a}')\"; echo \"HELP_S=$(awk -v a=$t2 -v b=$t3 'BEGIN{print b-a}')\"; "
            "echo \"RUN_S=$(awk -v a=$t0 -v b=$t4 'BEGIN{print b-a}')\"; echo RUN_OUT; cat /tmp/run.out"
            % (up, up, up, up, up))
        r = box.run(script, timeout=300)
        o = r.stdout
        kv = dict(l.split("=", 1) for l in o.splitlines() if re.match(r"^[A-Z_]+=", l))
        run_out = o.split("RUN_OUT", 1)[-1]
        try:
            ro = json.loads(run_out)
        except ValueError:
            ro = {}
        C(kv.get("UCI_RC") == "0" and float(kv.get("UCI_S", "99")) < 2.0, "F3 rpcd's own call answers at once while an agent "
          "write runs (it waited up to 25 s)", o[-900:] + r.stderr[-400:])
        C(kv.get("HELP_RC") == "0" and float(kv.get("HELP_S", "99")) < 3.0, "F3 a second omci.agent call answers too (the plugin "
          "defers, it does not wait)", o[-600:])
        C(kv.get("RUN_RC") == "0" and ro.get("code") == "done" and ro.get("exit") == 0 and 7.0 <= float(kv.get("RUN_S", "0")) < 20.0,
          "F3 the run's own answer arrives when it ends (deferred reply: exit 0, about 8 s)", o[-900:])
    finally:
        box.close()
        os.unlink(fpe.name)


def g_idle(a, C):
    """W1007: idle_off seconds with no agent call switch the API off (the uptime clock; an agent call restarts the count)"""
    s = Sbx(a)
    try:
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n\toption idle_off '60'\n")
        s.put("etc/config/rpcd", RPCD_CONFIG)
        s.ag("auth")
        C(s.exists("etc/omci_agent.token"), "idle: the login is set up first")
        tp = s.box.spawn("/usr/sbin/omng agent idle", env=s.env(), log=os.path.join(s.w, "idle.log"))
        C(s.box.wait_for("w/var/run/omci-ng/agent.idle", timeout=30), "idle: counting (its deadline file)")
        rc, out, err, j = s.ag("status", "--json")
        C(j and j["login"]["off_in_s"] is not None and 0 < j["login"]["off_in_s"] <= 60, "status: login.off_in_s counts down",
          out[:300])
        s.uptime(3040)
        time.sleep(3)
        s.ag("state")                       # an agent call at 3040: the count starts again
        time.sleep(3)
        s.uptime(3080)
        time.sleep(3)
        C(s.uci("omci_agent.main.enabled") == "1" and tp.poll() is None, "idle: an agent call 40 s in restarts the count (still on "
          "at 80 s)")
        s.uptime(3105)
        ok = timer_until(s, lambda: s.uci("omci_agent.main.enabled") == "0" and tp.poll() is not None, 30)
        C(ok and not s.exists("etc/omci_agent.token") and "omci-agent" not in (s.get("etc/config/rpcd") or "") and
          "init reload" in s.calls(), "idle: 60 s without a call -> switched off, the login removed, the service reloaded",
          (s.get("idle.log") or "") + s.calls()[-300:])
    finally:
        s.close()


ASSIST_FAKE = {"version": 1, "stages": [{"id": "light", "state": "ok", "code": "light.ok", "text": "ok"},
                                        {"id": "registration", "state": "ok", "code": "reg.o5", "text": "ok"},
                                        {"id": "services", "state": "warn", "code": "svc.not_delivered", "text": "HWTC12345678"}],
               "findings": [{"id": "F1", "code": "svc.not_delivered", "severity": "warn", "stage": "services",
                             "text": "the serial HWTC12345678", "detail": "CANPW12345", "applied": False}]}


# TASKS #777 R2 (W1281): gh_issue composes and posts; `omng agent issue` hands it the owner's words, the details and the agent's
# section. The fake records its argv and input and answers per verb (consent: GH_CONSENT; submit: gh_answer with exit gh_rc)
GH_FAKE = """#!/bin/sh
W="$OMNG_GH_ROOT"
echo "$@" >> "$W/gh_argv"
if [ "$1" = consent ]; then echo '{"ok":true,"code":"consent","text":"%s"}'; exit 0; fi
prev=""
for x in "$@"; do [ "$prev" = "--input" ] && cp "$x" "$W/gh_input.json"; prev="$x"; done
cat "$W/gh_answer"
exit $(cat "$W/gh_rc")
""" % GH_CONSENT

GH_DRY = {"ok": True, "code": "dry-run", "repo": "metal-stress/peter-pon-openwrt-falcon", "title": "[Bug] No IPTV since r699 (r700)",
          "body": "**Kind:** bug report\n**Firmware:** Peter-Pon r700\n", "labels": ["bug"],
          "gist": {"public": False, "bytes": 2000, "files": ["README.md", "details.json", "agent_draft.md", "pon_report.tgz.b64"]},
          "report": {"bytes": 1234, "sha256": "ab" * 32, "fresh": False, "parts": 1, "path": "/tmp/pon_report.tgz", "personal": False},
          "report_note": None,
          "fallback": {"new_issue_url": "https://github.com/metal-stress/peter-pon-openwrt-falcon/issues/new?title=x&body=y",
                       "url_bytes": 80, "body_cut": False, "how": "Open the link in a browser signed in to GitHub."}}


def g_issue(a, C):
    """W1007 + TASKS #777 R2: `omng agent issue` — the agent's section (no identity / credential / token in it) handed to gh_issue
    with the owner's words and the details; the draft = gh_issue's dry run + the section; --submit = gh_issue's post, a one-way
    door asked with gh_issue's own sentence"""
    s = Sbx(a)
    try:
        s.put("etc/config/rpcd", RPCD_CONFIG)
        s.ag("auth")
        tok = (s.get("etc/omci_agent.token") or "").split("\n")[0]
        s.put("etc/peterpon_release", 'PETERPON_NAME="Peter-Pon"\nPETERPON_REVISION="r700"\nPETERPON_BUILD_DATE="2026-10-30T10:00Z"\n')
        s.put("tmp/sysinfo/model", "Huawei MA5671A\n")
        s.put("tmp/sysinfo/board_name", "huawei,ma5671a\n")
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))
        s.put("var/run/omci-ng/omcid.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "omcid": {
            "olt": {"known": True, "vendor_id": "HWTC", "equipment_id": "MA5800-X7", "version": "V100R021"},
            "mib_state": {"resets": {"olt": 4}}, "reregistrations": {"count": 1},
            "identity": {"presented": {"serial": CANARY["serial"]}}}, "uptime_s": 1, "updated_s": 1}))
        s.put("var/run/omci-ng/service_map.json", json.dumps({"tool": "service_map", "v": 1, "services": [
            {"id": "bp:0x1103", "role": "unicast", "delivered": "yes", "why": "ok"},
            {"id": "bp:0x1104", "role": "multicast", "delivered": "no", "why": "the OLT set up no multicast subscriber"},
            {"id": "bp:0x1105", "role": "unicast", "delivered": "no", "why": "other UNI", "absent_uni": True}],
            "conflicts": [{"rule": "R4", "text": "uvlan 10 conflicts with the OLT's rule"}]}))
        s.put("usr/bin/omci_assist", "#!/bin/sh\ncat <<'EOF'\n%s\nEOF\n" % json.dumps(ASSIST_FAKE), 0o755)
        # W1135 (TASKS #726 C): the module line is `omng stick_id`'s board (sudo's G-010S-P: the DT model says MA5671A on every
        # unit); its user_set codes (a serial's vendor) never reach the section
        s.put("usr/sbin/omng", "#!/bin/sh\n[ \"$1 $2\" = 'stick_id --json' ] || exit 2\ncat <<'EOF'\n%s\nEOF\n" % json.dumps(
            {"schema": "omci-ng/1", "tool": "stick_id", "stick_id": {"version": 1, "board": {
                "verdict": "certain", "id": "sps", "name": "Source Photonics SPS-34-24T-HP-TDFO",
                "models": ["Huawei MA5671A", "Nokia G-010S-P", "FS GPON-ONU-34-20BI"], "fits": ["Nokia G-010S-P"],
                "model": "Nokia G-010S-P", "model_basis": "eeprom"},
                "eeprom": {"verdict": "chip"},
                "maker": {"verdict": "probably", "vendor": "ALCL", "name": "Nokia", "aka": None},
                "user_set": {"nserial_vendor": "ZQXV"}}}), 0o755)
        # experiments: a credential change (hidden), an identity option, a plain one, a run with a secret in its words, a note
        s.ag("try", "uci:gpon.onu.ploam_password=%s" % CANARY["ploam"], "--i-understand", "--note", "pw %s" % CANARY["lpwd"])
        s.ag("revert", "--i-understand")
        s.ag("try", "uci:gpon.onu.vendor_id=ZZVN", "uci:gpon.onu.omcc_version=128", "--i-understand")
        s.ag("revert", "--i-understand")
        s.ag("run", "--why", "check", "--", "echo", CANARY["loid"])
        s.put("usr/libexec/omci-ng/gh_issue", GH_FAKE, 0o755)
        s.put("gh_answer", json.dumps(GH_DRY) + "\n")
        s.put("gh_rc", "0\n")

        def gh_in():
            return json.loads(s.get("gh_input.json") or "{}")

        def gh_argv():
            return (s.get("gh_argv") or "").splitlines()

        rc, out, err, j = s.ag("issue", "--symptom", "No IPTV since r699\nit worked before", "--wait", "0", "--json")
        sec = (j or {}).get("section", "")
        gi = gh_in()
        C(rc == 0 and j and j["code"] == "issue" and j["kind"] == "bug" and j["title"] == GH_DRY["title"] and
          j["labels"] == ["bug"] and j["body"] == GH_DRY["body"] and j["gist"] == GH_DRY["gist"] and
          j["report"] == GH_DRY["report"] and j["fallback"] == GH_DRY["fallback"] and j["repo"] == GH_DRY["repo"],
          "issue --json: gh_issue's dry run passed on (title, labels, body, gist, report, the by-hand route)", out[:600])
        C(gh_argv()[-1:] and gh_argv()[-1].startswith("submit --dry-run --input ") and gi.get("kind") == "bug" and
          gi.get("comment") == "No IPTV since r699\nit worked before" and gi.get("consent") is False and gi.get("report") is True and
          gi.get("wait_s") == 0 and "no_pack" not in gi and gi.get("extra", {}).get("name") == "agent_draft.md" and
          gi.get("extra", {}).get("text") == sec and gi.get("details") == {"country": None, "isp": None, "ont": None, "olt_maker": None},
          "issue: the draft is gh_issue submit --dry-run with the words, no consent, the report, the section as agent_draft.md",
          "%r %s" % (gh_argv()[-1:], json.dumps(gi)[:500]))
        for part, why in (("- module: Nokia G-010S-P (the only model its EEPROM fits; board Source Photonics SPS-34-24T-HP-TDFO, "
                           "certain); EEPROM chip; maker probably Nokia\n",
                           "module: stick_id's model (W1169) and why, the board, EEPROM, maker (W1135)"),
                          ("- firmware built for: Huawei MA5671A (board huawei,ma5671a)\n", "what the firmware was built for"),
                          ("PLOAM state O5", "line"),
                          ("OLT MIB resets since omcid started: 4", "MIB resets"),
                          ("vendor HWTC, equipment MA5800-X7, version V100R021", "the OLT as omcid read it"),
                          ("services warn (svc.not_delivered)", "assistant stages"), ("svc.not_delivered (warn, services)", "findings"),
                          ("bp:0x1104 multicast: delivered no — the OLT set up no multicast subscriber", "a service not delivered"),
                          ("2 service(s): 1 delivered, 1 not delivered, 0 unknown (+1 for a UNI", "service counts"),
                          ("a local setting not placed: uvlan 10", "conflicts"),
                          ("uci:gpon.onu.ploam_password: (values left out)", "a credential's values left out"),
                          ("uci:gpon.onu.vendor_id: (values left out)", "an identity option's values left out"),
                          ("uci:gpon.onu.omcc_version: 160 -> 128", "a plain option old -> new"),
                          ("a command (its words are left out)", "a run's words left out"),
                          ("### Still wrong", "still wrong"), ("the OLT reset the MIB 4 times", "still wrong: resets")):
            C(part in sec, "issue section: %s" % why, part + " | " + sec[:1500])
        C("What goes wrong" not in sec and "Peter-Pon r700" not in sec and "Attachment" not in sec,
          "issue section: the owner's words, the firmware and the report are gh_issue's (not in the section)", sec[:600])
        leaks = [k for k, v in CANARY.items() if v in out + (s.get("gh_input.json") or "")] + \
            (["token"] if tok and tok in out + (s.get("gh_input.json") or "") else []) + \
            [x for x in ("ZZVN", "ZQXV") if x in out + (s.get("gh_input.json") or "")]
        C(not leaks, "issue: no credential, identity value, note, run word or token in the draft or gh_issue's input", "%s" % leaks)
        rc_t, out_t, _, _ = s.ag("issue", "--symptom", "No IPTV", "--wait", "0")
        C(rc_t == 0 and out_t.startswith("Title: %s\nLabels: bug\n\n%s" % (GH_DRY["title"], GH_DRY["body"])) and
          ("Report: /tmp/pon_report.tgz (no personal data; SHA-256 %s)" % ("ab" * 32)) in out_t and
          ("By hand (no internet): open %s" % GH_DRY["fallback"]["new_issue_url"]) in out_t and "- module: Nokia" in out_t and
          "--submit --accept-one-way=github" in out_t,
          "issue (text): title, labels, body, the section, the report's SHA-256, how to post, the by-hand link", out_t[-700:])
        # r684 part RV1b: gh_issue left the report out (its own bytes did not say masked): the text says so and the by-hand route
        # does not invite attaching one
        left = dict(GH_DRY, report=None, report_note="the report includes personal data (it was made with the logger's "
                    "\"Include personal data\" on), so it was left out: send again in a minute")
        s.put("gh_answer", json.dumps(left) + "\n")
        rc_l, out_l, _, _ = s.ag("issue", "--symptom", "No IPTV", "--wait", "0")
        C(rc_l == 0 and "Report: none (the report includes personal data" in out_l and
          ("By hand (no internet): open %s.\n" % GH_DRY["fallback"]["new_issue_url"]) in out_l and "attach the report" not in out_l,
          "issue (text), report left out: the reason, and the by-hand route without 'attach the report'", out_l[-600:])
        s.put("gh_answer", json.dumps(GH_DRY) + "\n")
        # W1135 + W1169: stick_id names no ONE model (board.model empty) -> the module line lists the models the EEPROM verdict
        # fits; with no fits, every model of the board
        for fits, want in ((["Nokia G-010S-P"], "Nokia G-010S-P"),
                           ([], "Huawei MA5671A / Nokia G-010S-P / FS GPON-ONU-34-20BI")):
            s.put("usr/sbin/omng", "#!/bin/sh\n[ \"$1 $2\" = 'stick_id --json' ] || exit 2\ncat <<'EOF'\n%s\nEOF\n" % json.dumps(
                {"schema": "omci-ng/1", "tool": "stick_id", "stick_id": {"version": 1, "board": {
                    "verdict": "certain", "id": "sps", "name": "Source Photonics SPS-34-24T-HP-TDFO",
                    "models": ["Huawei MA5671A", "Nokia G-010S-P", "FS GPON-ONU-34-20BI"], "fits": fits,
                    "model": "", "model_basis": None},
                    "eeprom": {"verdict": "chip"},
                    "maker": {"verdict": "probably", "vendor": "ALCL", "name": "Nokia", "aka": None}}}), 0o755)
            rc, out, err, j = s.ag("issue", "--symptom", "x", "--wait", "0", "--json")
            bf = (j or {}).get("section", "")
            line = "- module: %s (board Source Photonics SPS-34-24T-HP-TDFO, certain); EEPROM chip; maker probably Nokia\n" % want
            C(rc == 0 and line in bf, "issue (W1135/W1169): no single model -> %s" %
              ("the models the EEPROM fits" if fits else "every model of the board"), line + " | " + bf[:700])
        # W1135: stick_id gives no answer -> said so, never the device tree's model as the module
        s.put("usr/sbin/omng", "#!/bin/sh\nexit 1\n", 0o755)
        rc, out, err, j = s.ag("issue", "--symptom", "x", "--wait", "0", "--json")
        b2 = (j or {}).get("section", "")
        C(rc == 0 and "- module: not identified (omng stick_id gave no answer)\n" in b2 and
          "- firmware built for: Huawei MA5671A (board huawei,ma5671a)\n" in b2 and "- module: Huawei" not in b2,
          "issue (W1135): no stick_id answer -> the module is not identified; the DT model only as what it was built for", b2[:600])
        # a feature: gh_issue's suggestion, no report, no assistant / services in the section
        rc, out, err, j = s.ag("issue", "--symptom", "Add IPv6 & more", "--kind", "feature", "--wait", "0", "--json")
        gi = gh_in()
        C(rc == 0 and j["kind"] == "feature" and gi.get("kind") == "suggestion" and gi.get("report") is False and
          "### Connection assistant" not in j["section"] and "### Still wrong" not in j["section"],
          "issue --kind feature: a suggestion to gh_issue, no report asked, no assistant part", json.dumps(gi)[:400])
        # gh_issue's refusal of the draft passed on
        s.put("gh_answer", json.dumps({"ok": False, "code": "not-configured", "error": "this firmware was built without a GitHub "
                                       "client ID or repository"}) + "\n")
        s.put("gh_rc", "6\n")
        rc, out, err, j = s.ag("issue", "--symptom", "x", "--wait", "0", "--json")
        C(rc == 6 and j and j["code"] == "not-configured" and "client ID" in (j.get("error") or ""),
          "issue: gh_issue's refusal of the draft passed on, rc 6", out[:300])
        # --submit is a ONE-WAY DOOR — refused without --accept-one-way=github, with gh_issue's own sentence; nothing posted
        s.put("gh_answer", json.dumps({"ok": True, "code": "posted", "issue": {"url": "https://github.com/o/r/issues/7", "number": 7},
                                       "gist": {"url": "https://gist.github.com/u/abc", "public": False}, "report": None}) + "\n")
        s.put("gh_rc", "0\n")
        s.put("gh_argv", "")
        rc, out, err, j = s.ag("issue", "--symptom", "No IPTV", "--wait", "0", "--submit", "--json")
        e = (j or {}).get("error") or ""
        C(rc == 3 and j and j["code"] == "needs-ack" and 0 <= e.find("Ask the owner first") < e.find(GH_CONSENT) <
          e.find("--accept-one-way=github") and gh_argv() == ["consent"],
          "issue --submit without --accept-one-way=github: rc 3 needs-ack, gh_issue's sentence, only `consent` asked", out[:400])
        rc, out, err, j = s.ag("issue", "--symptom", "No IPTV", "--wait", "5", "--submit", "--accept-one-way=github",
                               "--country", "PT", "--olt-maker", "Huawei", "--json")
        gi = gh_in()
        C(rc == 0 and j and j["code"] == "posted" and j["issue"]["number"] == 7 and j["gist"]["public"] is False and
          gh_argv()[-1].startswith("submit --input ") and gi.get("consent") is True and gi.get("kind") == "bug" and
          gi.get("comment") == "No IPTV" and gi.get("details", {}).get("country") == "PT" and
          gi.get("details", {}).get("olt_maker") == "Huawei" and gi.get("details", {}).get("isp") is None and
          gi.get("wait_s") == 5 and gi.get("report") is True and gi.get("extra", {}).get("name") == "agent_draft.md" and
          "### Module" in gi.get("extra", {}).get("text", ""),
          "issue --submit --accept-one-way=github: gh_issue submit gets words, details, consent, the section; its answer passed on",
          out[:400] + " | " + json.dumps(gi)[:400])
        C(not [f for f in os.listdir(os.path.join(s.w, "tmp")) if f.startswith("omng_issue.")],
          "issue: gh_issue's input temp file is removed", str(os.listdir(os.path.join(s.w, "tmp"))))
        for code, grc in (("not-logged-in", 4), ("busy", 6)):
            s.put("gh_answer", json.dumps({"ok": False, "code": code, "error": "refused: %s" % code}) + "\n")
            s.put("gh_rc", "%d\n" % grc)
            rc, out, err, j = s.ag("issue", "--symptom", "No IPTV", "--wait", "0", "--submit", "--accept-one-way=github", "--json")
            C(rc == 6 and j and j["code"] == code, "issue --submit: gh_issue's refusal (%s) passed on, rc 6" % code, out[:300])
        # TASKS #764: the owner's GitHub token is never returned by a read, by its own path or through a link to it
        s.put("etc/omci_github.token", "gho_SECRETtoken0123456789abcdefABCDEF01\nocto\ngist,public_repo\n")
        os.symlink("/w/etc/omci_github.token", os.path.join(s.w, "tmp", "ghlink"))
        for path in ("/etc/omci_github.token", "/tmp/ghlink"):
            rc, out, err, j = s.ag("get", "file:" + path, "--json")
            C(rc == 6 and "gho_SECRET" not in out + err and "GitHub login" in out,
              "get file:%s: the GitHub token refused (rc 6), never in the answer" % path, out[:300])
        rc, out, err, _ = s.ag("issue", "--json")
        C(rc == 2 and "--symptom" in err, "issue: --symptom required (rc 2)")
        rc, out, err, _ = s.ag("issue", "--symptom", "x", "--kind", "wish")
        C(rc == 2, "issue: --kind other than bug|feature rc 2")
    finally:
        s.close()


def g_tokenleak(a, C):
    """W1007: the token never reaches a report, a log line, a status document or a stripped archive — every file the sandbox holds
    after a session (but the token file itself) and every output searched; positive control: the page's prompt DOES carry it"""
    s = Sbx(a)
    try:
        s.put("etc/config/rpcd", RPCD_CONFIG)
        s.put("bin/ubus", FAKE_UBUS, 0o755)
        s.put("sessions.jsonl", "")
        outs = []
        for args in (("auth",), ("auth", "--json"), ("status",), ("status", "--json"), ("state", "--full", "--json"),
                     ("try", "uci:gpon.onu.uvlan=11", "--json"), ("history", "--json"), ("events", "--since", "0", "--json"),
                     ("get", "doc:agent", "--json"), ("revert",), ("issue", "--symptom", "x", "--wait", "0", "--json")):
            rc, out, err, _ = s.ag(*args)
            outs.append(out + err)
        tok = (s.get("etc/omci_agent.token") or "").split("\n")[0]
        shutil.copy(os.path.join(AGENT, "rpcd/omci.agent"), os.path.join(s.w, "omci.agent"))
        prog = ("const uloop = require('uloop'); uloop.init(); const M = loadfile('/w/omci.agent')()['omci.agent']; let out = null; "
                "const DEF = { deferred: true }; const req = { args: {}, defer: function() { return DEF; }, "
                "reply: function(d) { out = d; uloop.end(); } }; const r = M.page.call(req); "
                "if (r === DEF) uloop.run(); else out = r; print(sprintf('%J\\n', out));")
        r = s.sh("ucode -e %s" % shlex.quote(prog))
        C(re.fullmatch(r"[0-9a-f]{32}", tok) and tok in r.stdout, "token leak: positive control — the page's prompt carries it (the "
          "search can find it)", r.stdout[:300] + r.stderr[:300])
        hits = []
        for dp, dn, fn in os.walk(s.w):
            for f in fn:
                p = os.path.join(dp, f)
                if os.path.relpath(p, s.w) == "etc/omci_agent.token" or os.path.islink(p):
                    continue
                try:
                    if tok.encode() in open(p, "rb").read():
                        hits.append(os.path.relpath(p, s.w))
                except OSError:
                    pass
        hits += ["output of %d" % i for i, o in enumerate(outs) if tok in o]
        doc = os.path.join(s.w, "var/run/omci-ng/agent.json")
        for mode in ([], ["--keep-personal"]):
            r = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal"] + mode + ["--tool", "agent", doc],
                               capture_output=True, text=True)
            if tok in r.stdout:
                hits.append("stripped agent.json %s" % mode)
        C(tok and not hits, "token leak: in no file of the sandbox (status documents, journal, history, configs), no output, no "
          "stripped agent.json", "%s" % hits)
        # the logger's reach (pon_watch.c, read — never a copy): it collects /var/run/omci-ng/*.json, two named /etc/omci-ng files
        # and `uci show` of a fixed package list; the token is outside all three and rpcd / omci_agent are not in the list
        src = open(PON_WATCH_C, errors="replace").read() if os.path.exists(PON_WATCH_C) else ""
        m = re.search(r'"uci show \(([^)]*)\)', src)
        C(src and m and "rpcd" not in m.group(1).split() and "omci_agent" not in m.group(1).split() and "omci_agent.token" not in src
          and "/etc/omci_agent" not in src, "token leak: pon_watch.c's uci show list has no rpcd / omci_agent, and it names no "
          "token file", m.group(1) if m else "no uci show list found")
    finally:
        s.close()



NET_CFG = """config interface 'loopback'
	option device 'lo'
	option proto 'static'
	option ipaddr '127.0.0.1'

config interface 'lct'
	option device 'lct0'
	option proto 'static'
	option ipaddr '192.168.1.10'

config interface 'host'
	option device 'host'
	option proto 'dhcp'
"""
FW_CFG = """config defaults
	option input 'REJECT'
	option output 'ACCEPT'
	option forward 'REJECT'

config zone
	option name 'lan'
	list network 'lct'
	option input 'ACCEPT'
	option output 'ACCEPT'
	option forward 'ACCEPT'

config zone
	option name 'wan'
	list network 'host'
	option input 'REJECT'
	option output 'ACCEPT'
	option forward 'REJECT'
"""


# W1037 (W1032 F13): fw4's ruleset for FW_CFG — the shape its templates render (ruleset.uc: input with the loopback accept, the ct
# state vmap, the syn-flood jump, the zone jumps by device, handle_reject; input_<zone> -> <verdict>_from_<zone>)
FW4_RULESET = """table inet fw4 {
	chain input {
		type filter hook input priority filter; policy drop;
		iif "lo" accept comment "!fw4: Accept traffic from loopback"
		ct state vmap { established : accept, related : accept } comment "!fw4: Handle inbound flows"
		tcp flags & (fin | syn | rst | ack) == syn jump syn_flood comment "!fw4: Rate limit TCP syn packets"
		iifname "lct0" jump input_lan comment "!fw4: Handle lan IPv4/IPv6 input traffic"
		iifname "host" jump input_wan comment "!fw4: Handle wan IPv4/IPv6 input traffic"
		jump handle_reject
	}
	chain handle_reject {
		meta l4proto tcp reject with tcp reset comment "!fw4: Reject TCP traffic"
		reject comment "!fw4: Reject any other traffic"
	}
	chain syn_flood {
		limit rate 25/second burst 50 packets return comment "!fw4: Accept SYN packets below rate-limit"
		drop comment "!fw4: Drop excess packets"
	}
	chain input_lan {
		jump accept_from_lan
	}
	chain input_wan {
		meta nfproto ipv4 udp dport 68 counter accept comment "!fw4: Allow-DHCP-Renew"
		icmp type echo-request counter accept comment "!fw4: Allow-Ping"
		@WAN@
		jump reject_from_wan
	}
	chain accept_from_lan {
		iifname "lct0" counter accept comment "!fw4: accept lan IPv4/IPv6 traffic"
	}
	chain reject_from_wan {
		iifname "host" counter jump handle_reject comment "!fw4: reject wan IPv4/IPv6 traffic"
	}
}
"""
FAKE_NFT = """#!/bin/sh
[ "$*" = "-j list ruleset" ] || { echo "nft: unexpected arguments $*" >&2; exit 2; }
[ -f /w/nft.json ] || { echo "Error: cannot open netlink socket" >&2; exit 1; }
cat /w/nft.json
"""


def nft_json(script):
    """the KERNEL's own listing of a ruleset: loaded into this host's nftables in a private network namespace (unshare -rn) and
    listed by nft as JSON — what the module's `nft -j list ruleset` prints (libnftables' JSON). BoxBroken when the host cannot"""
    fd, path = tempfile.mkstemp(suffix=".nft")
    with os.fdopen(fd, "w") as f:
        f.write(script)
    try:
        r = subprocess.run(["unshare", "-rn", "sh", "-c", 'nft -f "$1" && nft -j list ruleset', "sh", path], capture_output=True,
                           text=True, timeout=60)
    except (OSError, subprocess.SubprocessError) as e:
        raise BoxBroken("reach: this host cannot list a ruleset in a private network namespace (%s)" % e)
    finally:
        os.unlink(path)
    if r.returncode != 0 or not r.stdout.startswith('{"nftables"'):
        raise BoxBroken("reach: nft in unshare -rn failed: %s" % (r.stderr or r.stdout)[-300:])
    return r.stdout


# W1042 F4: the IMAGE's real fw4 ruleset, as gate 2ku renders it (gate_fw_zones.run_box: the image's board_detect, config_generate,
# uci-defaults and fw4 under qemu with a netifd stand-in and the image's kernel version in /proc/version — without one fw4 drops
# zone wan), for its `fresh` configuration; then the same configuration with a firewall rule committed and NOT loaded (live = the
# first ruleset)
FW4_REAL_EXTRA = r"""load fresh; fresh_state; snap agent_live
uci -q batch <<-EOC
	add firewall rule
	set firewall.@rule[-1].name='agent-test-ssh-wan'
	set firewall.@rule[-1].src='wan'
	set firewall.@rule[-1].proto='tcp'
	set firewall.@rule[-1].dest_port='22'
	set firewall.@rule[-1].target='ACCEPT'
	commit firewall
EOC
cp /etc/config/firewall $O/agent_live/firewall.committed
"""


def fw4_real(a):
    """-> the agent_live case of gate_fw_zones.run_box: {rules.nft, network, firewall, firewall.committed, ...}"""
    sys.path.insert(0, os.path.join(big(), "port_scoping/scripts"))
    import gate_fw_zones as G
    try:
        obs = G.run_box(a.rootfs, a.omng, G.OWRT, extra=FW4_REAL_EXTRA)
    except G.Broken as e:
        raise BoxBroken("reach: gate_fw_zones could not render the image's fw4 ruleset: %s" % e)
    d = obs.get("agent_live") or {}
    if d.get("fw4.rc", "1").strip() != "0" or "jump input_wan" not in d.get("rules.nft", ""):
        raise BoxBroken("reach: the image's fw4 rendered no zone wan: %s" % d.get("fw4.err", "")[-300:])
    return d


def g_reach(a, C):
    """W1007 item 4 + W1037 (W1032 F13): `omng agent status` says where the API is reachable from — off the LIVE firewall (the
    kernel's ruleset, nft -j list ruleset: the user's decision), on the configuration model's interfaces; the configuration
    model only when the live ruleset cannot be read (said so); a configuration that differs from the live ruleset is said"""
    s = Sbx(a)
    try:
        rc, out, err, j = s.ag("status", "--json")
        rc2, txt, _, _ = s.ag("status")
        C(rc == 0 and j and j.get("reach", "x") is None and "API reachable from: unknown (the network configuration cannot be "
          "read)" in txt, "reach: no network configuration -> null / unknown", out[:300] + txt[:300])
        s.put("etc/config/network", NET_CFG)
        s.put("etc/config/firewall", FW_CFG)
        s.put("etc/rc.d/S19firewall", "")
        # no live ruleset readable: the configuration's model, SAID to be the configuration's
        rc, out, err, j = s.ag("status", "--json")
        rc2, txt, _, _ = s.ag("status")
        r = (j or {}).get("reach") or {}
        ifs = {i["interface"]: i for i in r.get("interfaces", [])}
        C(rc == 0 and r.get("source") == "configuration" and r.get("firewall") == "on" and
          r.get("reachable_from") == "reachable from: lct (lan zone) only" and ifs.get("lct", {}).get("ssh") == "open" and
          ifs.get("host", {}).get("http") == "closed" and "\nAPI reachable from: lct (lan zone) only — from the firewall "
          "configuration: the live firewall cannot be read\n" in txt, "reach: the live firewall unreadable -> the configuration's "
          "model, said so", out[:600] + txt[:400])
        s.put("usr/sbin/nft", FAKE_NFT, 0o755)
        cases = [
            ("live", FW4_RULESET.replace("@WAN@", ""), "on", "reachable from: lct (lan zone) only",
             {"lct": ("lan", "open", "open"), "host": ("wan", "closed", "closed")}, False),
            ("not loaded (an empty ruleset)", "", "not-loaded", "reachable from: every interface (no firewall is loaded: the kernel "
             "filters no input)", {"lct": ("", "open", "open"), "host": ("", "open", "open")}, True),
            ("a change not loaded (live accepts ssh on wan)", FW4_RULESET.replace("@WAN@", "tcp dport 22 counter accept"), "on",
             None, {"lct": ("lan", "open", "open"), "host": ("wan", "open", "closed")}, True),
            ("a conditional accept", FW4_RULESET.replace("@WAN@", "ip saddr 10.0.0.0/8 tcp dport { 22, 443 } accept"), "on", None,
             {"host": ("wan", "some sources", "closed")}, True),
            ("another table's input filter (policy drop)", FW4_RULESET.replace("@WAN@", "") + "table ip filter {\n\tchain INPUT {\n"
             "\t\ttype filter hook input priority 0; policy drop;\n\t}\n}\n", "on", "reachable from: no interface (ssh and the web "
             "interface are closed on every one)", {"lct": ("", "closed", "closed")}, True),
        ]
        for name, script, fw, text, want, differs in cases:
            s.put("nft.json", nft_json(script))
            rc, out, err, j = s.ag("status", "--json")
            r = (j or {}).get("reach") or {}
            ifs = {i["interface"]: i for i in r.get("interfaces", [])}
            ok = (rc == 0 and r.get("source") == "live" and r.get("firewall") == fw and r.get("configuration_differs") is differs
                  and (text is None or r.get("reachable_from") == text))
            for ifc, (zone, ssh, http) in want.items():
                e = ifs.get(ifc, {})
                ok = ok and e.get("ssh") == ssh and e.get("http") == http and (zone == "" or e.get("zone") == zone)
            C(ok, "reach (live): %s" % name, json.dumps(r)[:700])
            if name.startswith("a change not loaded"):
                rc2, txt, _, _ = s.ag("status")
                C("the firewall configuration differs: it applies at the firewall's next reload" in txt, "reach (live, text): a "
                  "configuration that differs is said", txt[:400])
        # W1042 F4: the IMAGE's real ruleset (fw4's own rules for zone wan: MLD and ICMPv6 behind `icmpv6 type . icmpv6 code`
        # concatenations and `ip6 saddr fe80::/10` — the spare's status claimed host / host6 accepted ssh from some sources)
        real = fw4_real(a)
        s.put("etc/config/network", real["network"])
        s.put("etc/config/firewall", real["firewall"])
        s.put("nft.json", nft_json(real["rules.nft"]))
        rc, out, err, j = s.ag("status", "--json")
        r = (j or {}).get("reach") or {}
        ifs = {i["interface"]: i for i in r.get("interfaces", [])}
        C(rc == 0 and r.get("source") == "live" and r.get("firewall") == "on" and r.get("configuration_differs") is False and
          r.get("reachable_from") == "reachable from: lct (lan zone) only" and {"lct", "host", "host6"} <= set(ifs) and
          all(ifs["lct"][k] == "open" for k in ("ssh", "http", "https")) and
          all(ifs[i][k] == "closed" for i in ("host", "host6") for k in ("ssh", "http", "https")) and ifs["host"]["zone"] == "wan",
          "F4 the image's real fw4 ruleset: lct only, host / host6 closed (zone wan), the configuration agrees", json.dumps(r)[:900])
        s.put("etc/config/firewall", real["firewall.committed"])
        rc, out, err, j = s.ag("status", "--json")
        rc2, txt, _, _ = s.ag("status")
        r = (j or {}).get("reach") or {}
        ifs = {i["interface"]: i for i in r.get("interfaces", [])}
        C(rc == 0 and r.get("configuration_differs") is True and ifs.get("host", {}).get("ssh") == "closed" and
          "the firewall configuration differs" in txt, "F4 a rule committed and not loaded (ssh on wan): live closed, the "
          "configuration differs, said", json.dumps(r)[:600] + txt[:300])
        os.unlink(os.path.join(s.w, "nft.json"))
        os.unlink(os.path.join(s.w, "etc/rc.d/S19firewall"))
        rc, out, err, j = s.ag("status", "--json")
        C(rc == 0 and j["reach"]["firewall"] == "disabled" and "every interface" in j["reach"]["reachable_from"],
          "reach: the firewall service disabled (no live ruleset) -> every interface, said", out[:400])
    finally:
        s.close()


def g_closer(a, C):
    """W1024 (W1022 95-100): WHO CLOSED an experiment comes from who runs the close, never from a caller's word"""
    s = Sbx(a)
    try:
        for args in (["try", "uci:gpon.onu.uvlan=11", "--by", "timer"], ["confirm", "--by", "timer"], ["revert", "--by", "switch"],
                     ["do", "reregister", "--by", "boot"], ["run", "--by", "timer", "--", "echo", "x"]):
            rc, out, err, j = s.ag(*args, "--json")
            C(rc == 2 and j and j["code"] == "usage" and "--by" in j["error"], "%s --by: refused (no closer is a caller's word)"
              % args[0], out[:300])
        C(not s.exists("etc/omci-ng/agent/open.json") and not s.exists("etc/omci-ng/agent/history.jsonl"),
          "--by refused: nothing opened, nothing recorded")
        rc, out, err, _ = s.ag("boot")                   # this boot's step A (config_onu boot early), before any trial
        C(rc == 0, "boot: the first run in this boot", err[-300:])
        s.ag("try", "uci:gpon.onu.uvlan=11")
        for args in (["close", "revert", "switch"], ["close", "keep", "timer"]):
            rc, out, err, j = s.ag(*args, "--json")
            C(rc == 2 and journal_ok(s), "omng agent %s: no such verb (only the system executes agent.uc's close)" % " ".join(args),
              out[:300])
        rc, out, err, j = s.ag("off", "--json")
        C(rc == 6 and j["code"] == "refused" and journal_ok(s), "off while the API is on: refused, the trial still open", out[:300])
        rc, out, err, _ = s.ag("boot")
        C(rc == 7 and journal_ok(s), "boot a second time in this boot: rc 7, the open trial untouched", err[-300:])
        s.ag("revert")
        rc, out, err, j = s.ag("history", "--json")
        e = j["entries"][-1]
        C(e["by"] == "person" and e["by_close"] == "person", "history: started and closed by person", json.dumps(e)[:300])
        # the switch going off: `omng agent off` (the init's reload) closes it, and the history says the switch did
        s.ag("try", "uci:gpon.onu.uvlan=12")
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        rc, out, err, j = s.ag("off", "--json")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(rc == 0 and h[-1]["by_close"] == "switch" and s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json"),
          "off with the switch off: reverted, closed by switch", out[:300] + err[-300:])
        rc, out, err, j = s.ag("revert", "--json")
        C(rc == 5, "revert while off: rc 5 (no bypass word any more)", out[:200])
        init = open(os.path.join(AGENT, "files/omci_agent.init")).read()
        C('"$PROG" agent off' in init and "--by" not in init, "the init's reload runs `omng agent off`, no --by word")
    finally:
        s.close()


SERVICES = {"omcid.sh": {"instances": {"instance1": {"running": True, "pid": 930, "command": ["/usr/sbin/omcid", "-d"]}}},
            "gpon": {}, "omci_ngd": {"instances": {"instance1": {"running": True, "pid": 866, "command": ["/usr/sbin/omci_ngd"]}}},
            "pon_watch": {"instances": {"instance1": {"running": False, "command": ["/usr/sbin/pon_watch"]}}}}
FAKE_UBUS_SVC = r"""#!/bin/sh
echo "ubus $*" >> /w/calls.log
[ "$1" = "-t" ] && shift 2
case "$1 $2 $3" in
"call service list") cat /w/services.json; exit 0;;
esac
exit 4
"""


def g_service(a, C):
    """W1024 (W1022 21-24): service:NAME reads procd's view — a program resolves to its service, an unknown name is an error"""
    s = Sbx(a)
    try:
        s.put("bin/ubus", FAKE_UBUS_SVC, 0o755)
        s.put("services.json", json.dumps(SERVICES))
        for n in ("omcid.sh", "gpon", "omci_ngd", "pon_watch"):
            s.put("etc/init.d/" + n, "#!/bin/sh\n", 0o755)
        rc, out, err, j = s.ag("get", "service:omcid", "service:omcid.sh", "service:gpon", "service:pon_watch", "--json")
        v = {x["target"]: x for x in (j or {}).get("values", [])}
        C(rc == 0 and v["service:omcid"]["ok"] and v["service:omcid"]["value"]["service"] == "omcid.sh" and
          v["service:omcid"]["value"]["state"] == "running" and v["service:omcid"]["value"]["init_script"] is True,
          "get service:omcid: omcid.sh's procd view, running", out[:500])
        C(v["service:omcid.sh"]["value"]["state"] == "running" and v["service:gpon"]["value"]["state"] == "stopped" and
          v["service:pon_watch"]["value"]["state"] == "crash-loop or stopped", "get service: the service names, procd's states",
          json.dumps(v)[:800])
        rc, out, err, j = s.ag("get", "service:nosuchthing", "--json")
        x = (j or {}).get("values", [{}])[0]
        C(rc == 6 and x.get("ok") is False and "no service nosuchthing" in (x.get("error") or "") and "omcid.sh" in x["error"],
          "get service:nosuchthing: an error naming procd's services", out[:400])
        rc, out, err, j = s.ag("try", "service:omcid=stopped", "--dry-run", "--json")
        c0 = (j or {}).get("changes", [{}])[0]
        C(rc == 0 and c0.get("from") == "running" and c0.get("to") == "stopped", "try service:omcid --dry-run: from procd's "
          "running (the same reader)", out[:300])
        rc, out, err, j = s.ag("try", "service:nosuchthing=running", "--json")
        C(rc == 6 and j["code"] == "refused" and "no service nosuchthing" in j["error"], "try service:nosuchthing: refused",
          out[:300])
    finally:
        s.close()


# omci_ngd's `live` method for the live group: the SLOW ring in /w/live_ring.json ({seq, t[], m{}}: every sample), paged as
# ngd_live_sys.c live_doc / ngd_live.c ngd_live_window do (192 samples a page, from slow_since + 1, the newest alone for a cursor
# at or past seq - 1), each document a JSON STRING in docs[] (the FAST one first); /w/ngd.down = no such object (rc 4)
FAKE_UBUS_LIVE = r"""#!/usr/bin/ucode
import { readfile, writefile, open, access } from 'fs';
const f = open('/w/calls.log', 'a'); f.write('ubus ' + join(' ', ARGV) + '\n'); f.close();
let a = ARGV;
if (a[0] == '-t') a = slice(a, 2);
if (a[0] != 'call' || a[1] != 'omci_ngd' || a[2] != 'live' || access('/w/ngd.down')) exit(4);
const q = json(a[3] ?? '{}'), R = json(readfile('/w/live_ring.json'));
const n = length(R.t), oldest = R.seq - n + 1, since = q.slow_since ?? 0;
let first = (since >= R.seq - 1) ? R.seq : ((since + 1 < oldest) ? oldest : since + 1);
let cnt = R.seq - first + 1;
if (cnt > 192) cnt = 192;
const i0 = first - oldest, m = {};
for (let k in R.m) m[k] = slice(R.m[k], i0, i0 + cnt);
function env(tool, body) {
	const o = { schema: 'omci-ng/1', tool: tool, pid: 303 };
	o[tool] = body;
	o.uptime_s = 1;
	o.updated_s = 1;
	return sprintf('%J', o);
}
const docs = [ env('live', { seq: 9, ring: 'fast', tier: 'slow', t: [ 1000 ], m: { 'pon.state': [ 5 ] } }) ];
if (q.slow && n)
	push(docs, env('live_slow', { seq: first + cnt - 1, ring: 'slow', tier: 'slow', period_ms: 60000, t: slice(R.t, i0, i0 + cnt), m: m,
		gtc_totals: R.gtc_totals ?? null }));
printf('%J\n', { ok: true, seq: 9, pid: 303, tier: 'slow', period_ms: 60000, inv_seq: 1, slow_seq: R.seq, docs: docs, more: false,
	slow_more: first + cnt - 1 < R.seq });
"""


def live_ring(n, cols):
    """a SLOW ring of n samples (seq 1..n, one a minute), cols metrics: uni.rx_kbps = 1000 + i, the rest i % 7 (null every 50th)"""
    t = [600000 + 60000 * i for i in range(n)]
    m = {}
    for c in cols:
        m[c] = [1000 + i if c == "uni.rx_kbps" else (None if i % 50 == 49 else i % 7) for i in range(n)]
    return {"seq": n, "t": t, "m": m}


LIVE_COLS = ["uni.rx_kbps", "uni.tx_kbps", "optic.rx_nw", "pon.state", "pon.los", "alarm.any", "alarm.sets"] + \
    ["gem.%d.%s_kbps" % (g, d) for g in range(16) for d in ("rx", "tx")] + ["x%02d.y" % i for i in range(22)]


def g_live(a, C):
    """TASKS #702 item 9: `omng agent live` — omci_ngd's minute history read through its `live` method with watch false: the last
    hour by default, every sample once across pages (--since next_seq), --from-ms, --metrics, the reply below its bound, the
    reference's out line, no sampler = rc 7"""
    s = Sbx(a)
    try:
        s.put("bin/ubus", FAKE_UBUS_LIVE, 0o755)
        R = live_ring(300, LIVE_COLS[:3])
        s.put("live_ring.json", json.dumps(R))
        rc, out, err, j = s.ag("live", "--json")
        C(rc == 0 and j and j["seq"] == list(range(241, 301)) and j["t_ms"] == R["t"][240:] and j["more"] is False and
          j["next_seq"] == 300 and j["m"]["uni.rx_kbps"] == R["m"]["uni.rx_kbps"][240:] and len(j["wall"]) == 60,
          "live: the last hour by default (samples 241-300), columns oldest first, a wall time each", out[:400])
        C('"watch":false' in s.calls() and '"slow":true' in s.calls(), "live: read with watch false (never starts the 1-s sampling)",
          s.calls()[-300:])
        ck = (j or {}).get("clock") or {}
        C(ck and j["wall"] and wall_ms(ck["wall"]) - (ck["mono_ms"] - j["t_ms"][0]) == wall_ms(j["wall"][0]),
          "live: a sample's wall = the reply clock's wall - (now - its t_ms)", json.dumps([ck, j["wall"][:1]]))
        rv = ref_verb_rcs(ref_parse(open(getattr(a, "guide", None) or GUIDE).read()))
        C(set(j) - {"ok", "code", "error", "rc", "clock"} <= rv.get("live", {}).get("out", set()),
          "live: every member it replies is in the reference's out line", str(sorted(set(j) - rv.get("live", {}).get("out", set()))))
        rc, out, err, j = s.ag("live", "--since", "0", "--json")
        C(rc == 0 and j["seq"] == list(range(1, 301)) and j["m"]["optic.rx_nw"] == R["m"]["optic.rx_nw"] and j["more"] is False,
          "live --since 0: every sample of the ring once, across the method's 192-sample pages (nulls kept)", out[:300])
        rc, out, err, j = s.ag("live", "--from-ms", str(R["t"][149]), "--metrics", "uni.", "--json")
        C(rc == 0 and j["seq"][0] == 150 and j["seq"][-1] == 300 and set(j["m"]) == {"uni.rx_kbps", "uni.tx_kbps"},
          "live --from-ms T --metrics uni.: from the first sample at T, only the uni.* metrics", out[:300])
        # a ring larger than one reply: more true, next_seq continues, nothing twice or skipped; each reply below its bound
        R = live_ring(1440, LIVE_COLS)
        s.put("live_ring.json", json.dumps(R))
        got, cur, sizes = [], None, []
        for _ in range(10):
            rc, out, err, j = s.ag("live", "--since", str(cur if cur is not None else 0), "--json")
            if rc != 0 or not j:
                break
            sizes.append(len(out))
            got += j["seq"]
            cur = j["next_seq"]
            if not j["more"]:
                break
        C(len(sizes) >= 2 and got == list(range(1, 1441)) and max(sizes) < 400 * 1024,
          "live: 24 h of %d metrics pages below 400 KB (more + next_seq), every sample once" % len(LIVE_COLS),
          "sizes %s, %d samples" % (sizes, len(got)))
        rc, out, err, _ = s.ag("live", "--last", "2", "--metrics", "uni.rx_kbps")
        C(rc == 0 and out.startswith("# seq t_ms wall uni.rx_kbps\n1439 ") and "\n1440 " in out and " 2439\n" in out,
          "live (text): a header of the metrics, one line per sample", out[:300])
        rc1, _, e1, _ = s.ag("live", "--since", "3", "--last", "4")
        rc2, _, e2, _ = s.ag("live", "--from-ms", "soon")
        C(rc1 == 2 and rc2 == 2, "live: two starts rc 2; --from-ms not a number rc 2", e1 + e2)
        s.put("ngd.down", "")
        rc, out, err, j = s.ag("live", "--json")
        C(rc == 7 and j and j["code"] == "no-sampler" and "omci_ngd" in j["error"], "live: no omci_ngd -> rc 7 no-sampler", out[:300])
    finally:
        s.close()


# W1195: omcid's stand-in for the names the option validator (config_onu key_check) reads: `--library-names` (d DEVICE lines,
# W1189 §1.8; W1372: a family is no owner's choice, so no stack line) — the installed local profiles among the devices;
# /w/omcid.down = no answer
FAKE_OMCID_NAMES = """#!/bin/sh
echo "omcid $*" >> /w/calls.log
[ -f /w/omcid.down ] && exit 1
for f in /w/etc/omci-ng/models/x_*.json; do [ -f "$f" ] && { n=${f##*/}; L="$L ${n%.json}"; }; done
[ "$1" = --library-names ] || exit 2
for d in fgw6 zte_f601 g010g_r $L; do echo "d $d"; done
exit 0
"""
# `omng profile`'s stand-in (package X builds the applet, W1189 §1.8): import FILE --plan prints the plan (W1334 §5.6: {ok, name,
# label, base, grade, checks, overrides} — no change list: the trial writes the base alone), --install-only copies FILE to
# /etc/omci-ng/models/NAME.json, remove NAME deletes it. A file holding SCAN_REFUSE is refused as the credential scan would (rc 4,
# the field named). (Its real behaviour is profile_test.py's.)
FAKE_PROFILE = """#!/bin/sh
echo "profile $*" >> /w/calls.log
D=/w/etc/omci-ng/models
case "$1" in
import)
	f=$2
	grep -q SCAN_REFUSE "$f" && { echo '{"ok":false,"code":"scan","error":"refused by the credential scan: label.equipment_id holds the module serial"}'; exit 4; }
	n=$(sed -n 's/.*"name": *"\\(x_[a-z0-9_]*\\)".*/\\1/p' "$f" | head -n 1)
	if [ "$3" = --plan ]; then
		echo '{"ok":true,"name":"'$n'","label":"FGW5 copy","base":"fgw6","grade":"provisional","checks":[{"uci":"gpon.onu.omcc_version","item":null,"ok":false,"why":"not one of the versions"}],"overrides":[{"id":"vendor_id","owner":{"class":"diagnostic","value":"ABCD","hex":"41424344","store":"unit"},"model":{"class":"diagnostic","value":"HWTC","hex":"48575443","state":"value","source":"model","words":null,"inferred":null}}]}'
		exit 0
	fi
	[ "$3" = --install-only ] || exit 2
	mkdir -p $D && cp "$f" $D/$n.json && echo '{"ok":true,"name":"'$n'"}'; exit 0;;
remove)
	rm -f $D/$2.json $D/$2.ini; echo '{"ok":true}'; exit 0;;
esac
exit 2
"""
# (the preview of a profile:FILE dry run: that plan without its `ok`)
PLAN_PREVIEW = {"name": "x_fgw5", "label": "FGW5 copy", "base": "fgw6", "grade": "provisional",
                "checks": [{"uci": "gpon.onu.omcc_version", "item": None, "ok": False, "why": "not one of the versions"}],
                "overrides": [{"id": "vendor_id", "owner": {"class": "diagnostic", "value": "ABCD", "hex": "41424344", "store": "unit"},
                               "model": {"class": "diagnostic", "value": "HWTC", "hex": "48575443", "state": "value",
                                         "source": "model", "words": None, "inferred": None}}]}
PROFILE_FILE = ('{"format": 4, "kind": "export", "made_with": "r681", "device": {"name": "x_fgw5", "label": "FGW5 copy", '
                '"model": "x_fgw5"}, "model": {"id": "x_fgw5"}}\n')   # (library format 4: the entry and its model)


def uci_state(s):
    """gpon's values as uci show prints them, sorted: a list's items in their order, the options' order in the file ignored"""
    return sorted(s.sh("uci -c /w/etc/config -t /w/tmp/.uci show gpon").stdout.splitlines())


def profile_sbx(a):
    """a sandbox whose omcid (the agent's /w/usr/sbin/omcid and config_onu's /usr/sbin/omcid) is FAKE_OMCID_NAMES, with omng
    profile's stand-in at /w/usr/sbin/omng_profile: (sandbox, env)"""
    fake = os.path.join(a.work or tempfile.gettempdir(), "omcid_names_%d.sh" % os.getpid())
    with open(fake, "w") as f:
        f.write(FAKE_OMCID_NAMES)
    os.chmod(fake, 0o755)
    s = Sbx(a, binds=[(fake, "/usr/sbin/omcid")])
    s.put("usr/sbin/omcid", FAKE_OMCID_NAMES, 0o755)
    s.put("usr/sbin/omng_profile", FAKE_PROFILE, 0o755)
    return s, {"OMNG_AGENT_PROFILE": "/w/usr/sbin/omng_profile"}


# W1230: a scripted omcid on the sandbox's ubusd answering profile_resolve (the dry run's preview): it keeps the draft it got
FAKE_OMCID_RESOLVE = r"""'use strict';
import * as ubus from 'ubus';
import * as uloop from 'uloop';
import { writefile } from 'fs';
uloop.init();
let c = ubus.connect('/w/var/run/ubus/ubus.sock');
let o = c.publish('omcid', { profile_resolve: { args: { set: {} }, call: function(req) {
	writefile('/w/preview_set.json', sprintf('%J', req.args.set));
	return { ok: true, same: false, checks: [ { uci: 'gpon.onu.tm_option', ok: true, why: null } ],
		plan: { reregister: [ 'tm_option' ], live: [], refused: [] },
		persona: { v: 2, key: 'k', cells: [ { id: 'tm_option', model: { class: 'diagnostic', value: '0', hex: null, state: 'value',
			source: 'model', words: null, inferred: null }, owner: { class: 'diagnostic', value: '2', hex: null, store: 'profile' },
			in_force: { class: 'diagnostic', value: '2', hex: null, from: 'profile' }, same: false, runs: 'template' } ] },
		owner: { changes: [ { uci: 'gpon.onu.tm_option', n: null, value: '2', state: 'applied' } ], changes_n: 1 },
		suggest: [ { row: '65530.get.0=0' } ], suggest_more: 0 };
} } });
writefile('/w/fake.ready', '1');
uloop.run();
"""

# persona.json (W1408) in the product's CURRENT form: the renderer's own fixture document (tests/persona_cells/persona.model.json,
# omcid's t_persona_cells_fixtures writes it — never typed here; W1334 part R5: the hand-typed copy kept a member the product had
# left), its writer the sandbox's omcid (pid 555)
PERSONA_DOC = dict(json.load(open(os.path.join(NG, "tests/persona_cells/persona.model.json"))), pid=555)
PERSONA_V2 = PERSONA_DOC["persona"]

# W1189 §2 G1, G2: the retired names no agent source may hold (the test file names them to look for them)
RETIRED = ("persona_overlay", "agent_answers", "check-persona", "check-answers", "persona-devices", "answers_poll",
           "persona_use", "answer:CLASS", "'persona:'", "'answer:'", "persona=NAME", "IDENTITY_CLASSES")


def ref_examples(a):
    """help profile's `ex` lines (the reference the sandbox installs): [argv after `omng agent`]"""
    T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
    return [shlex.split(l[3:].split(" | ")[0])[2:] for l in T.get("profile", []) if l.startswith("ex omng agent ")]


def g_section(a, C):
    """W1334 part R2b: a custom profile ITSELF as a trial change — uci:gpon.u_NAME=profile makes the section (its items, persona
    naming it, in the same call), uci:gpon.u_NAME= removes it with its items; the revert takes back exactly what the trial did
    (a made section removed, a removed one made again whole at its place), a section changed since is kept; the refusals"""
    s, env = profile_sbx(a)
    try:
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        # (the file in uci's own form first: a commit that changes something writes that)
        s.sh(U + " set gpon.onu.x=1 && " + U + " commit gpon && " + U + " delete gpon.onu.x && " + U + " commit gpon")
        before = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_new=profile", "uci:gpon.u_new.label=Mine",
                               "uci:gpon.u_new.base=fgw6", "uci:gpon.u_new.cell+=256.4=2", "uci:gpon.onu.persona=u_new", "--json",
                               env=env)
        C(rc == 0 and j and j["code"] == "applied" and s.sh(U + " -q get gpon.u_new").stdout.strip() == "profile" and
          s.uci("gpon.u_new.base") == "fgw6" and s.uci("gpon.onu.persona") == "u_new" and
          s.sh(U + " -q get gpon.u_new.cell").stdout.split() == ["256.4=2"],
          "section: a custom profile made, its items set and persona naming it, as one trial", out[:500])
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        C(rc == 0 and s.get("etc/config/gpon") == before and not s.sh(U + " -q get gpon.u_new").stdout.strip(),
          "section: the revert removes the section the trial made (the file byte for byte)", (out[:300], s.get("etc/config/gpon")))
        # an option of a section made LATER in the call: no section yet
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_late.label=X", "uci:gpon.u_late=profile", "--json", env=env)
        C(rc == 6 and "no section" in (j or {}).get("error", "") and "uci:gpon.u_late=profile" in (j or {}).get("error", ""),
          "section: an item before the section that makes it -> refused, naming the form", out[:400])
        # a section changed since the trial made it is kept by the revert
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_kept=profile", "--json", env=env)
        s.sh(U + " set gpon.u_kept.label=Owner && " + U + " commit gpon")
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        C(rc == 0 and s.uci("gpon.u_kept.label") == "Owner" and
          any(k.get("target") == "uci:gpon.u_kept" for k in (j or {}).get("kept") or []),
          "section: a section changed since the trial made it is kept (changed-since)", out[:400])
        s.sh(U + " delete gpon.u_kept && " + U + " commit gpon")
        # the removal: whole section saved, made again at its place by the revert; an answer item -> the identity door
        s.sh(U + " set gpon.u_a=profile && " + U + " set gpon.u_a.label=A && " + U + " set gpon.u_a.base=fgw6 && " +
             U + " add_list gpon.u_a.policy=unknown_class=4 && " + U + " add_list gpon.u_a.policy=cp_type_any=on && " +
             U + " set gpon.u_b=profile && " + U + " set gpon.u_b.label=B && " + U + " commit gpon")
        before = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_a=", "--json", env=env)
        C(rc == 0 and j["code"] == "applied" and not s.sh(U + " -q get gpon.u_a").stdout.strip() and s.uci("gpon.u_b.label") == "B",
          "section: a custom profile removed with its items (the other untouched)", out[:400])
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        C(rc == 0 and s.get("etc/config/gpon") == before,
          "section: the revert makes the removed profile again whole, at its place (the file byte for byte)",
          (out[-300:], before, s.get("etc/config/gpon")))
        s.sh(U + " add_list gpon.u_a.answer=256.get=6 && " + U + " commit gpon")
        rc, out, err, j = s.ag("try", "uci:gpon.u_a=", "--json", env=env)
        C(rc == 3 and j and j.get("needs") == ["--accept-one-way=identity"] and s.sh(U + " -q get gpon.u_a").stdout.strip() == "profile",
          "section: removing a profile with an answer row of ME 256 -> the identity door (rc 3, nothing written)", out[:400])
        # refusals: in use (unless the call names another), its own items beside it, another type, absent, a bad name
        s.sh(U + " set gpon.onu.persona=u_b && " + U + " commit gpon")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_b=", "--json", env=env)
        C(rc == 6 and "persona names it" in (j or {}).get("error", ""), "section: removing the profile persona names -> refused",
          out[:400])
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.onu.persona=auto", "uci:gpon.u_b=", "--dry-run", "--json", env=env)
        C(rc == 0 and j and j["code"] == "dry-run" and j["needs"] == [],
          "section: removing it with persona set to another in the same call -> taken (dry run)", out[:400])
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.onu.persona=auto", "uci:gpon.u_b=", "uci:gpon.u_b.label=C",
                               "--dry-run", "--json", env=env)
        C(rc == 6 and "removed with every item" in (j or {}).get("error", ""),
          "section: removing a profile and changing its item in one call -> refused", out[:400])
        for w, frag in (("uci:gpon.onu=profile", "usage"), ("uci:gpon.u_none=", "no custom profile u_none"),
                        ("uci:gpon.ploam=", "usage")):
            rc, out, err, j = s.ag("try", "--i-understand", w, "--dry-run", "--json", env=env)
            C(rc in (2, 6) and frag in (j or {}).get("error", "") + (j or {}).get("code", ""),
              "section: %s refused (%s)" % (w, frag), out[:300])
        s.sh(U + " set gpon.u_x=ploam && " + U + " commit gpon")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_x=profile", "--dry-run", "--json", env=env)
        C(rc == 6 and "not a custom profile" in (j or {}).get("error", ""), "section: a u_ section of another type -> refused", out[:300])
        for name, ok in (("u_" + "a" * 22, True), ("u_" + "a" * 23, False)):
            rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.%s=profile" % name, "--dry-run", "--json", env=env)
            C((rc == 0) == ok and (ok or rc == 2), "section: the name %s (%d characters) %s" % (name[:6] + "…", len(name),
              "taken" if ok else "refused, rc 2"), out[:300])
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_y=other", "--dry-run", "--json", env=env)
        C(rc == 2, "section: a section of another type than profile -> usage", out[:300])
    finally:
        s.close()


def doc_bounds():
    """the status documents' bounds from their ONE home each: {path: max} (src/common/omng_status.h for omcid's three,
    src/omcid/omcid_library.h for library.json) — never the agent's copy"""
    st = open(os.path.join(NG, "src/common/omng_status.h")).read()
    lib = open(os.path.join(NG, "src/omcid/omcid_library.h")).read()
    num = lambda txt, n: int(re.search(r"#define %s\s+(\d+)u" % n, txt).group(1))     # noqa: E731
    return {"/var/run/omci-ng/omcid.json": num(st, "OMNG_OMCID_DOC_MAX"),
            "/var/run/omci-ng/persona.json": num(st, "OMNG_PERSONA_DOC_MAX"),
            "/var/run/omci-ng/owner.json": num(st, "OMNG_OWNER_DOC_MAX"),
            re.search(r'#define OMCID_LIB_DOC\s+"([^"]+)"', lib).group(1): num(lib, "OMCID_LIB_DOC_MAX")}


def g_getfile(a, C):
    """W1334 part R2b (W1429): get file: reads a status document whole up to ITS bound (the define - 1 bytes, the writer's
    buffer keeping one for the terminator) and refuses one byte more; any other file at 64 KiB; a link to a document is the
    document; the human form prints the value whole"""
    s = Sbx(a)
    try:
        B = doc_bounds()
        C(len(B) == 4 and min(B.values()) > 0, "getfile: four status documents' bounds read from their homes", str(B))
        for path, mx in sorted(B.items()):
            rel = path.lstrip("/")
            for n, ok in ((mx - 1, True), (mx, False)):
                s.put(rel, "x" * n)
                rc, out, err, j = s.ag("get", "file:" + path, "--json")
                v = ((j or {}).get("values") or [{}])[0]
                C((rc == 0 and v.get("ok") is True and v.get("value") == "x" * n) if ok else
                  (rc == 6 and v.get("ok") is False and str(mx - 1) in (v.get("error") or "")),
                  "getfile: %s at %d bytes %s" % (path, n, "read whole" if ok else "refused, naming the bound"),
                  (rc, out[:200]))
        lib = [p for p in B if p.endswith("/library.json")][0]
        s.put(lib.lstrip("/"), "q" * (B[lib] - 1))
        rc, out, err, _ = s.ag("get", "file:" + lib)
        C(rc == 0 and out.count("q") == B[lib] - 1, "getfile: the text form prints the largest document whole", (rc, len(out)))
        os.makedirs(os.path.join(s.w, "tmp/run"), exist_ok=True)
        os.symlink("/w/var/run/omci-ng/persona.json", os.path.join(s.w, "tmp/run/p.json"))
        s.put("var/run/omci-ng/persona.json", "z" * 70000)
        rc, out, err, j = s.ag("get", "file:/tmp/run/p.json", "--json")
        C(rc == 0 and ((j or {}).get("values") or [{}])[0].get("value") == "z" * 70000,
          "getfile: a link to a status document is the document (read past 64 KiB)", out[:200])
        s.put("tmp/other.json", "z" * 70000)
        rc, out, err, j = s.ag("get", "file:/tmp/other.json", "--json")
        C(rc == 6 and "64 KiB" in out, "getfile: any other file over 64 KiB still refused", out[:200])
    finally:
        s.close()


def g_profile(a, C):
    """W1195 (W1189 §1.3, §1.7, §1.8): the owner's rows as try uci: list changes (the exact old list back), try profile:FILE through
    omng profile (install, revert removes; a crash mid-apply too), the identity door as a value rule on a custom profile's
    answer list, get profile:, the removed targets, every example of help profile dry-run"""
    s, env = profile_sbx(a)
    try:
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        # (1) a row trial reverts to the EXACT old list (order and items), the other list option untouched — the lists of a custom
        # profile (W1334 step 6: gpon.u_NAME.policy / .answer / .fact; the section made by uci: the journal makes none)
        s.sh(U + " set gpon.u_t=profile && " + U + " add_list gpon.u_t.policy=dyn_pwr_later=off && " + U +
             " add_list gpon.u_t.policy=cp_type_any=on && " + U + " commit gpon")
        before = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.policy+=unknown_class=4", "--json", env=env)
        c0 = ((j or {}).get("changes") or [{}])[0]
        C(rc == 0 and j["code"] == "applied" and c0.get("door") is None and
          s.sh(U + " -q get gpon.u_t.policy").stdout.split() == ["dyn_pwr_later=off", "cp_type_any=on", "unknown_class=4"],
          "profile: a policy item added as a trial (no door), the list in order", out[:400])
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        C(rc == 0 and s.get("etc/config/gpon") == before, "profile: the revert restores the exact old list (the file byte for byte)",
          (s.get("etc/config/gpon") or "")[-300:])
        s.sh(U + " add_list gpon.u_t.answer=350.create=0 && " + U + " commit gpon")
        before = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.answer-=350.create=0", "--json", env=env)
        C(rc == 0 and s.uci("gpon.u_t.answer") is None and ((j or {}).get("changes") or [{}])[0].get("door") is None,
          "profile: the last answer row removed (the option gone), a ME 350 row no door", out[:300])
        s.ag("revert", "--i-understand", env=env)
        C(s.get("etc/config/gpon") == before, "profile: its revert brings the one-item list back as it was",
          (s.get("etc/config/gpon") or "")[-300:])
        # (1b) several changes of ONE option in one call are composed: one change, its old value saved once, every item in order;
        # the revert brings the exact old list back (found by package X: each change started from the same old value)
        s.sh(U + " delete gpon.u_t.fact; " + U + " add_list gpon.u_t.fact=-model.refusals && " + U + " commit gpon")
        before = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.fact+=-family.refusals", "uci:gpon.u_t.fact+=-family.known_classes",
                               "uci:gpon.u_t.fact-=-model.refusals", "--json", env=env)
        pf = [c for c in (j or {}).get("changes", []) if c["target"] == "uci:gpon.u_t.fact"]
        C(rc == 0 and len(pf) == 1 and json.loads(pf[0]["from"]) == ["-model.refusals"] and
          s.sh(U + " -q get gpon.u_t.fact").stdout.split() == ["-family.refusals", "-family.known_classes"],
          "profile: two adds and a removal of one list in one call = ONE change, applied in order", out[:500])
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        C(rc == 0 and s.get("etc/config/gpon") == before, "profile: its revert restores the exact old list",
          (s.get("etc/config/gpon") or "")[-300:])
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.fact=", "uci:gpon.u_t.fact+=+family.refusals",
                               "uci:gpon.u_t.fact+=+model.known_classes", "--json", env=env)
        C(rc == 0 and s.sh(U + " -q get gpon.u_t.fact").stdout.split() == ["+family.refusals", "+model.known_classes"],
          "profile: an unset then two adds in one call = the two items", out[:400])
        s.ag("revert", "--i-understand", env=env)
        C(s.get("etc/config/gpon") == before, "profile: its revert restores the exact old list too")
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.fact-=-family.refusals", "uci:gpon.u_t.fact+=-family.refusals",
                               "--json", env=env)
        C(rc == 6 and "at that point of the call" in (j or {}).get("error", "") and s.get("etc/config/gpon") == before,
          "profile: removing an item the composed list does not hold yet: refused, nothing written", out[:300])
        s.sh(U + " delete gpon.u_t.fact && " + U + " commit gpon")
        # (2) the identity door is a VALUE rule: an identity row added or removed needs it, passed once acknowledged
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.answer+=257.get.0=0", "--json", env=env)
        C(rc == 3 and j["code"] == "needs-ack" and j["needs"] == ["--accept-one-way=identity"] and
          "257.get.0=0" not in (s.get("etc/config/gpon") or ""), "profile: an identity answer row without the door: rc 3, nothing "
          "written", out[:300])
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.answer+=257.get.0=0", "--accept-one-way=identity", "--json", env=env)
        C(rc == 0 and j["changes"][0]["door"] == "identity" and "257.get.0=0" in (s.get("etc/config/gpon") or ""),
          "profile: written once the owner's door is passed", out[:300])
        s.ag("confirm", env=env)
        rc, out, err, j = s.ag("try", "--i-understand", "uci:gpon.u_t.answer-=257.get.0=0", "--dry-run", "--json", env=env)
        C(rc == 0 and j["needs"] == ["--accept-one-way=identity"], "profile: removing an identity row needs the door too", out[:300])
        s.sh(U + " delete gpon.u_t && " + U + " commit gpon")
        # (3) try profile:FILE: the plan, the installation, the revert removes the file and restores every option (compared
        # as uci show: a deleted option comes back at the section's end — the same values)
        s.put("tmp/fgw5.ontprofile.json", PROFILE_FILE)
        before = uci_state(s)
        rc, out, err, j = s.ag("try", "--i-understand", "profile:/w/tmp/fgw5.ontprofile.json", "--json", env=env)
        tg = [c["target"] for c in (j or {}).get("changes", [])]
        C(rc == 0 and j["code"] == "applied" and tg == ["profile:x_fgw5", "uci:gpon.onu.persona"] and
          s.exists("etc/omci-ng/models/x_fgw5.json") and s.uci("gpon.onu.persona") == "x_fgw5" and
          [l for l in uci_state(s) if not l.startswith("gpon.onu.persona=")] ==
          [l for l in before if not l.startswith("gpon.onu.persona=")],
          "profile: profile:FILE = the installation + the base, nothing else written (the base it installs passes)",
          out[:600] + err[-300:])
        C(j and j["changes"][0]["class"] == "none" and j["changes"][1]["class"] == "re-registration" and
          "--plan" in s.calls() and "--install-only" in s.calls(), "profile: the file alone changes nothing (class none); the "
          "base re-registers; omng profile planned it, then installed it", json.dumps((j or {}).get("changes"))[:500])
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        C(rc == 0 and j["code"] == "reverted" and not s.exists("etc/omci-ng/models/x_fgw5.json") and
          uci_state(s) == before and "profile remove x_fgw5" in s.calls(),
          "profile: the revert restores every option and removes the file it installed (omng profile remove)",
          out[:400] + (s.get("etc/config/gpon") or "")[-200:])
        # (5) refusals: the scan's (its error, nothing written), a name installed already
        s.put("tmp/bad.json", PROFILE_FILE.replace("FGW5 copy", "SCAN_REFUSE"))
        rc, out, err, j = s.ag("try", "--i-understand", "profile:/w/tmp/bad.json", "--json", env=env)
        C(rc == 6 and j["code"] == "refused" and "label.equipment_id" in j["error"] and uci_state(s) == before and
          not os.listdir(os.path.join(s.w, "etc/omci-ng/models")), "profile: omng profile's refusal is the error, nothing "
          "written", out[:400])
        s.put("etc/omci-ng/models/x_fgw5.json", PROFILE_FILE)
        n0 = s.calls().count("--install-only")
        rc, out, err, j = s.ag("try", "--i-understand", "profile:/w/tmp/fgw5.ontprofile.json", "--json", env=env)
        C(rc == 6 and "installed already" in (j or {}).get("error", "") and s.calls().count("--install-only") == n0,
          "profile: a local profile of that name installed already: refused", out[:400])
        os.unlink(os.path.join(s.w, "etc/omci-ng/models/x_fgw5.json"))
        # (6) get profile: = persona.json's persona member verbatim, writer_running; a name refused
        s.put("var/run/omci-ng/persona.json", json.dumps(PERSONA_DOC))
        rc, out, err, j = s.ag("get", "profile:", "--json", env=env)
        x = ((j or {}).get("values") or [{}])[0]
        C(rc == 0 and x.get("value") == PERSONA_V2 and x.get("writer_running") is True and x.get("exists") is True,
          "profile: get profile: = the persona member verbatim, its omcid running", out[:300])
        s.omcid(False)
        rc, out, err, j = s.ag("get", "profile:", "--json", env=env)
        C(rc == 0 and j["values"][0]["writer_running"] is False, "profile: get profile: while omcid is not running says so", out[:300])
        s.omcid(True)
        rc, out, err, j = s.ag("get", "profile:fgw6", "--json", env=env)
        C(rc == 2, "profile: get profile:NAME -> rc 2 (the profile in force is one)", out[:300])
        # (7) the removed targets: usage in try and get, named by no agent source
        for t in ("persona=fgw6", "persona:/w/tmp/x.json", "answer:350.create=0"):
            rc, out, err, j = s.ag("try", "--i-understand", t, "--json", env=env)
            C(rc == 2 and j and j["code"] == "usage", "profile: try %s -> rc 2 (removed)" % t, out[:300])
        for t in ("persona:", "answer:"):
            rc, out, err, j = s.ag("get", t, "--json", env=env)
            C(rc == 2, "profile: get %s -> rc 2 (removed)" % t, out[:300])
        hits = []
        for root, _d, files in os.walk(AGENT):
            if os.path.relpath(root, AGENT).split(os.sep)[0] == "test":
                continue
            for f in files:
                txt = open(os.path.join(root, f), errors="replace").read()
                hits += ["%s: %s" % (os.path.relpath(os.path.join(root, f), AGENT), n) for n in RETIRED if n in txt]
        C(not hits, "profile: no agent source names a removed target or its file (%d names looked for)" % len(RETIRED),
          "; ".join(hits))
        # (8) every example of help profile, dry-run in the sandbox: rc 0, nothing missing, nothing written — over the custom
        # profile u_mine its examples name (they presuppose it: `try` makes no section — the agent line's)
        exs = ref_examples(a)
        s.sh(U + " set gpon.u_mine=profile && " + U + " commit gpon")
        before = uci_state(s)
        for ex in exs:
            argv = [w.replace("/tmp/x.ontprofile.json", "/w/tmp/fgw5.ontprofile.json") for w in ex]
            rc, out, err, j = s.ag(*argv, "--dry-run", "--i-understand", "--json", env=env)
            C(rc == 0 and j and j["code"] == "dry-run" and j["needs"] == [] and uci_state(s) == before and
              not os.listdir(os.path.join(s.w, "etc/omci-ng/models")),
              "profile: help profile's example `%s` dry-runs (rc 0, no flag missing)" % " ".join(ex), out[:400] + err[-200:])
        C(len(exs) >= 5 and any("profile:" in " ".join(e) for e in exs) and any("--accept-one-way=identity" in e for e in exs),
          "profile: help profile carries its examples (%d: a profile: one and the identity door's among them)" % len(exs))
        # (9) W1230: a dry run's PREVIEW — what the OLT would see with the call's identity options (omcid's profile_resolve).
        # No ubusd in this sandbox: an identity change says not_running, a call with none says null, a profile:FILE says its
        # trial installs it
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=162", "--dry-run", "--json", env=env)
        C(rc == 0 and (j.get("preview") or {}).get("error") == "not_running",
          "profile: a dry run of an identity option with no omcid answering -> preview not_running", out[:300])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--dry-run", "--json", env=env)
        C(rc == 0 and "preview" in j and j["preview"] is None, "profile: a dry run with no identity option -> preview null", out[:300])
        # W1334 part R2b: a profile:FILE is previewed by the import plan omng profile gave (asked once: the plan profile_expand
        # took), its rows as the applet made them; with another identity option in the call: combined (the plan judges the saved
        # settings), nothing installed either way
        n0 = s.calls().count("--plan")
        rc, out, err, j = s.ag("try", "profile:/w/tmp/fgw5.ontprofile.json", "--dry-run", "--i-understand", "--json", env=env)
        pv = (j or {}).get("preview") or {}
        C(rc == 0 and pv == PLAN_PREVIEW and s.calls().count("--plan") == n0 + 1 and
          not os.listdir(os.path.join(s.w, "etc/omci-ng/models")),
          "profile: a dry run of profile:FILE -> preview = its import plan (name, label, base, grade, overrides[], checks[]), asked "
          "once, nothing installed", out[:600])
        rc, out, err, j = s.ag("try", "profile:/w/tmp/fgw5.ontprofile.json", "uci:gpon.onu.omcc_version=162", "--dry-run",
                               "--i-understand", "--json", env=env)
        C(rc == 0 and ((j or {}).get("preview") or {}).get("error") == "combined",
          "profile: a dry run of profile:FILE with another identity option -> preview error combined", out[:400])
        # ... and with the image's ubusd and a scripted omcid answering profile_resolve: the call's identity options at the values
        # the call gives (a list composed, an option unset as ""), the other options left out, omcid's answer trimmed
        s.put("fake_omcid.uc", FAKE_OMCID_RESOLVE)
        s.sh(U + " set gpon.onu.ont_version=OLDV && " + U + " commit gpon")
        u = start_ubusd(s.box, sock="w/var/run/ubus/ubus.sock")
        # W1334 §5.6 (part O5b): a draft with a custom profile's options through `omng profile try --dry-run` (the applet hands the
        # journal its words; the journal's preview hands omcid the draft) — the section's keys reach omcid as the draft holds them
        sec_draft = {"gpon.u_t.cell": ["256.4=2"], "gpon.u_t.base": "", "gpon.onu.omcc_version": "162"}
        s.put("tmp/sec.json", json.dumps(sec_draft))
        s.sh(U + " set gpon.u_t=profile && " + U + " commit gpon")   # (the journal makes no section: the page's Save does)
        # (the applet runs the journal as `ucode /usr/share/omci-ng/agent/agent.uc try …` — the IMAGE's copy in this box; its
        # OMNG_PROFILE_AGENT hands the same words to this tree's journal through `omng agent`, the sandbox's agent.uc)
        s.put("usr/sbin/agent_tree", "#!/bin/sh\nexec /usr/sbin/omng agent \"$@\"\n", 0o755)
        r = s.sh("/usr/bin/ucode /w/fake_omcid.uc & f=$!; i=0; while [ ! -e /w/fake.ready ] && [ $i -lt 100 ]; do sleep 0.1; "
                 "i=$((i+1)); done; /usr/sbin/omng agent try uci:gpon.onu.omcc_version=162 uci:gpon.onu.uvlan=11 "
                 "uci:gpon.onu.ont_version= --dry-run --json > /w/dry.json; "
                 "echo RC=$?; mv /w/preview_set.json /w/preview_set1.json; "
                 # (the saved model setting names the section the draft sets: `omng profile try` reads it first, W1334 part P1 —
                 # from the sandbox's settings, OMNG_PROFILE_ROOT)
                 "%s set gpon.onu.persona=u_t && %s commit gpon; "
                 "OMNG_PROFILE_ROOT=/w OMNG_PROFILE_AGENT=/w/usr/sbin/agent_tree /usr/sbin/omng profile try /w/tmp/sec.json --dry-run --json > /w/dry2.json; "
                 "echo RC2=$?; kill $f" % (U, U), env=env, timeout=240)
        s.box.stop(u)
        dj = json.loads(s.get("dry.json") or "{}") if (s.get("dry.json") or "").strip().startswith("{") else {}
        got = json.loads(s.get("preview_set1.json") or "{}") if s.exists("preview_set1.json") else None
        pv = dj.get("preview") or {}
        C("RC=0" in r.stdout and got == {"gpon.onu.omcc_version": "162", "gpon.onu.ont_version": ""},
          "profile: the preview hands omcid the call's identity options as planned (the unset as \"\", uvlan left out)",
          (r.stdout[-300:], r.stderr[-300:], got))
        dj2 = json.loads(s.get("dry2.json") or "{}") if (s.get("dry2.json") or "").strip().startswith("{") else {}
        got2 = json.loads(s.get("preview_set.json") or "{}") if s.exists("preview_set.json") else None
        C("RC2=0" in r.stdout and got2 == {"gpon.u_t.cell": ["256.4=2"], "gpon.u_t.base": "", "gpon.onu.omcc_version": "162"} and
          dj2.get("preview") == pv,
          "profile: omng profile try --dry-run of a draft with a custom profile's options — omcid gets the draft (the section's "
          "keys among them, a list as the journal composed it, \"\" unset) and the preview is omcid's answer, as for the agent's own try",
          (r.stdout[-300:], got2, dj2.get("preview")))
        C(pv.get("same") is False and pv.get("plan", {}).get("reregister") == ["tm_option"] and pv.get("checks") and
          pv.get("changes") == [{"uci": "gpon.onu.tm_option", "n": None, "value": "2", "state": "applied"}] and
          [(c.get("id"), (c.get("in_force") or {}).get("from"), c.get("same")) for c in pv.get("cells") or []] ==
          [("tm_option", "profile", False)] and (pv.get("cells") or [{}])[0].get("model", {}).get("value") == "0" and
          pv.get("suggest") == [{"row": "65530.get.0=0"}] and "persona" not in pv and "presented" not in pv,
          "profile: the dry run's preview = omcid's answer trimmed (same, plan, checks, changes — its owner's —, the draft's "
          "cells[] whole, suggest)", dj)
        # W1419 S4 (part O5b): `config_onu key_check` loads the model library for every line whose registry row is of the persona
        # kind — a custom profile's base as gpon.onu.persona —, never by the key's name: a shipped model ALONE on the line is taken
        # (omcid asked for its names), one the library lacks refused naming the library's devices; and the journal's dry run of it
        s.put("calls.log", "")
        r1 = s.sh("printf 'gpon.u_t.base=zte_f601\\n' | /usr/sbin/omng config_onu key_check; echo RC=$?", env=env)
        calls = s.calls()
        r2 = s.sh("printf 'gpon.u_t.base=nosuch\\n' | /usr/sbin/omng config_onu key_check; echo RC=$?", env=env)
        C(r1.stdout.strip() == "RC=0" and "omcid --library-names" in calls and "RC=1" in r2.stdout and
          "refused\tgpon.u_t.base\t" in r2.stdout and "zte_f601" in r2.stdout,
          "profile: config_onu key_check takes gpon.u_NAME.base = a shipped model alone on its line (the library's names asked "
          "for the persona kind's row), and refuses a name the library lacks, naming its devices", (r1.stdout, calls, r2.stdout))
        rc, out, err, j = s.ag("try", "uci:gpon.u_t.base=zte_f601", "--dry-run", "--json", env=env)
        C(rc == 0 and j and j.get("code") == "dry-run",
          "profile: try uci:gpon.u_t.base=zte_f601 --dry-run — the journal's option check takes a shipped model as a custom "
          "profile's base", out[:400] + err[-200:])
    finally:
        s.close()
    # (4) a power cut after the installation (a fresh sandbox: the stopped writer keeps the lock): the boot step removes the file
    s, env = profile_sbx(a)
    try:
        s.put("tmp/fgw5.ontprofile.json", PROFILE_FILE)
        before = uci_state(s)
        rc, out, err, _ = s.ag("try", "--i-understand", "profile:/w/tmp/fgw5.ontprofile.json",
                               env=env | {"OMNG_AGENT_TEST_STOP": "after-change-1"})
        mid = s.exists("etc/omci-ng/models/x_fgw5.json")
        rb, out, err2, _ = s.ag("boot", env=env)
        C(rc == 99 and mid and rb == 0 and not s.exists("etc/omci-ng/models/x_fgw5.json") and uci_state(s) == before and
          not s.exists("etc/omci-ng/agent/open.json"), "profile: a power cut after the installation -> the boot step removes "
          "the file", "rc %d mid %s boot %d %s" % (rc, mid, rb, (err + err2)[-300:]))
    finally:
        s.close()


def g_inspect(a, C):
    """W1024 (W1022 13): the guide's reads are READS over the API — inspect runs a read-only program of the table, nothing else"""
    s = Sbx(a)
    try:
        rc, out, err, j = s.ag("inspect", "--json", "--", "omci_assist", "--json")
        C(rc == 0 and j and j["code"] == "inspect" and j["program"] == "omci_assist" and j["argv"][:2] == ["/usr/bin/omci_assist",
          "--json"] and isinstance(j["exit"], int) and "stdout" in j, "inspect -- omci_assist --json: run, its output", out[:400])
        rc, out, err, j = s.ag("inspect", "--json", "--", "vlan_hw", "--gem-max", "8")
        C(rc == 0 and j and j["argv"][:3] == ["/usr/sbin/omng", "vlan_hw", "--gem-max"], "inspect -- vlan_hw: an omng applet",
          out[:300])
        C(not s.exists("etc/omci-ng/agent/history.jsonl") and not s.exists("etc/omci-ng/agent/seq") and
          not s.exists("etc/omci-ng/agent/open.json"), "inspect: no experiment, nothing recorded")
        for argv, what in ((["omci_assist", "apply", "x"], "apply"), (["omci_trace", "--pcap", "/tmp/x"], "--pcap"),
                           (["omci_mib", "--build"], "--build"), (["flash_map", "copy", "run", "--go"], "copy"),
                           (["slot_inspect", "/etc/passwd"], "/etc/passwd"), (["slot_inspect"], "slot_inspect"),
                           (["logread", "-e", "a b"], "a b"), (["us_grant", "--window", "x"], "x"), (["sh", "-c", "id"], "sh")):
            rc, out, err, j = s.ag("inspect", "--json", "--", *argv)
            C(rc == 2 and j and j["code"] == "usage" and what in j["error"], "inspect -- %s: refused, naming %s" % (" ".join(argv), what),
              out[:300])
        rc, out, err, j = s.ag("inspect", "--json", "--", "slot_inspect", "--slot", "1", "/dev/mtd3")
        C(rc == 0 and j["argv"][2:] == ["--slot", "1", "/dev/mtd3"], "inspect -- slot_inspect --slot 1 /dev/mtd3: accepted", out[:300])
        rc, out, err, j = s.ag("inspect", "--json")
        C(rc == 2, "inspect without -- PROGRAM: usage")
        # W1210 (TASKS #729): the profile in force / the installed profiles and the installed packages are reads too
        for argv, head in ((["profile", "list", "--json"], ["/usr/sbin/omng", "profile", "list", "--json"]),
                           (["profile", "export"], ["/usr/sbin/omng", "profile", "export"]),
                           (["apk", "info"], ["/usr/bin/apk", "info"])):
            rc, out, err, j = s.ag("inspect", "--json", "--", *argv)
            C(rc == 0 and j and j["code"] == "inspect" and j["argv"] == head and isinstance(j["exit"], int),
              "inspect -- %s: a read (its argv, its exit)" % " ".join(argv), (out or err)[:300])
        for argv, what in ((["profile", "import", "/tmp/x.json"], "import"), (["profile", "remove", "x_a"], "remove"),
                           (["profile"], "profile"), (["profile", "export", "--out", "/tmp/x"], "--out"),
                           (["apk", "add", "x.apk"], "add"), (["apk", "del", "luci"], "del"), (["apk"], "apk")):
            rc, out, err, j = s.ag("inspect", "--json", "--", *argv)
            C(rc == 2 and j and j["code"] == "usage" and what in j["error"],
              "inspect -- %s: a write form (or no form) is refused, naming %s" % (" ".join(argv), what), (out or err)[:300])
        T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
        http = "\n".join(T.get("http", []))
        C("inspect" in http and "never run for a read" in http and any(l.startswith("5 omng agent inspect -- omci_assist")
          for l in T.get("start", [])), "reference: the http and start topics read through inspect")
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        rc, out, err, j = s.ag("inspect", "--json", "--", "omci_assist", "--json")
        C(rc == 5, "inspect while off: rc 5")
    finally:
        s.close()
    g_inspect_json(a, C)


INSPECT_FAKE = "#!/bin/sh\ncat /w/inspect_out\n"


def g_inspect_json(a, C):
    """W1067 (Wacke's r674 agent unwrapped omci_assist's and vlan_hw's JSON from the stdout string with two helpers of its own):
    inspect's stdout_json = the program's output as JSON when it is whole and ONE object / array by RFC 8259 — never a text the
    reply's own readers could not parse (rpcd's json-c included: depth), stdout unchanged beside it. A fake omci_mib (bound over
    the image's) prints /w/inspect_out."""
    fake = os.path.join(a.work or tempfile.gettempdir(), "inspect_fake_%d.sh" % os.getpid())
    with open(fake, "w") as f:
        f.write(INSPECT_FAKE)
    os.chmod(fake, 0o755)
    s = Sbx(a, binds=[(fake, "/usr/bin/omci_mib")])
    try:
        def run(text):
            s.put("inspect_out", text)
            rc, out, err, j = s.ag("inspect", "--json", "--", "omci_mib", "--json")
            return rc, out, j
        doc = {"stage": "services", "findings": [{"code": "svc.ok", "n": 3}], "s": "caf\u00e9 \U0001f600 \"q\" \\ /",
               "neg": -1.5e-3, "none": None, "t": True}
        txt = json.dumps(doc, ensure_ascii=False, indent=1) + "\n"
        rc, out, j = run(txt)
        C(rc == 0 and j and j["stdout_json"] == doc and j["stdout"] == txt and j["truncated"] is False,
          "inspect: a whole JSON object -> stdout_json is it, parsed; stdout the same text as before", out[:400])
        rc, out, j = run("[1, [2, {\"a\": []}]]")
        C(rc == 0 and j and j["stdout_json"] == [1, [2, {"a": []}]], "inspect: a JSON array -> stdout_json", out[:300])
        # not ONE strict JSON object / array: null — and the reply stays valid JSON (j parsed) whatever the bytes
        bad = (("text output", "PLOAM state O5\nok\n"), ("a scalar", "5\n"), ("a trailing comma", '{"a":1,}'),
               ("text after it", '{"a":1} more'), ("two values", '{"a":1}{"b":2}'), ("a lax literal", '{"a":tru}'),
               ("a leading zero", '{"a":01}'), ("a bare word", '{"a":nan}'), ("a raw control byte", '{"a":"x\ty"}'),
               ("a lone surrogate escape", '{"a":"\\ud800"}'), ("a bad escape", '{"a":"\\x41"}'),
               ("invalid UTF-8", b'{"a":"\xff"}'), ("an overlong UTF-8 form", b'{"a":"\xc0\xaf"}'),
               ("a UTF-8 surrogate", b'{"a":"\xed\xa0\x80"}'), ("unclosed", '{"a":[1,2}'), ("empty", ""),
               ("deeper than 24", "[" * 25 + "]" * 25))
        for what, text in bad:
            rc, out, j = run(text)
            C(rc == 0 and j is not None and j["stdout_json"] is None and "stdout" in j,
              "inspect: %s -> stdout_json null, the reply still JSON" % what, out[:300])
        rc, out, j = run("[" * 24 + "]" * 24)
        C(rc == 0 and j and isinstance(j["stdout_json"], list), "inspect: 24 levels deep -> still parsed", out[:200])
        big = json.dumps({"rows": ["x" * 100] * 2100})          # ~214 KB: over the 192 KiB cap
        rc, out, j = run(big)
        C(rc == 0 and j and j["truncated"] is True and j["stdout_json"] is None and len(j["stdout"]) == 192 * 1024,
          "inspect: output over 192 KiB -> truncated, stdout_json null (never half a document)",
          "%s %s" % (j and j["truncated"], j and len(j["stdout"])))
        quotes = json.dumps({"q": ['"\\"' * 40] * 780})         # ~190 KB, every byte escaped: the reply fits all the same
        rc, out, j = run(quotes)
        C(rc == 0 and j and j["stdout_json"] == json.loads(quotes) and j["stdout"] == quotes,
          "inspect: a near-cap document of escaped bytes -> the reply fits (stdout and stdout_json)", out[-200:])
        rc, out, err, _ = s.ag("inspect", "--", "omci_mib", "--json")
        C(rc == 0 and out == quotes, "inspect (text form): the program's output unchanged")
    finally:
        s.close()
        os.unlink(fake)


def mon_put(s, ploam, los):
    s.put("proc/101/comm", "monitor\n")
    s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101, "monitor": {
        "ploam": {"state": ploam, "previous": 0}, "optic": {"los": los}}, "uptime_s": 1, "updated_s": 1}))


# ===================================================================================================================== W1037
# W1032's critical review (r671, R3): each finding turned into permanent checks — one group per finding class
CO_UBOOT_C = os.path.join(NG, "src/config_onu/co_uboot.c")


def door_rows(path=None):
    """agent.uc's door table, as gen_ref reads it (ONE reader of the table outside agent.uc)"""
    sys.path.insert(0, os.path.join(AGENT, "ref"))
    import gen_ref
    return gen_ref.door_table(open(path or os.path.join(AGENT, "agent.uc")).read())


def g_effects(a, C):
    """W1032 F1-F3 (W1037): a door is an EFFECT and holds on every route to it — a negative bootdelay (U-Boot never starts a
    firmware), the reset's marker pp_reset and `unit_env reset --go` (the overlay wiped), the calibration import through
    gpon.goi.* (goi_config written by config_onu) — and the import's trial keeps goi_config's old value, its revert restores it.
    The agent cannot change its own access settings (omci_agent.*)."""
    # the checker's codes the door table names are co_uboot.c's own ERROR findings (a renamed code would make the door vacuous)
    dt = door_rows(getattr(a, "agent_uc", None))
    src = open(CO_UBOOT_C).read()
    codes = [(d["name"], c) for d in dt["doors"] for _v, cs, _w in d["value"] for c in cs]
    C(codes and all(re.search(r'fnd\(out, CU_ERROR, "%s"' % c, src) for _d, c in codes), "effects: every checker finding the door "
      "table names is an ERROR finding co_uboot.c cu_validate emits", "%s" % codes)
    s = Sbx(a)
    try:
        s.put("env.txt", BOOT_ENV + "goi_config=%s-old\nnSerial=HWTC12345678\n" % CANARY["goi"])
        env0 = s.get("env.txt")
        # F1: a negative / malformed bootdelay = what boots (U-Boot never starts the firmware by itself): never a trial
        for v in ("-1", "-5", "x9", "-"):
            for dry in (True, False):
                rc, out, err, j = s.ag("try", "env:bootdelay=" + v, *(["--dry-run"] if dry else []), "--json")
                c0 = (j or {}).get("changes", [{}])[0]
                C(rc == 6 and j["code"] == "refused" and c0.get("door") == "slot" and "run --accept-one-way=slot" in j["error"] and
                  s.get("env.txt") == env0 and not s.exists("etc/omci-ng/agent/open.json"),
                  "F1 try env:bootdelay=%s%s: door slot, refused, nothing written" % (v, " --dry-run" if dry else ""), out[:300])
            rc, out, err, j = s.ag("run", "--json", "--", "fw_setenv", "bootdelay", v)
            C(rc == 3 and j["needs"] == ["--accept-one-way=slot"], "F1 run -- fw_setenv bootdelay %s: needs the slot door" % v, out[:300])
        # a checker that cannot judge the value: the door (unknown is never safe); deleting bootdelay (U-Boot's default) is a trial
        s.put("uboot_policy", "bootdelay broken\n")
        rc, out, err, j = s.ag("try", "env:bootdelay=5", "--dry-run", "--json")
        C(rc == 6 and (j or {}).get("changes", [{}])[0].get("door") == "slot" and "could not judge" in j["error"],
          "F1 a checker that cannot judge bootdelay=5: door slot", out[:300])
        s.put("uboot_policy", "")
        rc, out, err, j = s.ag("try", "env:bootdelay=", "--dry-run", "--json")
        C(rc == 0 and j["changes"][0]["door"] is None, "F1 try env:bootdelay= (unset: U-Boot's default delay): a trial", out[:300])
        # F2: the reset's marker and the reset itself = the wipe door, whatever the route
        rc, out, err, j = s.ag("try", "env:pp_reset=0", "--json")
        C(rc == 6 and j["changes"][0]["door"] == "wipe" and "run --accept-one-way=wipe" in j["error"] and s.get("env.txt") == env0,
          "F2 try env:pp_reset=0: door wipe, refused, nothing written", out[:300])
        s.put("usr/bin/ue_stub", "#!/bin/sh\necho \"ue_stub $*\" >> /w/calls.log\n", 0o755)
        for extra in ([], ["--reboot"]):
            rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/bin/ue_stub", "unit_env", "reset", "--go", *extra)
            C(rc == 3 and j["needs"] == ["--accept-one-way=wipe"], "F2 run -- unit_env reset --go %s: needs the wipe door" %
              " ".join(extra), out[:300])
        C("ue_stub" not in s.calls(), "F2 nothing of the reset ran without the acknowledgement")
        # F3: the calibration import through uci — the door, the old goi_config kept as a derived change, its revert restores it
        s.put("etc/config/gpon", GPON_CONFIG + "\nconfig gpon 'goi'\n")
        newgoi = "%s-imported" % CANARY["goi"]
        rc, out, err, j = s.ag("try", "uci:gpon.goi.overwrite=1", "uci:gpon.goi.goivalue=" + newgoi, "--dry-run", "--json")
        tg = {c["target"]: c for c in (j or {}).get("changes", [])}
        C(rc == 0 and j["code"] == "dry-run" and j["needs"] == ["--accept-one-way=goi_config"] and
          tg.get("uci:gpon.goi.overwrite", {}).get("door") == "goi_config" and tg.get("env:goi_config", {}).get("door") == "goi_config"
          and tg["env:goi_config"]["to"] == newgoi, "F3 + W1042 8h: the dry run of uci:gpon.goi.* REPORTS the goi_config door "
          "(needs[], rc 0 — it refused, rc 3), goi_config shown as the change its owner makes (in clear on the API: TASKS #739)",
          json.dumps(tg.get("env:goi_config"))[:500])
        rc, out, err, j = s.ag("try", "uci:gpon.goi.overwrite=1", "uci:gpon.goi.goivalue=" + newgoi, "--json")
        C(rc == 3 and j["code"] == "needs-ack" and j["needs"] == ["--accept-one-way=goi_config"] and
          ("goi_config=%s-old" % CANARY["goi"]) in s.get("env.txt") and s.uci("gpon.goi.overwrite") is None,
          "F3 the real call without the acknowledgement: rc 3, nothing written", out[:300])
        # a calibration change is no re-registration (the OLT reads no goi_config): no attempt spent, not OLT-visible
        rc, out, err, j = s.ag("try", "env:goi_config=%s-new" % CANARY["goi"], "--dry-run", "--json")
        C(rc == 0 and j["needs"] == ["--accept-one-way=goi_config"] and j["costs"]["reregistrations"] == 0 and
          j["changes"][0]["olt_visible"] is False, "a goi_config change costs no re-registration attempt (it counted one)", out[:400])
        # W1042 8h: an import of the value ALREADY in place writes nothing (config_onu's unchanged path) — no door, no derived change
        rc, out, err, j = s.ag("try", "uci:gpon.goi.overwrite=1", "uci:gpon.goi.goivalue=%s-old" % CANARY["goi"], "--dry-run", "--json")
        C(rc == 0 and j["needs"] == [] and all(c["door"] is None for c in j["changes"]) and
          not any(c["target"] == "env:goi_config" for c in j["changes"]), "8h an import of the value in place: no door (nothing "
          "one-way), no derived change", out[:400])
        rc, out, err, j = s.ag("try", "uci:gpon.goi.overwrite=1", "uci:gpon.goi.goivalue=" + newgoi, "--accept-one-way=goi_config",
                               "--json")
        e = journal_ok(s)
        dch = [c for c in (e or {}).get("changes", []) if c["target"] == "env:goi_config"]
        C(rc == 0 and dch and dch[0]["old"] == CANARY["goi"] + "-old" and dch[0]["new"] == newgoi and dch[0].get("derived") is True
          and ("goi_config=%s-old" % CANARY["goi"]) in s.get("env.txt") and "fw_setenv goi_config" not in s.calls(),
          "F3 applied: the journal keeps goi_config's old value, the trial itself writes no goi_config", out[:400])
        # config_onu's import at the Save & Apply (cmd_update_goi): goivalue into the env, both options deleted
        s.sh("/w/usr/sbin/fw_setenv goi_config %s && uci -c /w/etc/config -t /w/tmp/.uci delete gpon.goi.overwrite && "
             "uci -c /w/etc/config -t /w/tmp/.uci delete gpon.goi.goivalue && uci -c /w/etc/config -t /w/tmp/.uci commit gpon" %
             shlex.quote(newgoi))
        rc, out, err, j = s.ag("revert", "--json")
        C(rc == 0 and j["code"] == "reverted" and ("goi_config=%s-old" % CANARY["goi"]) in s.get("env.txt") and
          ("goi_config=%s\n" % newgoi) not in s.get("env.txt"), "F3 the revert restores goi_config (it said restored while the "
          "import had overwritten it)", out[:400] + s.get("env.txt")[-200:])
        # an import left PENDING (a refused one keeps its options): any gpon commit and any run reach it
        s.sh("uci -c /w/etc/config -t /w/tmp/.uci set gpon.goi.overwrite=1 && uci -c /w/etc/config -t /w/tmp/.uci set "
             "gpon.goi.goivalue=%s && uci -c /w/etc/config -t /w/tmp/.uci commit gpon" % shlex.quote(newgoi))
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--dry-run", "--json")
        C(rc == 0 and j["needs"] == ["--accept-one-way=goi_config"] and any(c["target"] == "env:goi_config" for c in j["changes"]),
          "F3 a pending import: a dry run of another gpon option reports the goi_config door", out[:400])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--json")
        C(rc == 3 and j["needs"] == ["--accept-one-way=goi_config"] and s.uci("gpon.onu.uvlan") == "10",
          "F3 a pending import: the real call needs the goi_config door", out[:300])
        # (W1264: pon_watch.main.collect_personal is the owner's consent — refused, never a dry run's door; another option of the
        # logger's package stands in for "outside gpon")
        rc, out, err, j = s.ag("try", "uci:pon_watch.main.enabled=1", "--dry-run", "--json")
        C(rc == 0 and j["code"] == "dry-run" and all(c["door"] is None for c in j["changes"]), "F3 a pending import: a change "
          "outside gpon is no door", out[:300])
        rc, out, err, j = s.ag("run", "--json", "--", "echo", "x")
        C(rc == 3 and j["needs"] == ["--accept-one-way=goi_config"], "F3 a pending import: run needs the goi_config door", out[:300])
        s.put("etc/config/gpon", GPON_CONFIG)
        rc, out, err, j = s.ag("run", "--json", "--", "echo", "/w/usr/sbin/config_onu", "update")
        C(rc == 3 and j["needs"] == ["--accept-one-way=goi_config"], "F3 run -- config_onu update: the goi_config door", out[:300])
        # F15 (the user's decision via W1037): the agent cannot change its own access settings
        rc, out, err, j = s.ag("try", "uci:omci_agent.main.idle_off=0", "--json")
        C(rc == 6 and j["code"] == "refused" and "owner" in j["error"] and "idle_off '0'" not in (s.get("etc/config/omci_agent") or ""),
          "F15 try uci:omci_agent.main.idle_off=0: refused, the owner's switch", out[:300])
        for argv in (["uci", "set", "omci_agent.main.idle_off=0"], ["sh", "-c", "echo x >> /etc/config/omci_agent"],
                     ["/etc/init.d/omci_agent", "stop"]):
            rc, out, err, j = s.ag("run", "--json", "--", *argv)
            C(rc == 6 and j["code"] == "refused" and "owner" in j["error"], "F15 run -- %s: refused" % " ".join(argv), out[:300])
    finally:
        s.close()


PE_FAILING = r'''#!/bin/sh
# fw_printenv whose whole-env reads fail at the read numbers listed in /w/pe_fail (one per line), as a read cut by sh()'s
# timeout or a failed fork would: exit 1, no output
E=/w/env.txt
echo "fw_printenv $*" >> /w/calls.log
[ -f $E ] || exit 1
if [ $# -eq 0 ]; then
	n=$(cat /w/pe_n 2>/dev/null || echo 0); n=$((n+1)); echo $n > /w/pe_n
	grep -qx "$n" /w/pe_fail 2>/dev/null && exit 1
	grep -qx "all" /w/pe_fail 2>/dev/null && exit 1
	cat $E; exit 0
fi
for n in "$@"; do
	l=$(grep "^$n=" $E) || { echo "## Error: \"$n\" not defined" >&2; exit 1; }
	echo "$l"
done
'''


def g_envfail(a, C):
    """W1032 F4: a failed env read is UNKNOWN, never "absent" — the run and the try refuse (nothing run, nothing written), the
    revert writes nothing over a value it cannot read; `get env:` says the env cannot be read (not exists false)"""
    s = Sbx(a)
    try:
        env0 = "bootdelay=3\nbootcmd=run flash_flash\ncommitted_image=1\ngoi_config=%s-old\nnSerial=HWTC12345678\n" % CANARY["goi"]
        s.put("env.txt", env0)
        s.put("usr/sbin/fw_printenv", PE_FAILING, 0o755)
        # (probe 5's shape) the 2nd whole-env read of the call fails: before, every variable was saved as created and revert emptied
        # the env; now the run refuses before running
        s.put("pe_n", "0\n")
        s.put("pe_fail", "2\n")
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/sbin/fw_setenv", "agent_x", "1")
        C(rc == 6 and j["code"] == "failed" and "cannot be read" in j["error"] and s.get("env.txt") == env0 and
          not s.exists("etc/omci-ng/agent/old/E1.json"), "F4 run: the env unreadable before -> nothing run, nothing saved", out[:400])
        s.put("pe_fail", "all\n")
        rc, out, err, j = s.ag("try", "env:ipaddr=10.9.9.9", "--json")
        C(rc == 6 and "cannot be read" in j["error"] and s.get("env.txt") == env0 and not s.exists("etc/omci-ng/agent/open.json"),
          "F4 try env: the env unreadable -> refused, nothing written", out[:300])
        rc, out, err, j = s.ag("try", "env:goi_config=x", "--accept-one-way=goi_config", "--json")
        C(rc == 6 and s.get("env.txt") == env0, "F4 try env:goi_config (acknowledged): the env unreadable -> refused", out[:300])
        rc, out, err, j = s.ag("get", "env:nSerial", "--json")
        v0 = (j or {}).get("values", [{}])[0]
        C(v0.get("ok") is False and "cannot be read" in (v0.get("error") or ""), "F4 get env:NAME: unreadable is an error, never "
          "exists false", out[:300])
        # the revert of a kept run while the env cannot be read: revert-failed, nothing written (the env is NOT emptied)
        s.put("pe_fail", "")
        rc, out, err, j = s.ag("run", "--json", "--", "/w/usr/sbin/fw_setenv", "agent_x", "1")
        eid = (j or {}).get("id")
        C(rc == 0 and j["saved"] == ["env:agent_x"], "F4 run (env readable): only what it changed is saved", out[:300])
        env1 = s.get("env.txt")
        s.put("pe_fail", "all\n")
        rc, out, err, j = s.ag("revert", eid or "E1", "--json")
        C(rc == 6 and j["code"] == "revert-failed" and s.get("env.txt") == env1, "F4 revert with the env unreadable: revert-failed, "
          "nothing written", out[:300])
        s.put("pe_fail", "")
        rc, out, err, j = s.ag("revert", eid or "E1", "--json")
        C(rc == 0 and j["code"] == "reverted" and sorted(s.get("env.txt").splitlines()) == sorted(env0.splitlines()),
          "F4 revert once readable: agent_x removed, every other variable kept", out[:300] + s.get("env.txt"))
    finally:
        s.close()


def g_door(a, C):
    """W1032 F5: the HTTP door's time — a write verb through --argv-file still running after the door's wait answers rc 8 code
    running and goes on to its end (record, saved values, lock released); a signal never ends a write verb half-done (probe 3:
    a `try` killed while fw_setenv runs left `applying`, no timer, the lock held)"""
    s = Sbx(a)
    try:
        # (one box command: the door's child must outlive the answer — the box's PID namespace ends with the command)
        s.put("argv", "run\0--json\0--timeout\0" + "30\0--\0sh\0-c\0sleep 6; echo written > /w/marker\0")
        cmd = ("t0=$(date +%s); /usr/sbin/omng agent --argv-file /w/argv </dev/null >/w/out 2>/dev/null; echo rc=$? > /w/rc; "
               "echo took=$(( $(date +%s) - t0 )) >> /w/rc; i=0; while [ ! -s /w/etc/omci-ng/agent/history.jsonl ] && [ $i -lt 40 ]; "
               "do sleep 1; i=$((i+1)); done; sleep 1; ls -d /w/var/run/omci-ng/assist.lock 2>/dev/null && echo LOCK-LEFT")
        r = s.sh(cmd, env={"OMNG_AGENT_DOOR_MS": "2000"}, timeout=180)
        rcl = s.get("rc") or ""
        jo = json.loads(s.get("out") or "{}") if (s.get("out") or "").strip().startswith("{") else {}
        took = int(re.search(r"took=(\d+)", rcl).group(1)) if re.search(r"took=(\d+)", rcl) else 99
        C("rc=8" in rcl and jo.get("code") == "running" and jo.get("rc") == 8 and took <= 4, "F5 the door: a write still running "
          "after its wait answers rc 8 running at once", rcl + (s.get("out") or "")[:300])
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(s.get("marker") == "written\n" and h and h[-1]["kind"] == "run" and h[-1]["rc"] == 0 and "LOCK-LEFT" not in r.stdout,
          "F5 the door: the command went on to its end, its record written, the lock released", r.stdout[-300:])
        # a `try` signalled (TERM) while its fw_setenv runs: it finishes — trial, timer started, lock released
        s.put("usr/sbin/fw_setenv", FAKE_FW_SETENV.replace("E=/w/env.txt\n", "E=/w/env.txt\nsleep 4\n", 1), 0o755)
        s.put("calls.log", "")
        r = s.sh("/usr/sbin/omng agent try env:ipaddr=10.9.9.9 --json >/w/try.out 2>&1 & p=$!; sleep 2; kill -TERM $p; "
                 "kill -HUP $p; wait $p; echo rc=$?; ls -d /w/var/run/omci-ng/assist.lock 2>/dev/null && echo LOCK-LEFT", timeout=180)
        e = journal_ok(s)
        C(e and e["state"] == "trial" and "init start" in s.calls() and "ipaddr=10.9.9.9" in s.get("env.txt") and
          "LOCK-LEFT" not in r.stdout and "rc=0" in r.stdout, "F5 try signalled mid-write: it finished (trial, the timer started, "
          "the lock released)", r.stdout[-300:] + json.dumps(e or {})[:200])
        s.ag("revert")
        # the plugin reads busybox timeout's kill as a timeout (rc 143; coreutils' 124 never came)
        src = open(getattr(a, "rpcd", None) or os.path.join(AGENT, "rpcd/omci.agent")).read()
        C(re.search(r"stopped = rc == 143", src) is not None, "F5 the plugin: rc 143 (busybox timeout's SIGTERM) = code timeout")
    finally:
        s.close()


def g_join(a, C):
    """W1032 F6 (probe 6): a --join whose change fails leaves the trial WITH its timer — the timer does not stop at the join's
    `applying`, and the failure path starts it again"""
    s = Sbx(a)
    try:
        s.put("usr/sbin/fw_setenv", FAKE_FW_SETENV.replace("E=/w/env.txt\n", 'E=/w/env.txt\nsleep 4\n[ "$1" = agent_bad ] && exit 1\n', 1),
              0o755)
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=128", "--json")
        C(rc == 0 and j["id"] == "E1", "F6 E1 on trial", out[:200])
        s.put("calls.log", "")
        cmd = ("cd /; /usr/sbin/omng agent timer & tp=$!; sleep 3; echo timer-alive-before: $(kill -0 $tp && echo yes); "
               "/usr/sbin/omng agent try --join E1 env:agent_bad=1 --json > /w/join.out 2>&1; echo join-rc: $?; sleep 3; "
               "echo timer-alive-after: $(kill -0 $tp 2>/dev/null && echo yes || echo no)")
        r = s.sh(cmd, timeout=180)
        e = journal_ok(s)
        calls = s.calls().splitlines()
        starts_after = [i for i, l in enumerate(calls) if l == "init start"]
        stops = [i for i, l in enumerate(calls) if l == "init stop timer"]
        C("join-rc: 6" in r.stdout and e and e["state"] == "trial" and "timer-alive-after: yes" in r.stdout and
          (not stops or (starts_after and starts_after[-1] > stops[-1])), "F6 the failed join: E1 still on trial, its timer running",
          r.stdout[-300:] + " | " + " / ".join(calls[-8:]))
        C(bool(starts_after), "F6 the failed join's path starts the timer (every write of `trial` is followed by its start)",
          " / ".join(calls[-8:]))
    finally:
        s.close()


def g_privacy(a, C):
    """W1032 F8: a person's free text (revert --why, do --why) never reaches a field kept without consent, the issue draft or a
    log line: it joins the record's note (personal)"""
    s = Sbx(a)
    try:
        s.put("usr/bin/logger", "#!/bin/sh\necho \"logger $*\" >> /w/calls.log\n", 0o755)
        secret = "PLOAMSECRET77 rejected"
        s.ag("try", "uci:gpon.onu.uvlan=11", "--note", "start note")
        rc, out, err, j = s.ag("revert", "--why", secret, "--json")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(rc == 0 and h and h[-1]["why"] is None and secret in (h[-1]["note"] or "") and "start note" in h[-1]["note"],
          "F8 revert --why: the text joins the note, why stays the system's", json.dumps(h[-1:])[:300])
        s.ag("run", "--why", secret, "--", "echo", "x")
        s.ag("do", "reboot", "--why", secret, "--i-understand")
        C(secret not in s.calls(), "F8 no log line and no reboot record carries the text", s.calls()[-400:])
        doc = os.path.join(s.w, "var/run/omci-ng/agent.json")
        r = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal", "--tool", "agent", doc], capture_output=True, text=True)
        C(r.returncode == 0 and secret not in r.stdout and '"agent"' in r.stdout, "F8 agent.json stripped without consent: no text",
          r.stdout[-300:] + r.stderr[-200:])
        s.put("proc/202/comm", "pon_watch\n")
        s.put("var/run/pon_watch.json", json.dumps({"pid": 202, "pack_seq": 1, "pack_agent": 1, "personal": 0}))
        s.put("tmp/pon_report.tgz", b"\x1f\x8b")
        s.put("usr/bin/omci_assist", "#!/bin/sh\ncat <<'EOF'\n%s\nEOF\n" % json.dumps(ASSIST_FAKE), 0o755)
        s.put("usr/libexec/omci-ng/gh_issue", GH_FAKE, 0o755)      # the draft is gh_issue's dry run + the agent's section (W1281)
        s.put("gh_answer", json.dumps(GH_DRY) + "\n")
        s.put("gh_rc", "0\n")
        rc, out, err, j = s.ag("issue", "--symptom", "no service", "--wait", "0", "--json")
        C(rc == 0 and secret not in out and "reverted" in out, "F8 the issue draft: no text", out[:300])
    finally:
        s.close()


def g_runlock(a, C):
    """W1032 F9: run takes the shared lock — a concurrent write answers busy, the lock is kept fresh while a long command runs (the
    60-s stale rule would otherwise hand it to the next caller) and released at its end, two runs at once never share an id, and
    the revert timer waits for a run (a busy close is no failed revert: it never gives up on one)"""
    s = Sbx(a)
    try:
        lock = os.path.join(s.w, "var/run/omci-ng/assist.lock")
        tp = s.box.spawn("/usr/sbin/omng agent run --json --timeout 120 -- sh -c 'while [ ! -e /w/go ]; do sleep 1; done; echo one' "
                         "> /w/r1.out 2>&1", env=s.env())
        C(timer_until(s, lambda: os.path.isdir(lock), 30), "F9 run holds the shared lock while its command runs")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--json")
        C(rc == 4 and j["code"] == "busy" and s.uci("gpon.onu.uvlan") == "10", "F9 a try while a run holds the lock: busy (rc 4)",
          out[:300])
        if os.path.isdir(lock):
            os.utime(lock, (946684800, 946684800))                   # as if held 26 years: the stale rule would take it over
        C(timer_until(s, lambda: os.path.isdir(lock) and os.stat(lock).st_mtime > 1600000000, 25), "F9 the lock kept fresh "
          "while the command runs")
        s.put("go", "")
        C(timer_until(s, lambda: tp.poll() is not None, 60) and not os.path.isdir(lock) and
          (s.jget("r1.out") or {}).get("stdout_tail") == "one\n", "F9 at the command's end: its answer, the lock released",
          (s.get("r1.out") or "")[:300])
        os.unlink(os.path.join(s.w, "go"))
        r = s.sh("/usr/sbin/omng agent run --json -- sh -c 'sleep 2; echo two' > /w/r2.out 2>&1 & p=$!; "
                 "/usr/sbin/omng agent run --json -- echo three > /w/r3.out 2>&1; echo r3=$?; wait $p; echo r2=$?", timeout=180)
        ids = [(s.jget(f) or {}).get("id") for f in ("r1.out", "r2.out", "r3.out")]
        h = [json.loads(x)["id"] for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(None not in ids and len(set(ids)) == 3 and sorted(h) == sorted(ids), "F9 two runs at once: their own ids, one history line "
          "each", "%s %s %s" % (ids, h, r.stdout))
        # the timer and a run: the trial's deadline passes while a run holds the lock — the timer waits, never gives up
        s.ag("try", "uci:gpon.onu.uvlan=11", "--revert-after", "10", "--json")
        rp = s.box.spawn("/usr/sbin/omng agent run --json --timeout 120 -- sh -c 'while [ ! -e /w/go ]; do sleep 1; done' "
                         "> /w/r4.out 2>&1", env=s.env())
        C(timer_until(s, lambda: os.path.isdir(lock), 30), "F9 a second long run holds the lock")
        tt = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        up = 3011
        for _ in range(4):                                         # four busy closes: the old timer gave up after three
            s.uptime(up)
            time.sleep(7)
            up += 6
        alive = tt.poll() is None
        s.put("go", "")
        timer_until(s, lambda: rp.poll() is not None, 60)
        s.uptime(up + 6)
        ok = timer_until(s, lambda: s.uci("gpon.onu.uvlan") == "10" and not s.exists("etc/omci-ng/agent/open.json"), 40)
        hh = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(alive and ok and hh[-1]["by_close"] == "timer", "F9 the timer waited out four busy closes, then reverted at the lock's "
          "release", "alive=%s ok=%s %s" % (alive, ok, json.dumps(hh[-1:])[:200]))
    finally:
        s.close()


def g_bounds(a, C):
    """W1032 F10-F12: a saved record over old/'s bound stays revertible; agent.json carries every journal entry (not the last
    20) within the logger's 64 KiB; the C readers read a journal of any size (the timer, status, the boot step)"""
    s = Sbx(a)
    try:
        big = "x" * 40000
        U = "uci -c /w/etc/config -t /w/tmp/.uci"
        rc, out, err, j = s.ag("run", "--json", "--", "sh", "-c", "printf 'config t s\\n\\toption o %s\\n' > /w/etc/config/bigpkg && %s "
                               "commit" % (big, U))
        eid = (j or {}).get("id")
        C(rc == 0 and j["revertible"] and s.exists("etc/omci-ng/agent/old/%s.json" % eid), "F10 a run's record over 32 KiB: kept, "
          "revertible (it was pruned the moment it was written)", out[:300])
        rc, out, err, j = s.ag("revert", eid or "E1", "--json")
        C(rc == 0 and not s.exists("etc/config/bigpkg"), "F10 its revert removes the file it created", out[:300])
        # F11: every entry of the journal in agent.json
        lines = "".join(json.dumps({"id": "E%d" % (100 + i), "kind": "run", "by": "person", "outcome": "done", "revertible": False,
                                    "rc": 0, "changes": []}) + "\n" for i in range(30))
        s.put("etc/omci-ng/agent/history.jsonl", lines)
        s.ag("run", "--", "echo", "x")
        d = s.jget("var/run/omci-ng/agent.json")
        C(d and len(d["agent"]["history"]) == 31, "F11 agent.json: all 31 journal entries (it carried 20)",
          "%s" % (len((d or {}).get("agent", {}).get("history", [])),))
        fat = "".join(json.dumps({"id": "E%d" % (200 + i), "kind": "experiment", "by": "person", "outcome": "reverted", "why": "y" * 900,
                                  "revertible": False, "changes": []}) + "\n" for i in range(90))
        s.put("etc/omci-ng/agent/history.1.jsonl", fat)
        s.ag("run", "--", "echo", "y")
        raw = s.get("var/run/omci-ng/agent.json") or ""
        d = json.loads(raw) if raw else {}
        hh = d.get("agent", {}).get("history", [])
        C(len(raw) <= 60 * 1024 and hh and hh[-1]["argv"] == "echo y", "F11 agent.json stays within the logger's bound, the newest "
          "entries kept", "%d bytes, last %s" % (len(raw), hh[-1:] and hh[-1].get("argv")))
        s.put("etc/omci-ng/agent/history.1.jsonl", "")
        # W1042 F5: get doc: reads a document of any size (mib.json is 150 KB on a unit); only a missing one is absent
        big_doc = {"schema": "omci-ng/1", "tool": "mib", "pid": 1, "uptime_s": 1, "updated_s": 1,
                   "mib": {"mes": [{"class": 256 + i, "inst": i, "attrs": "a" * 120} for i in range(1100)]}}
        s.put("var/run/omci-ng/mib.json", json.dumps(big_doc))
        rc, out, err, j = s.ag("get", "doc:mib", "--json")
        v0 = (j or {}).get("values", [{}])[0]
        C(os.path.getsize(os.path.join(s.w, "var/run/omci-ng/mib.json")) > 140000 and v0.get("ok") is True and v0.get("exists") is True
          and len(((v0.get("value") or {}).get("mib") or {}).get("mes", [])) == 1100, "F5 get doc:mib (150 KB): exists, read whole "
          "(it answered exists false)", out[:300])
        os.makedirs(os.path.join(s.w, "var/run/omci-ng/broken.json"), exist_ok=True)
        rc, out, err, j = s.ag("get", "doc:broken", "--json")
        v0 = (j or {}).get("values", [{}])[0]
        C(v0.get("ok") is False and v0.get("exists") is True and "cannot be read" in (v0.get("error") or ""), "F5 an unreadable "
          "document says so, never absent", out[:300])
        s.put("var/run/omci-ng/huge.json", "{\"x\":\"%s\"}" % ("z" * (1100 * 1024)))
        rc, out, err, j = s.ag("get", "doc:huge", "--json")
        v0 = (j or {}).get("values", [{}])[0]
        C(v0.get("ok") is False and "larger than 1 MiB" in (v0.get("error") or ""), "F5 a document over 1 MiB: said, never absent",
          out[:300])
        rc, out, err, j = s.ag("get", "doc:nosuch", "--json")
        v0 = (j or {}).get("values", [{}])[0]
        C(v0.get("ok") is True and v0.get("exists") is False, "F5 a missing document: exists false", out[:200])
        # F12: an open journal over 32 KiB — status, the timer and the boot step all read it
        s.put("etc/config/bigopt", "config t 's'\n\toption o '%s'\n" % ("a" * 30000))
        rc, out, err, j = s.ag("try", "uci:bigopt.s.o=" + "b" * 30000, "--json")
        C(rc == 0 and os.path.getsize(os.path.join(s.w, "etc/omci-ng/agent/open.json")) > 32 * 1024, "F12 a trial whose journal is "
          "over 32 KiB", out[:200])
        rc, out, err, j = s.ag("status", "--json")
        C(rc == 0 and (j.get("open") or {}).get("id") == (journal_ok(s) or {}).get("id"), "F12 status reads the big journal",
          out[:300])
        r = s.sh("cd /; /usr/sbin/omng agent timer & tp=$!; sleep 4; echo alive: $(kill -0 $tp 2>/dev/null && echo yes || echo no); "
                 "kill $tp", timeout=120)
        C("alive: yes" in r.stdout, "F12 the timer keeps watching the big journal (it read it as closed and stopped)", r.stdout)
        s.put("proc/sys/kernel/random/boot_id", BOOT2 + "\n")
        s.ag("boot")
        C(not s.exists("etc/omci-ng/agent/open.json") and s.uci("bigopt.s.o") == "a" * 30000 and
          not s.exists("etc/omci-ng/agent/foreign"), "F12 the boot step reverts the big journal (it moved it aside as not JSON)")
    finally:
        s.close()


def g_times(a, C):
    """W1044 O2: a command's / an action's history line carries its REAL start and close, on both clocks (wall s; uptime ms of
    that boot) — they were both stamped at the write, so a run answered `running` over HTTP showed no duration"""
    s = Sbx(a)
    try:
        # (the command moves the test's uptime clock by 10 s while it runs, and takes ~3 s of wall time)
        rc, out, err, j = s.ag("run", "--json", "--", "sh", "-c", "sleep 2; echo '3010.00 100.00' > /w/proc/uptime; sleep 1")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        e = h[-1] if h else {}
        C(rc == 0 and e.get("kind") == "run" and 3 <= e["closed_s"] - e["started_s"] <= 8 and e["started_up_ms"] == 3000000 and
          e["closed_up_ms"] == 3010000 and e["started_boot"] == e["closed_boot"], "run: closed - started = the command's own time "
          "(wall ~3 s, uptime 10 s)", json.dumps(e)[:400])
        s.put("etc/init.d/slowsvc", "#!/bin/sh\nsleep 2; echo '3025.00 100.00' > /w/proc/uptime\n", 0o755)
        rc, out, err, j = s.ag("do", "restart:slowsvc", "--json")
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        e = h[-1] if h else {}
        C(rc == 0 and e.get("action") == "restart:slowsvc" and 2 <= e["closed_s"] - e["started_s"] <= 7 and
          e["started_up_ms"] == 3010000 and e["closed_up_ms"] == 3025000, "do restart: the action's own start and close",
          json.dumps(e)[:400])
    finally:
        s.close()


def g_clock(a, C):
    """W1032 F14: the heartbeat on the monotonic clock — a wall-clock jump (the first NTP sync) does not revert a --heartbeat
    trial; no agent call for S seconds of uptime does"""
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.uvlan=11", "--heartbeat", "30")
        os.utime(os.path.join(s.w, "var/run/omci-ng/agent.beat"), (946684800, 946684800))     # the wall clock jumped ~26 years
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env())
        C(s.box.wait_for("w/var/run/omci-ng/agent.timer.pid", timeout=30), "F14: the timer started")
        seen(s, C, "F14 a wall-clock jump")                # (its first observation starts the heartbeat's count)
        C(s.uci("gpon.onu.uvlan") == "11" and s.exists("etc/omci-ng/agent/open.json"), "F14 a wall-clock jump: no heartbeat revert")
        s.uptime(3040)
        ok = timer_until(s, lambda: s.uci("gpon.onu.uvlan") == "10" and timer_ended(s), 30)
        h = [json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x]
        C(ok and h and "heartbeat" in (h[-1]["why"] or ""), "F14 40 s of uptime with no agent call: the heartbeat revert")
    finally:
        s.close()


def g_costs(a, C):
    """W1024 (W1022 41): dry-run says what a change costs and whether it can get a verdict; a re-registration the OLT cannot
    see (O1, no light) is not counted"""
    s = Sbx(a)
    try:
        mon_put(s, 1, True)
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omci_loid=X1", "--dry-run", "--json")
        k = (j or {}).get("costs") or {}
        C(rc == 0 and k.get("reregistrations") == 2 and k.get("counted") is False and k.get("verdict") == "not-possible" and
          any("no light" in w for w in k.get("why", [])), "dry-run in O1 without light: 2 re-registrations, not counted, no "
          "verdict possible", out[:500])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omci_loid=X1", "--json")
        s.ag("revert")
        st = s.jget("etc/omci-ng/assistant.state") or {}
        C(rc == 0 and not st.get("attempts"), "a credential trial applied and reverted in O1: no attempt counted",
          json.dumps(st)[:300])
        mon_put(s, 5, False)
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omci_loid=X2", "--dry-run", "--json")
        k = (j or {}).get("costs") or {}
        C(rc == 0 and k.get("counted") is True and k.get("verdict") == "possible", "dry-run in O5: counted, a verdict possible",
          out[:400])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omci_loid=X2", "--json")
        s.ag("revert", "--i-understand")                     # (the cool-down: the apply has no verdict yet)
        st = s.jget("etc/omci-ng/assistant.state") or {}
        C(len(st.get("attempts", [])) == 2, "in O5: the apply and the revert both counted", json.dumps(st)[:300])
        # applied in O1, the line back by the revert: the apply is counted at the close, with the undo
        mon_put(s, 1, True)
        s.ag("try", "uci:gpon.onu.omci_loid=X3", "--i-understand")
        mon_put(s, 5, False)
        s.ag("revert", "--i-understand")
        st = s.jget("etc/omci-ng/assistant.state") or {}
        C(len(st.get("attempts", [])) == 4, "applied in O1, reverted in O5: the deferred apply and the undo counted",
          json.dumps(st)[:300])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--dry-run", "--json")
        k = (j or {}).get("costs") or {}
        C(rc == 0 and k.get("reregistrations") == 0 and k.get("counted") is False, "a live change: no re-registration", out[:300])
    finally:
        s.close()



# ===================================================================================================================== TASKS #739 (W1162)
def rec_fixture(a, s, C):
    """Micallan's r660 recording rebuilt as omcid's log in the sandbox: True when it worked"""
    if not os.path.exists(MICALLAN):
        C(False, "the Micallan recording exists", MICALLAN)
        return False
    os.makedirs(os.path.join(s.w, "rec"), exist_ok=True)
    shutil.copy(MICALLAN, os.path.join(s.w, "rec/trace.txt"))
    mk = os.path.join(os.path.dirname(a.omng), "trace_mkring")
    r = subprocess.run(["qemu-mips-static", mk, os.path.join(s.w, "var/run/omci-ng/omci.log"), "text",
                        os.path.join(s.w, "rec/trace.txt"), "00"], env=dict(os.environ, QEMU_CPU="34Kf"),
                       capture_output=True, text=True, timeout=120)
    return C(r.returncode == 0, "trace_mkring rebuilt the recording", r.stderr)


def answer_result(r):
    """an up answer's result as the decoder gives it (null: none)"""
    return r.get("result") if r.get("dir") == "up" else None


def g_tracesel(a, C):
    """TASKS #739 item 2: trace's selection — --class / --action (a number or a name) / --dir / --seq / --to-ms, --last N = the
    newest N matches, --raw (header + bytes, the decoder's own bytes, never masked), --summary (the counts the decoded records
    give), the usage refusals, the reference's out line"""
    s = Sbx(a)
    try:
        if not rec_fixture(a, s, C):
            return
        full, _, _ = trace_all(s)
        C(len(full) > 100, "tracesel: the recording reads (%d records)" % len(full))
        by_seq = {r["seq"]: r for r in full}
        classes = {}
        for r in full:
            if r.get("class") is not None:
                classes[r["class"]] = classes.get(r["class"], 0) + 1
        cls = max((c for c in classes if c not in (2,)), key=lambda c: classes[c])
        rc, out, err, j = s.ag("trace", "--class", str(cls), "--raw", "--since", "0", "--json")
        want = [r["seq"] for r in full if r.get("class") == cls]
        got = [r["seq"] for r in (j or {}).get("records", [])]
        C(rc == 0 and got == want and want, "tracesel: --class %d = every record of that class, both directions, oldest first" % cls,
          "got %d want %d" % (len(got), len(want)))
        C(all(set(r) <= {"seq", "mono_ms", "wall", "dir", "origin", "len", "sent", "secret", "tci", "action", "class", "inst", "hex"}
            and "attrs" not in r for r in j["records"]) and
          all(r["hex"] == by_seq[r["seq"]]["hex"][:2 * r["len"]] for r in j["records"]),
          "tracesel: --raw = the header and the recorded bytes only, byte for byte the decoder's hex", json.dumps(j["records"][:1]))
        rc, out, err, j = s.ag("trace", "--action", "mib_reset", "--dir", "down", "--since", "0", "--json")
        want = [r["seq"] for r in full if r.get("type") == 15 and r["dir"] == "down"]
        C(rc == 0 and [r["seq"] for r in j["records"]] == want and len(want) >= 3,
          "tracesel: --action mib_reset --dir down = the OLT's MIB resets (a name of the decoder)", "%s" % want[:5])
        rc2, _, _, j2 = s.ag("trace", "--action", "15", "--dir", "down", "--since", "0", "--json")
        C(rc2 == 0 and [r["seq"] for r in j2["records"]] == [r["seq"] for r in j["records"]],
          "tracesel: --action 15 = --action mib_reset (a number or a name)")
        rc, out, err, j = s.ag("trace", "--class", str(cls), "--last", "3", "--json")
        C(rc == 0 and [r["seq"] for r in j["records"]] == [r["seq"] for r in full if r.get("class") == cls][-3:],
          "tracesel: --last 3 with a filter = the newest 3 MATCHES", json.dumps([r["seq"] for r in j["records"]]))
        lo, hi = full[10]["seq"], full[40]["seq"]
        rc, out, err, j = s.ag("trace", "--seq", "%d-%d" % (lo, hi), "--json")
        C(rc == 0 and [r["seq"] for r in j["records"]] == [r["seq"] for r in full if lo <= r["seq"] <= hi],
          "tracesel: --seq A-B = exactly those records (no --last 50 cut)", "%d-%d" % (lo, hi))
        rc, out, err, j = s.ag("trace", "--seq", str(lo), "--json")
        C(rc == 0 and [r["seq"] for r in j["records"]] == [lo], "tracesel: --seq N = that record")
        times = sorted({r["mono_ms"] for r in full})
        t0, t1 = times[len(times) // 4], times[len(times) // 2]
        rc, out, err, j = s.ag("trace", "--from-ms", str(t0), "--to-ms", str(t1), "--json")
        C(rc == 0 and [r["seq"] for r in j["records"]] == [r["seq"] for r in full if t0 <= r["mono_ms"] < t1],
          "tracesel: --from-ms A --to-ms B = the records of [A, B)", "%d-%d" % (t0, t1))
        # --summary: the counts the decoded records give
        rc, out, err, j = s.ag("trace", "--summary", "--json")
        sm = (j or {}).get("summary") or {}
        w_res = len([r for r in full if r["dir"] == "down" and r.get("type") == 15 and r.get("ar") and not r.get("ak")])
        w_up = len([r for r in full if r["dir"] == "down" and r.get("type") == 13 and r.get("ar") and not r.get("ak")])
        w_wr = len([r for r in full if r["dir"] == "down" and r.get("type") in (4, 6, 8, 29) and r.get("ar") and not r.get("ak")])
        w_ref = len([r for r in full if answer_result(r) not in (None, 0)])
        C(rc == 0 and sm.get("records") == len(full) and sm.get("olt_mib_resets") == w_res and sm.get("olt_mib_uploads") == w_up and
          sm.get("olt_writes") == w_wr and sm.get("refused") == w_ref and "records" not in j,
          "tracesel: --summary counts = the decoded records' (resets %d, uploads %d, writes %d, refused %d)" % (w_res, w_up, w_wr, w_ref),
          json.dumps({k: v for k, v in sm.items() if k != "rows"}))
        rows = sm.get("rows") or []
        C(sum(x["n"] for x in rows) <= len(full) and rows == sorted(rows, key=lambda x: -x["n"]) and
          sum(x["n"] for x in rows if x["dir"] == "up" and x["result"] not in (None, 0)) == w_ref,
          "tracesel: --summary rows: most frequent first, the refused rows add up to refused", json.dumps(rows[:3]))
        rc, out, err, j = s.ag("trace", "--summary", "--class", str(cls), "--json")
        C(rc == 0 and j["summary"]["records"] == classes[cls], "tracesel: --summary of a selection counts that selection")
        # NEVER MASKED: a record the decoder marks secret keeps its bytes in --raw (the recording holds them in clear)
        sec = [r for r in full if r.get("secret")]
        if sec:
            rc, out, err, j = s.ag("trace", "--seq", str(sec[0]["seq"]), "--raw", "--json")
            C(rc == 0 and j["records"][0]["hex"] == sec[0]["hex"][:2 * sec[0]["len"]] and j["records"][0]["secret"] is True,
              "tracesel: a credential's record in --raw: its bytes as recorded, marked secret, never blanked")
        rc, out, err, j = s.ag("trace", "--seq", str(full[0]["seq"]), "--raw")
        C(rc == 0 and out.startswith("%d " % full[0]["seq"]) and full[0]["hex"][:16] in out, "tracesel: --raw text: one line per record")
        for args, why in ((["--action", "bogus"], "an unknown action"), (["--seq", "9-3"], "a reversed range"),
                          (["--raw", "--summary"], "two outputs"), (["--dir", "sideways"], "a direction"),
                          (["--class", "70000"], "a class over 65535"), (["--from-ms", "900", "--to-ms", "800"], "an empty range")):
            rc, out, err, j = s.ag("trace", *args, "--json")
            C(rc == 2 and j and j["code"] == "usage" and err.strip(), "tracesel: %s -> rc 2 usage, said on stderr" % why, out[:200])
        rv = ref_verb_rcs(ref_parse(open(getattr(a, "guide", None) or GUIDE).read()))
        rc, out, err, j = s.ag("trace", "--summary", "--json")
        rc, out2, err, j2 = s.ag("trace", "--raw", "--last", "5", "--json")
        mem = set(j) | set(j["summary"]) | set(x for r in j2["records"] for x in r)
        mem -= {"ok", "code", "error", "rc", "clock", "rows"}
        C(not (mem - rv["trace"]["out"]), "tracesel: every member --summary / --raw reply is in the reference's out line",
          str(sorted(mem - rv["trace"]["out"])))
    finally:
        s.close()


def svc_put(s, path=None, pid=555):
    sm = json.load(open(path or WACKE_MAP))
    sm["pid"] = pid
    s.put("var/run/omci-ng/service_map.json", json.dumps(sm))
    return sm


# `ubus -S subscribe OBJECT`: one event line once /w/ev.go exists, then quiet; every other call fails (no ubusd)
FAKE_UBUS_SUB = r"""#!/bin/sh
echo "ubus $*" >> /w/calls.log
[ "$1" = "-S" ] && shift
[ "$1" = "subscribe" ] || exit 4
while [ ! -e /w/ev.go ]; do sleep 0.05; done
echo '{"ploam.state":{"state":5,"prev":2}}'
while :; do sleep 1; done
"""


def g_wait(a, C):
    """TASKS #739 item 3: `omng agent wait --until …` — met at once, a timeout = rc 9 with the reading, provisioned / delivered[:S]
    from the running omcid's Service Map, EVENT-DRIVEN (a ubus subscription wakes it well before its poll) with the poll as the
    fallback, the HTTP door's 25-s bound, usage refusals, the reference's out line"""
    s = Sbx(a)
    try:
        mon_put(s, 5, False)
        rc, out, err, j = s.ag("wait", "--until", "O5", "--timeout", "0", "--json")
        C(rc == 0 and j and j["code"] == "met" and j["until"] == [{"cond": "O5", "holds": True}] and j["line"]["ploam"] == 5,
          "wait: O5 holds -> met at once (rc 0)", out[:300])
        mon_put(s, 2, False)
        rc, out, err, j = s.ag("wait", "--until", "O5", "--timeout", "1", "--json")
        C(rc == 9 and j and j["code"] == "timeout" and j["ok"] is False and j["line"]["ploam"] == 2 and 900 <= j["waited_ms"] < 3000
          and err.strip(), "wait: O5 not reached -> rc 9 timeout after --timeout, the last reading, said on stderr", out[:300] + err)
        rc, out, err, j = s.ag("wait", "--until", "provisioned", "--timeout", "0", "--json")
        C(rc == 9 and j["line"]["service_map"] is None and j["line"]["provisioned"] is False,
          "wait: no Service Map -> not provisioned", out[:300])
        sm = svc_put(s)
        inet = [v for v in sm["services"] if not v.get("mc") and v.get("role") != "broadcast" and not v.get("absent_uni")]
        dl = [v for v in inet if v.get("delivered") == "yes"]
        rc, out, err, j = s.ag("wait", "--until", "provisioned,delivered", "--timeout", "0", "--json")
        C((rc == 0) == bool(inet and dl) and j["line"]["internet_services"] == len(inet) and j["line"]["delivered"] == len(dl) and
          j["line"]["service_map"] == "current", "wait: provisioned / delivered = the map's internet services (%d) and those "
          "delivered (%d)" % (len(inet), len(dl)), out[:400])
        if dl:
            rc, out, err, j = s.ag("wait", "--until", "delivered:" + dl[0]["id"], "--timeout", "0", "--json")
            C(rc == 0, "wait: delivered:ID of a delivered service holds", out[:200])
        purposes = {v.get("purpose") for v in sm["services"]}
        miss = next(p for p in ("voice", "management", "tv", "internet") if p not in purposes or
                    not any(v.get("purpose") == p and v.get("delivered") == "yes" for v in sm["services"]))
        rc, out, err, j = s.ag("wait", "--until", "delivered:" + miss, "--timeout", "0", "--json")
        C(rc == 9 and j["until"][0] == {"cond": "delivered:" + miss, "holds": False},
          "wait: delivered:%s (no delivered service of that purpose) does not hold" % miss, out[:200])
        svc_put(s, pid=999)
        rc, out, err, j = s.ag("wait", "--until", "provisioned", "--timeout", "0", "--json")
        C(rc == 9 and j["line"]["service_map"] is None, "wait: the map of an omcid that is not running is not read", out[:200])
        svc_put(s)
        # event-driven: the subscription's event wakes it ~1 s in; without it the poll (every 2 s with a subscription) would
        mon_put(s, 2, False)
        s.put("bin/ubus", FAKE_UBUS_SUB, 0o755)
        later = json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101, "monitor": {"ploam": {"state": 5, "previous": 2},
                                                                                               "optic": {"los": False}}})
        s.put("later.json", later)
        r = s.sh("( sleep 1; cp /w/later.json /w/var/run/omci-ng/monitor.json; touch /w/ev.go ) & "
                 "/usr/sbin/omng agent wait --until O5 --timeout 10 --json", timeout=60)
        j = json.loads(r.stdout) if r.stdout.strip().startswith("{") else {}
        C(r.returncode == 0 and j.get("source") == "events" and j["wakeups"]["events"] >= 1 and 900 <= j["waited_ms"] < 1700,
          "wait: woken by the ubus event (~1 s), not by its 2-s poll", r.stdout[:400] + r.stderr[-200:])
        C("ubus -S subscribe omci_ngd" in s.calls() and "ubus -S subscribe omcid" in s.calls(),
          "wait: it subscribes to omci_ngd and omcid", s.calls()[-300:])
        r = s.sh("ps | grep -c '[s]ubscribe'", timeout=30)
        C(r.stdout.strip() == "0", "wait: no subscriber child left behind", r.stdout)
        # the fallback: no ubus at all -> polled every second
        os.unlink(os.path.join(s.w, "bin/ubus"))
        os.unlink(os.path.join(s.w, "ev.go"))
        mon_put(s, 2, False)
        r = s.sh("( sleep 1; cp /w/later.json /w/var/run/omci-ng/monitor.json ) & "
                 "/usr/sbin/omng agent wait --until O5 --timeout 10 --json", timeout=60)
        j = json.loads(r.stdout) if r.stdout.strip().startswith("{") else {}
        C(r.returncode == 0 and j.get("source") == "poll" and j["wakeups"]["events"] == 0 and 900 <= j["waited_ms"] < 2600,
          "wait: no ubus -> the documents polled (source poll)", r.stdout[:400])
        # the HTTP door: --timeout at most 25
        s.put("argv", "wait\0--json\0--until\0O5\0--timeout\00030\0")
        r = s.sh("/usr/sbin/omng agent --argv-file /w/argv", timeout=60)
        j = json.loads(r.stdout) if r.stdout.strip().startswith("{") else {}
        C(r.returncode == 2 and j.get("code") == "usage" and "25" in j.get("error", ""), "wait: over HTTP --timeout > 25 refused (rc 2)",
          r.stdout[:300])
        for args, why in ((["--timeout", "1"], "no --until"), (["--until", "O6"], "an unknown condition"),
                          (["--until", "delivered:a b"], "a service word with a space")):
            rc, out, err, j = s.ag("wait", *args, "--json")
            C(rc == 2 and j and j["code"] == "usage", "wait: %s -> rc 2 usage" % why, out[:200])
        rv = ref_verb_rcs(ref_parse(open(getattr(a, "guide", None) or GUIDE).read()))
        rc, out, err, j = s.ag("wait", "--until", "O5", "--timeout", "0", "--json")
        mem = (set(j) | set(j["line"]) | set(j["wakeups"]) | set(x for u in j["until"] for x in u)) - {"ok", "code", "error", "rc", "clock",
                                                                                                        "services"}
        C(not (mem - rv["wait"]["out"]), "wait: every member it replies is in the reference's out line",
          str(sorted(mem - rv["wait"]["out"])))
    finally:
        s.close()


def keys_effects():
    """gpon_keys.h's (key -> effect) read here, independently of the program (tools/gpon_keys_src.py, the table's source reader)"""
    import gpon_keys_src
    return {r["key"]: r["effect"] for r in gpon_keys_src.read(os.path.join(NG, "src/common/gpon_keys.h"))}


def g_dryrun(a, C):
    """TASKS #739 item 5: try --dry-run shows the diff and each change's EFFECT CLASS (live · re-registration · reboot), read from
    the option registry; nothing written; values in clear on the API (the user, 2026-11-07), still hidden in history"""
    s = Sbx(a)
    try:
        KE = keys_effects()
        C(KE.get("gpon.onu.omcc_version") == "reregister" and KE.get("gpon.onu.uvlan") == "live" and
          KE.get("gpon.onu.failsafe_delay") == "next_boot", "dryrun: the registry's effects read (omcc_version, uvlan, failsafe_delay)")
        cfg0 = s.get("etc/config/gpon")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=128", "uci:gpon.onu.uvlan=12", "uci:gpon.onu.failsafe_delay=30",
                               "env:bootdelay=5", "--dry-run", "--json")
        ch = {c["target"]: c for c in (j or {}).get("changes", [])}
        C(rc == 0 and j["code"] == "dry-run" and ch["uci:gpon.onu.omcc_version"]["class"] == "re-registration" and
          ch["uci:gpon.onu.uvlan"]["class"] == "live" and ch["uci:gpon.onu.failsafe_delay"]["class"] == "reboot" and
          ch["env:bootdelay"]["class"] == "reboot", "dryrun: class per change = the registry's effect (re-registration, live, "
          "reboot, a U-Boot variable reboot)", json.dumps({k: v.get("class") for k, v in ch.items()}))
        C(j["diff"] == ["uci:gpon.onu.omcc_version: 160 -> 128 [re-registration]", "uci:gpon.onu.uvlan: 10 -> 12 [live]",
                        "uci:gpon.onu.failsafe_delay: (absent) -> 30 [reboot]", "env:bootdelay: 3 -> 5 [reboot]"],
          "dryrun: the diff, one line per change: old -> new [class]", json.dumps(j.get("diff")))
        C(j["effects"] == {"re-registration": ["uci:gpon.onu.omcc_version"], "live": ["uci:gpon.onu.uvlan"],
                           "reboot": ["uci:gpon.onu.failsafe_delay", "env:bootdelay"]}, "dryrun: effects = the targets per class",
          json.dumps(j.get("effects")))
        C(s.get("etc/config/gpon") == cfg0 and "bootdelay=3" in s.get("env.txt") and not s.exists("etc/omci-ng/agent/open.json"),
          "dryrun: nothing written (config, env, journal)")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.zz_invented=1", "--dry-run", "--json")
        C(rc == 0 and j["changes"][0]["class"] == "none", "dryrun: an option no program reads = class none", out[:300])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.ploam_password=%s" % CANARY["ploam"], "--dry-run", "--json")
        c0 = (j or {}).get("changes", [{}])[0]
        C(rc == 0 and c0.get("to") == CANARY["ploam"] and c0.get("class") == "re-registration",
          "dryrun: a credential's new value in clear on the API, class re-registration", out[:300])
        rc, out, err, _ = s.ag("try", "uci:gpon.onu.uvlan=12", "--dry-run")
        C(rc == 0 and "[live: live]" in out, "dryrun (text): each change shows its class and effect", out[:300])
        # applied: the reply in clear, history still hidden
        rc, out, err, j = s.ag("try", "uci:gpon.onu.ploam_password=%s" % CANARY["ploam"], "--i-understand", "--json")
        C(rc == 0 and j["changes"][0]["to"] == CANARY["ploam"] and j["changes"][0]["class"] == "re-registration",
          "dryrun: the applied reply in clear too", out[:300])
        s.ag("revert", "--i-understand")
        h = s.get("etc/omci-ng/agent/history.jsonl") or ""
        C(h and CANARY["ploam"] not in h and "(hidden)" in h, "dryrun: history keeps the credential hidden")
    finally:
        s.close()


def g_profiletry(a, C):
    """W1195 (W1189 §1.7), W1334 §5.6: try profile:NAME — gpon.onu.persona=NAME alone, one trial; the trial's
    report: what the OLT did before vs after it (the recording's counts and the line), in the close's reply and in history +
    agent.json; a device the library lacks refused by the option validator naming its devices; no library readable: only auto /
    generic; a bad name rc 2"""
    s, env = profile_sbx(a)
    try:
        s.put("var/run/omci-ng/persona.json", json.dumps(PERSONA_DOC))
        if not rec_fixture(a, s, C):
            return
        full, _, _ = trace_all(s)
        resets = [r["mono_ms"] for r in full if r["dir"] == "down" and r.get("type") == 15 and r.get("ar")]
        mid = resets[len(resets) // 2] + 1
        s.uptime(mid / 1000.0)
        before = uci_state(s)
        rc, out, err, j = s.ag("try", "profile:zte_f601", "--json", env=env)
        b = (j or {}).get("olt_before") or {}
        bw = (b.get("from_ms") or 0, b.get("to_ms") or 0)
        tg = [c["target"] for c in (j or {}).get("changes", [])]
        C(rc == 0 and j and j["code"] == "applied" and s.uci("gpon.onu.persona") == "zte_f601" and
          [l for l in uci_state(s) if not l.startswith("gpon.onu.persona=")] ==
          [l for l in before if not l.startswith("gpon.onu.persona=")] and s.uci("gpon.onu.uvlan") == "10" and
          tg == ["uci:gpon.onu.persona"] and "omcid --library-names" in s.calls() and "\nprofile " not in "\n" + s.calls(),
          "profiletry: profile:NAME = the base NAME alone (every other option kept, the applet not asked), the delivery kept; "
          "NAME judged by the option validator (the library's devices)",
          out[:400] + err[-300:])
        C(j and j["changes"][0]["class"] == "re-registration", "profiletry: the base change re-registers",
          json.dumps((j or {}).get("changes"))[:300])
        wb = len([t for t in resets if bw[0] <= t < bw[1]])
        C(abs(bw[1] - mid) <= 10 and bw[1] - bw[0] == 300000 and b.get("mib_resets") == wb and b.get("ploam") is None,
          "profiletry: before = the trial's length (300 s) ending at the apply: the OLT's MIB resets there (%d)" % wb, json.dumps(b)[:400])
        end = full[-1]["mono_ms"] + 1
        s.uptime(end / 1000.0)
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        o = (j or {}).get("olt") or {}
        aw = ((o.get("after") or {}).get("from_ms") or 0, (o.get("after") or {}).get("to_ms") or 0)
        wa = len([t for t in resets if aw[0] <= t < aw[1]])
        C(rc == 0 and uci_state(s) == before and aw[0] == bw[1] and abs(aw[1] - end) <= 10 and
          o.get("after", {}).get("mib_resets") == wa and wa > 0 and
          o.get("before", {}).get("mib_resets") == wb and ("MIB resets %d -> %d" % (wb, wa)) in (o.get("says") or ""),
          "profiletry: the revert restores every option and reports the OLT before vs after (resets %d -> %d)" % (wb, wa),
          out[:600] + err[-300:])
        hl = [json.loads(l) for l in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if l.strip()]
        doc = s.jget("var/run/omci-ng/agent.json") or {}
        dh = ((doc.get("agent") or {}).get("history") or [{}])[-1]
        C(hl and hl[-1].get("olt", {}).get("says") == o.get("says") and dh.get("olt", {}).get("after", {}).get("mib_resets") == wa,
          "profiletry: history and agent.json carry the report", json.dumps(dh.get("olt"))[:300])
        r = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal", "--tool", "agent",
                            os.path.join(s.w, "var/run/omci-ng/agent.json")], capture_output=True, text=True)
        C(r.returncode == 0, "profiletry: agent.json with the report passes the schema", r.stdout[-400:] + r.stderr[-300:])
        # an installed model: the base alone too (the OMCC version kept)
        s.put("etc/omci-ng/models/x_kept.json", '{"format":3,"device":{"name":"x_kept","label":"Kept"}}\n')
        before = uci_state(s)
        rc, out, err, j = s.ag("try", "profile:x_kept", "--i-understand", "--json", env=env)
        tg = [c["target"] for c in (j or {}).get("changes", [])]
        C(rc == 0 and j and s.uci("gpon.onu.persona") == "x_kept" and s.uci("gpon.onu.omcc_version") == "160" and
          tg == ["uci:gpon.onu.persona"],
          "profiletry: profile:x_NAME = the base alone (the OMCC version kept)",
          out[:500] + err[-300:])
        rc, out, err, j = s.ag("revert", "--i-understand", "--json", env=env)
        C(rc == 0 and uci_state(s) == before, "profiletry: its revert restores every option", out[:300])
        rc, out, err, j = s.ag("try", "profile:x_gone", "--i-understand", "--json", env=env)
        C(rc == 6 and j and j["code"] == "refused" and "x_gone" in j.get("error", "") and uci_state(s) == before,
          "profiletry: an installed model that is not installed: the option validator's refusal, nothing written", out[:300])
        os.unlink(os.path.join(s.w, "etc/omci-ng/models/x_kept.json"))
        rc, out, err, j = s.ag("try", "profile:nokia_x", "--i-understand", "--json", env=env)
        C(rc == 6 and j["code"] == "refused" and "zte_f601" in j["error"] and uci_state(s) == before,
          "profiletry: a device the library lacks is refused, naming the library's devices; nothing written", out[:300])
        rc, out, err, j = s.ag("try", "profile:Bad-Name", "--json", env=env)
        C(rc == 2, "profiletry: a malformed name -> rc 2", out[:200])
        s.put("omcid.down", "")
        rc, out, err, j = s.ag("try", "profile:fgw6", "--i-understand", "--json", env=env)
        C(rc == 6 and "no persona library could be read" in (j or {}).get("error", "") and uci_state(s) == before,
          "profiletry: the library's devices unreadable -> only auto / generic: refused, nothing written", out[:300])
    finally:
        s.close()


SFP_DOC = {"schema": "omci-ng/1", "tool": "sfp_i2c", "pid": 102, "sfp_i2c": {"ddm": {"raw": [0, 0, 0, 0, 100], "temp_c": 41.25,
                                                                                    "vcc_v": 3.29, "bias_ma": 11.5, "tx_mw": 2.0,
                                                                                    "rx_mw": 0.01}}, "uptime_s": 1, "updated_s": 1}


def g_monitor(a, C):
    """TASKS #739 item 7 (sandbox): telemetry answers while the agent API is off, touches no heartbeat and reports the documents'
    values; monitor_key on / rotate / token / off make, replace and revoke the read-only login omci-monitor (rpcd section, its
    0600 key, the sessions ended), refused through the HTTP door; status shows the switch, never the key; the reference's topic"""
    s = Sbx(a, enabled=False)
    try:
        mon_put(s, 5, False)
        s.put("proc/102/comm", "sfp_i2c\n")
        s.put("var/run/omci-ng/sfp_i2c.json", json.dumps(SFP_DOC))
        # W1184: omcid's two documents (W1408) — omcid.json with the OLT's OLT-G attributes, persona.json with the serial's
        # vendor code (omcid's own cut; W1195: persona version 2 — serial_maker_code, base.by)
        od = {"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "omcid": {"olt": {"known": True, "vendor_id": "HWTC",
              "equipment_id": "MA5800-X7", "version": "10", "set_mono_ms": 9000}}, "uptime_s": 1, "updated_s": 1}
        pd = json.loads(json.dumps(PERSONA_DOC))
        s.put("var/run/omci-ng/omcid.json", json.dumps(od))
        s.put("var/run/omci-ng/persona.json", json.dumps(pd))
        s.put("etc/peterpon_release", 'PETERPON_NAME="Peter-Pon"\nPETERPON_REVISION="r680"\nPETERPON_BUILD_DATE="2026-11-09"\n')
        sm = svc_put(s)
        s.put("bin/ubus", FAKE_UBUS_LIVE, 0o755)
        R = live_ring(30, ["uni.rx_kbps", "uni.tx_kbps", "uni.link", "uni.speed_mbps", "gtc.bip_ps", "optic.laser_c100", "soc.die_c100"])
        R["m"]["optic.laser_c100"][-1] = 4985                      # 49.85 C -> 49.9 (half away from zero)
        R["m"]["soc.die_c100"][-1] = 5585
        GTOT = {"t_ms": 2995000, "since_ms": 20000, "reads": 595, "restored": False, "driver_resets": 0, "bip": 7,
                "hec_corrected": 3, "hec_uncorrected": 1, "fec_corrected_bytes": 4800000123, "fec_corrected_codewords": 17000001,
                "fec_uncorrectable_codewords": 2}
        R["gtc_totals"] = GTOT
        s.put("live_ring.json", json.dumps(R))
        rc, out, err, j = s.ag("telemetry", "--json")
        C(rc == 0 and j and j["code"] == "telemetry", "telemetry: answers while the agent API is off", out[:300] + err)
        C(not s.exists("var/run/omci-ng/agent.beat"), "telemetry: no heartbeat (it never keeps the agent API on)")
        C(j["pon"]["state"] == 5 and j["pon"]["state_name"] == "O5" and j["pon"]["o5"] is True and j["pon"]["los"] is False,
          "telemetry: pon from the monitor", json.dumps(j["pon"]))
        C(j["optic"]["rx_dbm"] == -20.0 and j["optic"]["rx_source"] == "sfp_i2c" and j["optic"]["tx_dbm"] == 3.0 and
          j["optic"]["temp_c"] in (41.2, 41.3), "telemetry: the DDM levels (rx -20.0 dBm, tx 3.0 dBm)",
          json.dumps(j["optic"]))
        last = {k: v[-1] for k, v in R["m"].items()}
        C(j["minute"]["t_ms"] == R["t"][-1] and j["minute"]["m"] == last and j["link"] == {"up": bool(last["uni.link"]),
          "speed_mbps": last["uni.speed_mbps"]}, "telemetry: the newest minute sample, the link from it", json.dumps(j["minute"])[:300])
        inet = [v for v in sm["services"] if not v.get("mc") and v.get("role") != "broadcast" and not v.get("absent_uni")]
        C(j["services"]["internet"] == len(inet) and len(j["services"]["list"]) == len(sm["services"]) and
          j["persona"]["device"] == PERSONA_V2["name"] and j["persona"]["family"] == PERSONA_V2["family"]["name"] and
          "stack" not in j["persona"] and j["persona"]["chosen_by"] == "auto",
          "telemetry: services from the map, the persona (chosen_by auto: base.by identity)",
          json.dumps(j["services"])[:300])
        # W1184: what a monitoring tool needs without a root login — versioned shape, the boot, the build, both temperatures, the
        # error counters as totals since boot (omci_ngd's gtc_totals as they are), the OLT's version and equipment id
        u = j.get("unit") or {}
        C(j.get("telemetry_version") == 3 and u.get("revision") == "r680" and u.get("build_date") == "2026-11-09" and
          u.get("boot") == BOOT1[:8] and u.get("uptime_s") == 3000 and u.get("die_temp_c") == 55.9,
          "telemetry: telemetry_version 3; unit revision, build date, boot (8 hex), the module's uptime, the die temperature",
          json.dumps(u))
        C(j["optic"].get("laser_temp_c") == 49.9, "telemetry: the laser temperature from the minute sample (C, 1 decimal)",
          json.dumps(j["optic"]))
        e = j.get("errors") or {}
        C(e.get("boot") == BOOT1[:8] and e.get("t_ms") == GTOT["t_ms"] and e.get("age_s") == 5 and isinstance(e.get("wall"), (str, type(None)))
          and all(e.get(k) == GTOT[k] for k in ("bip", "hec_corrected", "hec_uncorrected", "fec_corrected_bytes",
                                                 "fec_corrected_codewords", "fec_uncorrectable_codewords")),
          "telemetry: errors = omci_ngd's totals since boot as they are (64-bit values included), with their boot and age",
          json.dumps(e))
        C(j["omcid"].get("olt_vendor") == "HWTC" and j["omcid"].get("olt_version") == "10" and
          j["omcid"].get("olt_equipment_id") == "MA5800-X7", "telemetry: the OLT's vendor, version and equipment id",
          json.dumps(j["omcid"]))
        # the serial's vendor code ONLY: never the serial (the env holds HWTC12345678), the PLOAM password, the LOID, a MAC
        C(u.get("serial_vendor") == PERSONA_V2["serial_maker_code"] and "12345678" not in out and not [v for v in CANARY.values() if v in out],
          "telemetry: serial_vendor is the 4-letter code; no serial, no credential canary anywhere in the reply", out[:400])
        rc, out2, err, j2 = s.ag("telemetry")
        C(rc == 0 and "errors.bip 7" in out2 and ("unit.serial_vendor \"%s\"" % PERSONA_V2["serial_maker_code"]) in out2 and "12345678" not in out2,
          "telemetry (text): the counters and the vendor code, never the serial", out2[:600])
        rv = ref_verb_rcs(ref_parse(open(getattr(a, "guide", None) or GUIDE).read()))
        mem = set(j)
        for k in ("unit", "pon", "optic", "link", "errors", "services", "omcid", "persona"):
            mem |= set(j[k])
        mem |= set(j["minute"]) - {"m"}
        mem -= {"ok", "code", "error", "rc", "clock", "list"}
        C(not (mem - rv["telemetry"]["out"]), "telemetry: every member is in the reference's out line",
          str(sorted(mem - rv["telemetry"]["out"])))
        rc, out, err, _ = s.ag("telemetry")
        C(rc == 0 and "pon.state 5" in out and "optic.rx_dbm -20.0" in out, "telemetry (text): one line per value", out[:300])
        # W1184: a vendor-code field that holds more than a vendor code (the full serial) never leaves: null
        pd["persona"]["serial_maker_code"] = "HWTC12345678"
        pd["persona"]["base"]["by"] = "owner"
        s.put("var/run/omci-ng/persona.json", json.dumps(pd))
        rc, out, err, j = s.ag("telemetry", "--json")
        C(rc == 0 and j["unit"]["serial_vendor"] is None and "12345678" not in out and j["persona"]["chosen_by"] == "owner",
          "telemetry: a vendor-code field holding the whole serial gives null (the serial never leaves)", out[:300])
        # no totals from omci_ngd (an older omci_ngd, or none read yet): the same members, null; no laser / die reading: null
        del R["gtc_totals"]
        R["m"]["optic.laser_c100"][-1] = None
        del R["m"]["soc.die_c100"]
        s.put("live_ring.json", json.dumps(R))
        rc, out, err, j = s.ag("telemetry", "--json")
        e = (j or {}).get("errors") or {}
        C(rc == 0 and sorted(e) == sorted(["boot", "t_ms", "wall", "age_s", "bip", "hec_corrected", "hec_uncorrected",
                                           "fec_corrected_bytes", "fec_corrected_codewords", "fec_uncorrectable_codewords"]) and
          e["boot"] == BOOT1[:8] and all(e[k] is None for k in e if k != "boot") and j["optic"]["laser_temp_c"] is None and
          j["unit"]["die_temp_c"] is None, "telemetry: without omci_ngd's totals every errors member is null (the shape stays)",
          json.dumps(e) + json.dumps(j.get("unit")))
        # omcid not running: its document is not read (no OLT values, no vendor code)
        s.omcid(False)
        rc, out, err, j = s.ag("telemetry", "--json")
        C(rc == 0 and j["unit"]["serial_vendor"] is None and j["omcid"]["olt_version"] is None and
          j["omcid"]["olt_equipment_id"] is None and j["omcid"]["running"] is False,
          "telemetry: omcid not running -> no OLT values and no vendor code from a stale document", out[:300])
        s.omcid(True)
        # the switch
        s.put("etc/config/rpcd", RPCD_CONFIG)
        s.put("bin/ubus", FAKE_UBUS, 0o755)
        s.put("sessions.jsonl", sessions_line(SID_ROOT, "root") + sessions_line(SID_AGENT, "omci-monitor"))
        rc, out, err, j = s.ag("monitor_key", "--json")
        C(rc == 0 and j["code"] == "off" and j["token"] is None and not s.exists("etc/omci_monitor.token"), "monitor_key: off by default")
        s.put("argv", "monitor_key\0--json\0on\0")
        r = s.sh("/usr/sbin/omng agent --argv-file /w/argv", timeout=60)
        C(r.returncode == 6 and '"owner-only"' in r.stdout and s.uci("omci_agent.main.monitor") in (None, "0"),
          "monitor_key: refused through the HTTP door (owner-only), nothing switched", r.stdout[:300])
        rc, out, err, j = s.ag("monitor_key", "on", "--json")
        tf = s.get("etc/omci_monitor.token") or ""
        tok, hsh = (tf.split("\n") + ["", ""])[:2]
        mode = os.stat(os.path.join(s.w, "etc/omci_monitor.token")).st_mode & 0o777 if tf else None
        logins = rpcd_logins(s.get("etc/config/rpcd"))
        mine = [(n, d) for n, d in logins if d.get("username") == "omci-monitor"]
        C(rc == 0 and j["code"] == "on" and j["token"] == tok and re.fullmatch(r"[0-9a-f]{32}", tok) and mode == 0o600 and
          s.uci("omci_agent.main.monitor") == "1", "monitor_key on: the switch 1, a 32-hex key in a 0600 file, printed", out[:300])
        C(len(mine) == 1 and mine[0][0] == "omci_monitor" and mine[0][1].get("password") == hsh and openssl_crypt(tok, hsh) == hsh and
          mine[0][1].get("read") == ["omci-monitor-token"] and "write" not in mine[0][1] and
          not [d for n, d in logins if d.get("username") == "omci-agent"],
          "monitor_key on: ONE login omci-monitor (its crypt hash, read omci-monitor-token, NO write list); the agent's login "
          "not made (its switch is off)", s.get("etc/config/rpcd"))
        rc, out, err, j = s.ag("status", "--json")
        C(rc == 0 and j["monitor"] == {"enabled": True, "user": "omci-monitor", "ready": True, "object": "omci.monitor"} and
          tok not in out, "status: the monitoring key on and ready, never the key", out[:400])
        rc, out, err, j = s.ag("auth", "--json")
        C(rc == 0 and j["monitor"]["on"] is True and j["monitor"]["changed"] is False and (s.get("etc/omci_monitor.token") or "")
          .startswith(tok), "auth: the monitoring key kept as it is", out[:300])
        rc, out, err, j = s.ag("monitor_key", "token", "--json")
        C(rc == 0 and j["token"] == tok, "monitor_key token: the key")
        s.put("sessions.jsonl", sessions_line(SID_ROOT, "root") + sessions_line(SID_AGENT, "omci-monitor"))
        rc, out, err, j = s.ag("monitor_key", "rotate", "--json")
        tok2 = (s.get("etc/omci_monitor.token") or "").split("\n")[0]
        C(rc == 0 and j["new_token"] is True and tok2 != tok and j["token"] == tok2 and j["sessions_ended"] == 1 and
          SID_AGENT not in (s.get("sessions.jsonl") or "") and SID_ROOT in (s.get("sessions.jsonl") or ""),
          "monitor_key rotate: a new key, the old key's session ended, root's kept", out[:300])
        s.put("sessions.jsonl", sessions_line(SID_ROOT, "root") + sessions_line(SID_AGENT, "omci-monitor"))
        rc, out, err, j = s.ag("monitor_key", "off", "--json")
        C(rc == 0 and j["code"] == "off" and not s.exists("etc/omci_monitor.token") and s.uci("omci_agent.main.monitor") == "0" and
          not [d for n, d in rpcd_logins(s.get("etc/config/rpcd")) if d.get("username") == "omci-monitor"] and
          SID_AGENT not in (s.get("sessions.jsonl") or ""), "monitor_key off: revoked — login, key and session gone", out[:300])
        rc, out, err, j = s.ag("monitor_key", "rotate", "--json")
        C(rc == 7, "monitor_key rotate while off -> rc 7", out[:200])
        T = ref_parse(open(getattr(a, "guide", None) or GUIDE).read())
        tl = "\n".join(T.get("monitor", []))
        C("omci-monitor" in tl and "omci.monitor" in tl and "curl" in tl and "command_line" in tl,
          "reference: the monitor topic (login, the call, curl, Home Assistant)")
    finally:
        s.close()


def g_monitorlogin(a, C):
    """TASKS #739 item 7 against the IMAGE's real rpcd + ubusd (this tree's ACL + plugin): the monitoring key logs in as
    omci-monitor; its session may call omci.monitor telemetry and NOT ONE other method of any object the box's rpcd serves (every
    `ubus -v list` method asked through rpcd's own ACL check), no uci config read or write, no file read / write / exec; a real
    call of omci.monitor telemetry answers; switched off -> its session destroyed, the key refused. Positive control: the agent's
    own login reaches omci.agent through the same check"""
    acl = getattr(a, "acl", None) or os.path.join(AGENT, "rpcd/omci-agent.json")
    plugin = getattr(a, "rpcd", None) or os.path.join(AGENT, "rpcd/omci.agent")
    box = ImageBox(a.rootfs, extra_binds=[(a.omng, "/usr/sbin/omng"), (acl, "/usr/share/rpcd/acl.d/omci-agent.json"),
                                          (plugin, "/usr/share/rpcd/ucode/omci.agent")], work=a.work)
    try:
        for rel, text in (("etc/config/rpcd", RPCD_CONFIG),
                          ("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n\toption monitor '1'\n")):
            p = box.p(rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w").write(text)
        start_ubusd(box)
        script = r'''
/sbin/rpcd -s /var/run/ubus/ubus.sock -t 30 & i=0
while ! ubus -t 1 list omci.monitor >/dev/null 2>&1 && [ $i -lt 60 ]; do sleep 1; i=$((i+1)); done
/usr/sbin/omng agent auth --json >/dev/null; echo "AUTH=$?"
MT=$(head -n1 /etc/omci_monitor.token); AT=$(head -n1 /etc/omci_agent.token)
login() { ubus call session login "{\"username\":\"$1\",\"password\":\"$2\",\"timeout\":3600}" | jsonfilter -e @.ubus_rpc_session; }
acc() { ubus call session access "{\"ubus_rpc_session\":\"$1\",\"scope\":\"$2\",\"object\":\"$3\",\"function\":\"$4\"}" | jsonfilter -e @.access; }
# (one session at a time: in the box rpcd's session ids repeat — no kernel randomness there — so the control's session is
# destroyed before the monitoring login)
AS=$(login omci-agent "$AT"); echo "AS=$AS"; echo "ACTRL=$(acc $AS ubus omci.agent state)"; echo "ACTRLM=$(acc $AS ubus omci.monitor telemetry)"
ubus call session destroy "{\"ubus_rpc_session\":\"$AS\"}"
MS=$(login omci-monitor "$MT"); echo "MS=$MS"; echo "MSELF=$(ubus call session list "{\"ubus_rpc_session\":\"$MS\"}" | jsonfilter -e @.data.username)"
ubus -v list > /tmp/objs
obj=
while IFS= read -r l; do
  case "$l" in
  "'"*) obj=$(echo "$l" | sed "s/^'\([^']*\)'.*/\1/");;
  *'"'*':'*) m=$(echo "$l" | sed 's/^[[:space:]]*"\([^"]*\)".*/\1/'); echo "ACC $obj $m $(acc $MS ubus $obj $m)";;
  esac
done < /tmp/objs
for c in $(ubus call uci configs | jsonfilter -e '@.configs[*]'); do
  echo "UCI $c read $(acc $MS uci $c read)"; echo "UCI $c write $(acc $MS uci $c write)"; done
for f in / /etc/config/rpcd /etc/omci_monitor.token /usr/sbin/omng; do
  for fn in read write exec list; do echo "FILE $f $fn $(acc $MS file $f $fn)"; done; done
ubus call omci.monitor telemetry > /tmp/tel 2>&1; echo "TEL_RC=$?"; jsonfilter -i /tmp/tel -e @.code
uci set omci_agent.main.monitor=0; uci commit omci_agent; /usr/sbin/omng agent auth --json >/dev/null; echo "AUTH2=$?"
echo "LEFT=$(ubus call session list | grep -c omci-monitor)"
ubus call session login "{\"username\":\"omci-monitor\",\"password\":\"$MT\"}" >/dev/null 2>&1; echo "LOGIN2=$?"
'''
        r = box.run(script, timeout=600)
        o = r.stdout
        kv = dict(l.split("=", 1) for l in o.splitlines() if re.match(r"^[A-Z_0-9]+=", l))
        C(kv.get("AUTH") == "0" and re.fullmatch(r"[0-9a-f]{32}", kv.get("MS", "")) and re.fullmatch(r"[0-9a-f]{32}", kv.get("AS", "")),
          "monitorlogin: the key logs in as omci-monitor (and the agent's token as omci-agent)", o[-1500:] + r.stderr[-600:])
        acc = [l.split() for l in o.splitlines() if l.startswith("ACC ")]
        granted = [(x[1], x[2]) for x in acc if len(x) == 4 and x[3] == "true"]
        objs = {x[1] for x in acc}
        C(len(acc) >= 30 and {"omci.agent", "omci.monitor", "session", "uci"} <= objs and
          all(len(x) == 4 and x[3] in ("true", "false") for x in acc),
          "monitorlogin: every method of every object (%d methods, %d objects) asked through rpcd's check" % (len(acc), len(objs)),
          o[-800:])
        C(granted == [("omci.monitor", "telemetry")], "monitorlogin: the monitoring session may call omci.monitor telemetry and "
          "NOTHING else (no write method, no other read)", str(granted))
        ucil = [l.split() for l in o.splitlines() if l.startswith("UCI ")]
        filel = [l.split() for l in o.splitlines() if l.startswith("FILE ")]
        C(len(ucil) >= 4 and all(x[3] == "false" for x in ucil) and len(filel) == 16 and all(x[3] == "false" for x in filel),
          "monitorlogin: no uci config readable or writable, no file read / write / exec / list", str([x for x in ucil + filel if
                                                                                                         x[3] != "false"]))
        C(kv.get("ACTRL") == "true" and kv.get("ACTRLM") == "false" and kv.get("MSELF") == "omci-monitor",
          "monitorlogin: positive control — the agent's login passes the same check for omci.agent state (and not for "
          "omci.monitor); the checked session is omci-monitor's", o[-300:])
        C(kv.get("TEL_RC") == "0" and "telemetry" in o.split("TEL_RC=0", 1)[-1][:40], "monitorlogin: omci.monitor telemetry answers",
          o[-400:])
        C(kv.get("AUTH2") == "0" and kv.get("LEFT") == "0" and kv.get("LOGIN2") not in (None, "0"),
          "monitorlogin: switched off -> the session destroyed, the key refused", o[-400:])
    finally:
        box.close()


# W1334 part R4: THE SWITCH GATES THE API'S CALLERS, NEVER THE MODULE'S OWN PROGRAMS. The Connection assistant's identity fix, as
# the page runs it (rpcd -> fixes.uc apply / undo in process -> this journal, run directly), with agent access OFF (the product's
# default) and ON: the same plan, record, attempt rule, refusals and undo, member by member. Known gap (the part's STOP): the OLT
# report's line readings (olt_before / olt.after: trace --summary and wait, readers behind the API's door) — compared apart.
MOD_UC = r"""'use strict';
const fs = require('fs');
const F = loadfile('/w/assist/fixes.uc')();
const c = json(fs.readfile('/w/mcase.json'));
const r = (c.verb == 'apply') ? F.apply(c.id, { root: '/w', doc: c.doc, values: c.values, i_understand: c.ack }) :
	F.undo(c.id, { root: '/w' });
print(sprintf('%J\n', r));
"""
MOD_GOLDEN = os.path.join(NG, "src/assist/test/golden/stalled_trace.json")
MOD_FIX, MOD_OPT, MOD_VALUE = "id.olt_checks_identity", "gpon.onu.persona", "generic"
# the members that differ by nature, never by the switch: the clocks, the journal's salted fingerprint (a new salt per record)
MOD_CLOCK = {"started_s", "closed_s", "time_s", "unit", "updated_s", "uptime_s"}


def mod_norm(v, drop=()):
    if isinstance(v, dict):
        return {k: mod_norm(x, drop) for k, x in v.items() if k not in MOD_CLOCK and k not in drop}
    if isinstance(v, list):
        return [mod_norm(x, drop) for x in v]
    return v


def mod_case(s, case):
    s.put("mcase.json", json.dumps(case))
    r = s.sh("ucode /w/usr/share/omci-ng/mcase.uc")
    try:
        return json.loads(r.stdout), r.stderr
    except ValueError:
        return {"_raw": (r.stdout + r.stderr)[-400:]}, r.stderr


def mod_run(a, enabled):
    """one box, agent access on or off: the assistant's identity fix applied (the page's confirm), applied again with no
    acknowledgement while that trial is open and after its undo (the attempt rule), `omng agent off`, the owner's undo. -> the
    record of every step"""
    s = Sbx(a, enabled=enabled)
    rec = {}
    try:
        s.put("usr/sbin/config_onu", FAKE_CONFIG_ONU.replace("key_check)\n", "keys)\n\texec /usr/sbin/omng config_onu keys;;\nkey_check)\n", 1), 0o755)
        s.put("usr/share/omci-ng/mcase.uc", MOD_UC)
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))
        doc = json.load(open(MOD_GOLDEN))
        f = [x for x in doc["findings"] if x["id"].startswith(MOD_FIX)][0]
        case = {"verb": "apply", "id": f["id"], "doc": doc, "values": {"persona": MOD_VALUE}, "ack": True}
        rec["apply"], rec["apply_stderr"] = mod_case(s, case)
        rec["value_on_trial"] = s.uci(MOD_OPT)
        rec["open"] = s.jget("etc/omci-ng/agent/open.json")
        rec["attempts_after_apply"] = (s.jget("etc/omci-ng/assistant.state") or {}).get("attempts")
        rec["again_open"], _ = mod_case(s, dict(case, ack=False))
        rc, out, err, j = s.ag("off", "--json")
        rec["off"] = {"rc": rc, "reply": j, "stderr": err}
        rec["open_after_off"] = s.jget("etc/omci-ng/agent/open.json")
        rec["value_after_off"] = s.uci(MOD_OPT)
        rec["undo"], rec["undo_stderr"] = mod_case(s, {"verb": "undo", "id": f["id"]})
        rec["value_end"] = s.uci(MOD_OPT)
        rec["history"] = [json.loads(l) for l in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if l.strip()]
        rec["attempts_end"] = (s.jget("etc/omci-ng/assistant.state") or {}).get("attempts")
        rec["again_undone"], _ = mod_case(s, dict(case, ack=False))
        rec["open_end"] = s.jget("etc/omci-ng/agent/open.json")
        rec["beat"] = s.exists("var/run/omci-ng/agent.beat")
        aj = (s.jget("var/run/omci-ng/agent.json") or {}).get("agent") or {}
        rec["agent_json_history"] = aj.get("history")
    finally:
        s.close()
    return rec


def g_moduleoff(a, C):
    """W1334 part R4: the module's own trial (the Connection assistant's identity fix through this journal) is the same with agent
    access off and on; `off` reverts only the API's trial; a credential the module's own journal call writes is one, off as on"""
    off, on = mod_run(a, False), mod_run(a, True)
    o, n = off["open"] or {}, on["open"] or {}
    ch = (n.get("changes") or [{}])[0]
    # the control: with the API on the option's facts are the table's (else the comparison below proves nothing)
    C(on["apply"].get("code") == "applied" and on["apply"].get("mode") == "trial" and ch.get("effect") == "reregister" and
      ch.get("owner") == "omcid" and len(on["attempts_after_apply"] or []) == 1,
      "moduleoff: the control — API on: the identity fix on trial, its change re-registers (omcid's), the attempt counted",
      json.dumps({"apply": on["apply"], "change": ch, "attempts": on["attempts_after_apply"]})[:500])
    # THE RECORD, member by member (the OLT report's line readings apart: the part's STOP)
    for k in ("apply", "apply_stderr", "value_on_trial", "again_open", "open_after_off", "value_after_off", "undo", "undo_stderr",
              "value_end", "again_undone", "open_end"):
        C(mod_norm(off[k], ("olt_before", "olt")) == mod_norm(on[k], ("olt_before", "olt")),
          "moduleoff: %s — the same with agent access off and on" % k,
          "OFF %s | ON %s" % (json.dumps(mod_norm(off[k], ("olt_before",)))[:400], json.dumps(mod_norm(on[k], ("olt_before",)))[:400]))
    C(mod_norm(o, ("olt_before",)) == mod_norm(n, ("olt_before",)) and o.get("via") == "module",
      "moduleoff: the open record (every change's effect, owner, judge, credential flag; via module) — the same off and on",
      "OFF %s | ON %s" % (json.dumps(mod_norm(o, ("olt_before",)))[:500], json.dumps(mod_norm(n, ("olt_before",)))[:500]))
    for k in ("attempts_after_apply", "attempts_end"):
        C(mod_norm(off[k]) == mod_norm(on[k]) and off[k], "moduleoff: %s — the attempt rule's record the same off and on" % k,
          "OFF %r | ON %r" % (off[k], on[k]))
    hn = [mod_norm(h, ("olt",)) for h in on["history"]]
    C([mod_norm(h, ("olt",)) for h in off["history"]] == hn and len(hn) == 1 and hn[0].get("by_close") == "person",
      "moduleoff: the history (one experiment, closed by the owner's undo) — the same off and on", json.dumps(off["history"])[:500])
    # the rails with the API off: an apply needing the owner's acknowledgement is refused without it (the trial open; then the
    # cool-down after the undo), the owner's undo restores, nothing is printed on the page's stderr
    C(off["again_open"].get("code") == "already-applied" and off["again_undone"].get("code") == "attempt-limit" and
      off["value_end"] is None and off["undo"].get("code") == "undone" and not off["apply_stderr"].strip(),
      "moduleoff: API off — applied again: refused while on trial, held by the cool-down without the acknowledgement after the "
      "undo; the undo restores; nothing printed on stderr",
      json.dumps({k: off[k] for k in ("again_open", "again_undone", "value_end", "apply_stderr")})[:500])
    # `off` (the switch going off, the init script's reload while off): the module's own trial is not the API's
    C(off["off"]["rc"] == 0 and (off["off"]["reply"] or {}).get("code") == "nothing-open" and off["open_after_off"] and
      off["value_after_off"] == MOD_VALUE, "moduleoff: omng agent off leaves the assistant's open trial open (not the API's)",
      json.dumps(off["off"])[:300])
    C(on["off"]["rc"] == 6 and "switched on" in on["off"]["stderr"], "moduleoff: omng agent off while the API is on: refused, "
      "as before", json.dumps(on["off"])[:300])
    # the OLT report's `says` — true of what happened (agent access off, closed by the owner's undo)
    so = ((off["history"] or [{}])[0].get("olt") or {}).get("says") or ""
    C(so.startswith("agent access was off when the change closed") and "switching" not in so,
      "moduleoff: API off — the report says agent access was off, never that the switch closed it", so)
    C(off["beat"] is False, "moduleoff: API off — the journal's own reads touch no heartbeat")
    # the API's own trial: switching off still reverts it (via api: the door sets it, never the caller)
    s = Sbx(a)
    try:
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--json")
        e = s.jget("etc/omci-ng/agent/open.json") or {}
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        rc2, out2, err2, j2 = s.ag("off", "--json")
        h = [json.loads(l) for l in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if l.strip()]
        C(rc == 0 and e.get("via") == "api" and rc2 == 0 and (j2 or {}).get("code") == "reverted" and s.uci("gpon.onu.uvlan") == "10"
          and h and h[-1].get("by_close") == "switch" and "closed by switching agent access off" in ((h[-1].get("olt") or {}).get("says") or ""),
          "moduleoff: the API's trial (via api) is reverted by the switch going off, closed by switch", json.dumps([e.get("via"), j2])[:400])
        # a credential the module's own program writes through the journal (run directly, as fixes.uc and omng profile do), the
        # API off: treated as one — its value in no record
        rc3, out3, err3 = (lambda r: (r.returncode, r.stdout, r.stderr))(s.sh(
            "ucode /w/agentlib/agent.uc try uci:gpon.onu.ploam_password=%s --i-understand --json" % CANARY["ploam"]))
        e = s.jget("etc/omci-ng/agent/open.json") or {}
        c0 = (e.get("changes") or [{}])[0]
        s.sh("ucode /w/agentlib/agent.uc revert --i-understand --json")
        txt = (s.get("etc/omci-ng/agent/history.jsonl") or "") + (s.get("var/run/omci-ng/agent.json") or "")
        C(rc3 == 0 and c0.get("credential") is True and c0.get("judge") == "credential" and e.get("via") == "module" and
          CANARY["ploam"] not in txt, "moduleoff: API off — the module's own credential trial: a credential (judge credential), "
          "its value in no history or agent.json", json.dumps({"rc": rc3, "change": {k: c0.get(k) for k in ("credential", "judge")},
                                                                   "via": e.get("via"), "err": err3[-200:]}))
    finally:
        s.close()
    mod_services(a, C)
    mod_attribution(a, C)


# W1334 part R4b: a stateful procd — /w/svc/NAME holds running|stopped, /etc/init.d/NAME start|stop writes it, `ubus call service
# list` prints it; /w/ubus.down = procd does not answer (the init scripts still exist)
MOD_UBUS = r"""#!/bin/sh
echo "ubus $*" >> /w/calls.log
[ -f /w/ubus.down ] && exit 4
[ "$1" = "-t" ] && shift 2
case "$1 $2 $3" in
"call service list")
	printf '{'; sep=
	for f in /w/svc/*; do n=${f##*/}; r=false; [ "$(cat $f)" = running ] && r=true
		printf '%s"%s":{"instances":{"instance1":{"running":%s,"command":["/usr/sbin/%s"]}}}' "$sep" "$n" "$r" "$n"; sep=,; done
	printf '}\n'; exit 0;;
esac
exit 4
"""
MOD_INIT = "#!/bin/sh\necho \"init.d/%s $*\" >> /w/calls.log\ncase \"$1\" in start) echo running > /w/svc/%s;; stop) echo stopped > /w/svc/%s;; esac\n"


def mod_svc_case(a, svc, want, closer, down=False):
    """an API trial `service:svc=want` (svca stopped, svcb running before it); then the API switched off and the revert with the
    API's door closed — `off` (the switch going off) or `boot` (a reboot nobody announced); down = procd does not answer at the
    revert. -> {after: the service's state, reply, history's last line, stderr}"""
    s = Sbx(a)
    try:
        s.put("bin/ubus", MOD_UBUS, 0o755)
        for n, st in (("svca", "stopped"), ("svcb", "running")):
            s.put("svc/" + n, st + "\n")
            s.put("etc/init.d/" + n, MOD_INIT % (n, n, n), 0o755)
        rc, out, err, j = s.ag("try", "service:%s=%s" % (svc, want), "--json")
        on_trial = (s.get("svc/" + svc) or "").strip()
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        if down:
            s.put("ubus.down", "")
        if closer == "off":
            rc2, out2, err2, j2 = s.ag("off", "--json")
        else:
            s.put("proc/sys/kernel/random/boot_id", "11111111-2222-3333-4444-555555555555\n")
            rc2, out2, err2, j2 = s.ag("boot")
        h = [json.loads(l) for l in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if l.strip()]
        return {"try": (j or {}).get("code"), "on_trial": on_trial, "after": (s.get("svc/" + svc) or "").strip(), "reply": j2,
                "last": h[-1] if h else None, "stderr": err2}
    finally:
        s.close()


def mod_services(a, C):
    """W1334 part R4b: a service change's revert with the API's door CLOSED — the state is read from procd's home (config_onu
    service_state, the reader `get service:` answers with), never through the door; a state that could not be read is never a state"""
    for svc, want, before in (("svca", "running", "stopped"), ("svcb", "stopped", "running")):
        for closer in ("off", "boot"):
            r = mod_svc_case(a, svc, want, closer)
            ch = ((r["last"] or {}).get("changes") or [{}])[0]
            rs = ((r["reply"] or {}).get("restored") or [{}])[0] if closer == "off" else {}
            C(r["try"] == "applied" and r["on_trial"] == want and r["after"] == before and ch.get("outcome") == "restored" and
              (r["last"] or {}).get("by_close") == ("switch" if closer == "off" else "boot") and
              (closer != "off" or (rs.get("from") == want and rs.get("to") == before and "why" not in rs)) and
              "switched off" not in r["stderr"],
              "moduleoff: service:%s=%s, then the %s with the API's door closed: procd READ (from %s), the service %s again" %
              (svc, want, closer, want, before), json.dumps(r)[:600])
    # procd does not answer at the revert: never "stopped" — put back to the trial's recorded prior state, and said so
    r = mod_svc_case(a, "svca", "running", "off", down=True)
    rs = ((r["reply"] or {}).get("restored") or [{}])[0]
    C(r["on_trial"] == "running" and r["after"] == "stopped" and rs.get("from") is None and rs.get("to") == "stopped" and
      "could not be read" in (rs.get("why") or "") and "procd did not answer" in (rs.get("why") or ""),
      "moduleoff: procd silent at the switch's revert: the service the trial started stopped again, by its recorded prior state, "
      "and the reply says the state could not be read", json.dumps(r)[:600])


def mod_attribution(a, C):
    """W1334 part R4b: who made a journal trial, by its `via` — the assistant's own trial is the assistant's (the attempt list's
    `by`, the page's applied fixes); an API trial whose note copies the assistant's is the agent's, never on the page's list"""
    view_uc = ("'use strict';\nconst F = loadfile('/w/assist/fixes.uc')();\nconst d = F.D.run({ root: '/w', no_trace: true });\n"
               "print(sprintf('%J\\n', { applied_fixes: d.applied_fixes, attempts: F.attempt_list(F.D.paths('/w')) }));\n")
    got = {}
    for who in ("module", "api"):
        s = Sbx(a)
        try:
            s.put("usr/sbin/config_onu", FAKE_CONFIG_ONU.replace("key_check)\n", "keys)\n\texec /usr/sbin/omng config_onu keys;;\nkey_check)\n", 1), 0o755)
            s.put("usr/share/omci-ng/mcase.uc", MOD_UC)
            s.put("usr/share/omci-ng/view.uc", view_uc)
            s.put("proc/101/comm", "monitor\n")
            s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
                  "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))
            doc = json.load(open(MOD_GOLDEN))
            f = [x for x in doc["findings"] if x["id"].startswith(MOD_FIX)][0]
            if who == "module":
                mod_case(s, {"verb": "apply", "id": f["id"], "doc": doc, "values": {"persona": MOD_VALUE}, "ack": True})
            else:
                s.ag("try", "uci:gpon.onu.persona=" + MOD_VALUE, "--note", "Connection assistant: %s (%s)" % (f["id"], f["code"]),
                     "--json")
            r = s.sh("ucode /w/usr/share/omci-ng/view.uc")
            try:
                got[who] = json.loads(r.stdout)
            except ValueError:
                got[who] = {"_raw": (r.stdout + r.stderr)[-300:]}
        finally:
            s.close()
    m, p = got["module"], got["api"]
    C([x.get("id") for x in m.get("applied_fixes") or []] == [MOD_FIX] and [x.get("by") for x in m.get("attempts") or []] == ["assistant"],
      "moduleoff: the assistant's trial — on the page's applied fixes, its attempt by assistant", json.dumps(m)[:400])
    C(not (p.get("applied_fixes") or []) and [x.get("by") for x in p.get("attempts") or []] == ["agent"],
      "moduleoff: an API trial with the assistant's note — not the assistant's fix, its attempt by agent", json.dumps(p)[:400])


# ===================================================================================================================== R5
# W1334 part R5 (the second reader's R-2): A CREDENTIAL'S VALUE IS NEVER RECORDED UNRECOGNISED. The option facts are read in
# batches of at most 64 (config_onu key_facts' cap); a try whose facts are unread for any option is REFUSED by name before anything
# is written or recorded. The value is then looked for EVERYWHERE in the box but the stores that ARE the setting (/etc/config, the
# uci staging dir, the fake env) and the journal's own restore copies (open.json, old/E<n>.json: 0600, flash, never collected —
# an undo needs them): never in history.jsonl, agent.json, a stripped report (either consent mode), any other file.
CRED_STORES = ("etc/config/", "tmp/.uci", "env.txt", "env.txt.new", "calls.log", "etc/omci-ng/agent/open.json",
               "etc/omci-ng/agent/old/")


def cred_nowhere(s, value):
    """-> the files of the box (under /w) holding value, but the setting's stores and the journal's restore copies"""
    hits = []
    for root, _d, files in os.walk(s.w):
        for f in files:
            p = os.path.join(root, f)
            rel = os.path.relpath(p, s.w)
            if rel.startswith(CRED_STORES) or rel.startswith("proc/") or os.path.islink(p):
                continue
            try:
                if value.encode() in open(p, "rb").read():
                    hits.append(rel)
            except OSError:
                pass
    return hits


def cred_report(s, value):
    """agent.json through THE stripper, without and with the owner's consent -> [consent modes that kept the value]"""
    doc = os.path.join(s.w, "var/run/omci-ng/agent.json")
    if not os.path.exists(doc):
        return []
    out = []
    for keep in (False, True):
        r = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal"] + (["--keep-personal"] if keep else []) +
                           ["--tool", "agent", doc], capture_output=True, text=True)
        if value in r.stdout:
            out.append("consent" if keep else "no consent")
    return out


def cred_box(a, enabled, fail=None):
    """a sandbox; fail = how `config_onu key_facts` fails: 'whole' (exit 1) · 'batch:NAME' (exit 1 for the batch naming NAME) ·
    'slow' (no answer within the journal's 30 s)"""
    s = Sbx(a, enabled=enabled)
    kf = {None: "\tshift; exec /usr/sbin/omng config_onu key_facts \"$@\";;",
          "whole": "\texit 1;;",
          "slow": "\tsleep 40; exit 0;;"}
    if fail and fail.startswith("batch:"):
        body = "\tcase \" $* \" in *\" %s \"*) exit 1;; esac\n\tshift; exec /usr/sbin/omng config_onu key_facts \"$@\";;" % fail[6:]
    else:
        body = kf[fail]
    s.put("usr/sbin/config_onu", FAKE_CONFIG_ONU.replace("\tshift; exec /usr/sbin/omng config_onu key_facts \"$@\";;", body, 1), 0o755)
    return s


def cred_try(s, words, door):
    """one try (through the API's door, or the journal run directly as the module's programs run it) -> (rc, reply)"""
    if door:
        rc, out, err, j = s.ag("try", *words, "--i-understand", "--json")
        return rc, j or {}
    p = s.sh("ucode /w/agentlib/agent.uc try " + " ".join(shlex.quote(w) for w in words) + " --i-understand --json")
    try:
        return p.returncode, json.loads(p.stdout)
    except ValueError:
        return p.returncode, {"_raw": (p.stdout + p.stderr)[-300:]}


def cred_revert(s, door):
    if door:
        s.ag("revert", "--i-understand", "--json")
    else:
        s.sh("ucode /w/agentlib/agent.uc revert --i-understand --json")


def g_credfail(a, C):
    """W1334 part R5 (R-2): the option facts in batches; a try with unread facts refused by name; a credential's value nowhere"""
    pw = CANARY["ploam"]
    # APPLIED: the facts read in batches — n options, the credential first / last / alone; each credential class; on / off
    applied = [("64 options, the PLOAM password last, API door", 63, "last", "uci:gpon.onu.ploam_password=" + pw, pw, True, True),
               ("65 options, the PLOAM password last, API door", 64, "last", "uci:gpon.onu.ploam_password=" + pw, pw, True, True),
               ("200 options, the PLOAM password first, the module, API off", 199, "first", "uci:gpon.onu.ploam_password=" + pw, pw,
                False, False),
               ("the PLOAM password alone, the module, API off", 0, "alone", "uci:gpon.onu.ploam_password=" + pw, pw, False, False),
               ("the serial alone, the module, API on", 0, "alone", "uci:gpon.onu.nSerial=" + CANARY["serial"], CANARY["serial"], True,
                False),
               ("the LOID alone, API door", 0, "alone", "uci:gpon.onu.omci_loid=" + CANARY["loid"], CANARY["loid"], True, True),
               ("the LOID password alone, the module, API off", 0, "alone", "uci:gpon.onu.omci_lpwd=" + CANARY["lpwd"], CANARY["lpwd"],
                False, False),
               ("the env PLOAM password, API door", 0, "alone", "env:nPassword=" + "3" + pw, "3" + pw, True, True)]
    for what, n, at, cw, val, en, door in applied:
        s = cred_box(a, en)
        try:
            fill = ["uci:gpon.onu.zz%03d=1" % i for i in range(n)]
            words = [cw] + fill if at == "first" else fill + [cw]
            rc, j = cred_try(s, words, door)
            e = s.jget("etc/omci-ng/agent/open.json") or {}
            c = [x for x in e.get("changes") or [] if x.get("target") == cw.split("=")[0]]
            calls = len([l for l in s.calls().splitlines() if "key_facts" in l])
            want_calls = (n // 64 + 1) if cw.startswith("uci:") else ((n + 63) // 64)
            C(rc == 0 and j.get("code") == "applied" and c and c[0].get("credential") is True and calls == want_calls,
              "credfail: %s — applied, the option table read in %d call(s), the change a credential" % (what, want_calls),
              json.dumps({"rc": rc, "code": j.get("code"), "error": j.get("error"), "calls": calls, "c": c[:1]})[:400])
            open_hits = cred_nowhere(s, val)
            cred_revert(s, door)
            C(not open_hits and not cred_nowhere(s, val) and not cred_report(s, val),
              "credfail: %s — the value nowhere (open and after the revert), no report keeps it" % what,
              json.dumps([open_hits, cred_nowhere(s, val), cred_report(s, val)]))
        finally:
            s.close()
    # REFUSED: the facts not read — whole, one batch of three, no answer in time; through the door and the module; API on / off
    refused = [("the facts read fails whole, the PLOAM password alone, the module, API off", "whole", 0, False, False),
               ("the facts read fails whole, API door", "whole", 5, True, True),
               ("the second batch of 130 options fails, the credential in the FIRST", "batch:gpon.onu.zz100", 129, True, True),
               ("the first batch fails, the credential in a later one", "batch:gpon.onu.zz000", 129, False, False),
               ("the facts read gives no answer in 30 s", "slow", 0, False, False)]
    for what, fail, n, en, door in refused:
        s = cred_box(a, en, fail)
        try:
            before = s.uci("gpon.onu.ploam_password")
            fill = ["uci:gpon.onu.zz%03d=1" % i for i in range(n)]
            words = (["uci:gpon.onu.ploam_password=" + pw] + fill) if "FIRST" in what else (fill + ["uci:gpon.onu.ploam_password=" + pw])
            rc, j = cred_try(s, words, door)
            C(rc == 6 and j.get("code") == "refused" and "the option table could not be read for " in (j.get("error") or "") and
              ": nothing was changed" in j["error"] and s.uci("gpon.onu.ploam_password") == before and
              not s.exists("etc/omci-ng/agent/open.json") and not s.exists("etc/omci-ng/agent/history.jsonl") and
              not cred_nowhere(s, pw), "credfail: %s — refused by name, nothing written or recorded, the value nowhere" % what,
              json.dumps({"rc": rc, "code": j.get("code"), "error": (j.get("error") or "")[:200], "hits": cred_nowhere(s, pw)}))
        finally:
            s.close()
    # the assistant's identity fix (the page's path) with the facts read failing: refused, nothing written
    s = cred_box(a, False, "whole")
    try:
        s.put("usr/sbin/config_onu", s.get("usr/sbin/config_onu").replace("key_check)\n", "keys)\n\texec /usr/sbin/omng config_onu keys;;\nkey_check)\n", 1), 0o755)
        s.put("usr/share/omci-ng/mcase.uc", MOD_UC)
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))
        doc = json.load(open(MOD_GOLDEN))
        f = [x for x in doc["findings"] if x["id"].startswith(MOD_FIX)][0]
        r, _ = mod_case(s, {"verb": "apply", "id": f["id"], "doc": doc, "values": {"persona": MOD_VALUE}, "ack": True})
        C(r.get("ok") is False and "the option table could not be read for gpon.onu.persona" in (r.get("error") or "") and
          s.uci(MOD_OPT) is None and not s.exists("etc/omci-ng/agent/open.json"),
          "credfail: the assistant's identity fix with the facts read failing — refused by the journal's words, nothing written", r)
    finally:
        s.close()

def jsonl_lines(text):
    """every line of text that is a JSON object; any other line as {"_line": it} (a check then sees it, never an exception)"""
    out = []
    for l in (text or "").splitlines():
        if not l.strip():
            continue
        try:
            out.append(json.loads(l))
        except ValueError:
            out.append({"_line": l})
    return out


# ---------------------------------------------------------------------------------------------- W1440 part TU: the bounded trial
# the init script of a bounded trial's sandbox: `start` starts the revert timer IN THE CALLER'S BOX (the scene runs in one
# box.spawn, so the try, the timer, the collector the timer starts and the timer's close share one PID namespace, as on the unit)
FAKE_INIT_TIMER = r'''#!/bin/sh
echo "init $*" >> /w/calls.log
[ "$1" = start ] || exit 0
p=$(cat /w/var/run/omci-ng/agent.timer.pid 2>/dev/null)
[ -n "$p" ] && [ -e /proc/$p/cmdline ] && exit 0
/usr/sbin/omng agent timer </dev/null >>/w/timer.log 2>&1 &
exit 0
'''
# the logger as the collector meets it: --plan-dump = a plan with every read the collector must never pass on mixed in; --once =
# what it was handed is recorded (argv, the plan file), then a snapshot file — or, with /w/pw_hang, a process that ignores the
# timeout's TERM and never ends (a collector stuck in an item)
FAKE_PON_WATCH = r'''#!/bin/sh
case " $* " in
*" --plan-dump "*)
	printf 'core onu ploamsg\ncore reg 0xBDC00108\nslow onu gpegcg 0 0 0\nslow reg 0xBDC002F4\nslow reg 0xBDC002F8\n'
	printf 'slow reg 0xBDC0010C\nslow reg 0xbdc00110\nslow proc-onu gtc\nslow proc-onu gtc_clear\nslow proc-onu ictrlg_table\n'
	printf 'slow onu gtcag\nslow proc-onu tcont_grant\nchange onu vig\nchange proc-onu ictrlg_table\nlatch onu gtcag\n'
	printf 'slow proc-optic status\n'
	exit 0;;
esac
echo "$*" > /w/pw_argv
plan=; out=; prev=
for x in "$@"; do [ "$prev" = -P ] && plan=$x; prev=$x; out=$x; done
[ -n "$plan" ] && cp "$plan" /w/pw_plan_seen
touch /w/pw_started
if [ -f /w/pw_hang ]; then trap '' TERM; while :; do touch /w/pw_tick; sleep 1; done; fi
echo "HEALTH PLOAM=1 (fake snapshot)" > "$out"
exit 0
'''
FAKE_LOGREAD = r'''#!/bin/sh
echo "Mon Dec  1 10:00:00 2026 daemon.info earlier: a line from before the trial"
echo "Mon Dec  1 10:00:01 2026 user.notice omng_agent: experiment E1 started: uci:gpon.onu.omcc_version"
echo "Mon Dec  1 10:00:02 2026 daemon.info after: a line of the trial"
'''
BOUNDED_GPON = GPON_CONFIG.replace("\tlist tvlan '2:41'\n", "\tlist tvlan '2:41'\n\tlist tvlan '5:45'\n")
# ONE experiment of every kind of change: a value set, an option unset, a list item removed + one added, an absent option set
BOUNDED_CHANGES = ["uci:gpon.onu.omcc_version=161", "uci:gpon.onu.uvlan=", "uci:gpon.onu.tvlan-=2:41", "uci:gpon.onu.tvlan+=3:42",
                   "uci:gpon.onu.vendor_id=ALCL"]


def uci_parse(text):
    """an independent reader of a UCI file (never libuci): [(type, name, {option: value | [items]})] in file order — options
    unordered (a revert re-adds a removed option at its section's end, as any UCI write does), list items in order"""
    secs, cur = [], None
    for ln in text.splitlines():
        w = shlex.split(ln, comments=True)
        if not w:
            continue
        if w[0] == "config":
            cur = (w[1], w[2] if len(w) > 2 else None, {})
            secs.append(cur)
        elif w[0] == "option" and cur is not None:
            cur[2][w[1]] = w[2] if len(w) > 2 else ""
        elif w[0] == "list" and cur is not None:
            cur[2].setdefault(w[1], [])
            cur[2][w[1]].append(w[2] if len(w) > 2 else "")
    return secs


def bsbx(a, init_timer=True):
    """a bounded trial's sandbox: the timer-starting init, the logger and logread stand-ins, the OMCI round omcid keeps, a
    Service Map with its service-level check, the events file"""
    s = Sbx(a)
    if init_timer:
        s.put("etc/init.d/omci_agent", FAKE_INIT_TIMER, 0o755)
    s.put("usr/sbin/pon_watch", FAKE_PON_WATCH, 0o755)
    s.put("sbin/logread", FAKE_LOGREAD, 0o755)
    s.put("etc/config/gpon", BOUNDED_GPON)
    for n, b in (("omci_first.log", b"OMLG-first\x00\x01"), ("omci_latest.log", b"OMLG-latest\x00\x02"), ("omci.log", b"OMLG-ring")):
        s.put("var/run/omci-ng/" + n, b)
    s.put("var/run/omci-ng/service_map.json", json.dumps({"schema": "omci-ng/1", "tool": "service_map", "pid": 555,
          "service_check": {"state": "watching", "requests": 2, "answers": 1}}))
    s.put("events.log", "")
    return s


def benv(extra=None):
    e = {"OMNG_AGENT_TEST_EVENTS": "/w/events.log"}
    e.update(extra or {})
    return e


def bscene(s, words, extra=None):
    """the scene: `try --bounded …` in a box.spawn that lives on (its namespace is the unit's: the timer, the collector and the
    close run in it). -> (spawned, reply or None)"""
    cmd = "/usr/sbin/omng agent try %s --json >/w/try.out 2>/w/try.err; echo $? >/w/try.rc; while :; do sleep 5; done" % \
        " ".join(shlex.quote(w) for w in words)
    sp = s.box.spawn("sh -c %s" % shlex.quote(cmd), env=s.env(benv(extra)))
    ok = s.box.wait_for("w/try.rc", proc=sp, timeout=90)
    j = None
    try:
        j = json.loads(s.get("try.out") or "")
    except ValueError:
        j = None
    return sp, (j if ok else None)


def hist_of(s, eid):
    return [h for h in (json.loads(x) for x in (s.get("etc/omci-ng/agent/history.jsonl") or "").splitlines() if x)
            if h.get("id") == eid]


def tar_list(s, rel):
    r = s.sh("tar -tzf /w/%s 2>&1" % rel)
    return r.stdout.split() if r.returncode == 0 else []


def tar_cat(s, rel, member):
    r = s.sh("tar -xzOf /w/%s %s 2>/dev/null" % (rel, shlex.quote(member)))
    return r.stdout if r.returncode == 0 else ""


def g_bounded(a, C):
    """W1440 part TU: try --bounded (agent.uc THE BOUNDED TRIAL, ag_timer.c, trial_collect.uc)"""
    arch = "etc/omci-ng/agent/evidence/E1.tgz"
    # --- refusals before anything is written (no timer needed)
    s = bsbx(a, init_timer=False)
    try:
        before = s.get("etc/config/gpon")
        for words, rc_want, what in (
                (["--bounded", "--revert-after", "121"], 2, "a deadline over 120 s"),
                (["--bounded", "--revert-after", "29"], 2, "a deadline under 30 s"),
                (["--wait"], 2, "--wait without --bounded"),
                (["--bounded", "--keep-if-held"], 2, "--bounded with --keep-if-held"),
                (["--bounded", "--across-reboot"], 2, "--bounded with --across-reboot")):
            rc, out, err, j = s.ag("try", "uci:gpon.onu.omcc_version=161", *words, "--json")
            C(rc == rc_want and s.get("etc/config/gpon") == before and not s.exists("etc/omci-ng/agent/open.json"),
              "refused, nothing written: " + what, "rc=%s %s" % (rc, (out + err)[-300:]))
        # too little room on the overlay for the evidence: refused (dry run too), nothing written, no event
        for kb in ("100", "255"):
            rc, out, err, j = s.ag("try", *BOUNDED_CHANGES, "--bounded", "--json", env=benv({"OMNG_AGENT_TEST_FREE_KB": kb}))
            C(rc == 6 and j and j.get("code") == "refused" and ("%s KiB free" % kb) in (j.get("error") or "") and
              s.get("etc/config/gpon") == before and not s.exists("etc/omci-ng/agent/open.json") and s.get("events.log") == "",
              "too little room (%s KiB, 256 needed): refused, nothing changed, no event" % kb, out[-400:])
        rc, out, err, j = s.ag("try", *BOUNDED_CHANGES, "--bounded", "--dry-run", "--json", env=benv({"OMNG_AGENT_TEST_FREE_KB": "100"}))
        C(rc == 6 and j and "KiB free" in (j.get("error") or ""), "too little room: the dry run says so", out[-300:])
        rc, out, err, j = s.ag("try", *BOUNDED_CHANGES, "--bounded", "--dry-run", "--json", env=benv({"OMNG_AGENT_TEST_FREE_KB": "256"}))
        C(rc == 0 and j and j.get("code") == "dry-run", "256 KiB free: the dry run passes (the bound is 192 + 64)", out[-300:])
        # a change read only at the next boot: no bounded trial (it reverts without a reboot)
        rc, out, err, j = s.ag("try", "env:bootdelay=4", "--bounded", "--json", env=benv({"OMNG_AGENT_TEST_FREE_KB": "999"}))
        C(rc == 6 and j and "next boot" in (j.get("error") or "") and "bootdelay=3" in (s.get("env.txt") or ""),
          "a change read at the next boot: refused", out[-300:])
        # no revert timer running within 10 s of the apply: reverted at once, refused (never applied without its timer)
        rc, out, err, j = s.ag("try", *BOUNDED_CHANGES, "--bounded", "--json", env=benv({"OMNG_AGENT_TEST_FREE_KB": "999"}))
        h = hist_of(s, "E1")
        C(rc == 6 and j and "timer did not start" in (j.get("error") or "") and uci_parse(s.get("etc/config/gpon")) ==
          uci_parse(before) and not s.exists("etc/omci-ng/agent/open.json") and len(h) == 1,
          "no timer: reverted at once, rc 6, the settings as before", out[-300:])
    finally:
        s.close()

    # --- THE HUNG COLLECTOR: the deadline reverts all the same, once; the archive keeps what was finished
    s = bsbx(a)
    try:
        s.put("pw_hang", "")
        before_text = s.get("etc/config/gpon")
        sp, j = bscene(s, BOUNDED_CHANGES + ["--bounded", "--revert-after", "30"], {"OMNG_AGENT_TEST_FREE_KB": "999"})
        t = (j or {}).get("trial") or {}
        C(j and j.get("code") == "applied" and t.get("bounded") is True and t.get("revert_in_s") == 30 and
          t.get("collect_in_s") == 5 and t.get("archive") == "/" + arch and t.get("keep_if_held") is False,
          "applied: bounded, 30 s, the collection from 5 s, the archive's path", (s.get("try.out") or "")[-400:] +
          (s.get("try.err") or "")[-300:])
        C(s.get("events.log") == "config.change gpon\n", "the apply: ONE config change event (one re-registration) for five "
          "changes", repr(s.get("events.log")))
        e = journal_ok(s) or {}
        C(e.get("bounded", {}).get("collect_s") == 25 and e.get("keep_if_held") is False and e.get("across_reboot") is False,
          "the journal: bounded, never kept, never across a reboot", json.dumps(e.get("bounded"))[:300])
        # what a bounded trial refuses while it is open
        for args, what in ((["confirm"], "confirm"), (["extend", "--by", "60"], "extend"),
                           (["try", "uci:gpon.onu.uvlan=12", "--join", "E1"], "a join"),
                           (["do", "reregister"], "do"), (["run", "--", "true"], "run")):
            rc, out, err, jj = s.ag(*args, "--json")
            C(rc == 6 and jj and jj.get("code") == "refused" and "bounded trial" in (jj.get("error") or ""),
              "while it is open: %s refused" % what, out[-300:])
        C(s.uci("gpon.onu.omcc_version") == "161" and journal_ok(s) is not None, "still on trial after the refusals")
        s.uptime(3004)
        C(timer_until(s, lambda: s.exists("var/run/omci-ng/agent.timer.pid"), 20), "the timer runs")
        time.sleep(3)
        C(not s.exists("w/pw_started") and not s.exists("pw_started"), "no collector before deadline - 25 s")
        s.uptime(3006)
        C(timer_until(s, lambda: s.exists("pw_started"), 40), "the collector started at deadline - 25 s and reached the logger",
          (s.get("var/run/omci-ng/agent.collect.pid") or "") + (s.get("timer.log") or "")[-300:])
        pidline = (s.get("var/run/omci-ng/agent.collect.pid") or "").split()
        C(len(pidline) == 2 and pidline[1] == "E1" and pidline[0] != "0", "its pid file: PID E1", repr(pidline))
        C(s.uci("gpon.onu.omcc_version") == "161", "the collector hangs: the trial is still in force before the deadline")
        s.uptime(3031)
        ok = timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s), 60)
        C(ok and uci_parse(s.get("etc/config/gpon")) == uci_parse(before_text),
          "the deadline reverted with the collector hung: every setting equal to the saved one (the set, the unset, the list "
          "items in order, the absent option absent)", (s.get("etc/config/gpon") or "") + (s.get("timer.log") or "")[-400:])
        C(s.uci("gpon.onu.vendor_id") is None and s.uci("gpon.onu.uvlan") == "10" and s.uci("gpon.onu.tvlan") == "2:41 5:45",
          "by uci too: vendor_id absent, uvlan 10, tvlan 2:41 5:45", "%s %s %s" % (s.uci("gpon.onu.vendor_id"),
                                                                           s.uci("gpon.onu.uvlan"), s.uci("gpon.onu.tvlan")))
        C(s.get("events.log") == "config.change gpon\nconfig.change gpon\n", "the revert: ONE more event (two re-registrations "
          "in all: the apply and the revert)", repr(s.get("events.log")))
        h = hist_of(s, "E1")
        v = (h[-1].get("bounded") if h else None) or {}
        C(len(h) == 1 and h[0]["outcome"] == "reverted" and h[0]["by_close"] == "timer" and "always reverts" in (h[0]["why"] or ""),
          "history: ONE close, reverted by the timer at the deadline", json.dumps(h)[:500])
        C(v.get("collection") == "cut" and v.get("settings_equal") is True and v.get("reverted_at_s") == 31 and
          v.get("archive") == "/" + arch and (v.get("archive_bytes") or 0) > 0,
          "verdict: collection cut, settings equal, reverted at 31 s, the archive", json.dumps(v)[:400])
        line = (s.get("etc/omci-ng/agent/evidence/E1.verdict") or "").strip()
        C(line == "E1: reverted at 31 s · archive %d bytes, /%s · settings equal to the saved ones: yes" %
          (v.get("archive_bytes") or -1, arch) and line == v.get("line"), "the verdict line beside the archive", line)
        st = os.stat(os.path.join(s.w, arch)) if s.exists(arch) else None
        dst = os.stat(os.path.join(s.w, "etc/omci-ng/agent/evidence"))
        C(st is not None and (st.st_mode & 0o777) == 0o600 and (dst.st_mode & 0o777) == 0o700 and
          (os.stat(os.path.join(s.w, "etc/omci-ng/agent/evidence/E1.verdict")).st_mode & 0o777) == 0o600,
          "the archive 0600, the verdict 0600, the directory 0700", "%o %o" % (st.st_mode if st else 0, dst.st_mode))
        names = tar_list(s, arch)
        man = tar_cat(s, arch, "E1/MANIFEST.txt")
        C(names and names[0].startswith("E1/") and "E1/MANIFEST.txt" in names and "E1/omci/omci_first.log" in names and
          "E1/omci/omci_latest.log" in names and "E1/service_map.json" in names, "the archive: E1/, the manifest, the OMCI round, "
          "the Service Map", " ".join(names)[:400])
        C(tar_cat(s, arch, "E1/omci/omci_first.log") == "OMLG-first\x00\x01", "the OMCI round kept binary, byte for byte")
        C("collection: CUT at the revert (by timer); item counters was in progress" in man and "item omci: ok" in man and
          "item service_map: ok" in man and "item us_grant:" in man and "change uci:gpon.onu.omcc_version: 160 -> 161" in man,
          "the manifest: cut, the item in progress named, the items before it, the changes", man[-900:])
        C(not s.exists("var/run/omci-ng/agent.collect.pid") and not s.exists("tmp/agent_evidence.E1"),
          "the collector's pid file and its stage are gone")
        m0 = os.stat(os.path.join(s.w, "pw_tick")).st_mtime if s.exists("pw_tick") else None
        time.sleep(3)
        C(m0 is not None and os.stat(os.path.join(s.w, "pw_tick")).st_mtime == m0, "the hung item is dead after the revert (its "
          "session killed: the loop ignoring TERM stopped)")
        # what the collector handed the logger: the allow rule
        plan = s.get("pw_plan_seen") or ""
        argv = s.get("pw_argv") or ""
        never = ("0xBDC002F8", "0xBDC0010C", "0xbdc00110", "proc-onu gtc\n", "gtc_clear", "ictrlg_table", "gtcag", "change ", "latch ")
        C(plan and all(x not in plan for x in never) and "slow proc-onu tcont_grant" in plan and "slow reg 0xBDC002F4" in plan and
          "core onu ploamsg" in plan, "the logger's plan: the allow rule kept core / slow, dropped every forbidden read", plan)
        C(argv and "--latch" not in argv and "--collect-personal" not in argv and "--omci-trace  --omci-mib " in argv and
          "--once" in argv and "/var/run/" not in argv.split("-d ")[1].split()[0], "the logger's argv: no --latch, no consent, "
          "its own directory", argv)
        # A SECOND REVERT NEVER HAPPENS: a person's revert, the boot step, a respawned timer
        rc, out, err, jj = s.ag("revert", "--json")
        C(rc == 7 and jj and jj.get("code") == "nothing-open", "a second revert (a person's): nothing open", out[-200:])
        tp = s.box.spawn("/usr/sbin/omng agent timer", env=s.env(benv()))
        C(timer_until(s, lambda: tp.poll() is not None, 30), "a respawned timer ends at once (no open experiment)")
        rc, out, err, _ = s.ag("boot")
        C(len(hist_of(s, "E1")) == 1 and s.get("events.log") == "config.change gpon\nconfig.change gpon\n" and
          uci_parse(s.get("etc/config/gpon")) == uci_parse(before_text), "no second revert: one close in history, two events, the "
          "settings unchanged after the person's revert, a timer's restart and the boot step", repr(s.get("events.log")))
        s.box.stop(sp)
    finally:
        s.close()

    # --- THE COMPLETE COLLECTION: the archive is whole on the overlay BEFORE the revert; --wait answers the verdict
    s = bsbx(a)
    try:
        before_text = s.get("etc/config/gpon")
        sp, j = bscene(s, ["uci:gpon.onu.omcc_version=161", "--bounded", "--revert-after", "30", "--wait"],
                       {"OMNG_AGENT_TEST_FREE_KB": "999"})
        # (--wait: the reply comes after the revert; the scene's try is still waiting now)
        C(j is None or j.get("code") != "applied", "--wait: no reply before the revert")
        s.uptime(3006)
        C(timer_until(s, lambda: s.exists(arch) and not s.exists("tmp/agent_evidence.E1"), 60),
          "the collector packed the archive", (s.get("timer.log") or "")[-300:])
        C(s.uci("gpon.onu.omcc_version") == "161" and (journal_ok(s) or {}).get("state") == "trial",
          "the evidence is on the overlay while the trial is still in force (BEFORE the revert)")
        man = tar_cat(s, arch, "E1/MANIFEST.txt")
        items = re.findall(r"^item (\w+): .*?, (\d+) ms, (\d+) bytes", man, re.M)
        C([i[0] for i in items] == ["omci", "service_map", "vlan_hw", "qos_hw", "us_grant", "counters", "service_check", "syslog"]
          and "collection: complete" in man, "the manifest: the eight items in their order, each timed, complete", man[-1200:])
        sl = tar_cat(s, arch, "E1/syslog.txt")
        C(sl.startswith("Mon Dec  1 10:00:01 2026 user.notice omng_agent: experiment E1 started:") and "after:" in sl and
          "earlier:" not in sl, "the system log from the trial's own start line", sl[:300])
        sc = json.loads(tar_cat(s, arch, "E1/service_check.json") or "{}")
        C((sc.get("service_check") or {}).get("requests") == 2, "the service-level check's counters", json.dumps(sc)[:200])
        s.uptime(3031)
        C(timer_until(s, lambda: s.exists("try.rc"), 60), "--wait returned after the revert", (s.get("try.err") or "")[-300:])
        j = json.loads(s.get("try.out") or "{}")
        v = j.get("verdict") or {}
        C(j.get("code") == "applied" and v.get("collection") == "complete" and v.get("settings_equal") is True and
          v.get("reverted_at_s") == 31 and (s.get("try.rc") or "").strip() == "0", "--wait: the apply's reply with its verdict, "
          "collection complete", (s.get("try.out") or "")[-500:])
        C(uci_parse(s.get("etc/config/gpon")) == uci_parse(before_text), "the settings equal to the saved ones")
        s.box.stop(sp)
    finally:
        s.close()

    # --- THE ARCHIVE'S BOUND (192 KiB on the overlay): items left out from the BOTTOM until it fits, the manifest says which
    s = bsbx(a)
    try:
        s.put("var/run/omci-ng/omci_latest.log", os.urandom(150 * 1024))
        s.put("var/run/omci-ng/service_map.json", os.urandom(100 * 1024))
        sp, j = bscene(s, ["uci:gpon.onu.omcc_version=161", "--bounded", "--revert-after", "30"], {"OMNG_AGENT_TEST_FREE_KB": "999"})
        s.uptime(3006)
        C(timer_until(s, lambda: s.exists(arch) and not s.exists("tmp/agent_evidence.E1"), 60), "bound: the collector packed")
        n = os.path.getsize(os.path.join(s.w, arch)) if s.exists(arch) else -1
        names = tar_list(s, arch)
        man = tar_cat(s, arch, "E1/MANIFEST.txt")
        gone = re.findall(r"^left out: (\w+) ", man, re.M)
        C(0 < n <= 192 * 1024 and "E1/omci/omci_latest.log" in names and "E1/service_map.json" not in names and
          gone == ["syslog", "counters", "us_grant", "qos_hw", "vlan_hw", "service_map"],
          "bound: %d bytes <= 192 KiB, the OMCI round kept, the rest left out from the bottom (%s)" % (n, ", ".join(gone)),
          man[-700:])
        s.uptime(3031)
        C(timer_until(s, lambda: not s.exists("etc/omci-ng/agent/open.json") and timer_ended(s), 60), "bound: reverted")
        s.box.stop(sp)
    finally:
        s.close()

    # --- A PERSON'S REVERT BEFORE THE COLLECTION: at once, the archive a manifest saying so
    s = bsbx(a)
    try:
        before_text = s.get("etc/config/gpon")
        sp, j = bscene(s, BOUNDED_CHANGES + ["--bounded", "--revert-after", "30"], {"OMNG_AGENT_TEST_FREE_KB": "999"})
        rc, out, err, jj = s.ag("revert", "--json", env=benv())
        v = (jj or {}).get("verdict") or {}
        man = tar_cat(s, arch, "E1/MANIFEST.txt")
        C(rc == 0 and v.get("collection") == "not-started" and v.get("settings_equal") is True and
          "collection: NOT STARTED: the trial was reverted (by person)" in man and uci_parse(s.get("etc/config/gpon")) ==
          uci_parse(before_text) and s.get("events.log") == "config.change gpon\nconfig.change gpon\n",
          "a person's revert before the collection: at once, not-started, settings equal, one event each way", out[-500:])
        s.box.stop(sp)
    finally:
        s.close()

    # --- A BOOT INSIDE THE TRIAL restores before omcid starts, and the archive says it was interrupted
    for collected in (False, True):
        s = bsbx(a)
        try:
            before_text = s.get("etc/config/gpon")
            sp, j = bscene(s, BOUNDED_CHANGES + ["--bounded", "--revert-after", "30"], {"OMNG_AGENT_TEST_FREE_KB": "999"})
            C(j and j.get("code") == "applied", "boot%s: applied" % (" after the collection" if collected else ""))
            if collected:
                s.uptime(3006)
                C(timer_until(s, lambda: s.exists(arch) and not s.exists("tmp/agent_evidence.E1"), 60), "boot: the archive packed first")
            s.box.stop(sp)                     # the power cut: the timer, any collector, the RAM are gone
            for d in ("var/run/omci-ng", "tmp"):
                shutil.rmtree(os.path.join(s.w, d), ignore_errors=True)
                os.makedirs(os.path.join(s.w, d))
            s.put("proc/sys/kernel/random/boot_id", BOOT2 + "\n")
            s.uptime(20)
            C(s.uci("gpon.onu.omcc_version") == "161", "boot: the trial's values are on flash after the cut")
            rc, out, err, _ = s.ag("boot", env=benv())
            h = hist_of(s, "E1")
            v = (h[-1].get("bounded") if h else None) or {}
            C(rc == 0 and uci_parse(s.get("etc/config/gpon")) == uci_parse(before_text) and not s.exists("etc/omci-ng/agent/open.json")
              and len(h) == 1 and h[0]["by_close"] == "boot", "boot%s: the saved settings back, one close by the boot step" %
              (" after the collection" if collected else ""), err[-300:])
            C(s.get("events.log").count("config.change") == 1, "boot: no event at the boot (nothing runs to read it yet)",
              repr(s.get("events.log")))
            man = tar_cat(s, arch, "E1/MANIFEST.txt")
            C(v.get("collection") == "interrupted" and v.get("reverted_at_s") is None and
              "collection: INTERRUPTED" in man and (("collection: complete" in man and "item omci: ok" in man) if collected else
                                                    "nothing had been collected" in man),
              "boot%s: the archive says it was interrupted" % (" after the collection" if collected else ""), man[-600:])
            C("at the boot after a restart (the trial was interrupted)" in (s.get("etc/omci-ng/agent/evidence/E1.verdict") or ""),
              "boot: the verdict line says so", s.get("etc/omci-ng/agent/evidence/E1.verdict") or "")
        finally:
            s.close()

    # --- the collector's own source: no driver path of its own, the reads it never makes named only in its deny rule
    src = open(getattr(a, "collect_uc", None) or os.path.join(AGENT, "trial_collect.uc")).read()
    code = "\n".join(l for l in src.splitlines() if not l.lstrip().startswith("//"))
    C("/proc/driver" not in code and "/proc/driver/onu/gtc" not in code, "trial_collect.uc names no /proc/driver path in its code")
    C(not re.search(r"--latch|collect-personal", code), "trial_collect.uc never passes --latch or --collect-personal")
    # the logger's REAL plan through the allow rule: what is left loads in the image's pon_watch (its own validator, rc 0)
    s = Sbx(a)
    try:
        s.put("t_plan.uc", "'use strict';\nconst C = loadfile('/w/agentlib/trial_collect.uc')()({ root: '', sh: function(c, t) { "
              "const p = require('fs').popen(c, 'r'); const o = p.read('all'); return { rc: p.close(), out: o }; }, q: function(x) { "
              "return \"'\" + replace('' + x, \"'\", \"'\\\\''\") + \"'\"; } });\nconst r = C.plan_allow('/usr/sbin/pon_watch', 20);\n"
              "print(r.error ?? r.text);\n")
        r = s.sh("ucode /w/t_plan.uc > /w/real.plan; /usr/sbin/pon_watch -P /w/real.plan --plan >/dev/null 2>/w/plan.err; echo rc=$?")
        plan = s.get("real.plan") or ""
        C("rc=0" in r.stdout and plan.count("\n") > 50 and "0xBDC002F8" not in plan and "ictrlg_table" not in plan and
          not re.search(r"^(change|latch) ", plan, re.M), "the image's logger plan, allowed: %d lines, accepted by pon_watch "
          "itself, no GTC_REJ_TC, no change / latch tier" % plan.count("\n"), r.stdout[-200:] + (s.get("plan.err") or "")[-300:])
    finally:
        s.close()
    # the archive's directory is in no export: the logger names no path of the agent's journal
    pw = open(PON_WATCH_C).read() if os.path.exists(PON_WATCH_C) else ""
    C(pw and "omci-ng/agent" not in pw and "agent/evidence" not in pw, "pon_watch.c names neither /etc/omci-ng/agent nor its evidence")


def g_r5(a, C):
    """W1334 part R5: R-1 a trial keeps its opener's origin (a join across origins refused by name); R-3 a service change with no
    recorded prior state fails by name; the boot step's once-only cleaning of an older firmware's run lines"""
    # R-1: the assistant's trial, an API caller's --join
    s = Sbx(a)
    try:
        s.put("usr/sbin/config_onu", FAKE_CONFIG_ONU.replace("key_check)\n", "keys)\n\texec /usr/sbin/omng config_onu keys;;\nkey_check)\n", 1), 0o755)
        s.put("usr/share/omci-ng/mcase.uc", MOD_UC)
        s.put("proc/101/comm", "monitor\n")
        s.put("var/run/omci-ng/monitor.json", json.dumps({"schema": "omci-ng/1", "tool": "monitor", "pid": 101,
              "monitor": {"ploam": {"state": 5, "previous": 4}}, "uptime_s": 1, "updated_s": 1}))
        view_uc = ("'use strict';\nconst F = loadfile('/w/assist/fixes.uc')();\nconst d = F.D.run({ root: '/w', no_trace: true });\n"
                   "print(sprintf('%J\\n', d.applied_fixes));\n")
        s.put("usr/share/omci-ng/view.uc", view_uc)
        doc = json.load(open(MOD_GOLDEN))
        f = [x for x in doc["findings"] if x["id"].startswith(MOD_FIX)][0]
        mod_case(s, {"verb": "apply", "id": f["id"], "doc": doc, "values": {"persona": MOD_VALUE}, "ack": True})
        e = s.jget("etc/omci-ng/agent/open.json") or {}
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--join", e.get("id", "E1"), "--json")
        e2 = s.jget("etc/omci-ng/agent/open.json") or {}
        listed = json.loads(s.sh("ucode /w/usr/share/omci-ng/view.uc").stdout or "[]")
        C(rc == 6 and (j or {}).get("code") == "refused" and "the module's own trial" in (j or {}).get("error", "") and
          e2.get("via") == "module" and len(e2.get("changes") or []) == 1 and s.uci("gpon.onu.uvlan") == "10" and
          [x.get("id") for x in listed] == [MOD_FIX], "r5: an API --join on the assistant's trial — refused by name, its via and "
          "changes kept, still the page's applied fix", json.dumps({"rc": rc, "j": j, "via": e2.get("via")})[:400])
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=11", "--json")
        C(rc == 6 and (j or {}).get("code") == "experiment-open" and "--join" not in (j or {}).get("error", "") and
          "the module's own trial" in (j or {}).get("error", ""), "r5: an API try while the module's trial is open — "
          "experiment-open, naming it, no --join offered", (j or {}).get("error"))
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        s.ag("off", "--json")
        u, _ = mod_case(s, {"verb": "undo", "id": f["id"]})
        C(u.get("code") == "undone" and s.uci(MOD_OPT) is None, "r5: after the refused join and the switch going off, the owner's "
          "Undo is the journal's revert", u)
        # the module joining an API trial: refused the other way
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '1'\n")
        rc, out, err, j = s.ag("try", "uci:gpon.onu.uvlan=12", "--json")
        p = s.sh("ucode /w/agentlib/agent.uc try uci:gpon.onu.uvlan=13 --join %s --json" % (j or {}).get("id", "E2"))
        jm = json.loads(p.stdout) if p.stdout.strip() else {}
        C(jm.get("code") == "refused" and "made through agent access" in (jm.get("error") or "") and s.uci("gpon.onu.uvlan") == "12",
          "r5: the module's --join on an API trial — refused by name", jm)
    finally:
        s.close()
    # R-3: an API service trial whose record holds no prior state, procd silent at the switch's revert
    s = Sbx(a)
    try:
        s.put("bin/ubus", MOD_UBUS, 0o755)
        s.put("svc/svcb", "running\n")
        s.put("etc/init.d/svcb", MOD_INIT % ("svcb", "svcb", "svcb"), 0o755)
        s.ag("try", "service:svcb=running", "uci:gpon.onu.uvlan=11", "--json")
        e = s.jget("etc/omci-ng/agent/open.json") or {}
        for c in e.get("changes") or []:
            if c.get("kind") == "service":
                c.pop("old", None)
        s.put("etc/omci-ng/agent/open.json", json.dumps(e, indent="\t"))
        s.put("etc/config/omci_agent", "config agent 'main'\n\toption enabled '0'\n")
        s.put("ubus.down", "")
        rc, out, err, j = s.ag("off", "--json")
        fl = (j or {}).get("failed") or []
        C((j or {}).get("code") == "revert-failed" and [x.get("target") for x in fl] == ["service:svcb"] and
          "no state before the trial was recorded" in fl[0].get("why", "") and (s.get("svc/svcb") or "").strip() == "running" and
          "init.d/svcb stop" not in s.calls(), "r5: a service change with no recorded prior state — failed by name, nothing "
          "started or stopped", json.dumps(j)[:500])
    finally:
        s.close()
    # the boot step's cleaning: an older firmware's run line (its command line as typed) — once
    s = Sbx(a)
    try:
        old = {"id": "E3", "kind": "run", "by": "person", "note": None, "started_s": 1, "closed_s": 2, "outcome": "done",
               "argv": "uci set gpon.onu.ploam_password=%s; uci commit gpon" % CANARY["ploam"], "rc": 0, "revertible": False,
               "changes": []}
        trial = {"id": "E2", "kind": "experiment", "by": "person", "outcome": "reverted", "changes": [], "started_s": 1, "closed_s": 2}
        s.put("etc/omci-ng/agent/history.jsonl", json.dumps(trial) + "\n" + json.dumps(old) + "\nnot json " + CANARY["ploam"] + "\n",
              0o600)
        s.put("etc/omci-ng/agent/seq", "3\n")
        rc, out, err, _ = s.ag("boot")
        h = jsonl_lines(s.get("etc/omci-ng/agent/history.jsonl"))
        C(rc == 0 and [x.get("id") for x in h] == ["E2", "E3"] and h[1].get("argv", "").startswith("(not kept: recorded by an older") and
          s.exists("etc/omci-ng/agent/history.masked") and not cred_nowhere(s, CANARY["ploam"]) and
          not cred_report(s, CANARY["ploam"]), "r5: the boot step drops an older firmware's run command line (and a line that is no "
          "JSON): the value nowhere, the marker written", json.dumps([rc, h, cred_nowhere(s, CANARY["ploam"]), err[-200:]])[:500])
        new = dict(old, id="E4", argv="echo kept")
        s.put("etc/omci-ng/agent/history.jsonl", s.get("etc/omci-ng/agent/history.jsonl") + json.dumps(new) + "\n", 0o600)
        s.put("proc/sys/kernel/random/boot_id", "11111111-2222-3333-4444-555555555555\n")
        s.ag("boot")
        h = jsonl_lines(s.get("etc/omci-ng/agent/history.jsonl"))
        C([x.get("argv") for x in h if x.get("id") == "E4"] == ["echo kept"], "r5: the cleaning runs once: a later run line kept",
          json.dumps(h)[:300])
    finally:
        s.close()


# ===================================================================================================================== W1446 RU
# TASKS #871: `omng agent model_report` — the "this model works on my line" document (STATUS_SCHEMA §43). The test that matters:
# it carries NO value of the unit's identity whatever the documents it reads hold (planted below, searched in the output)
MODEL_CANARIES = dict(CANARY, key="CANPKEY0001", label="CANPLABEL", equip="CANEQUIP77", oltver="CANOLTVER21", svcid="CANSVCID",
                      mac="CA:NA:00:C0:FF:EE", addr="10.77.66.55", matched="CANMATCHDEV", presented="CANPRESENTED")
MODEL_FID = {"g": 2, "l": "runs", "s": "firmware", "k": 40, "i": 3, "u": 2, "z": 12, "ua": ["263.5", "11.8"],
             "asks": ["hw_ont_dump"], "asked_unknown": [{"attr": "263.5", "reads": 3}]}


def model_put(s, o5_s=8000, delivered="yes", fidelity=True):
    """the documents model_report reads, each holding the unit's identity where its daemon would (the canaries): the sandbox's
    clock at 9000 s, the line in O5 for o5_s s"""
    K = MODEL_CANARIES
    s.put("proc/uptime", "9000.00 100.00\n")
    mon_put(s, 5, False)
    pd = json.loads(json.dumps(PERSONA_DOC))
    p = pd["persona"]
    p["key"], p["label"] = K["key"], K["label"]
    p["base"]["matched"] = {"device": K["matched"], "label": K["label"], "vendor_id": "SYNB", "equipment_id_prefix": K["equip"]}
    p["presented"] = [{"class": 256, "attr": 2, "value": K["serial"]}, {"class": 2, "attr": 1, "value": K["presented"]}]
    p["fidelity"] = json.loads(json.dumps(MODEL_FID)) if fidelity else None
    s.put("var/run/omci-ng/persona.json", json.dumps(pd))
    s.put("var/run/omci-ng/omcid.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "omcid": {
        "olt": {"known": True, "vendor_id": "HWTC", "equipment_id": K["equip"], "version": K["oltver"], "set_mono_ms": 9000},
        "reregistrations": {"count": 2, "active": False, "last": None},
        "identity": {"serial": K["serial"], "password": K["ploam"], "loid": K["loid"], "lpwd": K["lpwd"], "mac": K["mac"]}},
        "uptime_s": 1, "updated_s": 1}))
    s.put("proc/201/comm", "omci_ngd\n")
    s.put("var/run/omci-ng/events.json", json.dumps({"schema": "omci-ng/1", "tool": "ngd_events", "pid": 201, "ngd_events": {
        "ploam_state": {"current": 5, "previous": 4, "since_ms": (9000 - o5_s) * 1000}, "timeline": [], "ploam": []},
        "uptime_s": 1, "updated_s": 1}))
    s.put("var/run/omci-ng/service_map.json", json.dumps({"tool": "service_map", "v": 1, "pid": 555, "services": [
        {"id": K["svcid"], "role": "unicast", "purpose": "internet", "delivered": delivered, "mc": False, "absent_uni": False,
         "gem_ports": [{"id": 1201, "tcont": {"inst": 32769, "alloc_id": 1201}}], "us": [{"olt_vid": 12, "router_vid": 12}],
         "ip_host": {"address": K["addr"], "mac": K["mac"]}},
        {"id": "tv", "role": "broadcast", "purpose": "tv", "delivered": "no", "mc": True}]}))
    s.put("var/run/omci-ng/olt_asked.json", json.dumps({"schema": "omci-ng/1", "tool": "omcid", "pid": 555, "olt_asked": {
        "asked": [{"class": 256, "action": "get", "answer": "carried_out", "result": 0, "n": 3, "instances": [0]},
                  {"class": 256, "action": "get", "answer": "kept", "result": 0, "n": 2, "instances": [0]},
                  {"class": 262, "action": "set", "answer": "carried_out", "result": 0, "n": 4, "instances": [32769]}]},
        "uptime_s": 1, "updated_s": 1}))
    s.put("etc/peterpon_release", 'PETERPON_NAME="Peter-Pon"\nPETERPON_REVISION="r695"\n')


def model_leaks(text):
    """the planted identity values found in a text (the env's serial HWTC12345678 too)"""
    return [k for k, v in MODEL_CANARIES.items() if v in text] + (["env serial"] if "12345678" in text else [])


def g_modelreport(a, C):
    """TASKS #871 (W1446 part RU): model_report answers while the API is off with no heartbeat; every field from its document
    (the persona's model and fidelity, the OLT's maker and version, the hour in O5 from omci_ngd's ploam_state, the Service
    Map's services, the OLT's requests summed by class and action); ready = an hour in O5 + an internet service delivered; a
    dead omcid's documents are not taken; --original; NO planted identity value in the JSON or the text, and the document
    validates and survives both strip modes (status_check.py) unchanged"""
    s = Sbx(a, enabled=False)
    try:
        model_put(s)
        rc, out, err, j = s.ag("model_report", "--json")
        up = bool(rc == 0 and j and j.get("code") == "model_report" and j.get("report") == "model_works" and j.get("v") == 1)
        C(up, "model_report: answers while the agent API is off", out[:300] + err)
        if not up:
            return
        C(not s.exists("var/run/omci-ng/agent.beat"), "model_report: no heartbeat")
        C(j["ready"] == {"ok": True, "need_o5_s": 3600, "why": None} and j["line"] == {"ploam": 5, "o5_s": 8000, "hours_o5": 2,
          "reregistrations": 2}, "model_report: ready after an hour in O5 with internet delivered; the line's hours, re-registrations",
          json.dumps([j["ready"], j["line"]]))
        p = PERSONA_V2
        C(j["model"] == {"device": p["name"], "model_key": p["model_key"], "family": p["family"]["name"], "mode": p["mode"]["name"]}
          and j["build"] == {"revision": "r695"}, "model_report: the model from persona.json, the revision", json.dumps(j["model"]))
        C(j["fidelity"] == MODEL_FID and j["asked_unknown"] == MODEL_FID["asked_unknown"],
          "model_report: persona.fidelity as it is, asked_unknown from it", json.dumps(j["fidelity"]))
        C(j["olt"] == {"vendor": "HWTC"}, "model_report: the OLT's maker code only (its version and equipment id are personal)",
          json.dumps(j["olt"]))
        C(j["services"] == [{"role": "unicast", "purpose": "internet", "delivered": "yes", "internet": True},
                            {"role": "broadcast", "purpose": "tv", "delivered": "no", "internet": False}],
          "model_report: the services' role / purpose / delivered only", json.dumps(j["services"]))
        C(j["requests"] == [{"class": 256, "action": "get", "n": 5}, {"class": 262, "action": "set", "n": 4}] and
          j["requests_cut"] is False and j["original_is_model"] == "unknown",
          "model_report: the requests summed by class and action (answers merged); original_is_model unknown by default",
          json.dumps(j["requests"]))
        rct, txt, errt, _ = s.ag("model_report")
        C(rct == 0 and "ready yes" in txt and "HWTC" in txt, "model_report (text): the model, the OLT, ready", txt[:300])
        ins = "".join(s.get(f) or "" for f in ("env.txt", "var/run/omci-ng/persona.json", "var/run/omci-ng/omcid.json",
                                               "var/run/omci-ng/service_map.json"))
        C(sorted(model_leaks(ins)) == sorted(list(MODEL_CANARIES) + ["env serial"]),
          "model_report: every identity value is planted in the documents it reads (the search below measures)",
          str(sorted(set(MODEL_CANARIES) - set(model_leaks(ins)))))
        C(not model_leaks(out) and not model_leaks(txt), "model_report: no planted identity value in the JSON or the text",
          str(model_leaks(out) + model_leaks(txt)))
        doc = os.path.join(s.w, "tmp/model_report.json")
        with open(doc, "w") as f:
            f.write(out)
        r = subprocess.run([sys.executable, STATUS_CHECK, "--tool", "model_report"] +
                           sum((["--canary", v] for v in MODEL_CANARIES.values()), []) + [doc], capture_output=True, text=True)
        C(r.returncode == 0, "model_report: validates against the schema with every canary (status_check.py)",
          r.stdout[-400:] + r.stderr[-400:])
        for keep in ([], ["--keep-personal"]):
            r = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal"] + keep + ["--tool", "model_report", doc],
                               capture_output=True, text=True)
            C(r.returncode == 0 and json.loads(r.stdout or "null") == json.loads(out) and not model_leaks(r.stdout),
              "model_report: the strip%s keeps the public body whole, no identity value" % (" --keep-personal" if keep else ""),
              r.stdout[:300] + r.stderr[-200:])
        # --personal (the logger, with the owner's consent): the OLT's version and equipment id, nothing else more; the strip
        # without consent removes exactly those, with consent keeps them
        rcp, outp, errp, jp = s.ag("model_report", "--personal", "--json")
        pub = json.loads(out)
        withp = json.loads(json.dumps(pub))
        withp["olt"].update({"version": MODEL_CANARIES["oltver"], "equipment_id": MODEL_CANARIES["equip"]})
        C(rcp == 0 and jp == withp and sorted(model_leaks(outp)) == ["equip", "oltver"],
          "model_report --personal: the OLT's version and equipment id added, no other identity value",
          json.dumps((jp or {}).get("olt")) + str(model_leaks(outp)))
        docp = os.path.join(s.w, "tmp/model_report_personal.json")
        with open(docp, "w") as f:
            f.write(outp)
        for keep, want in (([], pub), (["--keep-personal"], withp)):
            r = subprocess.run([sys.executable, STATUS_CHECK, "--strip-personal"] + keep + ["--tool", "model_report", docp],
                               capture_output=True, text=True)
            C(r.returncode == 0 and json.loads(r.stdout or "null") == want,
              "model_report --personal, strip%s: %s" % (" --keep-personal" if keep else "",
                                                         "both kept" if keep else "exactly the OLT's version and equipment id removed"),
              r.stdout[:300] + r.stderr[-200:])
        rv = ref_verb_rcs(ref_parse(open(getattr(a, "guide", None) or GUIDE).read()))
        mem = set(j) | set(j["ready"]) | set(j["model"]) | set(j["build"]) | set(j["olt"]) | set(j["line"])
        mem -= {"ok", "code"}
        C(not (mem - rv["model_report"]["out"]), "model_report: every member is in the reference's out line",
          str(sorted(mem - rv["model_report"]["out"])))
        rc, out, err, j = s.ag("model_report", "--original", "yes", "--json")
        C(rc == 0 and j and j["original_is_model"] == "yes", "model_report --original yes", out[:200])
        rc, out, err, j = s.ag("model_report", "--original", "maybe", "--json")
        C(rc == 2 and j and j["code"] == "usage", "model_report --original maybe: rc 2 usage", out[:200])
        # not ready: under an hour in O5; then an hour but nothing delivered (and no statement)
        model_put(s, o5_s=1200)
        rc, out, err, j = s.ag("model_report", "--json")
        C(rc == 0 and j and j["ready"]["ok"] is False and "an hour" in j["ready"]["why"] and j["line"]["o5_s"] == 1200 and
          j["line"]["hours_o5"] == 0, "model_report: 20 min in O5 -> not ready, why: the hour", json.dumps((j or {}).get("ready")))
        C(j and j.get("report") == "not_proven", "model_report: not ready -> report not_proven, never model_works (W1462 AO)",
          json.dumps((j or {}).get("report")))
        model_put(s, delivered="no", fidelity=False)
        rc, out, err, j = s.ag("model_report", "--json")
        C(rc == 0 and j and j["ready"]["ok"] is False and "no internet service" in j["ready"]["why"] and j["fidelity"] is None and
          j["asked_unknown"] is None, "model_report: nothing delivered -> not ready; no statement -> fidelity null",
          json.dumps([(j or {}).get("ready"), (j or {}).get("fidelity")]))
        # a dead omcid: its documents are not this line's
        s.omcid(False)
        rc, out, err, j = s.ag("model_report", "--json")
        C(rc == 0 and j and j["model"]["device"] is None and j["fidelity"] is None and j["olt"]["vendor"] is None and
          j["requests"] is None and j["services"] is None and j["ready"]["ok"] is False,
          "model_report: no omcid running -> its documents not taken", out[:400])
    finally:
        s.close()


def model_status_json(a):
    """test-status-json's model_report document: the scenario above with --personal (the OLT's version and equipment id, the
    personal fields the strip test plants), its canaries every other planted identity value"""
    s = Sbx(a, enabled=False)
    try:
        model_put(s)
        rc, out, err, j = s.ag("model_report", "--personal", "--json")
        if rc != 0 or not j:
            print("BROKEN PROBE: model_report made no document (%s)" % err[-300:])
            return 2
        d = os.path.join(a.status_json, "model_report")
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "model_report.json"), "w") as f:
            f.write(out)
        with open(os.path.join(d, "model_report.canaries"), "w") as f:
            f.write("".join(v + "\n" for k, v in MODEL_CANARIES.items() if k not in ("equip", "oltver")))
        print("agent_test --status-json: %s" % os.path.join(d, "model_report.json"))
        return 0
    finally:
        s.close()


GROUPS = [("read", g_read), ("events", g_events), ("readclears", g_readclears), ("trial", g_trial), ("attempts", g_attempts),
          ("doors", g_doors), ("chipdoor", g_chipdoor), ("crash", g_crash), ("timer", g_timer), ("timerterm", g_timer_term), ("svccheck", g_timer_svc),
          ("agentev", g_agentev),
          # r684 part RV1b: the report's personal data and path from the logger's document, never the setting
          ("reportpd", g_reportpd),
          ("boot", g_boot), ("foreign", g_foreign),
          ("creds", g_creds), ("rpcd", g_rpcd), ("plan", g_plan), ("ref", g_ref), ("auth", g_auth), ("login", g_login),
          # W1116 (TASKS #702 item 10): every option the keys topic lists, as try takes it
          ("keystry", g_keystry),
          ("idle", g_idle), ("issue", g_issue), ("tokenleak", g_tokenleak), ("reach", g_reach), ("closer", g_closer),
          ("service", g_service), ("inspect", g_inspect), ("costs", g_costs), ("runsave", g_runsave), ("runmask", g_runmask),
          # W1195 (W1189 package A): the owner's rows, profile:FILE, the identity door's value rule, get profile:, help profile
          ("profile", g_profile),
          # W1334 part R2b: a custom profile itself as a trial change; get file: at the status documents' bounds
          ("section", g_section), ("getfile", g_getfile),
          # W1098 (TASKS #702 item 9): the minute history
          ("live", g_live),
          # W1037 (W1032 R3 #1-#13)
          ("effects", g_effects), ("envfail", g_envfail), ("door", g_door), ("join", g_join), ("privacy", g_privacy),
          ("runlock", g_runlock), ("bounds", g_bounds), ("clock", g_clock),
          # W1440 part TU: the bounded trial (the deadline always, its evidence first, one revert, the boot restores)
          ("bounded", g_bounded),
          # W1042 (the r672 spare test): F3 rpcd never blocked
          ("rpcdlive", g_rpcdlive),
          # W1044 O2: a command's real start and close
          ("times", g_times),
          # TASKS #678: the owner's consent asked in order; TASKS #679 (c), (b): the credential trial's refusal, the deadline's cool-down
          ("ask", g_ask), ("credrevert", g_credrevert), ("cooldown", g_cooldown),
          # W1067 (TASKS #683): a trial that sits in O1 for 30 s reverts at once
          ("timero1", g_timer_o1),
          # TASKS #712 (W1113): the verdict counts resets after the change settled, against the rate before it
          ("timerloop", g_timer_loop),
          # TASKS #739 (W1162): trace's selection, wait, the dry run's effect classes, the persona trial + its OLT report, the
          # monitoring key (sandbox, and every method against the real rpcd)
          ("tracesel", g_tracesel), ("wait", g_wait), ("dryrun", g_dryrun), ("profiletry", g_profiletry), ("monitor", g_monitor),
          ("monitorlogin", g_monitorlogin),
          # W1264 (TASKS #766, #768): the consent, rebootdirect, run's undo rows, the inspect plans, profile:-, TV trials
          ("safety766", g_safety766), ("inspect768", g_inspect768), ("profilestdin", g_profilestdin), ("tvtrial", g_tvtrial),
          # W1334 part R4: the module's own trial (the Connection assistant's identity fix) the same with agent access off and on
          ("moduleoff", g_moduleoff),
          # W1334 part R5: a credential never recorded unrecognised (the facts in batches, a try with unread facts refused); R-1, R-3,
          # the boot step's cleaning of an older firmware's run lines
          ("credfail", g_credfail), ("r5", g_r5),
          # W1446 part RU (TASKS #871): the model report — every field from its document, nothing of the unit's identity
          ("modelreport", g_modelreport)]

# ===================================================================================================================== mutants
# (file, needle, replacement, the group that must fail)
MUTANTS = [
    # r684 part RV1b: the report's personal data from the RUNNING logger's document, the path its pack_file
    ("agent.c", "\treturn p == 0 ? AG_PD_MASKED : p == 1 ? AG_PD_INCLUDED : AG_PD_UNKNOWN;", "\t(void)p;\n\treturn AG_PD_MASKED;", "c", "reportpd"),
    ("agent.c", "\tif (!pw.n || !ag_pid_alive(jv_get_s64(pw, \"pid\", 0))) return AG_PD_UNKNOWN;", "\tif (!pw.n) return AG_PD_UNKNOWN;",
     "c", "reportpd"),
    ("agent.c", "\tif (!pw.n || !jv_get_str(pw, \"pack_file\", pk, sizeof pk) || !pk[0]) strlcpy(pk, AG_REPORT, sizeof pk);",
     "\tstrlcpy(pk, AG_REPORT, sizeof pk);", "c", "reportpd"),
    ("ag_issue.c", "url, rpath[0] ? \" and attach the report\" : \"\");", "url, \" and attach the report\");", "c", "issue"),
    # TASKS #712 (W1113): the reset-loop trigger and the verdict
    ("ag_timer.c", "if (r >= 0 && t->resets_last >= 0 && r > t->resets_last && settled(t, now)) {",
     "if (r >= 0 && t->resets_last >= 0 && r > t->resets_last && t->window_ms) {", "c", "timerloop"),
    ("ag_timer.c", "\tif (inwin >= AG_RESETS_LOOP && !loop_before(t))", "\tif (inwin >= AG_RESETS_LOOP)", "c", "timerloop"),
    ("ag_timer.c", "\tt->before_n = (n >= (s32)AG_RESETS_LOOP || complete) ? n : -1;",
     "\tt->before_n = (n >= (s32)AG_RESETS_LOOP || complete) ? -1 : -1;", "c", "timerloop"),
    ("ag_timer.c", "\t\tif (!st || obs < need) return \"settling\";", "\t\tif (!st) return \"settling\";", "c", "timerloop"),
    ("ag_timer.c", "(ploam == 5 && (u64)t->after_n * w * 2u <= (u64)t->before_n * obs)", "(ploam == 5)", "c", "timerloop"),
    ("ag_timer.c", "\t\t\tif (t->before_omcid_pid > 0 && pid != t->before_omcid_pid) resettle(t);\n",
     "\t\t\tif (0) resettle(t);\n", "c", "timerloop"),
    ("ag_events.c", "\t\tif ((g_rec.msg[2] & 0x40) && (g_rec.msg[2] & 0x1fu) == 15) n++;", "", "c", "timerloop"),
    ("agent.uc", "(v == 'settling') ? 'too-short' : v", "v", None, "timerloop"),
    # W1067: inspect's stdout_json (strict JSON only), state's services digest and ignored rule files, the O1 revert, the SHA-256
    ("../../lib/json/json.c", "\t\tif (c < 0x20) return NULL;\n\t\tif (c == '\\\\') {", "\t\tif (c == '\\\\') {", "c", "inspect"),
    ("../../lib/json/json.c", "\t\t\tif (u >= 0xd800 && u <= 0xdbff) {", "\t\t\tif (0) {", "c", "inspect"),
    ("ag_inspect.c", "\tif (parsed) jv_put(&sb, sj); else sb_puts(&sb, \"null\");", "\tsb_puts(&sb, \"null\");", "c", "inspect"),
    ("ag_state.c", 'put_val_or_null(sb, gp, "tcont.alloc_id");', 'put_val_or_null(sb, svc, "tcont.alloc_id");', "c", "read"),
    ("ag_state.c", "\t\tif (up) pr[k].up = true; else pr[k].down = true;", "\t\tpr[k].up = true;", "c", "read"),
    ("ag_timer.c", "\tif (t->synced && t->o1_since_ms && now - t->o1_since_ms >= AG_O1_S * 1000u)",
     "\tif (0)", "c", "timero1"),
    ("ag_timer.c", "\tif (ploam >= 2 || t->before_synced) t->synced = true;", "\tt->synced = true;", "c", "timero1"),
    # W1090 (TASKS #692): a router-side trial judged by omcid's service-level check
    ("ag_timer.c", "\t\tif (str_eq(cs, \"unanswered\"))\n\t\t\treturn", "\t\tif (0)\n\t\t\treturn", "c", "svccheck"),
    ("ag_timer.c", "\tif (since < 0 || since * 1000 + 999 < applied)", "\tif (since < 0)", "c", "svccheck"),
    # W1112: a check that could not watch is no verdict — read as a failure, it would revert a working change
    ("ag_timer.c", "\t\tif (str_eq(cs, \"unanswered\"))\n\t\t\treturn",
     "\t\tif (str_eq(cs, \"unanswered\") || str_eq(cs, \"unavailable\"))\n\t\t\treturn", "c", "svccheck"),
    ("ag_timer.c", "\treturn t->svc_answered ? JE_BETTER : JE_NONE;", "\treturn JE_NONE;", "c", "svccheck"),
    ("agent.uc", "\t\t\tif (c.judge && c.judge != 'line' && !same(c.old, c.new))\n\t\t\t\tjc[c.judge] = true;",
     "\t\t\tif (c.judge && c.judge != 'line' && c.judge != 'router' && !same(c.old, c.new))\n\t\t\t\tjc[c.judge] = true;", None,
     "svccheck"),
    # W1280: the timer dispatches on the journal's judge classes
    ("ag_timer.c", "\t{ \"router\", 0, NULL, NULL, router_watch, router_evidence },", "\t{ \"router_\", 0, NULL, NULL, router_watch, router_evidence },",
     "c", "svccheck"),
    ("ag_timer.c", "\t} else t->o1_since_ms = 0;", "\t}", "c", "timero1"),
    # TASKS #777 R2 (W1281): the draft claims the owner's consent; the section not handed to gh_issue
    ("ag_issue.c", "submit ? \"true\" : \"false\", bug ? \"true\" : \"false\", wait);",
     "\"true\", bug ? \"true\" : \"false\", wait);", "c", "issue"),
    ("ag_issue.c", "\tomng_json_strn(&ib, sb.buf, sb.len);\n", "\tsb_puts(&ib, \"\\\"\\\"\");\n", "c", "issue"),
    # ---- W1024 (W1022's nosy pass): one per finding fixed
    # 1: a boot-selecting variable back as an ordinary trial (the row gone; the boot scripts not followed; the refusal skipped)
    ("agent.uc", "'bootargs', 'committed_image', ", "'bootargs', ", None, "doors"),
    ("agent.uc", "\tif (bs[name])\n\t\treturn { door: 'slot', why: 'a script the boot command runs' };\n", "", None, "doors"),
    ("agent.uc", "\t\t\tif (c.door && !DOORS[c.door].trial)\n\t\t\t\tpush(errors, not_trial(c, r.why));",
     "\t\t\tif (false)\n\t\t\t\tpush(errors, not_trial(c, r.why));", None, "doors"),
    # 11: an ordinary variable (ipaddr) behind a door again
    ("agent.uc", "\t\tenv: [ 'goi_config' ],", "\t\tenv: [ 'goi_config', 'ipaddr' ],", None, "doors"),
    # the overlay wipe back without its door
    ("agent.uc", "\t\t\t[ '(^|[ /])(firstboot|jffs2reset|jffs2mark)( |$)',", "\t\t\t[ 'NEVERMATCHES',", None, "doors"),
    # 2: the closer a caller's word again (--by accepted; agent.uc's close reachable through omng agent; off while on; boot twice)
    ("agent.uc", "values: [ 'revert-after', 'heartbeat', 'join', 'note' ] }", "values: [ 'revert-after', 'heartbeat', 'join', 'note', 'by' ] }",
     None, "closer"),
    ("agent.c", "if (!vb || (vb->sys && vb->ucode)) {", "if (!vb || (str_eq(v, \"doc\") && vb->sys)) {", "c", "closer"),
    ("agent.c", "\tif (ag_enabled())\n\t\treturn ag_fail(AG_REFUSED, a.json, \"refused\"", "\tif (0)\n\t\treturn ag_fail(AG_REFUSED, a.json, \"refused\"",
     "c", "closer"),
    ("agent.c", "\tif (!boot_once()) {", "\tif (!boot_once() && 0) {", "c", "closer"),
    # 3: service: a program not resolved to its service; an unknown name read as stopped; a dotted name read as a path
    ("../common/omng_service.c", "\t\t\t\t\t\tif (cmd_is(in, name)) {", "\t\t\t\t\t\tif (cmd_is(in, name) && 0) {", "c", "service"),
    ("../common/omng_service.c", "\tif (!found && !has_init) {\n\t\tstatic char list", "\tif (0) {\n\t\tstatic char list", "c", "service"),
    ("../common/omng_service.c", "bool found = member(r, name, &svc);", "bool found = jv_get(r, name, &svc) || (0 && member(r, name, &svc));", "c",
     "service"),
    # 4: a never-made id and a closed one answered alike
    ("agent.uc", "code: 'no-such-experiment'", "code: 'not-revertible'", None, "trial"),
    # 5: the raw wrapping driver clock back in the events
    ("ag_events.c", '\t\t\t\tif (k.n == 11 && !memcmp(k.p, "\\"driver_ms\\"", 11)) continue;\n', "", "c", "events"),
    # 6: the index copied into a topic fetch again
    ("agent.c", '\tsb_puts(&sb, ",\\"text\\":");\n\tomng_json_strn(&sb, tx.buf, tx.len);',
     '\tsb_puts(&sb, ",\\"topics\\":[],\\"text\\":");\n\tomng_json_strn(&sb, tx.buf, tx.len);', "c", "read"),
    # W1210 (TASKS #729): a service row without its delivery; the process list unsorted; a kernel thread listed as a process
    ("ag_state.c", "\t\t\tput_val_or_null(sb, v, \"olt_vid\");\n\t\t\tsb_putc(sb, '}');",
     "\t\t\tsb_puts(sb, \"null\");\n\t\t\tsb_putc(sb, '}');", "c", "read"),
    ("ag_state.c", "\tqsort(rows, n, sizeof rows[0], prow_cmp);", "\t(void)prow_cmp;", "c", "read"),
    ("ag_state.c", "\tif (f[9] & PROC_PF_KTHREAD) return 0;\n", "", "c", "read"),
    # 7: inspect accepting any word (a write form of a read program)
    ("ag_inspect.c", "static const char *words_ok(const struct ag_read *r, int n, char **w, const char **bad)\n{",
     "static const char *words_ok(const struct ag_read *r, int n, char **w, const char **bad)\n{\n\tif (n >= 0) return NULL;", "c", "inspect"),
    # 8: try not asking the option validator
    ("agent.uc", "\tconst kr = key_refusals(changes);", "\tconst kr = {};", None, "trial"),
    # 9: get key: without the registry's format; the keys topic with a source path again
    ("../common/gpon_keys_facts.c", 'if (k) { gk_format_text(k, fmt, sizeof fmt); omng_json_str(sb, fmt); } else sb_puts(sb, "null");',
     'if (0 && k) { gk_format_text(k, fmt, sizeof fmt); omng_json_str(sb, fmt); } else sb_puts(sb, "null");', "c", "trial"),
    ("GUIDE.md", "\nuci:gpon.onu.uvlan live omcid DL uvlan", "\nuci:gpon.onu.uvlan live omcid DL uvlan ng/omcid/omcid_config.c", "guide",
     "read"),
    # W1116 (TASKS #702 item 10): a keys row naming its option bare again — try refuses what the topic says
    ("GUIDE.md", "\nuci:gpon.onu.tvlan live omcid DL tvlan", "\ngpon.onu.tvlan live omcid DL tvlan", "guide", "keystry"),
    # 10: a re-registration the OLT cannot see counted; the deferred apply never counted
    # (the rule is fixes.uc's — its own mutants are mutate_assist.py's attempt-*; these are the agent's CALLS of it)
    ("agent.uc", "\tif (F.attempt_apply(P, st, 'agent:' + id, rec, attempt_by(rec)))", "\tif (push(st.attempts, { time_s: time(), id: 'agent:' + id, what: 'apply' }) || true)",
     None, "costs"),
    ("agent.uc", "\tif (F.attempt_undo(P, st, 'agent:' + e.id, e, attempt_by(e)))", "\tif (push(st.attempts, { time_s: time(), id: 'agent:' + e.id, what: 'undo' }) || true)",
     None, "costs"),
    ("agent.uc", "\tconst sees = F.olt_sees(line);", "\tconst sees = true;", None, "costs"),
    # (a): run's rail — the env no longer read; the configuration no longer read; a file not restored; a program's undo not kept;
    # the snapshot kept beside a program's undo; the reset's record not read; a credential's value left in the command line
    # (W1283: the rail by snapshot)
    ("agent.uc", "\tif (cls == 'env') {\n\t\tconst x = env_read();", "\tif (cls == 'none') {\n\t\tconst x = env_read();", None, "runsave"),
    ("agent.uc", "\tif (cls == 'config') return { ok: true, v: dir_read('/etc/config') };", "\tif (cls == 'config') return { ok: true, v: {} };",
     None, "runsave"),
    ("agent.uc", "\t\t\tok = write_atomic(ROOT + c.path, v, c.mode ?? 0644);", "\t\t\tok = true;", None, "runsave"),
    ("agent.uc", "\t\tconst changes = length(cancels) ? cancels : length(lost) ? [] : snap;", "\t\tconst changes = snap;", None, "runsave"),
    ("agent.uc", "\t\tconst changes = length(cancels) ? cancels : length(lost) ? [] : snap;",
     "\t\tconst changes = [ ...snap, ...cancels ];", None, "runsave"),
    ("agent.uc", "\t\tconst changes = length(cancels) ? cancels : length(lost) ? [] : snap;",
     "\t\tconst changes = length(cancels) ? cancels : snap;", None, "runsave"),
    ("agent.uc", "match(env.pp_reset ?? '', /^[0-9]+$/)", "match(env.pp_reset ?? '', /^x$/)", None, "runsave"),
    ("agent.uc", "\t\tline = replace(line, v, '(hidden)');", "\t\tline = line;", None, "runsave"),
    ("agent.uc", "\tfor (let k in CRED_KEYS) {", "\tfor (let k in []) {", None, "runsave"),
    # (W1433 part AU1: the U-Boot credentials' VALUES off — runsave's fw_setenv nPassword case is hidden by its KEY now, so the
    #  value rule is pinned by runmask's twin case: the ASCII of the env's hex nPassword, typed with no key)
    ("agent.uc", "\t\tif (ENV_CRED[t] == 'credential' && env)", "\t\tif (false)", None, "runmask"),
    # W1433 part AU1 (runmask): each rule of a run's command line in the history off; the 'credential' filter dropped (the audit's
    # patch: goi_config's value hidden as if a credential); the capture whole again; the command's own timeout gone; the boot word's
    # ${ built into the regexp as written
    ("agent.uc", "\t\t(m, pre, name, eq) => (pre ?? '') + name + eq + '(hidden)');   // agent-mutant:cred_key_eq",
     "\t\t(m) => m);", None, "runmask"),
    ("agent.uc", "\t\t(m, head) => head + ' (hidden)');                      // agent-mutant:cred_key_setenv", "\t\t(m) => m);", None,
     "runmask"),
    ("agent.uc", "\t\t\t\tpush(forms, join('', map(hx, (x) => chr(x))));   // agent-mutant:cred_ascii_twin", "\t\t\t\t;", None,
     "runmask"),
    ("agent.uc", "\t\t\t\t'(hidden)');                                   // agent-mutant:cred_hex_twin", "\t\t\t\t(m) => m);",
     None, "runmask"),
    ("agent.uc", "\t\tif (ENV_CRED[t] == 'credential' && env)", "\t\tif (env)", None, "runmask"),
    ("agent.uc", "\t\tconst x = sh(sprintf('set -o pipefail; { timeout %d %s 2>&1 >&3 3>&- </dev/null | tail -c %d >%s 3>&-; } 3>&1 | ' +\n"
     "\t\t\t'tail -c %d >%s', tmo, argv_cmd(words), RUN_TAIL, q(dir + '/err'), RUN_TAIL, q(dir + '/out')), tmo + 10);",
     "\t\tconst x = sh(sprintf('%s >%s 2>%s </dev/null', argv_cmd(words), q(dir + '/out'), q(dir + '/err')), tmo);", None, "runmask"),
    ("agent.uc", "\t\tconst x = sh(sprintf('set -o pipefail; { timeout %d %s 2>&1 >&3 3>&- </dev/null | tail -c %d >%s 3>&-; } 3>&1 | ' +\n"
     "\t\t\t'tail -c %d >%s', tmo, argv_cmd(words),",
     "\t\tconst x = sh(sprintf('set -o pipefail; { %s 2>&1 >&3 3>&- </dev/null | tail -c %d >%s 3>&-; } 3>&1 | ' +\n"
     "\t\t\t'tail -c %d >%s', argv_cmd(words),", None, "runmask"),
    ("agent.uc", "\t\t\t\tconst re = regexp('^' + join('', map(match(w, /\\$\\{[A-Za-z0-9_]*\\}|\\$[A-Za-z0-9_]+|[A-Za-z0-9_]+|./g), (x) =>\n"
     "\t\t\t\t\t(length(x[0]) > 1 && substr(x[0], 0, 1) == '$') ? '[A-Za-z0-9_]*' :\n"
     "\t\t\t\t\tmatch(x[0], /^[A-Za-z0-9_]+$/) ? x[0] : '.*')) + '$');   // agent-mutant:boot_word",
     "\t\t\t\tconst re = regexp('^' + replace(w, /\\$\\{[^}]*\\}|\\$[A-Za-z0-9_]+/g, '[A-Za-z0-9_]*') + '$');", None, "runmask"),
    ("agent.uc", "\tif (substr('' + c.target, 0, 5) == 'file:' || length(t) > 120)", "\tif (false)", None, "runsave"),
    # 12: a reply member its reference lacks (the strict reply check) 
    ("agent.uc", "\t\trestarted: r.restarted ?? [], olt: x.rep, error:", "\t\trestarted: r.restarted ?? [], olt: x.rep, spare: 1, error:", None,
     "trial"),
    # 13: the http topic without its codes
    ("GUIDE.md", "\ncodes JSON-RPC error", "\ncodez JSON-RPC error", "guide", "read"),
    # the journal written AFTER the apply (never before it): a crash mid-apply leaves nothing to revert
    ("agent.uc", "if (!jwrite(A.open, e))\n\t\t\treturn { ok: false, code: 'failed', error: 'cannot write the journal '",
     "if (false)\n\t\t\treturn { ok: false, code: 'failed', error: 'cannot write the journal '", None, "crash"),
    ("agent.uc", "\tfor (let i = length(chs) - 1; i >= 0; i--) {", "\tfor (let i = length(chs) - 1; i >= 1; i--) {", None, "trial"),
    ("agent.uc", "\t\tif (c.door && DOORS[c.door].trial && !accept[c.door])\n\t\t\tneeds[c.door] = true;", "\t\t(c.door);", None,
     "doors"),
    ("agent.uc", "\tif (c.credential)\n\t\treturn '(hidden)';", "\tif (false)\n\t\treturn '(hidden)';", None, "creds"),
    # W1280: a credential is the option table's class (judge credential), not a name list
    ("agent.uc", "\t\tc.credential = !f || !!(f.secret || f.judge == 'credential');", "\t\tc.credential = !f || !!f.secret;",
     None, "creds"),
    ("agent.uc", "\t\tif (e.state == 'trial' && e.across_reboot && e.reboot_announced", "\t\tif (e.state == 'trial'", None, "boot"),
    ("agent.c", "if (m != 1) {\n\t\t\tif (m == -1)", "if (m == 0) {\n\t\t\tif (m == -1)", "c", "foreign"),
    ("ag_timer.c", "if (!why && t.deadline >= 0 && now >= (u64)t.deadline) {", "if (0) {", "c", "timer"),
    # TASKS #796: the timer's own bound moved under the ordering the timer group asserts (omcid gone 20 s: no revert yet)
    ("ag_timer.c", "#define AG_OMCID_DOWN_S     30u", "#define AG_OMCID_DOWN_S     10u", "c", "timer"),
    ("../config_onu/boot/cb_pure.c", '\t{ "A", CB_EARLY, "agent", "agent journal", 0, 0, NULL, 120 },\n', "", "c", "plan"),
    # W993: the report's age back on the wall clock (the file's mtime) — an NTP step after the pack moves it
    ("ag_state.c", 'sb_printf(&sb, "%lld", (long long)(up / 1000u - (u64)pack_up));',
     'sb_printf(&sb, "%lld", (long long)(time(NULL) - st.st_mtime));', "c", "read"),
    # ---- W1098 (TASKS #702, W1094's outside-agent run): one per item
    # 1: a file name read as a document again (doc:events silently = events.json); the topic's name no longer mapped to its file
    ("ag_state.c", "\tif (other) {", "\tif (0) {", "c", "read"),
    ("ag_state.c", 'snprintf(rel, sizeof rel, AG_RUN_DIR "/%s.json", row ? row->file : name);',
     'snprintf(rel, sizeof rel, AG_RUN_DIR "/%s.json", name);', "c", "read"),
    # 2: the PLOAM messages the ring kept near a state change (Deactivate_ONU-ID) not read
    ("ag_events.c", '\tring(d, "ngd_events.ploam_kept", K_PLOAM_MSG, &kept_oldest);', "\t(void)kept_oldest;", "c", "events"),
    # 3: a loss said only past a cursor again (--since 0: lost []), and the rings' own counters ignored
    ("ag_events.c", "\treturn from_start || oldest == UINT64_MAX || since_t < oldest;", "\treturn !from_start && since_t < oldest;",
     "c", "events"),
    ("ag_events.c", "\t\ts64 n = jv_get_s64(d, R[i].lost, 0);", "\t\ts64 n = 0;", "c", "events"),
    # 4: trace's reply unbounded again; the HTTP door's size refusal gone (an empty success); --from-ms not honoured
    ("ag_events.c", "\t\tif (!f.summary && sb.len > AG_REPLY_MAX - 8192u) { more = true; break; }", "", "c", "events"),
    ("rpcd/omci.agent", "\t\tif (length(out) > REPLY_MAX)", "\t\tif (false)", "rpcd", "rpcd"),
    ("ag_events.c", "\t\t\t\tif (rec_t(&g_rec) >= from_ms) break;", "\t\t\t\tbreak;", "c", "events"),
    # 5: every moment's wall time the reply's now (a wall clock that maps nothing)
    ("agent.c", "\ts64 w = off + (s64)t_ms;", "\ts64 w = off + (s64)ag_uptime_ms();", "c", "events"),
    # 6: the DDM floor word (1 = a zero reading) read as a power, not the monitor's RSSI (the assistant's rule)
    ("ag_state.c", "\tif (d4 > 1) {", "\tif (d4 > 0) {", "c", "read"),
    # 7: omcid_start from the envelope's two whole seconds again (it moved by 1 s between reads)
    ("ag_events.c", '\ts64 t = jv_get_s64(d, "omcid.start.mono_ms", -1);',
     '\ts64 t = (jv_get_s64(d, "updated_s", -1) - jv_get_s64(d, "uptime_s", -1)) * 1000;', "c", "events"),
    # 8: doc:live without its sample's age and the why
    ("ag_state.c", '\tif (str_eq(name, "live")) {', "\tif (0) {", "c", "read"),
    # 9: the minute history read as a page watching it (starts the 1-s sampling)
    ("ag_events.c", '\\"watch\\":false}', '\\"watch\\":true}', "c", "live"),
    # (drop): a drop record's lists copied into its event
    ("ag_events.c", "jv_is(v, '[') ||", "", "c", "events"),
    # ---- W1288 (TASKS #702 re-audit on the reworked agent): one per gap closed
    # 1: the reference sends an agent to a document name get does not read
    ("GUIDE.md", "get doc:drops first", "get doc:drop first", "guide", "read"),
    # 2: a diagnose row naming a PLOAM message sends the agent to the O-states kind
    ("GUIDE.md", "events --kinds ploam_msg (Request_Password", "events --kinds ploam (Request_Password", "guide", "read"),
    # 3: the drops the store replaced unsaid; an omci_ngd restart's lost ring entries unsaid
    ("ag_events.c", '\ts64 gone = jv_get_s64(d, "drops.replaced", 0);', "\ts64 gone = 0;", "c", "events"),
    ("ag_events.c", '\tif (jv_get_s64(g_drops, "drops.restarts", 0) <= 0) return;', "\treturn;", "c", "events"),
    # (the coordinator's a + b): omci_ngd's gap windows unsaid; an ended window said past the cursor
    ("ag_events.c", "\t\t\t\tif (kinds & (1u << ks[i])) lost_gap(ks[i], src, (u64)from, to);", "\t\t\t\tif (0) lost_gap(ks[i], src, (u64)from, to);", "c",
     "events"),
    ("ag_events.c", "\t\t\tif (!(from_start || to < 0 || since_t < (u64)to)) continue;", "", "c", "events"),
    # 6: the received power off the assistant's conversion (state and telemetry agree with each other, not with it)
    ("ag_state.c", "*mw = (double)raw / RSSI_MW_DIV;", "*mw = (double)raw / 100000.0;", "c", "read"),
    # 7: the burst at the recording's edge an event again (its t_ms the oldest record held: it moves)
    ("ag_events.c", "\t\t\tif (wrapped && t - oldest <= REF_BURST_MS) {", "\t\t\tif (0) {", "c", "events"),
    # ---- W1002 (W1001 F1-F10): one per defect fixed
    # F1: rpcd's --json back AFTER the caller's words: a `run` command gets it as its last argument
    ("rpcd/omci.agent", "let argv = verb + '\\0--json\\0';\n\tfor (let w in words)\n\t\targv += w + '\\0';\n",
     "let argv = verb + '\\0';\n\tfor (let w in words)\n\t\targv += w + '\\0';\n\targv += '--json\\0';\n", "rpcd", "rpcd"),
    # F2: "the experiments are in it" whatever the logger packed
    ("agent.c", "bool any = entries || open_now, inside = pa == 1;", "bool any = entries || open_now, inside = true;", "c", "agentev"),
    # F3: an option the registry does not know read as `live` again
    ("../common/gpon_keys_facts.c", 'if (k) omng_json_str(sb, k->effect); else omng_json_str(sb, gk_registry_covers(key) ? "none" : "unknown");',
     'if (k) omng_json_str(sb, k->effect); else omng_json_str(sb, "live");', "c", "read"),
    ("agent.uc", "\t\t\tif (c.note)\n\t\t\t\tprint('    ' + c.note + '\\n');\n", "", None, "trial"),
    # F5: who STARTED it printed as who closed it
    ("agent.c", "const char *closer = byc[0] ? byc : by;", "const char *closer = by;", "c", "timer"),
    # F6: the agent event's time from the wall clock again (it moves between reads); the ring's kind not renamed; the started
    # event only while the experiment is open
    ("ag_events.c", "s64 t = jv_get_s64(e, ms_key, -1);",
     's64 t = (s64)up - ((s64)time(NULL) - jv_get_s64(e, "started_s", 0)) * 1000;', "c", "agentev"),
    ("ag_events.c", 'if (k.n == 6 && !memcmp(k.p, "\\"kind\\"", 6)) sb_puts(&g_x, "\\"type\\"");',
     'if (0) sb_puts(&g_x, "\\"type\\"");', "c", "agentev"),
    ("ag_events.c", 'if ((x = agent_at(e, "started_up_ms", "started_boot", up, boot8))) {',
     'if (open && (x = agent_at(e, "started_up_ms", "started_boot", up, boot8))) {', "c", "agentev"),
    # F7: the open experiment left out of history
    ("agent.c", 'bool open_shown = od.n && jv_get_str(od, "id", oid, sizeof oid) && (!id || str_eq(oid, id));',
     'bool open_shown = false;', "c", "trial"),
    # F8: the guide's switch-off line gone
    ("GUIDE.md", "uci set omci_agent.main.enabled=0; uci commit omci_agent; /etc/init.d/omci_agent reload",
     "uci set omci_agent.main.enabled=1", "guide", "read"),
    # W1004: a topic's size in the index not the size the applet cuts (the fresh reader budgets on it)
    ("GUIDE.md", "(TARGET grammar)\nsafety ", "(TARGET grammar)\nsafety 1", "guide", "read"),
    # W1004: the parser's range check gone (events --wait 99 accepted)
    ("agent.c", "if (parse_u32_full(v, 10, &x) || x < o->lo || (o->hi && x > o->hi)) {", "if (parse_u32_full(v, 10, &x)) {", "c", "ref"),
    # W1004: the reference's exit topic loses a code (the fresh reader then answers it wrong)
    ("GUIDE.md", "\n4 another action holds the lock\n", "\n", "guide", "ref"),
    # F9: the dry run's side effects not printed
    ("agent.uc", "for (let a in (c.also ?? []))", "for (let a in [])", None, "trial"),
    # F10: a closed trial's verdict left `pending`; the timer's pid file left by a SIGTERM; a document's age gone; HTTP "yes"
    # while off
    ("agent.uc", "return (v == '' || v == 'pending') ? 'undecided' : (v == 'settling') ? 'too-short' : v;", "return v || 'pending';", None, "trial"),
    ("ag_timer.c", "\t(void)sigaction(SIGTERM, &sa, NULL);\n", "", "c", "timerterm"),
    ("ag_state.c", 'if (upd >= 0 && (u64)upd <= up_s) sb_printf(sb, "%llu", (unsigned long long)(up_s - (u64)upd)); else sb_puts(sb, "null");',
     'if (0 && upd >= 0 && (u64)upd <= up_s) sb_printf(sb, "%llu", (unsigned long long)(up_s - (u64)upd)); else sb_puts(sb, "null");',
     "c", "read"),
    ("agent.c", ': en ? "yes (rpcd object omci.agent)"', ': true ? "yes (rpcd object omci.agent)"', "c", "read"),
    # W1007: the HTTP login — a stale empty-password login of the user kept (rpcd would accept ANY password for it)
    ("ag_auth.c", "if (others && rpcd_drop_others(idx, others, &ch)) {", "if (0) {", "c", "auth"),
    # switching off leaves the user's sessions alive
    ("ag_auth.c", "\tif (r->changed) r->sessions = sessions_kill(d->user);\n\treturn AG_OK;\n}", "\treturn AG_OK;\n}", "c", "auth"),
    # the ACL group grants page too (the real rpcd must refuse it)
    ("rpcd/omci-agent.json", '"inspect", "wait", "telemetry", "model_report" ]', '"inspect", "wait", "telemetry", "model_report", "page" ]', "acl", "login"),
    # an agent call does not restart the idle count
    ("ag_auth.c", "\t\t\thave = true;\n\t\t\tlast = now;", "\t\t\thave = true;", "c", "idle"),
    # the page's prompt without the login line / with it while the token is not readable
    ("rpcd/omci.agent", "(TOKEN) ?? '', '\\n')[0] ?? '');\n\treturn match(t, /^[0-9a-f]{32}$/) ? t : null;",
     "(TOKEN) ?? '', '\\n')[0] ?? '');\n\treturn null;", "rpcd", "rpcd"),
    # issue: every option's values shown (an identity option's value reaches the draft)
    ("ag_issue.c", "static bool name_ok(const char *target)\n{", "static bool name_ok(const char *target)\n{\n\tif (target) return true;", "c", "issue"),
    # status: the reachability read from the sandbox's ROOT ignored (the unit's own /etc read instead: absent in the box)
    ("agent.c", 'snprintf(cd, sizeof cd, "%s/etc/config", ag_root());\n\tsnprintf(rd, sizeof rd, "%s/etc/rc.d", ag_root());',
     'snprintf(cd, sizeof cd, "/etc/config");\n\tsnprintf(rd, sizeof rd, "%s/etc/rc.d", ag_root());', "c", "reach"),
    # TASKS #777 R2: the github door's sentence no longer read from gh_issue (agent.uc's table has no github row)
    ("agent.uc", "\tif (k != 'github')\n\t\treturn ASK[k];", "\tif (true)\n\t\treturn ASK[k];", None, "ask"),
    # issue: --submit posted without the owner's go (the door's flag)
    ("ag_issue.c", "if (submit && !ag_flag(&a, \"--accept-one-way=github\")) {", "if (0) {", "c", "issue"),
    ("ag_state.c", "\tif (stat(full, &a)) return false;", "\tif (full) return false;", "c", "issue"),
    # W1135 (TASKS #726 C): the module line back on the device tree's model; stick_id's fit list ignored
    ("ag_issue.c", "\tif (!d.n || !jv_get_str(d, \"stick_id.board.verdict\", verdict, sizeof verdict)) {",
     "\tif (1) {\n\t\tsb_puts(sb, model);", "c", "issue"),
    ("ag_issue.c", "pass ? \"stick_id.board.models\" : \"stick_id.board.fits\"", "\"stick_id.board.models\"", "c", "issue"),
    # the token reaches status (a status answer is what LuCI, the logs and the agents read)
    ("agent.c", 'sb_printf(&sb, ",\\"ready\\":%s,\\"idle_off_s\\":%u,\\"off_in_s\\":", lv.ready ? "true" : "false", lv.idle_off);',
     'sb_printf(&sb, ",\\"ready\\":%s,\\"idle_off_s\\":%u,\\"off_in_s\\":", lv.ready ? "true" : "false", lv.idle_off); '
     '{ char t_[512]; if (io_read_file(ag_p(AG_TOKEN), t_, sizeof t_) > 32) { t_[32] = 0; sb_printf(&sb, "\\"%s\\",\\"t\\":", t_); } }',
     "c", "tokenleak"),
    # ---- W1037 (W1032 R3 #1-#13): one per fix
    # F1: the checker's verdict on a value no door again; a checker that cannot judge = no door
    ("agent.uc", "\t\t\tif (length(filter(ck.findings, (f) => index(v[1], f.finding) >= 0)))", "\t\t\tif (false)", None, "effects"),
    ("agent.uc", "\t\t\tif (!ck.judged)\n\t\t\t\treturn { door: d, why: 'the boot loader checker could not judge this value' };\n", "",
     None, "effects"),
    # F2: the reset's marker an ordinary variable; unit_env reset --go back to the cancel rail alone
    ("agent.uc", "\t\tenv: [ 'pp_reset' ],", "\t\tenv: [],", None, "effects"),
    ("agent.uc", "\t\t\t[ 'unit_env reset .*--(go|preinit)',", "\t\t\t[ 'NEVERMATCHES',", None, "effects"),
    # F3: the uci routes ignored; the derived goi_config written by the trial itself; a pending import no door for run
    ("agent.uc", "\tfor (let u in uci_routes(changes)) {", "\tfor (let u in []) {", None, "effects"),
    ("agent.uc", "if (same(c.old, c.new) || c.derived) continue;", "if (same(c.old, c.new)) continue;", None, "effects"),
    ("agent.uc", "\tfor (let u in uci_routes(null))\n\t\tif (u.pending) {", "\tfor (let u in [])\n\t\tif (u.pending) {", None, "effects"),
    # F15: the agent's own access settings writable again (try; run)
    ("agent.uc", "\t\t\tif (c.cfg == OWNER_ONLY) {", "\t\t\tif (false) {", None, "effects"),
    ("agent.uc", "\tconst own = owner_only(words);\n\tif (own)\n\t\trefuse(6, 'refused', own);\n", "", None, "effects"),
    # W1264 (TASKS #766, #768)
    ("agent.uc", "\t\t\tif (OWNER_KEYS[c.cfg + '.' + c.sec + '.' + c.opt]) {", "\t\t\tif (false) {", None, "safety766"),
    ("agent.uc", "\tfor (let k in keys(OWNER_KEYS))\n", "\tfor (let k in [])\n", None, "safety766"),
    ("agent.uc", "\t\t\tif (rf?.judge == 'reboot' && c.new != null && index(rf.unchanged ?? [ null ], '' + c.new) < 0) {",
     "\t\t\tif (false) {", None, "safety766"),
    ("agent.uc", "\tfor (let id in sort(keys(D.read_state(P).fixes ?? {})))", "\tfor (let id in [])", None, "safety766"),
    ("agent.uc", "\t\tif (!undo0[k])\n", "\t\tif (true)\n", None, "safety766"),
    ("agent.uc", "\tif (cls == 'profiles') return { ok: true, v: dir_read(A.profiles_rel) };", "\tif (cls == 'profiles') return { ok: true, v: {} };",
     None, "safety766"),
    ("agent.uc", "\tif (cls == 'olt_fw') return { ok: true, v: file_read(A.olt_fw_state) };", "\tif (cls == 'olt_fw') return { ok: true, v: {} };",
     None, "safety766"),
    ("agent.uc", "\t\tif (st && st.type == 'link')\n", "\t\tif (false)\n", None, "safety766"),
    ("agent.uc", "\t\tif (v != null && !fs.symlink(v, ROOT + c.path))", "\t\tif (false)", None, "safety766"),
    ("ag_inspect.c", "\t\tif (r->opts[k].req && !(seen & (1u << (k & 31u)))) { *bad = r->opts[k].name; return \"is required for this read\"; }",
     "\t\tif (0) { *bad = r->opts[k].name; return \"is required for this read\"; }", "c", "inspect768"),
    ("ag_inspect.c", "\treturn !strstr(w, \"/../\") && !(n >= 3 && !strcmp(w + n - 3, \"/..\"));", "\treturn true;", "c", "inspect768"),
    ("ag_inspect.c", "\tif (!(pn == 1 && str_eq(argv[dd + 2], \"--help\"))) {", "\tif (true) {", "c", "inspect768"),
    ("agent.uc", "\t\tif (length(text) > PROFILE_STDIN_MAX)", "\t\tif (false)", None, "profilestdin"),
    ("agent.uc", "\tpush(AT_EXIT, stdin_profile_done);\n", "", None, "profilestdin"),
    ("rpcd/omci.agent", "const STDIN_VERBS = { try: true };", "const STDIN_VERBS = { try: true, run: true };", "rpcd", "profilestdin"),
    ("ag_timer.c", "\tif (t->tv_before == 1 && !t->tv_after && ch > 0 && rs - t->tv_base_rs >= (s64)AG_TV_QUIET_S)",
     "\tif (0)", "c", "tvtrial"),
    ("ag_timer.c", "\treturn !t->tv_after ? JE_WAITING : (t->tv_before == 1) ? JE_HELD : JE_BETTER;", "\treturn JE_HELD;", "c",
     "tvtrial"),
    ("agent.uc", "\t\t\tif (c.judge && c.judge != 'line' && !same(c.old, c.new))\n\t\t\t\tjc[c.judge] = true;",
     "\t\t\tif (c.judge && c.judge != 'line' && c.judge != 'tv' && !same(c.old, c.new))\n\t\t\t\tjc[c.judge] = true;", None,
     "tvtrial"),
    # F4: a failed env read taken as an empty env; the revert writing over a value it cannot read; get env: unreadable = absent
    ("agent.uc", "\treturn { ok: r.rc == 0 && n > 0, vars: vars };", "\treturn { ok: true, vars: vars };", None, "envfail"),
    ("agent.uc", "\t\tif (!nv.ok) {", "\t\tif (false) {", None, "envfail"),
    ("ag_state.c", "\tlong n = ag_env_read(g_val, sizeof g_val);\n\tif (n < 0) {", "\tlong n = ag_env_read(g_val, sizeof g_val);\n\tif (n < -1000) {",
     "c", "envfail"),
    # (W1037: a kept record's failed revert deleted the record)
    ("agent.uc", "\tif (outcome == 'revert-failed') {", "\tif (outcome == 'revert-failed' && !from_old) {", None, "envfail"),
    # F5: the door's child gone (the write verb in the door's own process again); the signal handlers gone; rc 143 not a timeout
    ("agent.c", "\tif (g_door) return door_ucode(av, envp, json);", "\tif (0) return door_ucode(av, envp, json);", "c", "door"),
    ("agent.uc", "for (let sg in [ 'TERM', 'HUP', 'INT', 'PIPE' ])", "for (let sg in [])", None, "door"),
    ("rpcd/omci.agent", "const stopped = rc == 143 || rc == 124;", "const stopped = rc == 124;", "rpcd", "door"),
    # F6: the timer stops at a join's `applying` again; the failed join's path without its timer start
    ("ag_timer.c", '!(str_eq(state, "trial") || str_eq(state, "applying") || str_eq(state, "reverting"))', '!str_eq(state, "trial")', "c",
     "join"),
    ("agent.uc", "\t\t\t\t\tjwrite(A.open, e);\n\t\t\t\t\ttimer('start');\n", "\t\t\t\t\tjwrite(A.open, e);\n", None, "join"),
    # F7: the calibration vote ignored; the journal's own goi_config change not recognised; no warning for an unproven journal
    ("agent.c", "\tint cal = vote_calibration(d), chip = vote_chip(d);", "\tint cal = vote_calibration(d) * 0 - 1, chip = vote_chip(d);",
     "c", "foreign"),
    ("agent.c", "\t\t\t\tif (same) return 1;", "\t\t\t\tif (same && 0) return 1;", "c", "foreign"),
    ("agent.c", "int a = hex_digit((unsigned char)s[2 * i]), b = hex_digit((unsigned char)s[2 * i + 1]);",
     "int a = s[2 * i] >= 'a' ? s[2 * i] - 'a' + 10 : s[2 * i] - '0', b = s[2 * i + 1] >= 'a' ? s[2 * i + 1] - 'a' + 10 : "
     "s[2 * i + 1] - '0';", "c", "foreign"),
    ("agent.uc", "\t\tconst warning = join_warn(at.warning, unproven);", "\t\tconst warning = at.warning;", None, "foreign"),
    # F8: a person's --why back in `why`; the do reboot text carried into the reboot record
    ("agent.uc", "\tconst sys_why = (by == 'person') ? null : why;", "\tconst sys_why = why;", None, "privacy"),
    ("agent.uc", "'the agent API (omng agent do reboot, ' + id + ')'", "'the agent API: ' + (o.why ?? '')", None, "privacy"),
    # F9: run without the lock; the lock not kept fresh; the timer counting a busy close as a failed revert
    ("agent.uc", "\tconst r = locked(() => {\n\t\t// W1440 part TU: a run holds the lock", "\tconst r = ((fn) => fn())(() => {\n\t\t// W1440 part TU: a run holds the lock",
     None, "runlock"),
    ("agent.uc", "\t\tlock_keeper();\n", "", None, "runlock"),
    ("ag_timer.c", "\t\t\t}\n\t\t\tif (rc == AG_BUSY) {", "\t\t\t}\n\t\t\tif (0) {",
     "c", "runlock"),
    # F10: the record just written pruned; F11: the last 20 entries only, no size bound; F12: a 32-KiB journal reader again
    ("agent.uc", "\t\tif (f == keep + '.json')\n\t\t\tcontinue;\n", "", None, "bounds"),
    ("agent.uc", "\tfor (let h in history_lines()) {", "\tfor (let h in slice(history_lines(), -20)) {", None, "bounds"),
    ("agent.uc", "\twhile (length(text) > DOC_MAX && length(hist)) {", "\twhile (false) {", None, "bounds"),
    ("ag_json.c", "(u64)st.st_size >= AG_JV_FILE_MAX", "(u64)st.st_size >= 32768u", "c", "bounds"),
    # F13: the reach off the configuration again (the live ruleset ignored); a conditional accept read as open
    ("agent.c", "\tR.is_live = ag_fw_live(&R.live, &R.loaded) == 0;", "\tR.is_live = false;", "c", "reach"),
    ("ag_fwlive.c", "\t\tif (cond) { p->some = true; return V_CONT; }", "\t\tif (0) { p->some = true; return V_CONT; }", "c", "reach"),
    # ---- W1042 (the r672 spare test)
    # F3: the plugin blocking rpcd again (a wait inside the call); F4: fw4's icmpv6 concatenation read as unknown again; F5: get
    # doc: a read error as absent, a fixed 64 KiB document buffer; 8h: a dry run refusing at the door; an in-place import a door
    ("rpcd/omci.agent", "\tif (started !== true)\n\t\treturn shape ? shape(started) : started;\n\treturn req.defer();",
     "\tif (started !== true)\n\t\treturn shape ? shape(started) : started;\n\tsystem('sleep 6');\n\treturn req.defer();", "rpcd", "rpcdlive"),
    ("ag_fwlive.c", "&& other_l4(proto)) return M_FALSE;\n\t\t\t}", "&& other_l4(proto) && 0) return M_FALSE;\n\t\t\t}", "c", "reach"),
    ("ag_state.c", "\tif (n == -ENOENT) {\n\t\tsb_puts(sb, \",\\\"ok\\\":true,\\\"exists\\\":false",
     "\tif (n < 0) {\n\t\tsb_puts(sb, \",\\\"ok\\\":true,\\\"exists\\\":false", "c", "bounds"),
    ("ag_json.c", "\tif ((u64)st.st_size >= AG_JV_FILE_MAX) return -EFBIG;", "\tif ((u64)st.st_size >= 65536u) return -EFBIG;", "c", "bounds"),
    ("agent.uc", "\t\tif (o.dry_run) {\n\t\t\tconst at = attempts_check(counted, o.i_understand, 'apply', null, true);",
     "\t\tif (o.dry_run && !length(p.needs)) {\n\t\t\tconst at = attempts_check(counted, o.i_understand, 'apply', null, true);",
     None, "effects"),
    ("agent.uc", "\t\t\tif (!pending && writes == null)\n\t\t\t\tcontinue;", "\t\t\tif (false)\n\t\t\t\tcontinue;", None, "effects"),
    # (W1037: the calibration counted as a re-registration again)
    ("agent.uc", "\t\tc.judge = ENV_CRED[c.target] ?? 'line';", "\t\tc.judge = (ENV_CRED[c.target] != null) ? 'credential' : 'line';",
     None, "effects"),
    # W1044 O2: a command's start stamped at its write again
    ("agent.uc", "started_s: start.s, closed_s: time(), started_up_ms: start.up_ms,", "started_s: time(), closed_s: time(), started_up_ms: uptime_ms(),",
     None, "times"),
    # ---- TASKS #678: the owner's consent asked in order (ask, why, flag) — ask_owner's order, the ASK row a refusal names, the dry
    # run's question, run's door refusal, the prompt's rule line back
    ("agent.uc", "\treturn sprintf('Ask the owner first. Tell them: %s%s. Only if they agree, %s.', why, detail ? ' (' + detail + ')' : '', how);",
     "\treturn sprintf('Only if they agree, %s. Ask the owner first. Tell them: %s%s.', how, why, detail ? ' (' + detail + ')' : '');",
     None, "ask"),
    ("agent.uc", "\t\treturn ask_owner([ 'cooldown' ], sprintf(", "\t\treturn ask_owner([ 'accepted' ], sprintf(", None, "ask"),
    ("agent.uc", "ask: length(asks) ? join(' ', asks) : null,\n", "ask: null,\n", None, "ask"),
    ("agent.uc", "\t\t\t\terror: ask_owner(missing, 'the command: '", "\t\t\t\terror: 'needs a door' || ask_owner(missing, 'the command: '",
     None, "ask"),
    ("rpcd/omci.agent", "(it undoes itself unless confirmed).\\n' +",
     "(it undoes itself unless confirmed). Ask me before a one-way door and before re-registering more than twice in a day.\\n' +",
     "rpcd", "rpcd"),
    # ---- TASKS #679: the agent's calls of the attempt rule — the cool-down on a person's revert and at the deadline, the
    # refused verdict stored, the credential flag, the timer's refusal trigger and its start guard, the deadline's deferral
    ("agent.uc", "\tif (!(by == 'person' || (by == 'timer' && trigger == 'deadline')))", "\tif (!(by == 'timer' && trigger == 'deadline'))",
     None, "attempts"),
    ("agent.uc", "\tif (!(by == 'person' || (by == 'timer' && trigger == 'deadline')))", "\tif (!(by == 'person'))", None, "cooldown"),
    ("agent.uc", "\t\tif (F.attempt_mark(st, 'agent:' + e.id, 'refused'))", "\t\tif (false && F.attempt_mark(st, 'agent:' + e.id, 'refused'))",
     None, "credrevert"),
    ("agent.uc", "\t\t\tif (c.judge && c.judge != 'line' && !same(c.old, c.new))\n\t\t\t\tjc[c.judge] = true;",
     "\t\t\tif (c.judge && c.judge != 'line' && c.judge != 'credential' && !same(c.old, c.new))\n\t\t\t\tjc[c.judge] = true;", None,
     "credrevert"),
    ("agent.uc", "const g = F.attempt_gate(P, st, { what: what, automated: true, undo_of: undo_of, ack: !!ack });",
     "const g = F.attempt_gate(P, st, { what: what, automated: false, undo_of: undo_of, ack: !!ack });", None, "attempts"),
    ("ag_timer.c", "\tif (t->moved && ploam == 2 && prev >= 3 && prev <= 5) {", "\tif (0) {", "c", "credrevert"),
    # W1053: the candidate reverted without the rule's judgement (a window not given = a rejection again); the 60-s O5 grace back
    ("agent.uc", "\t\tif (n < F.REJECT_K)\n", "\t\tif (false)\n", None, "credrevert"),
    ("ag_timer.c", "\t{ \"credential\", AG_CRED_GRACE_S,", "\t{ \"credential\", 0,", "c", "credrevert"),
    # the orchestrator's decision: K consecutive rejections (fixes.uc, the rule's own file: kind assist) — K = 1; the count not
    # reset by an acceptance
    ("fixes.uc", "const REJECT_K = 4;", "const REJECT_K = 1;", "assist", "credrevert"),
    ("fixes.uc", "\t\tfor (let x in accepted_sessions(L, j.tl))\n\t\t\tfrom = max(", "\t\tfor (let x in [])\n\t\t\tfrom = max(",
     "assist", "credrevert"),
    # (the old credential's rejections before the apply never count — the rule's judgement start; the timer's own start guard only
    # saves asks: it is not behaviour-bearing since the rule judges every candidate)
    ("fixes.uc", "\t\tconst j = judged_from(a, L);\n\t\tlet from = j.from;", "\t\tconst j = judged_from(a, L);\n\t\tlet from = 0;", "assist",
     "credrevert"),
    ("ag_timer.c", "\t\t\tif (rc == AG_NEED_ACK && trig && str_eq(trig, \"deadline\")) {", "\t\t\tif (0) {", "c", "cooldown"),
    ("ag_timer.c", "\t\t\ttrig = \"deadline\";\n", "\t\t\ttrig = NULL;\n", "c", "cooldown"),
    # F14: the heartbeat on the wall clock again
    ("ag_timer.c", "\tif (t->heartbeat_s && now - t->beat_ms >= (u64)t->heartbeat_s * 1000u) return",
     "\tstruct timespec rt_;\n\tclock_gettime(CLOCK_REALTIME, &rt_);\n\tif (t->heartbeat_s && rt_.tv_sec - t->beat_seen.tv_sec >= (time_t)t->heartbeat_s) return",
     "c", "clock"),
    # ---- TASKS #739 (W1162)
    # item 2: the class filter ignored; --last counting record numbers instead of matches; the summary's refusals not counted
    ("ag_events.c", "\tif (f->ncls) {\n\t\tu32 c = (u32)r->msg[4] << 8 | r->msg[5], i;", "\tif (0) {\n\t\tu32 c = (u32)r->msg[4] << 8 | r->msg[5], i;",
     "c", "tracesel"),
    ("ag_events.c", "\tu32 skip = filtered && last && matches > last ? matches - last : 0;", "\tu32 skip = 0;", "c", "tracesel"),
    ("ag_events.c", "\tif (res >= 0) { t->answers++; if (res) t->refused++; }", "\tif (res >= 0) { t->answers++; }", "c", "tracesel"),
    # item 3: no subscription (the wait polls only); a multicast service taken for an internet one
    ("ag_wait.c", "\t\t\tif (subs[i].fd < 0 && now >= subs[i].next_try) sub_start(&subs[i], now);",
     "\t\t\tif (0 && subs[i].fd < 0 && now >= subs[i].next_try) sub_start(&subs[i], now);", "c", "wait"),
    ("ag_wait.c", "\t\ts->internet = !mc && !str_eq(s->role, \"broadcast\") && !absent;", "\t\ts->internet = true;", "c", "wait"),
    # item 5: a reboot-class change reported live; the diff not shown
    ("agent.uc", "\tif (c.effect == 'next_boot' || c.effect == 'uboot')\n\t\treturn 'reboot';", "", None, "dryrun"),
    ("agent.uc", "changes: view, diff: diff_of(view), effects: effects_of(view),", "changes: view, diff: [], effects: effects_of(view),",
     None, "dryrun"),
    # item 4: the after window from the boot instead of the apply
    ("agent.uc", "\tconst a = olt_side(e.applied_up_ms, now, (index(e.judge ?? [], 'tv') >= 0)",
     "\tconst a = olt_side(0, now, (index(e.judge ?? [], 'tv') >= 0)", None, "profiletry"),
    # item 7: the monitoring login with a write list; the door refusal gone; telemetry refused while the API is off; the monitor
    # group granted one more method (the real rpcd must refuse every other one)
    ("ag_auth.c", "{ AG_MON_SEC, AG_MON_USER, AG_MON_ACL, AG_MON_TOKEN, false }", "{ AG_MON_SEC, AG_MON_USER, AG_MON_ACL, AG_MON_TOKEN, true }",
     "c", "monitor"),
    ("ag_monitor.c", "\tif (ag_door())\n\t\treturn ag_fail(AG_REFUSED, json, \"owner-only\",", "\tif (0)\n\t\treturn ag_fail(AG_REFUSED, json, \"owner-only\",",
     "c", "monitor"),
    ("agent.c", "\tif (str_eq(v, \"telemetry\")) return ag_telemetry(argc, argv);\n", "", "c", "monitor"),
    # W1184: the serial's vendor code read raw (a field holding the serial would leave); the totals from another member; the die
    # temperature from the laser's row; the errors shape not kept without totals; the boot id given whole
    ("ag_monitor.c", "\tbool ok = d.n && jv_get(d, path, &v) && jv_str(v, c, sizeof c) && strlen(c) == 4u;",
     "\tbool ok = false;\n\t(void)v;\n\tif (d.n) { put_at(sb, d, path); return; }", "c", "monitor"),
    ("ag_monitor.c", "jv_get(md, \"live_slow.gtc_totals\", &gt)", "jv_get(md, \"live_slow.gtc_total\", &gt)", "c", "monitor"),
    ("ag_monitor.c", "\tput_c100(&sb, m, have_min, \"soc.die_c100\", idx);", "\tput_c100(&sb, m, have_min, \"optic.laser_c100\", idx);",
     "c", "monitor"),
    ("ag_monitor.c", "\t} else sb_puts(&sb, \"null,\\\"wall\\\":null,\\\"age_s\\\":null\");", "\t} else sb_puts(&sb, \"null\");", "c",
     "monitor"),
    ("ag_monitor.c", "\tboot[8] = 0;", "\t(void)0;", "c", "monitor"),
    ("rpcd/omci-agent.json", '"omci.monitor": [ "telemetry" ]', '"omci.monitor": [ "telemetry" ], "omci.agent": [ "status" ]', "acl",
     "monitorlogin"),
    # ---- W1195 (W1189 package A)
    # the identity door's value rule gone (the item rows ignored); a removed identity row no door (only additions judged)
    ("agent.uc", "\t\t\tconst ir = item_route(c.cfg + '.' + c.sec + '.' + c.opt, c.old, c.new);",
     "\t\t\tconst ir = null;", None, "profile"),
    ("agent.uc", "\tconst moved = [ ...filter(a, (x) => index(b, x) < 0), ...filter(b, (x) => index(a, x) < 0) ];",
     "\tconst moved = [ ...filter(b, (x) => index(a, x) < 0) ];", None, "profile"),
    # the door's run row gone (a command naming a custom profile's answer list passes)
    ("agent.uc", "\t\t\t[ 'gpon\\\\.u_[a-z0-9_]+\\\\.answer', ", "\t\t\t[ 'NEVERMATCHES', ", None, "ask"),
    # profile:FILE's revert leaves the file; the installation not judged by its read-back
    ("agent.uc", "\t\tconst r = (v == null) ? profile_cmd([ 'remove', c.name ]) : profile_cmd([ 'import', c.src, '--install-only' ]);",
     "\t\tconst r = (v == null) ? { rc: 0, d: null } : profile_cmd([ 'import', c.src, '--install-only' ]);", None, "profile"),
    # the base a profile:FILE installs judged by the option validator before it is installed (refused: not in the library yet)
    ("agent.uc", "\t\tif (c.kind == 'uci' && c.planned && !c.section && !(c.profile != null && c.target == 'uci:gpon.onu.persona' && c.new == c.profile &&",
     "\t\tif (c.kind == 'uci' && c.planned && !c.section && !(false &&", None, "profile"),
    # choosing a model writes an owner option beside the base (W1334 §5.6 "Writers": the one write)
    ("agent.uc", "\tconst x = parse_change('uci:gpon.onu.persona=' + name, c.k);",
     "\tpush(out, parse_change('uci:gpon.onu.omcc_version=', c.k));\n\tconst x = parse_change('uci:gpon.onu.persona=' + name, c.k);",
     None, "profile"),
    # the changes of one option not composed (each from the same old value: only the last lands)
    ("agent.uc", "\t\tconst cx = compose(px.changes);", "\t\tconst cx = { changes: px.changes };", None, "profile"),
    # profile:NAME not checked against the library; profile:NAME asking the applet (a model by name is the base alone)
    ("agent.uc", "c.new == c.profile &&\n", "true ||\n", None, "profiletry"),
    ("agent.uc", "\tif (c.src != null) {\n\t\tconst r = profile_cmd([ 'import', c.src, '--plan' ]);",
     "\tif (true) {\n\t\tconst r = profile_cmd([ 'import', c.src, '--plan' ]);", None, "profiletry"),
    # a uci list restored as one joined value (the exact old list lost)
    ("agent.uc", "\t\telse\n\t\t\tok = cu.c.set(c.cfg, c.sec, c.opt, v);",
     "\t\telse\n\t\t\tok = cu.c.set(c.cfg, c.sec, c.opt, (type(v) == 'array') ? join(' ', v) : v);", None, "profile"),
    # get profile: the member of another path; writer_running always true
    ("ag_state.c", "\tif (!jv_get(d, \"persona\", &p)) {", "\tif (!jv_get(d, \"persona.stack\", &p)) {", "c", "profile"),
    ("ag_state.c", "\tsb_puts(sb, pid > 0 ? (ag_pid_alive(pid) ? \"true\" : \"false\") : \"null\");\n\tsb_puts(sb, \",\\\"value\\\":\");\n\tjv_put(sb, p);",
     "\tsb_puts(sb, pid > 0 ? \"true\" : \"null\");\n\tsb_puts(sb, \",\\\"value\\\":\");\n\tjv_put(sb, p);", "c", "profile"),
    # the telemetry persona on version 1's members again
    ("ag_monitor.c", "put_vendor_code(&sb, ped, \"persona.serial_maker_code\");", "put_vendor_code(&sb, ped, \"persona.serial.maker_code\");",
     "c", "monitor"),
    ("ag_monitor.c", "str_eq(by, \"owner\") ? \"owner\" : \"auto\"", "\"auto\"", "c", "monitor"),
    # W1419 S4 (part O5b): config_onu key_check loads the library by the key's NAME again (a custom profile's base refused)
    ("../config_onu/config_onu.c", "\t\tif (gk_needs_library(g_kc[i].k, g_kc[i].v))",
     "\t\tif (str_eq(g_kc[i].k, \"gpon.onu.persona\") && gk_needs_library(g_kc[i].k, g_kc[i].v))", "c", "profile"),
    # the dry run's preview without a custom profile's options (part O5b: omcid never sees the section the draft sets)
    ("agent.uc", "(index(PROFILE_KEYS, k) < 0 && !match(k, /^gpon\\.u_[a-z0-9_]+\\.[a-z_]+$/))", "index(PROFILE_KEYS, k) < 0",
     None, "profile"),
    # ---- W1334 part R2b
    # the preview's cells[] dropped; the file's plan not used (a profile:FILE dry run says nothing); combined never said
    ("agent.uc", "\t\tcells: p.cells ?? [] };", "\t\tcells: [] };", None, "profile"),
    ("agent.uc", "\t\tPLANS[name] = r.d;", "\t\tPLANS[name] = null;", None, "profile"),
    ("agent.uc", "\t\tif (n)\n\t\t\treturn { error: 'combined',", "\t\tif (false)\n\t\t\treturn { error: 'combined',", None, "profile"),
    # the section form: the revert removes a section changed since (the rule bypassed); persona's guard gone; the door on a
    # removed answer list gone; a removed section made again without its options; its place lost; items of a section made in
    # the same call refused
    ("agent.uc", "\t\tif (!same(cur, c.new) && !force) {", "\t\tif (!same(cur, c.new) && !force && !c.section) {", None, "section"),
    ("agent.uc", "\tif (persona == c.sec) {", "\tif (false) {", None, "section"),
    ("agent.uc", "\tconst ir = item_route('gpon.' + c.sec + '.answer', c.old.answer ?? null, null);", "\tconst ir = null;", None,
     "section"),
    ("agent.uc", "\t\t\t\tif (substr(k, 0, 1) != '.')\n\t\t\t\t\tok = cu.c.set(c.cfg, c.sec, k, v[k]);", "\t\t\t\tok = ok;",
     None, "section"),
    ("agent.uc", "\t\t\tif (ok !== false && c.index != null)", "\t\t\tif (false)", None, "section"),
    ("agent.uc", "x.section && x.k < c.k && x.sec == c.sec &&", "false && x.k < c.k && x.sec == c.sec &&", None, "section"),
    # get file: a status document at 64 KiB again; one byte over its bound taken; the bound's copy drifted from omcid's
    ("ag_state.c", "\tu32 dmax = file_doc_max(ag_p(path));", "\t(void)file_doc_max(ag_p(path));\n\tu32 dmax = 0;", "c", "getfile"),
    ("ag_state.c", "\t\tif (dn >= 0 && (u64)dn >= dmax) {", "\t\tif (dn >= 0 && (u64)dn > dmax) {", "c", "getfile"),
    ("ag.h", "#define AG_LIBRARY_DOC_MAX  131072u", "#define AG_LIBRARY_DOC_MAX  131073u", "c", "getfile"),
    # help profile's examples: one that try refuses (an unknown option)
    ("GUIDE.md", "ex omng agent try uci:gpon.u_mine.fact+=-family.refusals |", "ex omng agent try uci:gpon.u_mine.fact+=-family.refusals --bogus |",
     "guide", "profile"),
    # W1334 part R4: the journal's option facts through the API's door again (the code before the part); who opened an experiment
    # ignored / not set by the door; the switch's revert guard gone; the untrue `says` back; the door's reads printing on the caller's
    # stderr; the switch's gate dropped for an external caller (group read: every verb refused rc 5 while off)
    ("agent.uc", "\t\tconst r = sh(argv_cmd([ A.config_onu, 'key_facts', ...batch ]) + ' 2>/dev/null', 30);\n\t\tlet d = null;\n\t\ttry { d = json(trim(r.out)); } catch (e) { d = null; }",
     "\t\tconst r = sh(argv_cmd([ SELF, 'agent', 'get', ...map(batch, (k) => 'key:' + k), '--json' ]), 30);\n\t\tlet d = null;\n\t\ttry { const g = json(trim(r.out)); d = {}; for (let v in (g.values ?? [])) if (type(v.value) == 'object') d[substr(v.target, 4)] = v.value; } catch (e) { d = null; }",
     None, "moduleoff"),
    ("agent.uc", "const VIA = (getenv('OMNG_AGENT_VIA') == 'api') ? 'api' : 'module';", "const VIA = 'api';", None, "moduleoff"),
    ("agent.uc", "if (by == 'switch' && p.open && (p.open.via ?? 'api') != 'api') {", "if (false) {", None, "moduleoff"),
    ("agent.uc", "\tif (by == 'switch')\n\t\treturn { before: e.olt_before, after: null, says: 'closed by",
     "\tif (conf('enabled', '0') != '1')\n\t\treturn { before: e.olt_before, after: null, says: 'closed by", None, "moduleoff"),
    ("agent.uc", "[ SELF, 'agent', ...args, '--json' ]) + ' 2>/dev/null', 30);", "[ SELF, 'agent', ...args, '--json' ]), 30);", None,
     "moduleoff"),
    ("agent.c", "\tif (setenv(\"OMNG_AGENT_VIA\", \"api\", 1))", "\tif (0)", "c", "moduleoff"),
    ("agent.c", "\tif (!ag_enabled())\n\t\treturn ag_fail(AG_OFF,", "\tif (0)\n\t\treturn ag_fail(AG_OFF,", "c", "read"),
    # W1334 part R4b: a service's state through the API's door again; a failed read taken as "stopped" (the code before the part);
    # the API's trial taken as the assistant's by its note alone; every journal attempt attributed to the agent
    ("agent.uc", "\tconst r = sh(argv_cmd([ A.config_onu, 'service_state', name ]) + ' 2>/dev/null', 30);    // (the answer carries its error)\n\tlet v = null;\n\ttry { v = json(trim(r.out)); } catch (e) { v = null; }",
     "\tconst sr = sh(argv_cmd([ SELF, 'agent', 'get', 'service:' + name, '--json' ]), 30);\n\tlet d = null;\n\ttry { d = json(trim(sr.out)); } catch (e) { d = null; }\n\tconst v = (type(d) == 'object' && type(d.values) == 'array') ? d.values[0] : null;",
     None, "moduleoff"),
    ("agent.uc", "\treturn sv.ok ? { ok: true, v: sv.running ? 'running' : 'stopped' } : { ok: false, why: sv.error };",
     "\treturn { ok: true, v: (sv.ok && sv.running) ? 'running' : 'stopped' };", None, "moduleoff"),
    ("diagnose.uc", "\tif (type(e) != 'object' || e.via !== 'module' || type(e.note) != 'string' || type(e.id) != 'string')",
     "\tif (type(e) != 'object' || type(e.note) != 'string' || type(e.id) != 'string')", "assist", "moduleoff"),
    ("agent.uc", "\treturn D.assistant_trial(e) ? 'assistant' : 'agent';", "\treturn 'agent';", None, "moduleoff"),
    # W1334 part R5: the try with unread facts applied again; the batch cap off (one call of 65 names); a credential's value shown
    # in the history; an API --join on the module's trial accepted; a service with no recorded prior state stopped; the boot
    # step's cleaning off
    ("agent.uc", "\tif (length(kf.unread))\n\t\tpush(errors, unread_refusal(kf.unread));", "", None, "credfail"),
    ("agent.uc", "const KEY_FACTS_MAX = 64;", "const KEY_FACTS_MAX = 1000;", None, "credfail"),
    ("agent.uc", "\tif (c.credential)\n\t\treturn '(hidden)';", "\tif (false)\n\t\treturn '(hidden)';", None, "credfail"),
    ("agent.uc", "\tif (other && o.join == open.id)", "\tif (false)", None, "r5"),
    ("agent.uc", "\tif (c.kind == 'service' && old != 'running' && old != 'stopped') {", "\tif (false) {", None, "r5"),
    ("agent.uc", "\tif (fs.stat(mark) || !fs.stat(A.dir))\n\t\treturn;", "\tif (true)\n\t\treturn;", None, "r5"),
]


def stop_hooks_check(C):
    """the crash group's stop points exist in agent.uc (a renamed point would make the crash group vacuous)"""
    src = open(os.path.join(AGENT, "agent.uc")).read()
    for p in ("after-applying", "after-change-1", "after-change-2", "after-trial", "after-reverting"):
        C(("test_stop('%s')" % p) in src or "test_stop('after-change-' + " in src, "stop point %s exists" % p)


def run_group(a, name, fn):
    """one group in its own Checks (its lines buffered): (Checks, the BoxBroken text or None)"""
    C = Checks(a.verbose, out=[], stop=a.stop_at_first)
    C.group = name
    t0 = time.time()
    try:
        fn(a, C)
    except mutlib.Decided:
        pass                        # (the early stop: the group's finally blocks have run; its first failure is in C.fails)
    except BoxBroken as e:
        return C, str(e)
    except (IndexError, KeyError, TypeError, ValueError, AttributeError, FileNotFoundError) as e:
        # a reply / a file missing what the check reads: that check FAILED (a mutant's broken journal does this)
        if a.verbose:
            import traceback
            traceback.print_exc()
        try:
            C(False, "the group's checks ran to the end", "%s: %s" % (type(e).__name__, e))
        except mutlib.Decided:
            pass                    # (an early stop's run: this failure is its first — the run ends here either way)
    if a.verbose:
        C.say("# %s: %.1f s" % (name, time.time() - t0))
    return C, None


def run_groups(a, only):
    """every group selected, CONCURRENTLY through the machine-wide test pool (W1168: the groups are independent — each its own
    image box, work dir and sandbox root; serially the run was ~18 min, mostly the timer groups' real-time waits). Their lines and
    counts are merged in GROUPS order, so the output is the serial run's whatever order they end in; a BoxBroken or a group that
    ran no check is reported at its place in that order (rc 2), as the serial loop stopped there. OMNG_TEST_SLOTS=1 = the serial
    reference."""
    sel = [(name, fn) for name, fn in GROUPS if not only or name in only]
    res = test_slots.pmap(lambda g: run_group(a, g[0], g[1]), sel, rss_mb=200, label="agent")
    C = Checks(a.verbose)
    for (name, _), (G, broken) in zip(sel, res):
        for line in G.out:
            print(line)
        C.n += G.n
        C.bad += G.bad
        C.fails += G.fails
        C.groups.update(G.groups)
        if broken is not None:
            print("BROKEN PROBE: %s" % broken)
            sys.exit(2)
        if not C.groups.get(name):
            print("BROKEN PROBE: group %s ran no check" % name)
            sys.exit(2)
    return C


# a mutant's kind -> the option of the child run that hands it the mutated copy (None: agent.uc; "c": a rebuilt omng)
MUT_OPT = {None: "--agent-uc", "rpcd": "--rpcd", "acl": "--acl", "guide": "--guide", "assist": "--assist-file"}
MUT_RSS_MB = 200    # a child run's peak, its whole process tree (2026-11-28: 59-116 MB over login / rpcdlive / monitorlogin / reach)


def mut_path(rel, kind):
    """a MUTANTS row's file, relative to omci-utils-ng (its rel is AGENT's, or src/assist's for an assist mutant)"""
    return os.path.normpath(os.path.join("src/assist" if kind == "assist" else "src/agent", rel))


def mut_list():
    """MUTANTS as mutlib.Mutant: name = group.file.<hash of needle + new text> (stable when the table moves), row =
    (file, kind, group, new text)"""
    out = []
    for rel, needle, repl, kind, group in MUTANTS:
        h = hashlib.sha1(("%s\0%s\0%s" % (rel, needle, repl)).encode()).hexdigest()[:6]
        out.append(mutlib.Mutant("%s.%s.%s" % (group, os.path.basename(rel), h), [(mut_path(rel, kind), needle, repl)],
                                 (rel, kind, group, repl)))
    return out


def mutants(a):
    """--mutants through mutlib (TASKS #834 part BLA): each mutant a child run of its group (--only GROUP --stop-at-first) over
    the mutated input; a C mutant's omng rebuilt from the build plan (mutlib.Plan: the tree plus that one file)"""
    only = [x for x in (a.only or "").split(",") if x]          # (--only GROUP,…: the mutants of those groups only)
    muts = [m for m in mut_list() if not only or m.row[2] in only]
    if not muts:
        print("BROKEN PROBE: no mutant of the groups %s" % ",".join(only))
        return 2
    plan = [None]

    def the_plan():
        if plan[0] is None:
            if not a.plan:
                raise mutlib.Broken("a C mutant needs the build plan (--plan build/mips/omng.plan)")
            plan[0] = mutlib.Plan(NG, os.path.relpath(os.path.abspath(a.plan), NG))
        return plan[0]

    def one(m, d):
        rel, kind, group, _ = m.row
        texts = mutlib.mutate_texts(m, lambda f: open(os.path.join(NG, f)).read())
        argv = [sys.executable, os.path.abspath(__file__), "--rootfs", a.rootfs, "--only", group, "--stop-at-first",
                "--work", d]
        if kind == "c":
            pl = the_plan()                 # (trace_mkring: the groups run it from beside omng — the tree's own)
            argv += ["--omng", pl.rebuild(texts, os.path.join(d, "build"),
                                          extra=[os.path.join(os.path.dirname(pl.program), "trace_mkring")])]
        else:
            mp = os.path.join(d, os.path.basename(rel))
            with open(mp, "w") as f:
                f.write(texts[m.edits[0][0]])
            argv += ["--omng", a.omng, MUT_OPT[kind], mp]
        r = mutlib.sh(argv, cwd=NG, timeout=1800)
        what = "%-14s %-60s" % (rel, " ".join(m.edits[0][2].split())[:60] or "(deleted)")     # (the text applied: a planted one's too)
        first = re.findall(r"^agent_test: first failing check: (.*)$", r.out, re.M)
        if r.rc == 1 and first:
            return mutlib.caught("%s caught by %s" % (what, first[0]))
        if r.rc == 0 and "agent_test: PASS" in r.out:
            return mutlib.survived("%s NOT CAUGHT (%s)" % (what, " ".join(shlex.quote(x) for x in argv)))
        raise mutlib.Broken("%s: the group's run ended rc %d%s\n%s" % (what, r.rc, r.signal_note(), r.out[-1500:]))

    def plant_broken(ms):
        """MUTLIB_PLANT_BROKEN=1: the first C mutant's file with a line that cannot compile — it must read BROKEN"""
        c = next((m for m in ms if m.row[1] == "c"), None)
        if c is None:
            return None
        f, needle, _ = c.edits[0]
        return mutlib.Mutant("_planted_broken", [(f, needle, needle + "\n#error a planted build failure\n")], c.row)

    work = tempfile.mkdtemp(prefix="agent_mut.", dir=a.work)
    rc = mutlib.run("agent_mut", muts, one, work=work, rss_mb=MUT_RSS_MB, plant_key=lambda m: m.row[2],
                    plant_broken=plant_broken, cost_file=a.cost_file)
    print("agent_test --mutants: %s" % ("PASS — every mutant caught" if rc == 0 else "FAIL (rc %d)" % rc))
    return rc


def status_json(a):
    """test-status-json's producer: a real agent.json (an open experiment, a kept one holding goi_config, a reverted credential
    change, a `run`) + the canaries planted in the credential values it must never carry"""
    s = Sbx(a)
    try:
        s.ag("try", "uci:gpon.onu.ploam_password=%s" % CANARY["ploam"], "uci:gpon.onu.nSerial=%s" % CANARY["serial"],
             "--i-understand", "--note", "a credential trial")
        s.ag("revert")
        s.ag("try", "env:goi_config=%s-x" % CANARY["goi"], "--accept-one-way=goi_config")
        s.ag("confirm")
        s.ag("run", "--", "echo", "x")
        rc, out, err, _ = s.ag("try", "uci:gpon.onu.uvlan=11", "--json")
        doc = os.path.join(s.w, "var/run/omci-ng/agent.json")
        if rc != 0 or not os.path.exists(doc):
            print("BROKEN PROBE: the scenario made no agent.json (%s)" % err[-300:])
            return 2
        d = os.path.join(a.status_json, "agent")
        os.makedirs(d, exist_ok=True)
        shutil.copy(doc, os.path.join(d, "agent.json"))
        with open(os.path.join(d, "agent.canaries"), "w") as f:
            f.write("".join(v + "\n" for v in CANARY.values()))
        print("agent_test --status-json: %s" % os.path.join(d, "agent.json"))
        return 0
    finally:
        s.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--omng", required=True)
    ap.add_argument("--rootfs", required=True)
    ap.add_argument("--only", default="")
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--cost-file", default=None, help="the mutants' last run times (the pool starts the dearest first)")
    ap.add_argument("--plan", default=None, help="the build plan a C mutant's omng is rebuilt from (build/mips/omng.plan)")
    ap.add_argument("--stop-at-first", action="store_true", help="a group's run ends at its first failing check (a mutant's)")
    ap.add_argument("--agent-uc", default=None, help="this agent.uc instead of the tree's (a mutant's)")
    ap.add_argument("--collect-uc", default=None, help="this trial_collect.uc instead of the tree's (a mutant's)")
    ap.add_argument("--guide", default=None, help="this GUIDE.md instead of the tree's (a mutant's)")
    ap.add_argument("--rpcd", default=None, help="this rpcd object instead of the tree's (a mutant's)")
    ap.add_argument("--acl", default=None, help="this rpcd ACL instead of the tree's (a mutant's)")
    ap.add_argument("--assist-file", default=None, help="this file in place of the assistant's file of its name (a mutant's)")
    ap.add_argument("--status-json", metavar="DIR", help="write DIR/agent/agent.json + agent.canaries (test-status-json)")
    ap.add_argument("--work", default=None, help="where the boxes live (default: TMPDIR)")
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    a.omng = os.path.abspath(a.omng)
    a.agent_uc = os.path.abspath(a.agent_uc) if a.agent_uc else os.path.join(AGENT, "agent.uc")
    a.collect_uc = os.path.abspath(a.collect_uc) if a.collect_uc else os.path.join(AGENT, "trial_collect.uc")
    if not os.path.exists(a.omng) or not os.path.exists(os.path.join(a.rootfs, "usr/bin/ucode")):
        print("BROKEN PROBE: no omng at %s or no image root with ucode at %s" % (a.omng, a.rootfs))
        return 2
    lib = tempfile.mkdtemp(prefix="agent_lib.", dir=a.work)
    for f in ("assist/diagnose.uc", "assist/fixes.uc", "assist/mem_admit.uc", "kb/kb.uc", "kb/kb.json"):
        shutil.copy(os.path.join(NG, "src", f), lib)
    a.assist_files = [os.path.join(lib, f) for f in os.listdir(lib)]
    if a.assist_file:
        if os.path.basename(a.assist_file) not in os.listdir(lib):
            print("BROKEN PROBE: --assist-file %s names none of the assistant's files (%s)" % (a.assist_file, " ".join(os.listdir(lib))))
            return 2
        a.assist_files = [os.path.abspath(a.assist_file) if os.path.basename(f) == os.path.basename(a.assist_file) else f
                          for f in a.assist_files]
    try:
        if a.status_json:
            return status_json(a) or model_status_json(a)
        if a.mutants:
            return mutants(a)
        only = [x for x in a.only.split(",") if x]
        C = run_groups(a, only)
        if a.verbose or C.bad:
            print("groups: %s" % ", ".join("%s %d" % kv for kv in C.groups.items()))
        print("agent_test: %s — %d checks%s" % ("PASS" if not C.bad else "FAIL", C.n, "" if not C.bad else ", %d failed: %s" %
                                                (C.bad, ", ".join(C.fails[:12]))))
        if a.stop_at_first and C.bad:
            print("agent_test: first failing check: %s" % C.fails[0])     # (the line a mutant's verdict is read from)
        return 1 if C.bad else 0
    finally:
        shutil.rmtree(lib, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
