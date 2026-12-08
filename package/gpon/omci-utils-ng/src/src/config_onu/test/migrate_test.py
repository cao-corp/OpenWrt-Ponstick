#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""migrate_test.py --rootfs ROOT --script FILE --stub FILE --say FILE --work DIR --omng BUILD/MIPS/OMNG [--mutants] [--only RE]
                   [-v] [--corpus-testers DIR] [--corpus-configs DIR ...]
                   [--plan BUILD/MIPS/OMNG.PLAN --catch-file FILE --cost-file FILE]  (with --mutants)
— /usr/libexec/omci-ng/gpon_config_migrate (W922, TASKS #657 D2 step 4: the retired option gpon.ploam.nPassword; W927, D3: THE
table's other rows — the renames to 7.5.1's names, the retired options, olt_remote_debug, six PEs; see TABLE CASES below) RUN with the
image's own busybox sh + uci under qemu-mips (tools/image_box.py run_root), on a throw-away box per case, through its uci-defaults
caller /etc/uci-defaults/96_gpon_config_migrate (the stub — the same script `omng unit_env restore` runs after a restore). The box:
/etc/config/gpon as a unit upgraded from an image before W922 keeps it; `fw_printenv` a stub answering `-n nPassword` from the case's
env (exit 1 when the env holds none, as uboot-envtools does); `logger` a stub recording every line; --say the shared log helper
(src/common/files/omng_say.sh) at /lib/functions/omng_say.sh, which the script sources; /dev/log a socket node
(logd up) and /dev/kmsg a plain file — a case with logd=False (t_before_logd, W1023) has no socket, as at S10 before logd
starts, and its lines must be in the kernel log as "<13>TAG: TEXT", none handed to logger. Per case it checks:
  R  the result: gpon.ploam's and gpon.onu's options after the run equal the case's EXPECTED ones (the decision table in the
     script's header: the vendor default deleted; another password the boot used moved into gpon.onu.ploam_password in hex
     notation; one it did not use, or not a password at all, deleted)
  N  no-op: a case without the option leaves the file BYTE-identical (nothing committed)
  I  idempotent: a second run leaves the file byte-identical to the first run's
  L  the log: each expected phrase present; NO password value — neither its words nor its hex digits (D12, the brief)
  X  exit status 0 of both runs (a uci-defaults script that fails is kept and re-run at every boot)
TABLE CASES (W927): each a set of configuration files (/etc/config/gpon, nmea, synce, sfp_eeprom) and the uci view EXPECTED of
each after the run (`uci show` of the FILES in the box, the readers' view): R (every key), N, I, L and X as above, C (no uci
delta left uncommitted: a change only in /tmp/.uci is lost — or committed by the next writer), F (W1133: every file under
the box's /etc after the run — exactly the case's EXPECTED removals gone, every other file present, and every file that is not
one of the uci-checked configurations byte-identical; /etc/omci-ng/rules.d gone only where the case expects it); and T, a static
check — the script's RENAMES block is exactly EXPECTED_RENAMES (each new name cited to mod_onu's CLI help) and lists no goi key,
no U-Boot env name and not gpon.onu.nSerial; its RETIRED block (W1133) is exactly EXPECTED_RETIRED, with no env name, no goi key,
no renamed name and no credential among them.
W1189 (the identity redesign, the user 2026-11-10): t_mod_omcid_* — the retired switch gpon.onu.mod_omcid (a version stored
while it was set and not '1' deleted with it, one line each; a version with the switch on, or with no switch, kept);
t_agent_files — /etc/omci-ng/persona_overlay.json and agent_answers.json removed, one line each; t_uni_* — row 8, ONCE per unit:
a stored gpon.onu.uni_type 'pptp' deleted and the row recorded in /etc/omci-ng/gpon_config_migrate.once (ONCE below), never
again once recorded (the owner's later 'pptp' is kept), 'veip' kept. Every table case: F expects the once file as the one new
file, holding exactly the rows that ran; L also checks that no credential value of the case's configuration (the GPON serial,
the PLOAM password, the LOID pair) is in the log.
ROW 9 (W1403, W1334 §5.5.1 — the identity settings r684 reset; --omng is the image's MIPS omng, in the box as /usr/sbin/omng):
t_reset_* — an r682-shaped configuration (the credentials, the common cells' and the delivery options beside the old option)
with a distinct planted value in each shape (plain, a blank, a quote, a tab, a newline, a list of four items, a list of every
vector of record_escape.json, a value past the reader's bound, a record already holding another setting's lines and an older
line of this one): after the upgrade's run (the
uci-defaults stub) — the old option gone, every other key unchanged (R), the record /etc/omci-ng/identity_reset exactly its
lines (V: other settings' lines byte for byte first, then one line per value, every field escaped by the record's rule —
record_escape.json: \\ \t \n \r), root's and 0600 (M), nothing
else of /etc touched (F), `omng config_onu notice --json` naming each removed setting with its exact value, label and now / gone
(N), ONE log line naming every label and holding no planted value or credential (L); a second run changes and says nothing (I);
`notice --dismiss` (twice, rc 0) leaves no record and nothing pending, and a further run writes none (D); a restore of the same
configuration — the table's other caller, /usr/libexec/omci-ng/gpon_config_migrate — brings the notice back (B). Before logd,
the line in the kernel log. n_* — the reader alone on a written record: no record, the bounds (64 rows; a value longer than 512
bytes hides its row whole; a line that is not six fields — each counted in `more`, nothing cut), the grouping of consecutive
lines, now / gone, the place ({kind, id} or null; a five-field line of an earlier build and a place of another form counted in
`more`: no released image wrote the record), every byte back through JSON, every vector of record_escape.json decoded and its malformed fields counted
in `more`, the command line, a record that cannot be read or removed (rc 1, the reason). The test's model of the rule
(rec_esc / rec_unesc below) is checked against the same vectors before any case runs (else BROKEN PROBE).
T (static, row 9): `--identity-table` (run in the box) is exactly EXPECTED_RESET, above the log helper's line; each row kind
option | profile; no row names an option `config_onu keys` classes credential / delivery (judge credential, router, tv; the
secret flag), a common cell's or a credential; no row names an option the registry still holds but the conditional row
(persona) and RESET_PENDING's — K2's STOP "a row whose option a step 6 part still reads at MP2" as a check: a pending line whose
option the registry no longer holds fails (stale), so the second merge point must find the list empty; `now` is the table's
text, never set from a value; the conditional row is the code's one `[ "$opt" = … ]`; the script's record path is config_onu.c's
OMNG_IDENTITY_RESET. K2c (W1334 row W1, its W1418 clause): THE PLACE — every row whose `now` is a place carries the id of the row
of `config_onu keys` that place is (cell:ID / group:ID), and the words after the text's " — " are that row's label as `config_onu
keys` prints it (alone, or followed by ": "); a gone row carries none; a row whose place is no row of those tables is PLACE_NONE's
(a debt register: a line whose row gains a place, or that names no row, fails). The clause's own control: one label retyped in
the box's table fails it (else BROKEN PROBE); with --mutants, PLACE_MUTANTS (the cleaner's table mutated) must each fail it.
K2 (W1334 §5.6 "Old identity configuration": the step 6 rows — eleven options, the installed profiles, persona when it names
one): t_reset_r682_all — every step 6 option in a form its r682 registry row took (enums, a hex number, row lists of two items),
three installed profiles of r682 (x_NAME.json + .ini + .use, one a document alone; their own labels, one holding a quote and a
tab) beside a file of another kind in their directory, and gpon.onu.persona naming one: every option and profile file removed,
persona with them, the other file (and so the directory) kept; each profile one record line (its own label, its document's
file name), the syslog line the table's label only. t_reset_testers / t_reset_tester_device — the testers' own shapes (tm_option
'0' / '2', cp_hw_ver_sync '1', persona a shipped device or 'generic': port_scoping/tester_logs): persona stays.
t_reset_profiles_only (persona naming a shipped device stays; a profile whose document is not JSON listed by its name; the
emptied directory goes) · t_reset_persona_nofile (persona naming an x_ name the run does not remove stays) · u_r682_upgrade_boot
— the FIRST BOOT as base-files runs it (the image's own uci_apply_defaults from its /etc/init.d/boot, the stub in
/etc/uci-defaults): U the stub removed (what marks the table done), a second boot runs nothing, a run of the table changes
nothing. t_cut_* — A POWER CUT (CUTS: the table killed before the record's rename, before the option deletes, before the gpon
commit, before the profiles' files, after the first of them; the RAM's uci deltas dropped; the stub still in uci-defaults), each
proven reached, then the next boot: the uninterrupted run's configuration, record lines and notice rows (as sets), the stub
removed, no temporary left. The corpus's tester reports also run as boot:* — each configuration through the first boot: P, the
record exactly the step 6 options it held with their values, the notice, a second boot and a table run changing nothing.
K2b (the owner, 2026-11-19: THE CARRY — the table's one carry row, kind carry:256.4, tm_option): its value is KEPT as the item
256.4=VALUE of the custom profile u_kept ("Kept at the upgrade"; base = gpon.onu.persona's value, `auto` when it was unset / auto /
named a profile the run removes) with gpon.onu.persona naming it, in the commit that deletes the option, when the older image had
it in force (one value the image's `config_onu key_check` takes as the cell's item; no custom profile in the configuration), the
record line of kind `carried`, a second log line naming the kept labels; else listed as reset, its reason in the reset line. Each
R case states its carry by hand (carry= the base, or None); the corpus uses carry_model (this test's own model). t_carry_* /
u_carry_boot: the shapes (a) persona unset / auto, (b) generic / a device (t_reset_testers, t_reset_tester_device), (c) a removed or
an unknown x_ name (t_reset_r682_all, t_reset_persona_nofile), (d) a value the model states anyway (kept), (e) an invalid value, a
list, a configuration with a custom profile (reset); K: what the carry wrote passes `config_onu key_check` in the box; the cut
c1b_before_carry (between the deletes and the writes); n_carried / n_carried_only: the reader lists kept rows first ("kept: now
on"). T: one carry row; its COORD a custom-profile cell whose form (`config_onu keys`) is CARRY_FORMS (the option's r682 range).
--mutants --plan: also the READER's mutants (CO_MUTANTS, config_onu.c) — omng rebuilt with the mutated copy (tools/mutlib.py
Plan over build/mips/omng.plan: the steps config_onu.c reaches, over the tree's own objects) at /usr/sbin/omng in the box; its
control: the plan's rebuild of the unmutated copy is --omng byte for byte (the program every row-9 case passed with).
LEFTOVERS (W1133): t_leftovers* — an /etc tree holding everything an image from r600 to r677 (or stock2 / another firmware a
tester kept) left that this image does not read: every RETIRED option, the sfp_pins tx_fault / mod_def sections, /etc/config/
omci_rules and omci, /etc/omci-ng/rules.d (README + rule files, the assistant's 60-assistant-*.rules among them),
/etc/omci-ng/olt_memory.json — beside the state this image DOES read (registered options, the los / tx_disable pins, the
calibration files, /etc/omci-ng/assistant.state, cred_change.state, olt_type, agent/, a file of another kind in rules.d):
exactly the leftovers removed, one log line each, nothing else touched.
CORPUS (W927; property checks, not a fixed expectation): --corpus-testers DIR — every `uci show` of gpon + sfp_eeprom in a
tester report's BUILD*.scrubbed.txt under DIR (scrubbed values become the placeholder BLANKED), --corpus-configs DIR — every
directory holding etc/config/gpon under DIR (a shipped tree, the vendors' images: their files byte for byte, comments and
quoting included). Per corpus entry: X, I, and P — every old name gone with its value under the new name (the new name's own
value when both were set), every retired option gone, the log level / six-PE rows as the table says, EVERY other key and every
section the same value. An empty corpus where one was asked for is a BROKEN PROBE.
--mutants: each MUTANT (one needle of the script) and each SAY_MUTANT (one needle of the log helper — its own selftest is
src/common/test/say_test.py; these prove THIS script reaches the helper's rule) must make at least one case fail (the corpus is
not re-run for them). Row 9's mutants (RESET_MUTANTS) are the only ones that run the t_reset_* / u_* cases, the power-cut mutants
(CUT_MUTANTS) the only ones that run the t_cut_* cases; a cut whose line a mutant removed fails the case (the mutants are written
not to touch them). They run after the behaviour run passed (their control), through tools/mutlib.py (TASKS #834 part BL6):
every mutant side by side in the test pool, its cases one after another, and the FIRST case that fails decides it (CAUGHT
"<case>: <its first failing check>"); a mutant no case fails runs every case (SURVIVED, rc 1). --catch-file keeps the case
that caught each mutant, which runs first next time (a mutant with none: the cases that caught the most of its kind first),
--cost-file each mutant's time (the dearest start first) — the order alone, never a verdict. A box run is bounded (run_box: 120 s, the box's processes killed): a mutant whose run hangs reads
TIMEOUT (rc 2). mutlib's controls: MUTLIB_PLANT_SURVIVOR=1|each (one identity mutant per kind must SURVIVE), MUTLIB_PLANT_BROKEN=1
(a reader mutant that does not compile: BROKEN), MUTLIB_PLANT_HUNG=1 (the script sleeping at its first line: TIMEOUT),
MUTLIB_ONLY=<label,…>.
Exit: 0 pass · 1 a check failed · 2 BROKEN PROBE (no rootfs / uci / busybox, no --omng, no image box, the box did not run, a mutant needle
not exactly once, an empty corpus) · 3 usage.
Every case (and every mutant's case) runs in tools/test_slots.py's machine-wide pool (W1168); OMNG_TEST_SLOTS=1 = the serial reference.
LIMITATIONS: emulation — logger and fw_printenv are stubs (the real fw_printenv reads the U-Boot env through /etc/fw_env.config;
the stub models only its `-n NAME` answer and exit code); the boot readers' constant (config_onu co_pure.h
CO_PW_VENDOR_DEFAULT_WORDS) is proven by their own tests (cb_box_test cfg_bad, omcid_test, cc_test), not here. Synthetic values only.
"""
import argparse, copy, json, os, re, shutil, stat, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import image_box  # noqa: E402  (W929: THE image box)
import test_slots  # noqa: E402  (W1168: every case — the mutants' too — in the machine-wide case pool)
import mutlib  # noqa: E402  (TASKS #834 part BL6: the mutants — side by side, the first failing case decides, the plan rebuild)

DEFAULT = "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30"
OTHER = "0x51 0x58 0x43 0x41 0x4e 0x41 0x52 0x59 0x37 0x37"           # "QXCANARY77": a canary, never in a log
OTHER_HEX = "51584341" + "4e415259" + "3737"
SHORT = "0x1 0x2 0x3 0x4 0x5 0x6 0x7 0x8 0x9 0xA"
SHORT_HEX = "0102030405060708090a"
PLOAM = {"ploam_timeout_1": "10", "ploam_timeout_2": "100"}            # the section's other options: never touched
LOG_MOVED = "The PLOAM password moved from the old option gpon.ploam.nPassword to gpon.onu.ploam_password."
LOG_BAD = "The old option gpon.ploam.nPassword held no PLOAM password the module could use: removed."


class Broken(mutlib.Broken):
    pass


def check(out, name, ok, detail=""):
    if not ok:
        out.append("FAIL %s%s" % (name, (": " + str(detail)) if detail else ""))
    return ok


def gpon_text(npw, onu=None, ploam_section=True):
    t = "config gpon 'onu'\n\toption mib_file 'data_1g_8q_us1280_ds512.ini'\n"
    for k, v in (onu or {}).items():
        t += "\toption %s '%s'\n" % (k, v)
    if ploam_section:
        t += "\nconfig gpon 'ploam'\n"
        if npw is not None:
            t += "\toption nPassword '%s'\n" % npw
        for k, v in PLOAM.items():
            t += "\toption %s '%s'\n" % (k, v)
    return t


def C(name, npw, onu=None, env=None, want_onu=None, logs=(), absent_logs=(), ploam_section=True, files=(), noop=False):
    """want_onu: gpon.onu's options after (None = unchanged); the ploam section must end without nPassword, its other options
    as they were — except a noop case (the option absent to uci): the file byte-identical"""
    return dict(name=name, npw=npw, onu=onu or {}, env=env, want_onu=want_onu, logs=logs, absent_logs=absent_logs,
                ploam_section=ploam_section, files=files, noop=noop or npw is None)


def cases():
    L = []
    # ---- the vendor default (ten 0x30, DECODED: any case of the 0x prefix and of the digits): deleted, nothing logged
    L.append(C("default_deleted", DEFAULT, absent_logs=(LOG_MOVED, LOG_BAD)))
    L.append(C("default_upper", "0X30 0x30 0x30 0x30 0x30 0X30 0x30 0x30 0x30 0x30", absent_logs=(LOG_MOVED, LOG_BAD)))
    L.append(C("default_with_env", DEFAULT, env=OTHER, absent_logs=(LOG_MOVED, LOG_BAD)))
    # ---- no option / no section: nothing changes
    L.append(C("absent", None))
    L.append(C("no_ploam_section", None, ploam_section=False))
    # ---- another password, used by the boot (no configured one, no env nPassword): moved in hex notation
    L.append(C("other_moved", OTHER, want_onu={"ploam_password": OTHER_HEX, "ploam_password_fmt": "hex"}, logs=(LOG_MOVED,)))
    L.append(C("other_upper_digits", OTHER.upper().replace("0X", "0x"),
               want_onu={"ploam_password": OTHER_HEX, "ploam_password_fmt": "hex"}, logs=(LOG_MOVED,)))
    L.append(C("short_words_padded", SHORT, want_onu={"ploam_password": SHORT_HEX, "ploam_password_fmt": "hex"},
               logs=(LOG_MOVED,)))
    # ---- another password the boot did NOT use: the env's came first / the configured one came first — deleted, not moved
    L.append(C("other_env_first", OTHER, env=DEFAULT, absent_logs=(LOG_MOVED,)))
    L.append(C("other_cfg_first", OTHER, onu={"ploam_password": "CFGPLOAM01"}, absent_logs=(LOG_MOVED,)))
    # ---- not a password the boot's `onu gtccs` took (not exactly ten 0xH / 0xHH words): deleted, one line
    L.append(C("nine_words", " ".join(OTHER.split()[:9]), logs=(LOG_BAD,)))
    L.append(C("eleven_words", OTHER + " 0x31", logs=(LOG_BAD,)))
    L.append(C("text_value", "QXCANARY77", logs=(LOG_BAD,)))
    L.append(C("three_digit_word", "0x301 " + " ".join(DEFAULT.split()[1:]), logs=(LOG_BAD,)))
    # an EMPTY value is no option to libuci (its parser drops it — what every reader saw): nothing to do, nothing logged
    L.append(C("empty_value_is_absent", "", noop=True, absent_logs=(LOG_MOVED, LOG_BAD)))
    # a word a shell would glob: with a file of that name in the working directory it must stay a word (set -f), never a match
    L.append(C("glob_word_literal", "0x5[1] " + " ".join(OTHER.split()[1:]), logs=(LOG_BAD,), files=("0x51",)))
    return L


# ------------------------------------------------------------------------------------------------ the box
def build_box(rootfs, d, say_text):
    for sub in ("lib", "lib/functions", "bin", "sbin", "usr/bin", "usr/sbin", "usr/libexec/omci-ng", "etc/config", "etc/uci-defaults",
                "tmp", "var", "dev"):
        os.makedirs(os.path.join(d, sub), exist_ok=True)
    open(os.path.join(d, "lib/functions/omng_say.sh"), "w").write(say_text)
    open(os.path.join(d, "dev/null"), "w").close()      # the bind-mount target (run_box): the script's 2>/dev/null
    # W1023: logd's /dev/log (a socket node: the script tests `-S /dev/log`, the logger stub records the line) and the kernel
    # log (a plain file here) — a case with logd=False removes the socket, as at S10 before logd starts
    os.mknod(os.path.join(d, "dev/log"), stat.S_IFSOCK | 0o666)
    open(os.path.join(d, "dev/kmsg"), "w").close()
    for f in os.listdir(os.path.join(rootfs, "lib")):
        p = os.path.join(rootfs, "lib", f)
        if f.startswith(("ld-musl", "libc.so", "libgcc_s", "libuci", "libubox")):
            if os.path.islink(p):
                os.symlink(os.readlink(p), os.path.join(d, "lib", f))
            else:
                shutil.copy2(p, os.path.join(d, "lib", f))
    shutil.copy2(os.path.join(rootfs, "bin/busybox"), os.path.join(d, "bin/busybox"))
    # chmod: row 6's root-only mode (W1038; the image has /bin/chmod); rmdir: row 7's emptied rules.d (W1133; /bin/rmdir);
    # mkdir: row 8's record directory (W1189; /bin/mkdir); mv: row 9's record renamed into place (W1403; /bin/mv)
    for a in ("sh", "grep", "tr", "cat", "echo", "rm", "chmod", "rmdir", "mkdir", "mv", "ls", "basename", "sync"):
        os.symlink("busybox", os.path.join(d, "bin", a))
    # K2: row 9 reads an installed profile's own label with the image's jsonfilter (libjson-c beside it); ls, basename and sync:
    # base-files' uci_apply_defaults (the boot cases)
    shutil.copy2(os.path.join(rootfs, "usr/bin/jsonfilter"), os.path.join(d, "usr/bin/jsonfilter"))
    os.makedirs(os.path.join(d, "usr/lib"), exist_ok=True)
    for f in os.listdir(os.path.join(rootfs, "usr/lib")):
        p = os.path.join(rootfs, "usr/lib", f)
        if f.startswith("libjson-c"):
            if os.path.islink(p):
                os.symlink(os.readlink(p), os.path.join(d, "usr/lib", f))
            else:
                shutil.copy2(p, os.path.join(d, "usr/lib", f))
    shutil.copy2(os.path.join(rootfs, "sbin/uci"), os.path.join(d, "sbin/uci"))
    with open(os.path.join(d, "usr/bin/logger"), "w") as f:
        f.write("#!/bin/sh\necho \"$*\" >> /tmp/logger.out\n")
    # uboot-envtools' fw_printenv: `-n NAME` prints the value, exit 1 when the env holds none (the case's env in /tmp/env.NAME)
    with open(os.path.join(d, "usr/sbin/fw_printenv"), "w") as f:
        f.write("#!/bin/sh\n[ \"$1\" = -n ] || exit 2\n[ -f \"/tmp/env.$2\" ] || { echo \"## Error: \\\"$2\\\" not defined\" >&2; "
                "exit 1; }\ncat \"/tmp/env.$2\"\n")
    for p in ("usr/bin/logger", "usr/sbin/fw_printenv"):
        os.chmod(os.path.join(d, p), 0o755)


def run_box(d, script, timeout=120):
    env = dict(os.environ, QEMU_CPU="34Kf", PATH="/usr/sbin:/usr/bin:/sbin:/bin")
    env.pop("QEMU_STRACE", None)
    # (a SIGKILL of the box is not judged here by mutlib.death: the power-cut cases kill their own script with `kill -9 $$` on
    #  purpose, so rc -9 is one of this test's own endings. A kill for MEMORY while the mutants run is seen by mutlib.run itself —
    #  the cgroup's kill count, oom_kills — and makes the whole run BROKEN, whatever its cases read.)
    return image_box.run_root(d, ["/bin/busybox", "sh", "-c", "cd / && sh " + script], kill_after=timeout, env=env, netns=False,
                              raise_timeout=True)


def parse_uci(text):
    out, cur = {}, None
    for line in text.splitlines():
        m = re.match(r"^config (\S+)(?: '([^']*)')?", line)
        if m:
            cur = out.setdefault(m.group(2) or "", {})
            continue
        m = re.match(r"^\s+option (\S+) '((?:[^']|'\\'')*)'", line)
        if m and cur is not None:
            cur[m.group(1)] = m.group(2).replace("'\\''", "'")
    return out


def one(a, case, script_text, tag="", say_text=None):
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    try:
        build_box(a.rootfs, d, a.say_text if say_text is None else say_text)
        install_reader(a, d)     # (K2b: the image's omng — THE CARRY asks its validator, `config_onu key_check`)
        sp = os.path.join(d, "usr/libexec/omci-ng/gpon_config_migrate")
        open(sp, "w").write(script_text)
        os.chmod(sp, 0o755)
        st = os.path.join(d, "etc/uci-defaults/96_gpon_config_migrate")
        shutil.copy2(a.stub, st)
        os.chmod(st, 0o755)
        if case["env"] is not None:
            open(os.path.join(d, "tmp/env.nPassword"), "w").write(case["env"] + "\n")
        for f in case["files"]:
            open(os.path.join(d, f), "w").close()
        gp = os.path.join(d, "etc/config/gpon")
        open(gp, "w").write(gpon_text(case["npw"], case["onu"], case["ploam_section"]))
        os.chmod(gp, 0o644)                                   # W1038: as shipped / as an older image left it
        before = open(gp, "rb").read()
        r1 = run_box(d, "/etc/uci-defaults/96_gpon_config_migrate")
        after1 = open(gp, "rb").read()
        mode1 = os.stat(gp).st_mode & 0o777
        lp = os.path.join(d, "tmp/logger.out")
        log1 = open(lp).read() if os.path.exists(lp) else ""
        r2 = run_box(d, "/etc/uci-defaults/96_gpon_config_migrate")
        after2 = open(gp, "rb").read()
        n = case["name"] + tag
        out = []
        check(out, "%s X exit" % n, r1.returncode == 0 and r2.returncode == 0,
              "rc %d/%d %s" % (r1.returncode, r2.returncode, (r1.stderr + r2.stderr)[-300:]))
        u = parse_uci(after1.decode("utf-8", "replace"))
        if case["ploam_section"]:
            want_ploam = dict(PLOAM, nPassword=case["npw"]) if case["noop"] and case["npw"] is not None else PLOAM
            check(out, "%s R gpon.ploam" % n, u.get("ploam") == want_ploam, "got %s want %s" % (u.get("ploam"), want_ploam))
        want_onu = dict({"mib_file": "data_1g_8q_us1280_ds512.ini"}, **case["onu"])
        if case["want_onu"]:
            want_onu.update(case["want_onu"])
        check(out, "%s R gpon.onu" % n, u.get("onu") == want_onu, "got %s want %s" % (u.get("onu"), want_onu))
        if case["noop"]:
            check(out, "%s N untouched" % n, after1 == before, "a no-op case changed the file")
        check(out, "%s I idempotent" % n, after2 == after1, "the second run changed the file")
        check(out, "%s M root-only" % n, mode1 == 0o600, "/etc/config/gpon mode %s after the run (want 0600, W1038)" % oct(mode1))
        for phrase in case["logs"]:
            check(out, "%s L log %r" % (n, phrase[:40]), phrase in log1, log1[-300:])
        for phrase in case["absent_logs"]:
            check(out, "%s L no %r" % (n, phrase[:40]), phrase not in log1, log1[-300:])
        leaked = [v for v in (OTHER, OTHER_HEX, SHORT_HEX, "QXCANARY77", "CFGPLOAM01", " ".join(OTHER.split()[:3]))
                  if v.lower() in log1.lower()]
        check(out, "%s L no value logged" % n, not leaked, "the log holds a password value")
        if a.verbose:
            out.append("  %-26s %s  %s" % (n, "FAIL" if out else "ok", log1.strip().replace("\n", " | ")[:200]))
        return out
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)


# the file each mutant table mutates (mutant_needles.py: this harness also names config_onu.c and its fixtures, which made the
# script's needles read as gone from them — W1404)
NEEDLES_IN = {'MUTANTS': 'src/config_onu/files/gpon_config_migrate', 'RESET_MUTANTS': 'src/config_onu/files/gpon_config_migrate',
              'SAY_MUTANTS': 'src/common/files/omng_say.sh', 'CO_MUTANTS': 'src/config_onu/config_onu.c',
              'PLACE_MUTANTS': 'src/config_onu/files/gpon_config_migrate'}
# (label, needle, replacement) — each must make at least one case fail
MUTANTS = [
    ("the option never deleted", "uci -q delete gpon.ploam.nPassword", "true"),
    ("never committed", "uci -q commit gpon", "true"),
    ("the gpon file left world-readable (W1038)", "\t[ -f /etc/config/gpon ] && chmod 600 /etc/config/gpon\n", ""),
    ("the default moved too", "elif [ \"$hex\" != \"30303030303030303030\" ]; then", "elif true; then"),
    ("moved over the env's", "if [ -z \"$cur\" ] && [ -z \"$env\" ]; then", "if [ -z \"$cur\" ]; then"),
    ("moved over the configured one", "if [ -z \"$cur\" ] && [ -z \"$env\" ]; then", "if [ -z \"$env\" ]; then"),
    ("no hex notation", "\t\tuci -q set gpon.onu.ploam_password_fmt=hex\n", ""),
    ("a short word not padded", "0[xX][0-9a-fA-F]) hex=\"${hex}0${w#??}\" ;;", "0[xX][0-9a-fA-F]) hex=\"${hex}${w#??}\" ;;"),
    ("any word count", "[ \"$n\" -eq 10 ] || form=0", ":"),
    ("a bad word accepted", "\t\t*) form=0 ;;", "\t\t*) : ;;"),
    ("globbing on", "set -f   ", ":   "),
    ("upper case kept", "hex=$(echo \"$hex\" | tr 'A-F' 'a-f')", ":"),
    ("a value logged", "to gpon.onu.ploam_password.\"", "to gpon.onu.ploam_password. $hex\""),
    ("the bad form silent", "\tomng_say config_onu \"The old option gpon.ploam.nPassword held no PLOAM password",
     "\t: \"The old option gpon.ploam.nPassword held no PLOAM password"),
]
# (W922's own mutants run the nPassword cases first, the rows' after them the table cases first — the order only, mutant_table)
PW_LABELS = {m[0] for m in MUTANTS}


# ------------------------------------------------------------------------------------------------ W927 (TASKS #657 D3)
# THE SPEC of the renames: <config> <section> <old> <new>, each new name the parameter the option becomes in a 7.5.1 driver verb,
# from mod_onu.ko's own CLI help (`strings -a port_scoping/oracle_751/ko/mod_onu.ko`): gtc_cfg_set (gtccs) "rogue_msg_id_upstream_
# reset … rogue_msg_enable, ploam_timeout_1, ploam_timeout_2"; gtc_init (gtci) "dlos_enable … laser_en_start_ext"; psm_cfg_set
# (psmcs) "enum psm mode"; gpe_init (gpei) "num_pe" (uni_port_enable0..3 feed its ictrll[i] AND octrll[i]: no one 7.5.1 name);
# gpe_tod_nmea_cfg_set (gpetncs) "format, time_offset"; lan_synce_cfg_set (lanscs) "synce_mode, sgmii_squelch_enable"
EXPECTED_RENAMES = [
    ("gpon", "ploam", "nT01", "ploam_timeout_1"), ("gpon", "ploam", "nT02", "ploam_timeout_2"),
    ("gpon", "ploam", "nRogueMsgIdUpstreamReset", "rogue_msg_id_upstream_reset"),
    ("gpon", "ploam", "nRogueMsgRepeatUpstreamReset", "rogue_msg_repeat_upstream_reset"),
    ("gpon", "ploam", "nRogueMsgIdDeviceReset", "rogue_msg_id_device_reset"),
    ("gpon", "ploam", "nRogueMsgRepeatDeviceReset", "rogue_msg_repeat_device_reset"),
    ("gpon", "ploam", "nRogueEnable", "rogue_msg_enable"),
    ("gpon", "gtc", "bDlosEnable", "dlos_enable"), ("gpon", "gtc", "bDlosInversion", "dlos_inversion"),
    ("gpon", "gtc", "nDlosWindowSize", "dlos_window_size"), ("gpon", "gtc", "nDlosTriggerThreshold", "dlos_trigger_threshold"),
    ("gpon", "gtc", "nLaserGap", "laser_gap"), ("gpon", "gtc", "nLaserOffset", "laser_offset"),
    ("gpon", "gtc", "nLaserEnEndExt", "laser_en_end_ext"), ("gpon", "gtc", "nLaserEnStartExt", "laser_en_start_ext"),
    ("gpon", "gtc", "ePower", "psm_mode"),
    ("gpon", "ethernet", "bUNI_PortEnable0", "uni_port_enable0"), ("gpon", "ethernet", "bUNI_PortEnable1", "uni_port_enable1"),
    ("gpon", "ethernet", "bUNI_PortEnable2", "uni_port_enable2"), ("gpon", "ethernet", "bUNI_PortEnable3", "uni_port_enable3"),
    ("gpon", "gpe", "nPeNumber", "num_pe"),
    ("nmea", "message", "nmea_format", "format"),
    ("synce", "ethernet", "nSyncE_Mode", "synce_mode"), ("synce", "ethernet", "bSyncE_SGMII_Squelch", "sgmii_squelch_enable"),
]
# never renamed (W887 §4.2, DESIGN_657 §2): a U-Boot env name (U-Boot itself, a stock image in the other slot, the host's
# EEPROM commands read them), a goi key (the calibration travels inside the env variable goi_config), gpon.onu.nSerial
ENV_NAMES = {"nSerial", "nPassword", "omci_loid", "omci_lpwd", "sfp_a2_info", "sfp_a0_low_128", "goi_config", "goi_calibrated",
             "gSerial", "olt_type", "mib_file", "omci_iop_mask", "sgmii_mode", "ploam_emergency_stop_state", "nDyingGaspEnable",
             "bertEnable", "gDtiaGentEnable", "is1PPS_mode", "isTod_init", "tx_fault_pin", "preboot", "image0_version",
             "image1_version", "nOntVersion", "nOmcidVersion", "pp_reset", "ethaddr", "ipaddr", "netmask", "gatewayip",
             "serverip", "asc0"}
# THE SPEC of the retired options (W1133 — an independent copy of the script's RETIRED block; T pins the two equal): every option an
# image from r600 on shipped or wrote, or a tester's kept configuration holds, that no reader of this image takes (DATA: the
# r600-r677 images' /etc/config, LuCI forms, uci-defaults and program strings; gpon_keys.h's history; the tester reports'
# `uci show`). Since W1133 the #672 options (iopmask, igmp_version, the recipes' and the rules' switches) are this table's too:
# deleting a dead option converts nothing (the user's 2026-10-29 rule forbids converters — W1036's reading, that it forbade the
# deletion as well, is superseded by W1133's brief: the one-way rule, no unused state left).
RETIRED_GPON = ["gtc.nDyingGaspEnable", "gtc.nDyingGaspHyst", "gtc.nDyingGaspMsg", "onu.omci_status", "onu.dual_vlan",
                "onu.vlan_mapper_map", "onu.dual_vlan_mapper_list", "onu.tai_utc_offset", "onu.hook_debug",
                "onu.mib_customized", "onu.override_commit", "onu.omcidrestart", "onu.totalomcidtry", "onu.mod_omcc",
                "onu.iopmask", "onu.igmp_version", "onu.mvlan", "onu.mvlansource", "onu.mtvlan", "onu.forceuvlan",
                "onu.forceme309", "onu.forcemerule", "onu.ds_split", "onu.lan_mode", "onu.mock_mibs", "onu.olt_vendor",
                "onu.engine", "onu.engine_auto", "onu.mod_omcid"]
RETIRED_EEPROM = ["vendor_name", "vendor_partno", "vendor_rev", "vendor_oui", "serial_no", "datecode", "addr_eeprom_0",
                  "addr_eeprom_1"]
RETIRED_PONWATCH = ["slow_off_applied"]
EXPECTED_RETIRED = ([("gpon",) + tuple(k.split(".")) for k in RETIRED_GPON] +
                    [("sfp_eeprom", "default", o) for o in RETIRED_EEPROM] + [("pon_watch", "main", o) for o in RETIRED_PONWATCH])
# never retired: a credential (the identity settings carry over with no code, user 2026-10-29), anything the registry or a
# shipped file names (gpon_keys_check.py K9 proves those over the real sources; these are the ones a slip would cost the line)
NEVER_RETIRED = {"nSerial", "ploam_password", "ploam_password_fmt", "omci_loid", "omci_lpwd", "vendor_id", "equipment_id",
                 "ont_version", "omcid_version", "omcid_version2", "omci_iop_mask", "uvlan", "tvlan", "mgmt_vlan", "omcc_version",
                 "goivalue", "overwrite", "a0_vendor_name", "a0_vendor_pn", "a0_vendor_rev", "a0_vendor_oui", "a0_vendor_sn",
                 "a0_date_code", "slow_divisor", "vlandebug"}
R660 = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures", "r660_config", "etc", "config")
CONFIGS = ("gpon", "nmea", "synce", "sfp_eeprom", "sfp_pins", "pon_watch")
LOG_REMOVED = "Removed the setting %s, which this firmware does not read: "
LOG_FILE = "Removed the file %s, which this firmware does not read: "
LOG_PIN = "Removed the sfp_pins entry %s, which this firmware does not read: "
LOG_RENAMED = "Settings renamed to the names the GPON driver uses:"
LOG_OLTDBG = "olt_remote_debug '1' removed: an OLT's remote-debug command (ME 158) is never run now"
# W1189: row 1's versions held off by the switch, row 8's default port type, the record of the rows that run once
LOG_VERSION = "Removed the setting gpon.onu.%s: it was stored while its switch was off, so the OLT never received it"
LOG_PPTP = "Removed the setting gpon.onu.uni_type 'pptp': it is the default, the same as no setting."
ONCE = "omci-ng/gpon_config_migrate.once"
ONCE_ROWS = ("uni_type_default",)
# the credential options whose values never reach a log line (D12)
CRED_OPTS = ("nSerial", "ploam_password", "omci_loid", "omci_lpwd", "nPassword")
SHOW_SH = "".join("echo '@@ %s'; uci -q show %s; " % (c, c) for c in CONFIGS)


def script_renames(text):
    """the script's RENAMES='…' block -> [(config, section, old, new)]"""
    m = re.search(r"^RENAMES='\n(.*?)^'$", text, re.M | re.S)
    if not m:
        raise Broken("migrate_test: BROKEN PROBE: no RENAMES='…' block in the script")
    return [tuple(l.split()) for l in m.group(1).splitlines() if l.strip()]


def check_table_static(text):
    """T: the script's table is the spec, and never names an env name, a goi key or nSerial"""
    out = []
    rows = script_renames(text)
    check(out, "T RENAMES == EXPECTED_RENAMES", rows == EXPECTED_RENAMES,
          "missing %s / extra %s" % (sorted(set(EXPECTED_RENAMES) - set(rows)), sorted(set(rows) - set(EXPECTED_RENAMES))))
    for r in rows:
        check(out, "T %s.%s.%s: four words" % r[:3] if len(r) == 4 else "T row %r" % (r,), len(r) == 4)
        if len(r) != 4:
            continue
        c, s, o, n = r
        check(out, "T %s.%s.%s: not an env name / goi key / nSerial" % (c, s, o),
              o not in ENV_NAMES and n not in ENV_NAMES and c not in ("goi_config", "goi_defaults") and s != "goi")
    # W1133: the RETIRED block — `<config> <section> <option> <what it did>`, exactly EXPECTED_RETIRED, each with a text
    ret = script_retired(text)
    keys = [r[:3] for r in ret]
    check(out, "T RETIRED == EXPECTED_RETIRED", keys == EXPECTED_RETIRED,
          "missing %s / extra %s" % (sorted(set(EXPECTED_RETIRED) - set(keys)), sorted(set(keys) - set(EXPECTED_RETIRED))))
    four = [r for r in rows if len(r) == 4]
    renamed = {(c, s, o) for c, s, o, n in four} | {(c, s, n) for c, s, o, n in four}
    for r in ret:
        c, s, o = r[:3]
        check(out, "T RETIRED %s.%s.%s: a text says what it did" % (c, s, o), len(r) > 3 and len(" ".join(r[3:])) >= 20)
        # (gpon.gtc.nDyingGaspEnable shares its NAME with the env variable the bring-up writes itself; the option is stock2's
        #  dead copy, W927 row 1)
        check(out, "T RETIRED %s.%s.%s: no env name, goi key, credential, renamed or live name" % (c, s, o),
              (o not in ENV_NAMES or (c, s, o) == ("gpon", "gtc", "nDyingGaspEnable")) and o not in NEVER_RETIRED and c not in ("goi_config", "goi_defaults") and s != "goi" and
              (c, s, o) not in renamed)
    return out


def script_retired(text):
    """the script's RETIRED='…' block -> [(config, section, option, word…)]"""
    m = re.search(r"^RETIRED='\n(.*?)^'$", text, re.M | re.S)
    if not m:
        raise Broken("migrate_test: BROKEN PROBE: no RETIRED='…' block in the script")
    return [tuple(l.split()) for l in m.group(1).splitlines() if l.strip()]


def uq(raw):
    """a uci show value 'x' (single option) -> x; None stays None"""
    if raw is None:
        return None
    m = re.fullmatch(r"'((?:[^']|'\\'')*)'", raw)
    return m.group(1).replace("'\\''", "'") if m else raw


def parse_show(text):
    """the box's SHOW_SH output -> {config: {key: raw value}} (a config uci cannot read: {})"""
    out, cur = {}, None
    for line in text.splitlines():
        m = re.match(r"^@@ (\S+)$", line)
        if m:
            cur = out.setdefault(m.group(1), {})
            continue
        if cur is not None and "=" in line:
            k, v = line.split("=", 1)
            cur[k] = v
    return out


def pending(d):
    """the uci deltas left in the box's savedir (/tmp/.uci): names of the configs with an uncommitted change"""
    p = os.path.join(d, "tmp/.uci")
    return sorted(n for n in os.listdir(p) if os.path.getsize(os.path.join(p, n))) if os.path.isdir(p) else []


def show_box(d):
    """the box's configuration FILES through uci (`uci show`): a delta left in /tmp/.uci is moved aside while it reads, so an
    uncommitted change is not mistaken for a written one"""
    with open(os.path.join(d, "show.sh"), "w") as f:
        f.write(SHOW_SH + "exit 0\n")
    sv, aside = os.path.join(d, "tmp/.uci"), os.path.join(d, "tmp/.uci.aside")
    moved = os.path.isdir(sv)
    if moved:
        os.rename(sv, aside)
    try:
        p = run_box(d, "/show.sh")
    finally:
        if moved:
            os.rename(aside, sv)
    if p.returncode != 0 or "@@ gpon" not in p.stdout:
        raise Broken("migrate_test: BROKEN PROBE: uci show in the box failed (rc %d, %r)" % (p.returncode, p.stderr[-200:]))
    return parse_show(p.stdout)


def T(name, configs, edits=None, logs=(), absent_logs=(), noop=False, env=None, logd=True, etc=None, gone=(), once=None):
    """a table case: configs {name: file text}; edits = the EXPECTED change of the uci view, by hand — {key: raw value} sets
    (None deletes), plus "@ren": [(config, section, old, new)] moves (the value under the new name), plus "@pins": the names of
    the sfp_pins sections EXPECTED gone (the view re-numbered). logd False (W1023): no /dev/log socket — the uci-defaults run at
    S10, before logd (S12): the log lines must reach the KERNEL log instead.
    etc (W1133): {path under /etc: bytes} — more files of the box's /etc; gone: the paths under /etc (files, or a directory with a
    trailing /) the run must REMOVE — every other path stays, and every file that is not a uci-checked configuration (CONFIGS)
    stays byte-identical (F)
    once (W1189): the rows of ONCE_ROWS the case expects the record to hold after the run (default: all of them — every case
    starts without a record unless etc holds one)"""
    return dict(kind="table", name=name, configs=configs, edits=edits or {}, logs=logs, absent_logs=absent_logs, noop=noop,
                env=env, logd=logd, etc=etc or {}, gone=tuple(gone), once=ONCE_ROWS if once is None else tuple(once))


def apply_edits(view, edits):
    exp = {c: dict(v) for c, v in view.items()}
    for c, s, o, n in edits.get("@ren", ()):
        ko, kn = "%s.%s.%s" % (c, s, o), "%s.%s.%s" % (c, s, n)
        if ko in exp.get(c, {}):
            exp[c][kn] = exp[c].pop(ko)
    for k, v in edits.items():
        if k.startswith("@"):
            continue
        c = k.split(".", 1)[0]
        if v is None:
            exp.setdefault(c, {}).pop(k, None)
        else:
            exp.setdefault(c, {})[k] = v
    if edits.get("@pins"):
        exp["sfp_pins"] = drop_pins(exp.get("sfp_pins", {}), edits["@pins"])
    return exp


def drop_pins(view, names):
    """the sfp_pins uci view without its `pin` sections named in names, the anonymous rest re-numbered in order (what uci shows
    after deleting them); a named section or another type is kept as it is"""
    secs, other = {}, {}
    for k, v in view.items():
        m = re.match(r"^sfp_pins\.@pin\[(\d+)\](?:\.(.+))?$", k)
        if m:
            secs.setdefault(int(m.group(1)), {})[m.group(2)] = v
        else:
            other[k] = v
    out, j = dict(other), 0
    for i in sorted(secs):
        if uq(secs[i].get("name")) in names:
            continue
        for o, v in secs[i].items():
            out["sfp_pins.@pin[%d]%s" % (j, "" if o is None else "." + o)] = v
        j += 1
    return out


# the shipped files before W927 (gpon-stack-config's, comments dropped; nmea / synce in stock2's own quoting and comments)
PRE_GPON = """config gpon 'ploam'
\toption nT01 '11000'
\toption nT02 '100'
\toption nRogueMsgIdUpstreamReset '255'
\toption nRogueMsgRepeatUpstreamReset '3'
\toption nRogueMsgIdDeviceReset '255'
\toption nRogueMsgRepeatDeviceReset '3'
\toption nRogueEnable '0'

config gpon 'gtc'
\toption bDlosEnable '0'
\toption bDlosInversion '0'
\toption nDlosWindowSize '0'
\toption nDlosTriggerThreshold '0'
\toption ePower '0'
\toption nLaserGap '0'
\toption nLaserOffset '0'
\toption nLaserEnEndExt '0'
\toption nLaserEnStartExt '0'

config gpon 'ethernet'
\toption bUNI_PortEnable0 '1'
\toption bUNI_PortEnable1 '1'
\toption bUNI_PortEnable2 '1'
\toption bUNI_PortEnable3 '1'

config gpon 'gpe'
\toption nPeNumber '6'

config gpon 'onu'
\toption iopmask '1'
\toption igmp_version '3'
\toption disable_rx_los_status '1'
\toption o1_watchdog '0'
\toption lan_watchdog '0'
\toption lan_policer '0'
\toption olt_fw_download 'pretend'

config gpon 'goi'
"""
PRE_NMEA = ("config 'nmea' 'message'\n\toption 'nmea_format'\t'1'\t# 0:NMEA_GPZDA 1:NMEA_GPZDG\n"
            "\toption 'time_offset'\t'19'\t# ignored when using NMEA_GPZDG\n")
PRE_SYNCE = "config 'synce' 'ethernet'\n\toption 'nSyncE_Mode' '1'\t# 0: Dis  1: En\n\toption 'bSyncE_SGMII_Squelch' '0'\n"
PRE_EEPROM = "config 'sfp_eeprom' 'default'\n\toption 'eeprom' '1'\n"


def post_d3(text):
    """a file with the new names (what an image after W927 ships): every option line renamed, quoting kept — and without the
    two options TASKS #672 Part 2 (W975) took out of the shipped file (iopmask, igmp_version: RETIRED rows since W1133)"""
    for c, s, o, n in EXPECTED_RENAMES:
        text = re.sub(r"(\toption '?)%s('?\s)" % re.escape(o), r"\g<1>%s\g<2>" % n, text)
    return re.sub(r"(?m)^\toption (?:iopmask|igmp_version) '[^']*'\n", "", text)


def table_cases():
    L = []
    # every pre-W975 file below carries r660's shipped iopmask '1' / igmp_version '3': RETIRED since W1133, so they go too
    ALL = {"@ren": EXPECTED_RENAMES, "gpon.onu.iopmask": None, "gpon.onu.igmp_version": None}
    shipped = {"gpon": PRE_GPON, "nmea": PRE_NMEA, "synce": PRE_SYNCE, "sfp_eeprom": PRE_EEPROM}
    # ---- the shipped files before W927: every row renamed, every value kept, one log line
    L.append(T("t_shipped_pre_d3", shipped, ALL, logs=(LOG_RENAMED,)))
    # ---- W1023 (W1020 O2): the upgrade's first boot runs the table at S10, before logd: the line goes to the kernel log
    L.append(T("t_before_logd", shipped, ALL, logs=(LOG_RENAMED,), logd=False))
    # ---- a DISTINCT value per option: a table that maps one old name onto another's new name shows here
    dist = PRE_GPON
    for i, (c, s, o, n) in enumerate(r for r in EXPECTED_RENAMES if r[0] == "gpon"):
        dist = re.sub(r"(\toption %s ')[^']*'" % o, r"\g<1>%d'" % (101 + i), dist)
    L.append(T("t_distinct_values", {"gpon": dist, "nmea": PRE_NMEA.replace("'1'", "'7'"),
                                     "synce": PRE_SYNCE.replace("'1'", "'2'").replace("'0'", "'5'")}, ALL, logs=(LOG_RENAMED,)))
    # ---- the files after W927 (new names): nothing to do, the files byte-identical, no log line
    L.append(T("t_already_new", {k: post_d3(v) for k, v in shipped.items()}, noop=True, absent_logs=(LOG_RENAMED,)))
    # ---- both names set: the new name's value stays the one in force, the old option goes
    both = PRE_GPON.replace("\toption nT01 '11000'\n", "\toption nT01 '11000'\n\toption ploam_timeout_1 '22000'\n")
    L.append(T("t_both_names", {"gpon": both, "synce": PRE_SYNCE + "\toption synce_mode '0'\n"},
               dict(ALL, **{"gpon.ploam.nT01": None, "gpon.ploam.ploam_timeout_1": "'22000'", "synce.ethernet.nSyncE_Mode": None,
                            "synce.ethernet.synce_mode": "'0'"}), logs=(LOG_RENAMED,)))
    # ---- an unknown option, an unknown section and an ANONYMOUS gpon section with an old name: untouched (the readers read
    #      named sections only)
    unk = PRE_GPON.replace("config gpon 'gpe'\n", "config gpon 'gpe'\n\toption zz_unknown 'keep me'\n") + \
        "\nconfig gpon 'zz_section'\n\toption nT01 '5'\n\nconfig gpon\n\toption nT01 '6'\n\toption nPeNumber '4'\n"
    L.append(T("t_unknown_kept", {"gpon": unk}, ALL, logs=(LOG_RENAMED,)))
    # ---- no nmea / synce / sfp_eeprom file (a unit whose package never installed them): gpon alone
    L.append(T("t_gpon_only", {"gpon": PRE_GPON}, ALL, logs=(LOG_RENAMED,)))
    # ---- a value with a space, a quote and shell characters: the same bytes under the new name
    odd = PRE_GPON.replace("\toption nT01 '11000'\n", "\toption nT01 '11 000 it'\\''s $x *'\n")
    L.append(T("t_value_bytes", {"gpon": odd}, ALL, logs=(LOG_RENAMED,)))
    # ---- some old names only
    part = "config gpon 'ploam'\n\toption nT01 '9000'\n\toption ploam_timeout_2 '100'\n\nconfig gpon 'gtc'\n\toption laser_gap '0'\n"
    L.append(T("t_partial", {"gpon": part, "nmea": PRE_NMEA}, ALL, logs=(LOG_RENAMED,)))
    # ---- an EMPTY old value is no option to libuci (its parser drops it): nothing to rename, nothing written
    L.append(T("t_empty_old_value", {"gpon": "config gpon 'ploam'\n\toption nT01 ''\n\toption ploam_timeout_2 '100'\n"}, noop=True,
               absent_logs=(LOG_RENAMED,)))
    # ---- six packet engines (TASKS #540): the vendor's '4' moves to '6' under the new name; any other value stays
    L.append(T("t_six_pe_4", {"gpon": PRE_GPON.replace("nPeNumber '6'", "nPeNumber '4'")}, dict(ALL, **{"gpon.gpe.num_pe": "'6'"}),
               logs=(LOG_RENAMED,)))
    L.append(T("t_six_pe_5", {"gpon": PRE_GPON.replace("nPeNumber '6'", "nPeNumber '5'")}, ALL, logs=(LOG_RENAMED,)))
    L.append(T("t_six_pe_new_4", {"gpon": post_d3(PRE_GPON).replace("num_pe '6'", "num_pe '4'")}, {"gpon.gpe.num_pe": "'6'"},
               absent_logs=(LOG_RENAMED,)))
    # ---- W922's move into a file WITHOUT the onu section (a Zyxel / OEM file: the vendor corpus found it — `uci set` of an
    #      option fails without its section, and the password the boot used was deleted, not moved)
    L.append(T("t_npw_no_onu_section", {"gpon": "config 'gpon' 'ploam'\n\toption 'nPassword' '%s'\n" % OTHER},
               {"gpon.ploam.nPassword": None, "gpon.onu": "gpon", "gpon.onu.ploam_password": "'%s'" % OTHER_HEX,
                "gpon.onu.ploam_password_fmt": "'hex'"}, logs=(LOG_MOVED,)))
    # ---- the options nothing reads (TASKS #620): deleted; a log level the switch had disabled goes with the switch
    ret = post_d3(PRE_GPON).replace("config gpon 'onu'\n", "config gpon 'onu'\n" + "".join(
        "\toption %s 'x'\n" % k.split(".")[1] for k in RETIRED_GPON if k.startswith("onu.")) +
        "\toption mod_omci_log_level '0'\n\toption omci_log_level '2'\n").replace(
        "config gpon 'gtc'\n", "config gpon 'gtc'\n\toption nDyingGaspEnable '1'\n\toption nDyingGaspHyst '3'\n"
        "\toption nDyingGaspMsg '3'\n")
    eep = PRE_EEPROM + "".join("\toption %s 'x'\n" % o for o in RETIRED_EEPROM) + "\toption a0_vendor_name 'KEEP'\n"
    gone = {"gpon." + k: None for k in RETIRED_GPON}
    gone.update({"sfp_eeprom.default." + o: None for o in RETIRED_EEPROM})
    gone.update({"gpon.onu.mod_omci_log_level": None, "gpon.onu.omci_log_level": None})
    L.append(T("t_retired", {"gpon": ret, "sfp_eeprom": eep}, gone, absent_logs=(LOG_RENAMED,),
               logs=tuple(LOG_REMOVED % ("gpon." + k) for k in RETIRED_GPON) +
               tuple(LOG_REMOVED % ("sfp_eeprom.default." + o) for o in RETIRED_EEPROM)))
    # ---- the OMCI log level: 5..7 -> 0 (the old scale's "everything"); a switch '1' goes, its level stays; 0..4 kept
    lv = post_d3(PRE_GPON).replace("config gpon 'onu'\n", "config gpon 'onu'\n\toption mod_omci_log_level '1'\n"
                                   "\toption omci_log_level '6'\n")
    L.append(T("t_loglevel_switch_on", {"gpon": lv}, {"gpon.onu.mod_omci_log_level": None, "gpon.onu.omci_log_level": "'0'"}))
    L.append(T("t_loglevel_7", {"gpon": post_d3(PRE_GPON).replace("config gpon 'onu'\n", "config gpon 'onu'\n"
                                                                  "\toption omci_log_level '7'\n")},
               {"gpon.onu.omci_log_level": "'0'"}))
    L.append(T("t_loglevel_3", {"gpon": post_d3(PRE_GPON).replace("config gpon 'onu'\n", "config gpon 'onu'\n"
                                                                  "\toption omci_log_level '3'\n")}, noop=True))
    # ---- olt_remote_debug (TASKS #622): deleted; '1' says so in the log
    for v, logs, absent in (("1", (LOG_OLTDBG,), ()), ("0", (), (LOG_OLTDBG,))):
        L.append(T("t_olt_remote_debug_%s" % v, {"gpon": post_d3(PRE_GPON).replace(
            "config gpon 'onu'\n", "config gpon 'onu'\n\toption olt_remote_debug '%s'\n" % v)},
            {"gpon.onu.olt_remote_debug": None}, logs=logs, absent_logs=absent))
    # ---- THE shipped configuration of r660 (the 2026-10-23 tester release; fixtures/r660_config, package defaults): renamed,
    #      the vendor-default nPassword deleted, and (W1133) its #672-retired defaults iopmask '1' / igmp_version '3' and its
    #      omci_rules file removed — each said in the log; no value carried anywhere (the 2026-10-29 rule: no converter)
    r660 = {c: open(os.path.join(R660, c), "rb").read() for c in ("gpon", "nmea", "synce", "sfp_eeprom", "omci_rules")}
    L.append(T("t_r660_shipped", r660, dict(ALL, **{"gpon.ploam.nPassword": None, "gpon.onu.iopmask": None,
                                                     "gpon.onu.igmp_version": None}),
               logs=(LOG_RENAMED, LOG_REMOVED % "gpon.onu.iopmask", LOG_REMOVED % "gpon.onu.igmp_version",
                     LOG_FILE % "/etc/config/omci_rules"),
               absent_logs=("omci_iop_mask",), gone=("config/omci_rules",)))
    L += leftover_cases()
    L += identity_cases()
    return L


# ---------------------------------------------------------------- W1189: the identity redesign's rows (the user, 2026-11-10)
# a configuration carrying every credential (canaries: none of them may reach a log line) beside the rows under test
CANARY_ONU = ("\toption nSerial 'QXCA00C0FFEE'\n\toption ploam_password 'QXCANARY99'\n\toption omci_loid 'qxloid-canary'\n"
              "\toption omci_lpwd 'qxlpwd-can'\n")


def onu_with(text):
    """today's configuration (post_d3) with these onu option lines and the canaries"""
    return post_d3(PRE_GPON).replace("config gpon 'onu'\n", "config gpon 'onu'\n" + CANARY_ONU + text)


def identity_cases():
    L = []
    sw = LOG_REMOVED % "gpon.onu.mod_omcid"
    v1, v2 = LOG_VERSION % "omcid_version", LOG_VERSION % "omcid_version2"
    # row 1: the switch off ('0') -> both versions were never sent: deleted with it, one line each
    L.append(T("t_mod_omcid_off", {"gpon": onu_with("\toption mod_omcid '0'\n\toption omcid_version 'V5R019C10S125'\n"
                                                     "\toption omcid_version2 'V5R019C10S100'\n")},
               {"gpon.onu.mod_omcid": None, "gpon.onu.omcid_version": None, "gpon.onu.omcid_version2": None},
               logs=(sw, v1, v2), absent_logs=("V5R019",)))
    # the switch on: the versions were sent and stay; the switch goes
    L.append(T("t_mod_omcid_on", {"gpon": onu_with("\toption mod_omcid '1'\n\toption omcid_version 'V5R019C10S125'\n"
                                                    "\toption omcid_version2 'V5R019C10S100'\n")},
               {"gpon.onu.mod_omcid": None}, logs=(sw,), absent_logs=(v1, v2)))
    # any other stored value of the switch is "not 1": its versions go (the old page tested == '1')
    L.append(T("t_mod_omcid_other", {"gpon": onu_with("\toption mod_omcid 'yes'\n\toption omcid_version2 'W2'\n")},
               {"gpon.onu.mod_omcid": None, "gpon.onu.omcid_version2": None}, logs=(sw, v2), absent_logs=(v1,)))
    # no switch stored: a version is this image's own (or the boot's anchor of one typed with the switch on) -> kept, no line
    L.append(T("t_mod_omcid_absent", {"gpon": onu_with("\toption omcid_version 'V5R019C10S125'\n")}, noop=True,
               absent_logs=("Removed the",)))
    # the switch alone
    L.append(T("t_mod_omcid_off_alone", {"gpon": onu_with("\toption mod_omcid '0'\n")}, {"gpon.onu.mod_omcid": None},
               logs=(sw,), absent_logs=(v1, v2)))
    # row 7: what an agent's trials left (the format changed: removed, never converted), one line each; another file stays
    files = {"omci-ng/persona_overlay.json": b'{"format": 2, "overlay": true, "use": {"device": "fgw6"}}\n',
             "omci-ng/agent_answers.json": b'{"answers": [{"class": 257, "action": "get", "result": 0}]}\n'}
    L.append(T("t_agent_files", {"gpon": onu_with("")}, logs=tuple(LOG_FILE % ("/etc/" + k) for k in files),
               etc=dict(KEEP_ETC, **files), gone=tuple(files)))
    # row 8, once per unit: the old page's stored default port type goes, the row is recorded
    L.append(T("t_uni_pptp", {"gpon": onu_with("\toption uni_type 'pptp'\n")}, {"gpon.onu.uni_type": None},
               logs=(LOG_PPTP,)))
    L.append(T("t_uni_veip", {"gpon": onu_with("\toption uni_type 'veip'\n")}, noop=True, absent_logs=(LOG_PPTP,)))
    # recorded already (a later upgrade, or a restore on a unit that ran it): the owner's 'pptp' stays, the record unchanged
    L.append(T("t_uni_pptp_once_done", {"gpon": onu_with("\toption uni_type 'pptp'\n")}, noop=True, absent_logs=(LOG_PPTP,),
               etc={ONCE: b"uni_type_default\n"}))
    # the record holding another word (a row of a later image): this row still runs once, its word appended
    L.append(T("t_uni_pptp_once_other", {"gpon": onu_with("\toption uni_type 'pptp'\n")}, {"gpon.onu.uni_type": None},
               logs=(LOG_PPTP,), etc={ONCE: b"zz_later_row\n"}, once=("zz_later_row", "uni_type_default")))
    # every row of this image's redesign on one old configuration (r680's shape), credentials beside them
    old = ("\toption uni_type 'pptp'\n\toption mod_omcid '0'\n\toption omcid_version 'V5R1'\n\toption persona 'fgw6'\n"
           "\toption vendor_id 'PTIN'\n")
    L.append(T("t_r680_identity", {"gpon": onu_with(old)},
               {"gpon.onu.uni_type": None, "gpon.onu.mod_omcid": None, "gpon.onu.omcid_version": None},
               logs=(LOG_PPTP, sw, v1) + tuple(LOG_FILE % ("/etc/" + k) for k in files),
               etc=dict(KEEP_ETC, **files), gone=tuple(files)))
    # before logd (S10): the same lines in the kernel log
    L.append(T("t_uni_pptp_before_logd", {"gpon": onu_with("\toption uni_type 'pptp'\n")}, {"gpon.onu.uni_type": None},
               logs=(LOG_PPTP,), logd=False))
    return L


# ---------------------------------------------------------------- W1133: what the removed features left, beside what stays
# today's configuration (post_d3) with every retired option, a value per option (a crossed delete shows)
LEFT_GPON = post_d3(PRE_GPON).replace("config gpon 'onu'\n", "config gpon 'onu'\n" + "".join(
    "\toption %s 'v%d'\n" % (k.split(".")[1], i) for i, k in enumerate(RETIRED_GPON) if k.startswith("onu.")) +
    "\toption uvlan '10'\n\toption tvlan '20:30'\n\toption vlandebug '0'\n"
    "\toption nSerial 'ZZZZ00000001'\n\toption omcc_version '0xa0'\n").replace(
    "config gpon 'gtc'\n", "config gpon 'gtc'\n\toption nDyingGaspEnable '1'\n\toption nDyingGaspHyst '3'\n"
    "\toption nDyingGaspMsg '3'\n") + "\toption goivalue 'KEEP-GOI'\n\nconfig ui 'ui'\n\toption expert '1'\n"
LEFT_EEPROM = PRE_EEPROM + "".join("\toption %s 'x%d'\n" % (o, i) for i, o in enumerate(RETIRED_EEPROM)) + \
    "\toption a0_vendor_name 'KEEP'\n\toption allow_host_boot_env '1'\n"
# r660's shipped sfp_pins (stock2's order: tx_fault, tx_disable, los, mod_def) — the two the readers take stay, by name
LEFT_PINS = ("config pin\n\toption name 'tx_fault'\n\toption pin '2'\n\nconfig pin\n\toption name 'tx_disable'\n\toption pin '255'\n\n"
             "config pin\n\toption name 'los'\n\toption pin '5'\n\toption restriction 'ASC_RX'\n\n"
             "config pin\n\toption name 'mod_def'\n\toption pin '32'\n")
LEFT_PONWATCH = ("config pon_watch 'main'\n\toption enabled '1'\n\toption slow_divisor '0'\n\toption slow_off_applied '1'\n"
                 "\toption pack_file '/tmp/pon_report.tgz'\n")
# files this image reads or owns: each must stay byte for byte
KEEP_ETC = {
    "config/goi_config": b"config goi_config 'onu'\n\toption calibrated '1'\n",
    "config/goi_defaults": b"config goi_defaults 'monitor'\n\toption RogueAlarm_Threshold_P0 '7'\n",
    "config/omci_agent": b"config omci_agent 'main'\n\toption enabled '0'\n",
    "config/network": b"config interface 'lct'\n\toption device 'lct0'\n",
    "omci-ng/assistant.state": b"{\"seq\": 1}\n",
    "omci-ng/cred_change.state": b"salted\n",
    "omci-ng/olt_type": b"1\n",
    "omci-ng/sfp_a0_original": b"\x00\x01\x02",
    "omci-ng/agent/open.json": b"{}\n",
}
LEFT_ETC = {
    "config/omci_rules": b"config rules 'main'\n\toption enabled '1'\n\toption user_rules '1'\n\tlist disable 'mock-listed'\n",
    "config/omci": b"config omci 'default'\n\toption status_file '/tmp/omci_status'\n",
    "omci-ng/olt_memory.json": b"{\"olts\": {}}\n",
    "omci-ng/rules.d/README": b"Your rule files go here.\n",
    "omci-ng/rules.d/50-myisp.rules": b"rule myisp\n",
    "omci-ng/rules.d/60-assistant-me.unknown_class_441.rules": b"rule assistant\n",
}


def leftover_cases():
    L = []
    configs = {"gpon": LEFT_GPON, "sfp_eeprom": LEFT_EEPROM, "sfp_pins": LEFT_PINS, "pon_watch": LEFT_PONWATCH}
    edits = {"gpon." + k: None for k in RETIRED_GPON}
    edits.update({"sfp_eeprom.default." + o: None for o in RETIRED_EEPROM})
    edits.update({"pon_watch.main." + o: None for o in RETIRED_PONWATCH})
    edits["@pins"] = ("tx_fault", "mod_def")
    logs = tuple(LOG_REMOVED % "%s.%s.%s" % r for r in EXPECTED_RETIRED) + \
        tuple(LOG_FILE % ("/etc/" + p) for p in LEFT_ETC) + (LOG_PIN % "tx_fault", LOG_PIN % "mod_def")
    # every leftover beside the state that stays: exactly the leftovers removed; rules.d emptied -> the directory goes too
    L.append(T("t_leftovers", configs, edits, logs=logs, absent_logs=(LOG_RENAMED, "omci_iop_mask", "ploam"),
               etc=dict(KEEP_ETC, **LEFT_ETC), gone=tuple(LEFT_ETC) + ("omci-ng/rules.d/",)))
    # a file of another kind in rules.d (the owner's notes): it stays, and so does the directory
    L.append(T("t_leftovers_rulesd_other", configs, edits, logs=logs,
               etc=dict(KEEP_ETC, **dict(LEFT_ETC, **{"omci-ng/rules.d/notes.txt": b"mine\n"})), gone=tuple(LEFT_ETC)))
    # before logd (S10): the same removals, the lines in the kernel log (the box's /dev/kmsg is a plain file that each `>` write
    # truncates — the device's is a record device —, so only the LAST line can be checked by text; one_table's before-logd
    # clause checks that every line there is a kernel-log line and that none went to logger)
    L.append(T("t_leftovers_before_logd", configs, edits, logs=(LOG_PIN % "mod_def",), logd=False, etc=dict(KEEP_ETC, **LEFT_ETC),
               gone=tuple(LEFT_ETC) + ("omci-ng/rules.d/",)))
    # the two dead pin sections next to each other, first in the file (a delete re-numbers the rest: the next one is at the
    # same index), the readers' two after them
    adj = ("config pin\n\toption name 'tx_fault'\n\toption pin '2'\n\nconfig pin\n\toption name 'mod_def'\n\toption pin '32'\n\n"
           "config pin\n\toption name 'tx_disable'\n\toption pin '255'\n\nconfig pin\n\toption name 'los'\n\toption pin '5'\n")
    L.append(T("t_leftovers_pins_adjacent", {"gpon": post_d3(PRE_GPON), "sfp_pins": adj}, {"@pins": ("tx_fault", "mod_def")},
               logs=(LOG_PIN % "tx_fault", LOG_PIN % "mod_def")))
    # today's state only: nothing removed, nothing written, no line
    L.append(T("t_leftovers_none", {"gpon": post_d3(PRE_GPON), "sfp_eeprom": PRE_EEPROM,
                                    "sfp_pins": LEFT_PINS.split("config pin\n\toption name 'mod_def'")[0].replace(
                                        "config pin\n\toption name 'tx_fault'\n\toption pin '2'\n\n", ""),
                                    "pon_watch": LEFT_PONWATCH.replace("\toption slow_off_applied '1'\n", "")},
               noop=True, etc=KEEP_ETC, absent_logs=("Removed the ",)))
    return L


def one_table(a, case, script_text, tag="", say_text=None):
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    try:
        build_box(a.rootfs, d, a.say_text if say_text is None else say_text)
        install_reader(a, d)     # (K2b: the image's omng — THE CARRY asks its validator, `config_onu key_check`)
        sp = os.path.join(d, "usr/libexec/omci-ng/gpon_config_migrate")
        open(sp, "w").write(script_text)
        os.chmod(sp, 0o755)
        st = os.path.join(d, "etc/uci-defaults/96_gpon_config_migrate")
        shutil.copy2(a.stub, st)
        os.chmod(st, 0o755)
        if case.get("env") is not None:
            open(os.path.join(d, "tmp/env.nPassword"), "w").write(case["env"] + "\n")
        for c, text in case["configs"].items():       # a corpus file byte for byte
            with open(os.path.join(d, "etc/config", c), "wb" if isinstance(text, bytes) else "w") as fh:
                fh.write(text)
        for rel, data in case.get("etc", {}).items():   # W1133: more of /etc (the leftovers and the state that stays)
            p = os.path.join(d, "etc", rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as fh:
                fh.write(data)
        if not case.get("logd", True):
            os.unlink(os.path.join(d, "dev/log"))

        def files():
            return {c: open(os.path.join(d, "etc/config", c), "rb").read() for c in CONFIGS
                    if os.path.exists(os.path.join(d, "etc/config", c))}

        def tree():
            """every path under the box's /etc: {rel: bytes} for a file, {rel + '/': None} for a directory"""
            out = {}
            for dp, dns, fns in os.walk(os.path.join(d, "etc")):
                rel = os.path.relpath(dp, os.path.join(d, "etc"))
                for n in dns:
                    out[os.path.normpath(os.path.join(rel, n)) + "/"] = None
                for n in fns:
                    out[os.path.normpath(os.path.join(rel, n))] = open(os.path.join(dp, n), "rb").read()
            return out
        before_t = tree()
        before_f = files()
        before = show_box(d)
        # the two callers: a table case through the uci-defaults stub, a corpus entry (a backup's file) as `omng unit_env
        # restore` runs it — the table's own path, no stub
        caller = ("/etc/uci-defaults/96_gpon_config_migrate" if case["kind"] == "table"
                  else "/usr/libexec/omci-ng/gpon_config_migrate")
        r1 = run_box(d, caller)
        after1_f = files()
        after1_t = tree()
        lp = os.path.join(d, "tmp/logger.out")
        log1 = open(lp).read() if os.path.exists(lp) else ""
        kmsg1 = open(os.path.join(d, "dev/kmsg")).read()
        if not case.get("logd", True):
            # W1023: no logd yet — every line in the kernel log as "<13>TAG: TEXT" (user.notice), none handed to logger
            bad = [l for l in kmsg1.splitlines() if not re.match(r"<13>(config_onu|gpon): \S", l)]
            if log1 or bad or not kmsg1:
                return ["FAIL %s%s L before logd: logger %r, kernel log %r" % (case["name"], tag, log1[-200:], kmsg1[-200:])]
            log1 = kmsg1
        elif kmsg1:
            return ["FAIL %s%s L logd up: a line went to the kernel log too: %r" % (case["name"], tag, kmsg1[-200:])]
        after = show_box(d)
        r2 = run_box(d, caller)
        after2_f = files()
        after2_t = tree()
        n = case["name"] + tag
        out = []
        check(out, "%s X exit" % n, r1.returncode == 0 and r2.returncode == 0,
              "rc %d/%d %s" % (r1.returncode, r2.returncode, (r1.stderr + r2.stderr)[-300:]))
        check(out, "%s I idempotent" % n, after2_f == after1_f and after2_t == after1_t, "the second run changed a file")
        check(out, "%s C committed" % n, not pending(d), "uncommitted uci changes left: %s" % pending(d))
        if case["kind"] == "table":
            exp = apply_edits(before, case["edits"])
            for c in CONFIGS:
                e, g = exp.get(c, {}), after.get(c, {})
                if e != g:
                    diff = sorted(set(e.items()) ^ set(g.items()))[:6]
                    check(out, "%s R %s" % (n, c), False, "differs (expected ^ got): %s" % diff)
            if case["noop"]:
                check(out, "%s N untouched" % n, after1_f == before_f, "a no-op case changed a file")
            # F (W1133): exactly the expected removals; every other path stays, byte-identical unless uci-checked (R)
            gone = set(case.get("gone", ()))
            uci_checked = {"config/" + c for c in CONFIGS}
            missing = sorted(k for k in before_t if k not in after1_t and k not in gone)
            extra_gone = sorted(k for k in gone if k in after1_t)
            never_there = sorted(k for k in gone if k not in before_t)
            changed_ = sorted(k for k in before_t if k in after1_t and k not in uci_checked and after1_t[k] != before_t[k])
            # W1189: row 8's record — the one file the table may add; it holds exactly the rows the case expects to have run
            want_once = "".join(w + "\n" for w in case["once"]).encode()
            changed_ = [k for k in changed_ if k != ONCE]
            new = sorted(k for k in after1_t if k not in before_t and k not in (ONCE, "omci-ng/"))
            check(out, "%s F the once record" % n, after1_t.get(ONCE, b"") == want_once,
                  "%s holds %r, want %r" % (ONCE, after1_t.get(ONCE), want_once))
            check(out, "%s F removed exactly" % n, not (missing or extra_gone or never_there or changed_ or new),
                  "removed but kept-expected %s / expected removed, still there %s / expected but never there %s / "
                  "changed %s / new %s" % (missing, extra_gone, never_there, changed_, new))
            for phrase in case["logs"]:
                check(out, "%s L log %r" % (n, phrase[:40]), phrase in log1, log1[-300:])
            for phrase in case["absent_logs"]:
                check(out, "%s L no %r" % (n, phrase[:40]), phrase not in log1, log1[-300:])
            creds = [uq(v) for c in before.values() for k, v in c.items() if k.rsplit(".", 1)[-1] in CRED_OPTS]
            leaked = [v for v in creds if v and len(v) >= 4 and v.lower() in log1.lower()]
            check(out, "%s L no credential" % n, not leaked, "the log holds a credential value")
        else:
            for f in corpus_props(before, after):
                check(out, "%s P %s" % (n, f), False)
            if not before.get("gpon"):      # uci cannot read it: no reader can either, so nothing is migrated (P holds)
                out.append("NOTE %s: uci cannot read its gpon file" % n)
        if a.verbose:
            out.append("  %-34s %s  %s" % (n, "FAIL" if out else "ok", log1.strip().replace("\n", " | ")[:200]))
        return out
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)


# ---------------------------------------------------------------- the corpus: property checks (an independent model of THE table)
def corpus_props(before, after):
    """the findings of one corpus entry: `after` against the table's model applied to `before` (every key not named here the
    same value; every section kept)"""
    exp = {c: dict(v) for c, v in before.items()}
    g = exp.setdefault("gpon", {})
    exp.setdefault("sfp_eeprom", {})
    # step 1 (retired; the log level)
    lvl, mod = uq(g.get("gpon.onu.omci_log_level")), uq(g.get("gpon.onu.mod_omci_log_level"))
    if lvl and mod != "1" and "gpon.onu.mod_omci_log_level" in g:
        g.pop("gpon.onu.omci_log_level")
        lvl = ""
    g.pop("gpon.onu.mod_omci_log_level", None)
    if lvl in ("5", "6", "7"):
        g["gpon.onu.omci_log_level"] = "'0'"
    # (W1189) a version stored while the software-version switch was set and not '1' goes with it
    if "gpon.onu.mod_omcid" in g and uq(g["gpon.onu.mod_omcid"]) != "1":
        g.pop("gpon.onu.omcid_version", None)
        g.pop("gpon.onu.omcid_version2", None)
    # step 8 (W1189, once: a corpus box holds no record): the old page's stored default port type
    if uq(g.get("gpon.onu.uni_type")) == "pptp":
        g.pop("gpon.onu.uni_type")
    for c, s, o in EXPECTED_RETIRED:
        exp.get(c, {}).pop("%s.%s.%s" % (c, s, o), None)
    # step 7 (W1133): the sfp_pins sections no reader takes
    if exp.get("sfp_pins"):
        exp["sfp_pins"] = drop_pins(exp["sfp_pins"], ("tx_fault", "mod_def"))
    # step 2, step 3 (W922's decision; the box holds no env nPassword)
    g.pop("gpon.onu.olt_remote_debug", None)
    npw = g.pop("gpon.ploam.nPassword", None)
    if npw is not None:
        words = (uq(npw) or "").split()
        if len(words) == 10 and all(re.fullmatch(r"0[xX][0-9a-fA-F]{1,2}", w) for w in words):
            hx = "".join(w[2:].rjust(2, "0") for w in words).lower()
            if hx != "30" * 10 and not uq(g.get("gpon.onu.ploam_password")):
                g.setdefault("gpon.onu", "gpon")             # the section made when the file had none
                g["gpon.onu.ploam_password"] = "'%s'" % hx
                g["gpon.onu.ploam_password_fmt"] = "'hex'"
    # step 9 (W1403): the identity settings r684 reset — removed (their values go to the record, not to a configuration); K2b: a
    # carry row's value kept in the custom profile when it was in force (carry_model; a corpus entry installs no profile)
    base, cells = carry_model(g)
    for kind, o, *_ in EXPECTED_RESET:
        if (kind == "option" or kind.startswith("carry:")) and o != RESET_CONDITIONAL:
            g.pop("gpon.onu." + o, None)
    if base:
        g.update(carry_keys(base, cells))
    # step 4 (the renames) and step 5 (six PEs)
    for c, s, o, n in EXPECTED_RENAMES:
        cv = exp.setdefault(c, {})
        ko, kn = "%s.%s.%s" % (c, s, o), "%s.%s.%s" % (c, s, n)
        if ko in cv:
            v = cv.pop(ko)
            cv.setdefault(kn, v)
    if uq(g.get("gpon.gpe.num_pe")) == "4":
        g["gpon.gpe.num_pe"] = "'6'"
    finds = []
    for c in CONFIGS:
        ev, gv = {k: v for k, v in exp.get(c, {}).items()}, after.get(c, {})
        for k in sorted(set(ev) | set(gv)):
            if ev.get(k) != gv.get(k):
                finds.append("%s: expected %s got %s" % (k, ev.get(k), gv.get(k)))
    for c, s, o, n in EXPECTED_RENAMES:
        if "%s.%s.%s" % (c, s, o) in after.get(c, {}):
            finds.append("%s.%s.%s: an old name left" % (c, s, o))
    return finds[:8]


def show_to_uci(lines, cfg):
    """a report's `uci show` lines of one config -> that config's file (sections in order; a scrubbed value -> 'BLANKED'; a
    list -> list lines); anonymous sections (cfg.@type[N]) stay anonymous"""
    secs, order = {}, []
    tok = r"'(?:[^']|'\\'')*'"
    for l in lines:
        m = re.match(r"^%s\.([^.=]+)=(.*)$" % re.escape(cfg), l)
        if m:
            name, typ = m.groups()
            typ = typ if re.fullmatch(r"[A-Za-z0-9_]+", typ) else cfg
            if name not in secs:
                order.append(name)
            secs[name] = (typ, secs.get(name, (None, []))[1])
            continue
        m = re.match(r"^%s\.([^.=]+)\.([A-Za-z0-9_]+)=(.*)$" % re.escape(cfg), l)
        if m:
            sec, opt, val = m.groups()
            if sec not in secs:
                order.append(sec)
                secs[sec] = (cfg, [])
            secs[sec][1].append((opt, val))
    out = []
    for name in order:
        typ, opts = secs[name]
        anon = re.fullmatch(r"@[A-Za-z0-9_]+\[\d+\]", name)
        out.append("config %s%s" % (typ, "" if anon else " '%s'" % name))
        for opt, val in opts:
            if re.fullmatch(tok, val):
                out.append("\toption %s %s" % (opt, val))
            elif re.fullmatch(r"%s(?: %s)+" % (tok, tok), val):
                out += ["\tlist %s %s" % (opt, t) for t in re.findall(tok, val)]
            else:
                out.append("\toption %s 'BLANKED'" % opt)
        out.append("")
    return "\n".join(out) + "\n"


def corpus_testers(root):
    """every BUILD*.scrubbed.txt under root holding a `uci show` of gpon -> corpus cases (gpon + sfp_eeprom)"""
    L = []
    for dp, dns, fns in os.walk(root):
        dns.sort()
        for f in sorted(fns):
            if not re.fullmatch(r"(?:[A-Z]_)?BUILD\.scrubbed\.txt", f):
                continue
            text = open(os.path.join(dp, f), encoding="utf-8", errors="replace").read()
            m = re.search(r"^===== uci show \([^\n]*=====\n(.*?)(?=^===== |\Z)", text, re.M | re.S)
            if not m or not re.search(r"^gpon\.", m.group(1), re.M):
                continue
            lines = m.group(1).splitlines()
            cfgs = {"gpon": show_to_uci(lines, "gpon")}
            if any(l.startswith("sfp_eeprom.") for l in lines):
                cfgs["sfp_eeprom"] = show_to_uci(lines, "sfp_eeprom")
            L.append(dict(kind="corpus", name="tester:" + os.path.relpath(os.path.join(dp, f), root), configs=cfgs))
    return L


def corpus_configs(root):
    """every directory under root holding etc/config/gpon (a shipped tree, a vendor image) -> one corpus case: its gpon, nmea,
    synce and sfp_eeprom files byte for byte"""
    L = []
    for dp, dns, fns in os.walk(root):
        dns.sort()
        if os.path.basename(dp) == "config" and "gpon" in fns and os.path.basename(os.path.dirname(dp)) == "etc":
            cfgs = {}
            for c in CONFIGS:
                p = os.path.join(dp, c)
                if os.path.isfile(p) and not os.path.islink(p):
                    cfgs[c] = open(p, "rb").read()
            L.append(dict(kind="corpus", name="config:" + os.path.relpath(os.path.dirname(dp), root), configs=cfgs))
    return L


# W927: the table's other rows — each must make at least one TABLE case fail (the static T check is not run for mutants)
MUTANTS += [
    ("W927 rename never applied", 'uci -q rename "$cfg.$sec.$old=$new"', "true"),
    ("W927 the old name wins over the new", 'uci -q delete "$cfg.$sec.$old"\n',
     'uci -q delete "$cfg.$sec.$new"; uci -q rename "$cfg.$sec.$old=$new"\n'),
    ("W927 a row dropped", "gpon gpe nPeNumber num_pe\n", ""),
    ("W927 two rows crossed", "gpon gtc nLaserGap laser_gap\ngpon gtc nLaserOffset laser_offset\n",
     "gpon gtc nLaserGap laser_offset\ngpon gtc nLaserOffset laser_gap\n"),
    ("W927 nmea never committed", "uci -q commit nmea", "true"),
    ("W927 synce never committed", "uci -q commit synce", "true"),
    ("W927 sfp_eeprom never committed", "uci -q commit sfp_eeprom", "true"),
    ("W927 nothing marked changed", 'case "$CHANGED" in *" $1 "*) ;; *) CHANGED="$CHANGED$1 " ;; esac', ":"),
    ("W927 no rename log", 'omng_say config_onu "Settings renamed to the names the GPON driver uses:$done_list."', ":"),
    ("W927 six PEs read the old name", '[ "$(uci -q get gpon.gpe.num_pe)" = "4" ]', '[ "$(uci -q get gpon.gpe.nPeNumber)" = "4" ]'),
    ("W927 six PEs move any value", '[ "$(uci -q get gpon.gpe.num_pe)" = "4" ] || return 0', "has gpon.gpe.num_pe || return 0"),
    ("W927 six PEs before the renames", "renames\nsix_pe\n", "six_pe\nrenames\n"),
    ("W927 log level 5..7 kept", "5|6|7) uci -q set gpon.onu.omci_log_level='0' && changed gpon ;;", "5|6|7) : ;;"),
    ("W927 a disabled log level kept", "uci -q delete gpon.onu.omci_log_level && changed gpon", "true"),
    ("W927 dead options kept", 'uci -q delete "$cfg.$sec.$opt" || continue', "continue"),
    ("W1133 dead options deleted unmarked (never committed)", '\t\tchanged "$cfg"\n\t\tomng_say', "\t\tomng_say"),
    ("W1133 a removal not logged", 'omng_say config_onu "Removed the setting $cfg.$sec.$opt', ': "Removed the setting $cfg.$sec.$opt'),
    ("W1133 the r660 default iopmask kept", "gpon onu iopmask the switch of the VLAN rules, a removed feature\n", ""),
    ("W1133 an EEPROM row dropped", "sfp_eeprom default addr_eeprom_1 an EEPROM address no program used\n", ""),
    ("W1133 the pon_watch marker kept", "pon_watch main slow_off_applied a one-time marker of an older update\n", ""),
    ("W1133 pon_watch never committed", "uci -q commit pon_watch", "true"),
    ("W1133 sfp_pins never committed", "uci -q commit sfp_pins", "true"),
    ("W1133 the files row not run", "private_mode\nleftovers\n", "private_mode\n"),
    ("W1133 a retired file kept", 'rm -f "$f" && omng_say config_onu "Removed the file $f, which this firmware does not read: $why."',
     ': "$f"'),
    ("W1133 omci_rules kept", "/etc/config/omci_rules the switches of the OMCI rules, a removed feature\n", ""),
    ("W1133 rule files kept", "for f in /etc/omci-ng/rules.d/*.rules /etc/omci-ng/rules.d/README; do",
     "for f in /etc/omci-ng/rules.d/zz-none; do"),
    ("W1133 every file of rules.d removed", "for f in /etc/omci-ng/rules.d/*.rules /etc/omci-ng/rules.d/README; do",
     "for f in /etc/omci-ng/rules.d/*; do"),
    ("W1133 rules.d removed with what it holds", "rmdir /etc/omci-ng/rules.d 2>/dev/null", "rm -rf /etc/omci-ng/rules.d"),
    ("W1133 an emptied rules.d left", "rmdir /etc/omci-ng/rules.d 2>/dev/null", ":"),
    ("W1133 the dead pins kept", "\t\t\ttx_fault|mod_def)\n", "\t\t\tzz_none)\n"),
    ("W1133 every pin deleted", "\t\t\ttx_fault|mod_def)\n", "\t\t\t*)\n"),
    ("W1133 the pin after a deleted one skipped", "\t\t\t\tchanged sfp_pins\n", "\t\t\t\tchanged sfp_pins; i=$((i + 1))\n"),
    ("W927 olt_remote_debug kept", "uci -q delete gpon.onu.olt_remote_debug", "true"),
    ("W927 olt_remote_debug silent", 'omng_say gpon "olt_remote_debug', ': "olt_remote_debug'),
    ("W927 no onu section made for the move", "uci -q get gpon.onu >/dev/null || uci -q set gpon.onu=gpon", ":"),
    ("W1025 the helper not sourced (every log line lost)", ". /lib/functions/omng_say.sh\n", "omng_say() { :; }\n"),
]
# W1189: the identity redesign's rows — each must make at least one table case fail
MUTANTS += [
    ("W1189 a version kept while its switch was off", 'if has gpon.onu.mod_omcid && [ "$sw" != "1" ]; then', "if false; then"),
    ("W1189 versions deleted with the switch on", 'if has gpon.onu.mod_omcid && [ "$sw" != "1" ]; then',
     "if has gpon.onu.mod_omcid; then"),
    ("W1189 versions deleted with no switch stored", 'if has gpon.onu.mod_omcid && [ "$sw" != "1" ]; then',
     'if [ "$sw" != "1" ]; then'),
    ("W1189 a version deleted silently", '\t\t\tomng_say config_onu "Removed the setting gpon.onu.$o: it was stored',
     '\t\t\t: "Removed the setting gpon.onu.$o: it was stored'),
    # (EQUIVALENT, not a mutant: the version step's own `changed gpon` — a version is deleted only where the switch is stored,
    #  and the switch's RETIRED row deletes it in the same run and marks gpon, so the commit happens either way; the line stays
    #  because every step marks what it changes, the table's rule. Measured: the mutant survived every case, 2026-11-10)
    ("W1189 the software-version switch kept",
     "gpon onu mod_omcid the switch of the software version fields; gpon.onu.omcid_version applies without it\n", ""),
    ("W1189 the persona overlay kept",
     "/etc/omci-ng/persona_overlay.json the ONT model changes an agent tried, a removed format; such changes are made in the "
     "custom profile on the ONT Profile page now\n", ""),
    ("W1189 the agent's answer table kept",
     "/etc/omci-ng/agent_answers.json the fixed answers an agent tried, a removed format; such answers are rows of "
     "the custom profile on the ONT Profile page now\n", ""),
    ("W1189 a stored pptp kept", 'if [ "$(uci -q get gpon.onu.uni_type)" = "pptp" ]; then', "if false; then"),
    ("W1189 veip deleted too", 'if [ "$(uci -q get gpon.onu.uni_type)" = "pptp" ]; then',
     'if [ -n "$(uci -q get gpon.onu.uni_type)" ]; then'),
    ("W1189 pptp deleted again after the record", "\tonce_done uni_type_default && return 0\n", ""),
    ("W1189 the record never written", '\techo "$w" >> "$ONCE_FILE"\n', "\t:\n"),
    ("W1189 the record written at every run", '\tonce_done uni_type_default && return 0\n',
     '\tonce_done uni_type_default && { ONCE_NEW="$ONCE_NEW uni_type_default"; return 0; }\n'),
    ("W1189 the row not run", "leftovers\nuni_default\n", "leftovers\n"),
    ("W1189 a deleted pptp not logged", "\t\tomng_say config_onu \"Removed the setting gpon.onu.uni_type 'pptp'",
     "\t\t: \"Removed the setting gpon.onu.uni_type 'pptp'"),
    ("W1189 a credential in the log line", "so the OLT never received it; enter it again to send it.\"",
     "so the OLT never received it; enter it again to send it. $(uci -q get gpon.onu.ploam_password)\""),
]
# W1023 / W1025: the log helper's rule as THIS script meets it (needles of src/common/files/omng_say.sh)
SAY_MUTANTS = [
    ("W1023 logger before logd (the line lost at S10)", '\tif [ -S "$IPKG_INSTROOT/dev/log" ]; then', "\tif true; then"),
    ("W1023 the kernel log always (a second copy once logd runs)", '\tif [ -S "$IPKG_INSTROOT/dev/log" ]; then', "\tif false; then"),
    ("W1025 the kernel log at another priority", "local pri=13 sev=notice", "local pri=5 sev=notice"),
]


# ---------------------------------------------------------------- W1403 (W1334 §5.5.1): row 9 — the identity settings r684 reset
# THE SPEC of the table — an independent copy of the script's IDENTITY_RESET (T pins the two equal): (kind, option, label, was_on,
# now, place). label and was_on as the r683 pages have them (the script cites FILE:LINE @ R683 beside each row); now = where the
# same thing is set in r684, or "gone: WHY"; place (K2c) = the row of `config_onu keys` that now names (cell:ID / group:ID), "-"
# for a gone row and for PLACE_NONE's. Never a credential, a common cell or a delivery option (T, from `config_onu keys`).
# K2 (W1334 §5.6 "Old identity configuration"): the step 6 rows — the eleven options, the installed profiles (kind profile: the
# directory under /etc/omci-ng) and the conditional row (gpon.onu.persona, only while it names a profile the run removes).
R683 = "359921a014c9130d9a5178fffaca3f3bd3361bc3"
_G = "GPON › ONT Profile › "
_CP = "ONT Profile › the custom profile — "
EXPECTED_RESET = [
    ("option", "persona_stack", "Software family", _G + "Model",
     "gone: the family follows the model in force, or the serial's maker where the model names none — choose a model of "
     "that family", "-"),
    ("carry:256.4", "tm_option", "Traffic Management Option", _G + "Presented values", _CP + "Traffic management option",
     "cell:tm_option"),
    ("option", "ident_pad", "Identity Padding", _G + "Presented values",
     "gone: a value is typed with its own padding (\\0 or blanks); the model's padding applies to what is left unpadded", "-"),
    ("option", "cp_hw_ver_sync", "Card Identity", _G + "Presented values", _CP + "Card identity", "cell:card_identity"),
    ("option", "persona_accept", "Answer Rule", _G + "Answers", _CP + "What the module cannot carry out", "cell:unsupported"),
    ("option", "persona_quirk", "Quirks", _G + "Answers", _CP + "Answers", "group:answers"),
    ("option", "persona_answer", "Answer Rows", _G + "Answers", _CP + "Answers: its answer rows (the same row texts)",
     "group:answers"),
    ("option", "persona_attr", "Attribute Rows", _G + "Answers", _CP + "Answers: its attribute rows (the same row texts)",
     "group:answers"),
    ("option", "persona_class", "Class Rows", _G + "Answers", _CP + "Answers: its class rows (the same row texts)",
     "group:answers"),
    ("option", "persona_fact", "Fact Rows", _G + "Answers", _CP + "Answers: its evidence switches", "group:answers"),
    ("option", "omci_iop_mask", "Compatibility switches", _G + "Compatibility switches", _CP + "Compatibility switches",
     "cell:iop_mask"),
    ("option", "persona_dying_gasp", "Dying Gasp", _G + "Leaving the line", _CP + "Dying Gasp", "cell:dying_gasp"),
    ("profile", "profiles", "Made on this module", _G + "Share",
     "ONT Profile — Custom profiles: make it again (on a model of this firmware, or import the model's document)", "group:profiles"),
    ("option", "persona", "The operator's ONT model", "GPON › ONU Configuration › What the OLT sees",
     "ONU Configuration › What the OLT sees — The operator's ONT model", "option:gpon.onu.persona"),
]
# K2c: THE ROWS WHOSE PLACE IS NO ROW OF `config_onu keys` — a debt register, {option: why}: their `now` names a place the
# identity's tables do not hold, so a page can show only the text. T fails a line whose row carries a place (stale: delete the
# line) or names no row of the table. Each needs a row of the tables (a `group` / `cell` row, or a label on the option's row)
# before it can carry one. EMPTY since W2: its last line, `profiles`, names the group PROFILE_GROUPS `profiles` ("Custom
# profiles", the ONT Profile page's list of the custom profiles).
PLACE_NONE = {}
# THE CONDITIONAL ROW (the script's `[ "$opt" = persona ]`): a LIVE option, removed only while it names a profile of the same run
RESET_CONDITIONAL = "persona"
# W1334 §5.8 row K2's STOP ("a row whose option a step 6 part still reads at MP2"), made a check: a row's option that the option
# registry (`config_onu keys`, the image's own omng) still holds would be an upgrade deleting a LIVE setting. T: a registered row
# option FAILS unless it is the conditional row or listed here — {option: the part retiring it}, for a row that lands before its
# part; a line here whose option is no longer registered FAILS (stale: delete the line). EMPTY since part O3's merge, which
# retired the nine it held (the check failed on each of the nine until they were deleted).
RESET_PENDING = {}
# the credentials (the user: never touched, never logged, never listed) — no row may name one (with config_onu keys' classes)
RESET_CREDS = {"nSerial", "ploam_password", "ploam_password_fmt", "omci_loid", "omci_lpwd"}
RECORD = "omci-ng/identity_reset"           # under the box's /etc — OMNG_IDENTITY_RESET (config_onu.c): T checks the two
LOG_RESET = "Earlier identity settings were reset by this firmware: %s. Set them again on the pages named in the notice."
# K2b (the owner, 2026-11-19): THE CARRY — the table's one carry row keeps its value in the custom profile CARRY_SECTION when the
# older image had it in force; this test's own copy of what it writes (the script's CARRY_SECTION / CARRY_LABEL, pinned by the
# cases) and of the cell's form (T pins it to `config_onu keys`' gpon.@profile.cell form, which must equal the retired option's
# r682 range 0 · 1 · 2: gpon_keys.h @ 585cc71c, K2.md §K2.2)
LOG_KEPT = "Earlier identity settings were kept by this firmware in the custom profile 'Kept at the upgrade' on the ONT Profile page: %s."
CARRY_SECTION, CARRY_LABEL = "u_kept", "Kept at the upgrade"
CARRY_FORMS = {"256.4": "enum:0|1|2"}
CARRY_NOT_IN_USE = " (its value was not in use)"
NOTICE = "/usr/sbin/omng config_onu notice"
STUB = "/etc/uci-defaults/96_gpon_config_migrate"         # the first boot of an upgrade
TABLE = "/usr/libexec/omci-ng/gpon_config_migrate"        # `omng unit_env restore` runs the table itself
RESET_LIMIT = 512                                          # config_onu.c NOTICE_VALUE: a longer value hides its row (more)
# W1404: THE record's escape rule — its vectors, read by both sides' cases (the writer's t_reset_escape, the reader's
# n_vectors / n_malformed); rec_esc / rec_unesc are this test's model of it, checked against the vectors in main()
ESCAPE = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "record_escape.json"), encoding="utf-8"))


def rec_esc(v):
    return v.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r")


def rec_unesc(f):
    """a record field decoded, or None (a backslash before another character, or last)"""
    out, i = [], 0
    while i < len(f):
        if f[i] != "\\":
            out.append(f[i])
        elif i + 1 < len(f) and f[i + 1] in "\\tnr":
            out.append({"\\": "\\", "t": "\t", "n": "\n", "r": "\r"}[f[i + 1]])
            i += 1
        else:
            return None
        i += 1
    return "".join(out)


def check_escape_model():
    bad = [v for v in ESCAPE["vectors"] if rec_esc(v["value"]) != v["record"] or rec_unesc(v["record"]) != v["value"]]
    bad += [m for m in ESCAPE["malformed"] if rec_unesc(m) is not None]
    if bad or len(ESCAPE["vectors"]) < 10 or not ESCAPE["malformed"]:
        raise Broken("migrate_test: BROKEN PROBE: the test's model of the record's escape rule disagrees with "
                     "record_escape.json: %r" % (bad[:3],))


def etc_tree(d):
    """every path under the box's /etc: {rel: bytes} for a file, {rel + '/': None} for a directory"""
    out = {}
    for dp, dns, fns in os.walk(os.path.join(d, "etc")):
        rel = os.path.relpath(dp, os.path.join(d, "etc"))
        for n in dns:
            out[os.path.normpath(os.path.join(rel, n)) + "/"] = None
        for n in fns:
            out[os.path.normpath(os.path.join(rel, n))] = open(os.path.join(dp, n), "rb").read()
    return out


def install_reader(a, d, reader=None):
    """the notice's reader in the box at /usr/sbin/omng: the image's omng (--omng), or a reader mutant's omng (its plan
    rebuild, run_mutants) — reader = ("omng", path)"""
    reader = reader or a.reader
    if reader is None:
        raise Broken("migrate_test: BROKEN PROBE: the identity cases need --omng (build/mips/omng)")
    kind, path = reader
    if kind != "omng":
        raise Broken("migrate_test: BROKEN PROBE: a reader of kind %r (only omng)" % kind)
    shutil.copy2(path, os.path.join(d, "usr/sbin/omng"))


def box_sh(d, text, timeout=120):
    """run a shell text in the box (a script file at its root): CompletedProcess"""
    with open(os.path.join(d, "x.sh"), "w") as f:
        f.write(text)
    return run_box(d, "/x.sh", timeout)


def notice_json(d):
    """`omng config_onu notice --json` in the box -> (rc, the parsed object or None, stderr)"""
    import json
    p = box_sh(d, NOTICE + " --json\n")
    try:
        return p.returncode, json.loads(p.stdout), p.stderr
    except ValueError:
        return p.returncode, None, "not JSON: %r %s" % (p.stdout[:200], p.stderr[-200:])


def reset_table(d):
    """the script's table as `sh gpon_config_migrate --identity-table` prints it, in the box -> [fields]"""
    p = box_sh(d, "sh %s --identity-table\n" % TABLE)
    if p.returncode:
        raise Broken("migrate_test: BROKEN PROBE: --identity-table rc %d %r" % (p.returncode, p.stderr[-200:]))
    return [tuple(l.split("\t")) for l in p.stdout.split("\n") if l]


def profile_cell_forms(d):
    """`config_onu keys` (the image's omng in the box): the custom profile's cells -> {COORD: form} (gpon.@profile.cell's form
    pcell:N:COORD=FORM;…)"""
    p = box_sh(d, "/usr/sbin/omng config_onu keys\n")
    row = [l.split("\t") for l in p.stdout.split("\n") if l.startswith("gpon.@profile.cell\t")]
    m = re.fullmatch(r"pcell:\d+:(.*)", row[0][6]) if row and len(row[0]) > 6 else None
    if not m:
        raise Broken("migrate_test: BROKEN PROBE: config_onu keys has no gpon.@profile.cell row with a pcell form")
    return dict(x.split("=", 1) for x in m.group(1).split(";") if "=" in x)


def forbidden_options(d):
    """`config_onu keys` (the image's omng in the box) -> (bad, registered): bad = the gpon.onu options no row may name — a
    credential (judge credential, or the secret flag), a delivery option (judge router / tv), a common cell's option (a cell
    row, common 1) — with why; registered = every gpon.onu option of the registry (K2: a row naming one deletes a live setting)"""
    p = box_sh(d, "/usr/sbin/omng config_onu keys\n")
    lines = p.stdout.split("\n")
    if p.returncode or not lines or lines[0] != "omng-keys 5":
        raise Broken("migrate_test: BROKEN PROBE: config_onu keys rc %d %r" % (p.returncode, (p.stdout[:80], p.stderr[-200:])))
    bad, registered = {}, set()
    for l in lines[1:]:
        f = l.split("\t")
        if f[0] == "cell" and len(f) > 9 and f[7] == "1" and f[9].startswith("gpon.onu."):
            bad[f[9][9:]] = "a common cell (%s)" % f[1]
        elif f[0].startswith("gpon.onu.") and len(f) > 16:
            registered.add(f[0][9:])
            if f[16] in ("credential", "router", "tv") or "secret" in f[5].split(","):
                bad[f[0][9:]] = "judge %s, flags %s" % (f[16], f[5])
    # the instrument: the classes it must know (a parse that found nothing would let every row through)
    for o in ("ploam_password", "omci_loid", "omci_lpwd", "uvlan", "tvlan", "vendor_id"):
        if o not in bad:
            raise Broken("migrate_test: BROKEN PROBE: config_onu keys did not class gpon.onu.%s (%d classed)" % (o, len(bad)))
    if not {"persona", "uni_type", "vendor_id"} <= registered:
        raise Broken("migrate_test: BROKEN PROBE: config_onu keys: %d registered gpon.onu options, persona / uni_type / "
                     "vendor_id not among them" % len(registered))
    return bad, registered


def place_labels(d):
    """`config_onu keys` (the image's omng in the box): THE identity tables' rows a place may name -> {"cell:ID": label,
    "group:ID": title} (each text unescaped as gk_tsv_text wrote it: \\\\ \\n \\f \\t \\r)"""
    p = box_sh(d, "/usr/sbin/omng config_onu keys\n")
    lines = p.stdout.split("\n")
    if p.returncode or not lines or lines[0] != "omng-keys 5":
        raise Broken("migrate_test: BROKEN PROBE: config_onu keys rc %d %r" % (p.returncode, (p.stdout[:80], p.stderr[-200:])))
    un = {"\\": "\\", "n": "\n", "f": "\f", "t": "\t", "r": "\r"}

    def text(s):
        return None if s == "-" else re.sub(r"\\(.)", lambda m: un.get(m.group(1), m.group(0)), s)
    got = {}
    for l in lines[1:]:
        f = l.split("\t")
        if f[0] == "cell" and len(f) > 4:
            got["cell:" + f[1]] = text(f[4])
        elif f[0] == "group" and len(f) > 2:
            got["group:" + f[1]] = text(f[2])
        elif "." in f[0] and len(f) >= 19 and f[18] != "-":
            got["option:" + f[0]] = text(f[18])            # (an option row's own label, its last column: gpon_keys.h label)
    # the instrument: the rows it must find (a parse that found nothing would fail every row for the wrong reason)
    if got.get("cell:tm_option") != "Traffic management option" or got.get("group:answers") != "Answers" or \
            "option:gpon.onu.persona" not in got:
        raise Broken("migrate_test: BROKEN PROBE: config_onu keys: no cell tm_option / group answers row as expected (%d rows)"
                     % len(got))
    return got


def place_clause(rows, places):
    """K2c (W1334 row W1, W1418): every row whose now is a place names the row of `config_onu keys` that place is, by that row's
    own label — the words after the text's " — ", alone or followed by ": "; a gone row names none; PLACE_NONE's rows none
    (a line whose row carries one, or that names no row, fails) -> the failures, as check() lines"""
    out = []
    opts = {r[1] for r in rows if len(r) == 6}
    for r in rows:
        if len(r) != 6:
            continue
        kind, opt, label, was, now, place = r
        if now.startswith("gone: "):
            check(out, "T place %s: a gone row names no place" % opt, place == "-", place)
            continue
        if opt in PLACE_NONE:
            check(out, "T place %s: PLACE_NONE's (%s) — else the line is stale, delete it" % (opt, PLACE_NONE[opt]),
                  place == "-", "it names %s" % place)
            continue
        lab = places.get(place)
        check(out, "T place %s: %s is a row of config_onu keys" % (opt, place), lab is not None, sorted(places)[:6])
        words = now.split(" — ", 1)[1] if " — " in now else None
        check(out, "T place %s: the text names %s by its own label %r" % (opt, place, lab),
              lab is not None and words is not None and (words == lab or words.startswith(lab + ": ")), now)
    for o in sorted(set(PLACE_NONE) - opts):
        check(out, "T PLACE_NONE %s: a row of the table — else the line is stale, delete it" % o, False)
    return out


def check_reset_static(a, text):
    """T for row 9: the table = EXPECTED_RESET, above the log helper's line (so --identity-table runs on any host), each row
    five fields, kind option | profile; no row names a credential, a common cell or a delivery option; no row names an option the
    registry holds but the conditional row and RESET_PENDING's (K2: MP2 finds the list empty — a stale line fails); `now` is
    the table's text, never set from a value; the conditional row is the code's; the record's path is the one the reader reads
    (config_onu.c OMNG_IDENTITY_RESET)"""
    out = []
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    try:
        build_box(a.rootfs, d, a.say_text)
        install_reader(a, d)
        sp = os.path.join(d, TABLE.lstrip("/"))
        open(sp, "w").write(text)
        os.chmod(sp, 0o755)
        rows = reset_table(d)
        bad, registered = forbidden_options(d)
        pcell = profile_cell_forms(d)
        places = place_labels(d)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    check(out, "T IDENTITY_RESET == EXPECTED_RESET", rows == EXPECTED_RESET, "got %r" % (rows,))
    # K2b: ONE carry row (the owner's decision names one option); its COORD a cell of the custom profile (config_onu keys'
    # gpon.@profile.cell form) whose form is the retired option's range (CARRY_FORMS)
    carries = [r for r in rows if r and r[0].startswith("carry:")]
    check(out, "T one carry row, tm_option's", [(r[0], r[1]) for r in carries] == [("carry:256.4", "tm_option")], carries)
    for r in carries:
        co = r[0][len("carry:"):]
        check(out, "T the carry %s: a custom-profile cell whose form is the option's old range" % r[1],
              pcell.get(co) is not None and pcell.get(co) == CARRY_FORMS.get(co), "keys: %r, the test: %r" % (pcell.get(co),
                                                                                                         CARRY_FORMS.get(co)))
    for r in rows:
        check(out, "T reset row %r: six fields" % (r[:2],), len(r) == 6 and all(r))
        if len(r) < 6:
            continue
        check(out, "T reset row %s: kind option, profile or carry:COORD" % r[1], r[0] in ("option", "profile") or
              re.fullmatch(r"carry:\d+(\.\d+)+", r[0]) is not None)
        if r[0] == "profile":
            check(out, "T reset row %s: a directory of /etc/omci-ng" % r[1], re.fullmatch(r"[a-z_]+", r[1]) is not None)
            continue
        check(out, "T reset row %s: no credential, common cell or delivery option" % r[1],
              r[1] not in bad and r[1] not in RESET_CREDS, bad.get(r[1], "a credential"))
        if r[1] in registered and r[1] != RESET_CONDITIONAL:
            check(out, "T reset row %s: not a live option (the registry holds it; a step 6 part still reads it)" % r[1],
                  r[1] in RESET_PENDING, "an upgrade would delete a live setting")
        check(out, "T reset row %s: now is a place or 'gone: WHY'" % r[1], r[4].startswith("gone: ") or " › " in r[4])
    out += place_clause(rows, places)
    # the clause's own control: one label retyped in the table the box printed must fail it (else it measures nothing)
    # (the first placed row's label gains a letter: a retype whatever the table holds — a PLACE_MUTANT's table included)
    k = next((i for i, r in enumerate(rows) if len(r) == 6 and r[5] != "-" and " — " in r[4]), None)
    ctl = [r[:4] + (r[4].replace(" — ", " — X", 1),) + r[5:] if i == k else r for i, r in enumerate(rows)]
    if k is None or not place_clause(ctl, places):
        raise Broken("migrate_test: BROKEN PROBE: the place clause passes a table whose first placed label is retyped")
    opts = {r[1] for r in rows if r[0] == "option" or r[0].startswith("carry:")}
    for o, part in sorted(RESET_PENDING.items()):
        check(out, "T RESET_PENDING %s (%s): still registered — else the line is stale, delete it" % (o, part),
              o in registered, "the registry no longer holds gpon.onu.%s" % o)
        check(out, "T RESET_PENDING %s: a row of the table" % o, o in opts)
    check(out, "T the conditional row: one, a registered option", [r[1] for r in rows if r[1] == RESET_CONDITIONAL] ==
          [RESET_CONDITIONAL] and RESET_CONDITIONAL in registered)
    i_tab, i_say = text.find("\nIDENTITY_RESET='"), text.find("\n. /lib/functions/omng_say.sh")
    check(out, "T the table above the log helper", 0 <= i_tab < i_say, "table at %d, helper at %d" % (i_tab, i_say))
    m = re.search(r"^identity_reset\(\) \{\n(.*?)^\}$", text, re.M | re.S)
    body = m.group(1) if m else ""
    check(out, "T the cleaner's now: the table's only", m and "read -r kind opt label was now" in body and
          not re.search(r"\bnow=", body) and body.count("$now") == 1, "now set or used elsewhere in identity_reset()")
    check(out, "T the conditional row is the code's", body.count('[ "$opt" = %s ]' % RESET_CONDITIONAL) == 1 and
          body.count('[ "$opt" = ') == 1, "the cleaner names another option, or not this one")
    hdr = os.path.join(os.path.dirname(os.path.abspath(a.script)), "..", "config_onu.c")
    hm = re.search(r'^#define OMNG_IDENTITY_RESET "([^"]+)"', open(hdr).read(), re.M) if os.path.isfile(hdr) else None
    sm = re.search(r"^IDENTITY_RECORD=(\S+)$", text, re.M)
    check(out, "T the record's path is the reader's", hm and sm and hm.group(1) == sm.group(1) == "/etc/" + RECORD,
          "script %s, config_onu.c %s" % (sm and sm.group(1), hm and hm.group(1)))
    return out


def R(name, onu_lines, planted, prior=b"", logd=True, profiles=(), keep_etc=None, boot=False, carry=None, extra=""):
    """a row-9 case: onu_lines = the old configuration's onu option / list lines beside the canaries; planted = {option: [its
    values in order, as uci holds them]} — the options the run must REMOVE (an option of onu_lines not in planted must stay:
    the conditional row's persona naming no profile of the run); prior = the record's bytes before the run (another setting's
    lines, an older line of this one); profiles = [(name, its own label or None, {ext: bytes})] — the installed profiles of
    /etc/omci-ng/profiles an older image left (ext json / ini / use: their files), every one removed; keep_etc = {path under
    /etc: bytes} beside them that must stay; boot = the first run is the BOOT (the image's own uci_apply_defaults over
    /etc/uci-defaults, the stub in it) instead of the stub alone. K2b: carry = None (no value KEPT: a carry row's option, when
    planted, is listed as reset) or the BASE the custom profile CARRY_SECTION is made on (the value kept: its cell, the section,
    gpon.onu.persona naming it) — written by hand per case; extra = more sections of /etc/config/gpon (a custom profile)"""
    return dict(kind="reset", name=name, gpon=onu_with(onu_lines) + extra, planted=planted, prior=prior, logd=logd,
                profiles=tuple(profiles), keep_etc=dict(keep_etc or {}), boot=boot, carry=carry)


def PROF(name, label, exts=("json", "ini", "use"), doc=None):
    """an installed profile as r682 left it (/etc/omci-ng/profiles/x_NAME.json + .ini + .use: profile.c, W1245) — synthetic"""
    files = {"json": doc if doc is not None else json.dumps({"format": 3, "device": {
        "name": name, "label": label, "evidence": "provisional", "stack": "huawei"}}).encode() + b"\n",
             "ini": b"256 0 QXCA\n", "use": b'{"format":1,"omcc_runs":null,"stack_rows":[]}\n'}
    return (name, label if doc is None else None, {e: files[e] for e in exts})


def prof_order(profiles):
    """the order the cleaner lists them: the shell's globs x_*.json, x_*.ini, x_*.use in turn, each sorted (C), a name once"""
    seen = []
    for e in ("json", "ini", "use"):
        for n in sorted(p[0] for p in profiles if e in p[2]):
            if n not in seen:
                seen.append(n)
    return [next(p for p in profiles if p[0] == n) for n in seen]


def prof_paths(case):
    return ["omci-ng/profiles/%s.%s" % (p[0], e) for p in case["profiles"] for e in p[2]]


def reset_cases():
    L = []
    q = "'\\''"          # a quote inside a uci single-quoted value: close, an escaped quote, open again
    L.append(R("t_reset_plain", "\toption persona_stack 'qxhuawei'\n", {"persona_stack": ["qxhuawei"]}))
    L.append(R("t_reset_blank", "\toption persona_stack 'qx zte fam'\n", {"persona_stack": ["qx zte fam"]}))
    L.append(R("t_reset_quote", "\toption persona_stack 'qx%ss'\n" % q, {"persona_stack": ["qx's"]}))
    L.append(R("t_reset_tab", "\toption persona_stack 'qx\ttab'\n", {"persona_stack": ["qx\ttab"]}))
    # W1404: a value holding a newline (libuci keeps one; W1334 §14.6's STOP) — one record line, the notice shows it whole
    L.append(R("t_reset_newline", "\toption persona_stack 'qxa\nqxb'\n", {"persona_stack": ["qxa\nqxb"]}))
    # W1404: every vector of the record's escape rule as one list's items, in order (the writer's half of record_escape.json)
    vec = ["qx" + v["value"] for v in ESCAPE["vectors"]]
    L.append(R("t_reset_escape", "".join("\tlist persona_stack '%s'\n" % v.replace("'", q) for v in vec), {"persona_stack": vec}))
    L.append(R("t_reset_list", "\tlist persona_stack 'qxl1'\n\tlist persona_stack 'qx l2'\n\tlist persona_stack 'qx%sl3'\n"
               "\tlist persona_stack 'qx\tl4'\n" % q, {"persona_stack": ["qxl1", "qx l2", "qx'l3", "qx\tl4"]}))
    # the record holding another setting's lines (a later row of an earlier upgrade, kept byte for byte, first) and an older
    # line of this setting (replaced by this run's)
    other = "option\tZz other setting\tGPON › Elsewhere\tgone: a test row\t-\tqxother\n".encode()
    stale = ("option\tSoftware family\t%s\t%s\t%s\tqxstale\n" % EXPECTED_RESET[0][3:6]).encode()
    L.append(R("t_reset_kept_other", "\toption persona_stack 'qxnew'\n", {"persona_stack": ["qxnew"]}, prior=other + stale))
    # a value past the reader's bound: recorded whole, its row not shown and counted (never cut)
    lv = "qxlong" + "z" * (RESET_LIMIT + 10)
    L.append(R("t_reset_long", "\toption persona_stack '%s'\n" % lv, {"persona_stack": [lv]}))
    # at S10, before logd: the line in the kernel log
    L.append(R("t_reset_before_logd", "\toption persona_stack 'qxearly'\n", {"persona_stack": ["qxearly"]}, logd=False))
    # K2 (W1334 §5.6): an r682 configuration holding EVERY step 6 option in a form its registry row took (gpon_keys.h @ r682:
    # the enums, the number in hex, the row lists with several items — their grammars' shapes), two installed profiles, a third
    # profile's document only, and gpon.onu.persona naming one of them: every option and every profile file removed, persona
    # with them; a file of another kind in the profiles directory stays (and so does the directory)
    # (K2b: its tm_option '2' is kept on the automatic choice — persona named a profile of the run, so it goes: shape (c))
    L.append(R("t_reset_r682_all", R682_ONU, R682_PLANTED, profiles=R682_PROFILES,
               keep_etc={"omci-ng/profiles/notes.json": b"{\"the owner's own notes\": 1}\n"}, carry="auto"))
    # the testers' own shapes (port_scoping/tester_logs, every `uci show gpon` of 77 reports, 9 of them r682's: tm_option '0' and
    # '2', cp_hw_ver_sync '1', persona a shipped device or 'generic' — no other step 6 option set): the two options removed,
    # persona (no profile of the run) kept
    # (K2b: tm_option kept — on generic, on the device: shape (b))
    L.append(R("t_reset_testers", "\toption tm_option '2'\n\toption cp_hw_ver_sync '1'\n\toption persona 'generic'\n",
               {"tm_option": ["2"], "cp_hw_ver_sync": ["1"]}, carry="generic"))
    L.append(R("t_reset_tester_device", "\toption tm_option '0'\n\toption persona 'fgw6'\n", {"tm_option": ["0"]}, carry="fgw6"))
    # profiles only, persona naming a shipped device: the profiles go, persona stays (the conditional row); the directory
    # emptied goes; a profile whose document is not JSON is listed by its name
    L.append(R("t_reset_profiles_only", "\toption persona 'fgw6'\n", {},
               profiles=(PROF("x_qxone", "qxLabelOne"), PROF("x_qxbad", None, doc=b"not json\n"))))
    # persona naming an x_ name the run does not remove (no such file): it stays — never a value guessed
    # (K2b: the value kept on the model the option named — a name the library may not hold is judged as the option was)
    L.append(R("t_reset_persona_nofile", "\toption persona 'x_qxgone'\n\toption tm_option '1'\n", {"tm_option": ["1"]},
               profiles=(PROF("x_qxother", "qxLabelOther"),), carry="x_qxgone"))
    # the first boot of an upgrade, as base-files runs it (the image's uci_apply_defaults: the stub removed once it ran — what
    # marks the table done), on the r682 configuration
    L.append(R("u_r682_upgrade_boot", R682_ONU, R682_PLANTED, profiles=R682_PROFILES, boot=True, carry="auto"))
    # K2b — THE CARRY (the owner, 2026-11-19): tm_option kept in the custom profile when the older image had it in force.
    # (a) gpon.onu.persona unset / auto (the model found automatically, or none): the section's base `auto` — the same model in force
    #     (omcid_profile.c omcid_profile_resolve: a base "" or "auto" is the automatic choice, as the option unset). The testers'
    #     nine configurations that set it are all this shape (anime4000 '0', daniil '2'; port_scoping/tester_logs).
    L.append(R("t_carry_unset_anime", "\toption tm_option '0'\n", {"tm_option": ["0"]}, carry="auto"))
    L.append(R("t_carry_unset_daniil", "\toption tm_option '2'\n\toption uni_type 'veip'\n", {"tm_option": ["2"]}, carry="auto"))
    L.append(R("t_carry_persona_auto", "\toption tm_option '1'\n\toption persona 'auto'\n", {"tm_option": ["1"]}, carry="auto"))
    # (a) on the first boot as base-files runs it
    L.append(R("u_carry_boot", "\toption tm_option '0'\n", {"tm_option": ["0"]}, boot=True, carry="auto"))
    # (d) a value the model in force states anyway: kept all the same (the owner set it; the resolver judges it `same`)
    #     — t_carry_unset_daniil ('2' = the template's). (e) a value outside the option's range, a list of two: not in force
    #     before (r682's validator refused them), listed as reset with the reason, nothing written
    L.append(R("t_carry_invalid", "\toption tm_option 'qxtm7'\n", {"tm_option": ["qxtm7"]}))
    L.append(R("t_carry_invalid_digit", "\toption tm_option '3'\n\toption persona 'fgw6'\n", {"tm_option": ["3"]}))
    L.append(R("t_carry_list", "\tlist tm_option '0'\n\tlist tm_option '1'\n", {"tm_option": ["0", "1"]}))
    # a configuration custom profiles exist on (r684's: the option was read by nothing there): listed, nothing written, the owner's
    # section and choice untouched — persona naming his section; a section of his beside a device choice
    prof = "\nconfig profile 'u_mine'\n\toption base 'auto'\n\tlist cell '256.4=1'\n"
    L.append(R("t_carry_later_persona", "\toption tm_option '0'\n\toption persona 'u_mine'\n", {"tm_option": ["0"]}, extra=prof))
    L.append(R("t_carry_later_section", "\toption tm_option '0'\n\toption persona 'fgw6'\n", {"tm_option": ["0"]},
               extra=prof.replace("u_mine", "u_kept")))
    # the record already holding an older line of this setting under the OTHER kind (a reset of an earlier run): replaced
    stale = ("option\tTraffic Management Option\t%s\t%s\t%s\tqxstale\n" % EXPECTED_RESET[1][3:6]).encode()
    L.append(R("t_carry_replaces_reset_line", "\toption tm_option '0'\n", {"tm_option": ["0"]}, prior=stale, carry="auto"))
    return L


# K2: one value of every step 6 option, in a form its r682 registry row took (synthetic values, qx-free where a form is closed)
R682_ONU = ("\toption tm_option '2'\n\toption ident_pad 'space'\n\toption cp_hw_ver_sync 'all'\n\toption persona_accept 'strict'\n"
            "\tlist persona_quirk '+dyn_pwr_later'\n\tlist persona_quirk '-unknown_class_4'\n"
            "\tlist persona_answer '350.create=0'\n\tlist persona_answer '281.set/0x0080=0'\n"
            "\tlist persona_attr '84.1=rw'\n\tlist persona_attr '84.2=absent'\n"
            "\tlist persona_class '350=absent'\n\tlist persona_class '65535=present'\n"
            "\tlist persona_fact '+model.policy'\n\tlist persona_fact '-stack.known_classes'\n"
            "\toption omci_iop_mask '0x18'\n\toption persona_dying_gasp '0'\n\toption persona 'x_qxhome'\n"
            "\toption uni_type 'veip'\n\toption omcc_version '0xa0'\n")
R682_PLANTED = {"tm_option": ["2"], "ident_pad": ["space"], "cp_hw_ver_sync": ["all"], "persona_accept": ["strict"],
                "persona_quirk": ["+dyn_pwr_later", "-unknown_class_4"], "persona_answer": ["350.create=0", "281.set/0x0080=0"],
                "persona_attr": ["84.1=rw", "84.2=absent"], "persona_class": ["350=absent", "65535=present"],
                "persona_fact": ["+model.policy", "-stack.known_classes"], "omci_iop_mask": ["0x18"],
                "persona_dying_gasp": ["0"], "persona": ["x_qxhome"]}
R682_PROFILES = (PROF("x_qxhome", "qxMy line's\tprofile"), PROF("x_qxwork", "qxWork"), PROF("x_qxzdoc", "qxDocOnly", exts=("json",)))


def expected_own(case):
    """the lines this run writes, in the table's order: (kind, label, was_on, now, place, value) unescaped"""
    L = []
    for kind, opt, label, was, now, place in EXPECTED_RESET:
        if kind.startswith("carry:") and opt in case["planted"]:     # K2b: kept (carried) or listed as reset (option)
            L += [("carried" if case.get("carry") else "option", label, was, now, place, v) for v in case["planted"][opt]]
        elif kind == "option" and opt in case["planted"]:
            L += [(kind, label, was, now, place, v) for v in case["planted"][opt]]
        elif kind == "profile":
            for name, plabel, files in prof_order(case["profiles"]):
                doc = "%s.%s" % (name, next(e for e in ("json", "ini", "use") if e in files))
                L.append((kind, plabel or name, was, now, place, doc))
    return L


def expected_record(case):
    """the record after the run: the prior lines of OTHER settings byte for byte, then this run's own, escaped"""
    own_lines = expected_own(case)
    own = {(k, rec_esc(lab)) for k, lab, *_ in own_lines}
    own |= {(k, rec_esc(lab)) for _, lab, *_ in own_lines if lab in CARRY_LABELS for k in ("option", "carried")}
    keep = b"".join(l + b"\n" for l in case["prior"].splitlines() if tuple(l.decode().split("\t")[:2]) not in own)
    return keep + "".join("\t".join(rec_esc(x) for x in t) + "\n" for t in own_lines).encode()


def reader_model(rec):
    """config_onu.c cmd_notice's --json on the record's bytes (a model: the n_* cases test the reader itself) -> (rows, more)"""
    rows, more, cur = [], 0, None
    for l in rec.decode().split("\n"):
        if not l:
            continue
        f = l.split("\t", 5)
        f = [rec_unesc(x) for x in f] if len(f) == 6 else None
        if not f or None in f or place_model(f[4]) is False:
            more += 1
            continue
        if cur is None or cur["k"] != f[:5]:
            cur = {"k": f[:5], "v": [], "over": False}
            rows.append(cur)
        if len(f[5].encode()) > RESET_LIMIT:
            cur["over"] = True
        else:
            cur["v"].append(f[5])
    more += max(0, len(rows) - 64)
    rows = rows[:64]
    out = []
    for r in rows:
        if r["over"]:
            more += 1
            continue
        kind, label, was, now, place = r["k"]
        gone = now.startswith("gone: ")
        out.append(dict(kind=kind, label=label, was_on=was, now=None if gone else now, gone=now[6:] if gone else None,
                        place=place_model(place), value=r["v"][0] if len(r["v"]) == 1 else r["v"]))
    return out, more


def place_model(f):
    """a record's place field as config_onu.c notice_place reads it -> {kind, id}, None ("-") or False (not one of the forms)"""
    if f == "-":
        return None
    m = re.fullmatch(r"(cell|group|option):([a-z0-9_.]+)", f)
    return {"kind": m.group(1), "id": m.group(2)} if m else False


CARRY_LABELS = {lab for kind, _, lab, *_ in EXPECTED_RESET if kind.startswith("carry:")}


def reset_log_labels(case):
    """the reset line's labels: the table's, of every row this run removed something of and did not keep, in the table's order
    (a carry row not kept with its reason) -> (the reset labels, the kept labels); "" = that line not said"""
    reset, kept = [], []
    for kind, opt, lab, *_ in EXPECTED_RESET:
        if kind.startswith("carry:") and opt in case["planted"]:
            (kept if case.get("carry") else reset).append(lab if case.get("carry") else lab + CARRY_NOT_IN_USE)
        elif (kind == "option" and opt in case["planted"]) or (kind == "profile" and case["profiles"]):
            reset.append(lab)
    return "; ".join(reset), "; ".join(kept)


def log_lines_ok(case, log):
    """the run's identity lines: the reset line naming exactly its labels when any, the kept line when any, nothing more"""
    r, k = reset_log_labels(case)
    return ((log.count(LOG_RESET % r) == 1 if r else "were reset by" not in log) and
            (log.count(LOG_KEPT % k) == 1 if k else "were kept by" not in log) and
            log.count("Earlier identity settings") == bool(r) + bool(k))


def add_boot(a, d):
    """the first boot's own step in the box: base-files' uci_apply_defaults, read from the image's /etc/init.d/boot (never a copy:
    BROKEN PROBE when it is not found), with the files it sources; the box script /boot.sh runs it"""
    t = open(os.path.join(a.rootfs, "etc/init.d/boot")).read()
    m = re.search(r"^uci_apply_defaults\(\) \{\n.*?^\}\n", t, re.M | re.S)
    if not m or "rm -f $applied" not in m.group(0):
        raise Broken("migrate_test: BROKEN PROBE: no uci_apply_defaults (removing what it applied) in the image's /etc/init.d/boot")
    for rel in ("lib/functions.sh", "lib/functions/system.sh", "usr/share/libubox/jshn.sh", "lib/config/uci.sh"):
        if os.path.isfile(os.path.join(a.rootfs, rel)):
            os.makedirs(os.path.dirname(os.path.join(d, rel)), exist_ok=True)
            shutil.copy2(os.path.join(a.rootfs, rel), os.path.join(d, rel))
    with open(os.path.join(d, "boot.sh"), "w") as f:
        f.write(m.group(0) + "uci_apply_defaults\n")


def plant_reset(a, d, case, script_text, say_text, reader):
    """the box of a row-9 case: the reader, the table, the stub (in /etc/uci-defaults), the configuration, the state that stays,
    the prior record, the profiles"""
    build_box(a.rootfs, d, a.say_text if say_text is None else say_text)
    install_reader(a, d, reader)
    add_boot(a, d)
    sp = os.path.join(d, TABLE.lstrip("/"))
    open(sp, "w").write(script_text)
    os.chmod(sp, 0o755)
    shutil.copy2(a.stub, os.path.join(d, STUB.lstrip("/")))
    os.chmod(os.path.join(d, STUB.lstrip("/")), 0o755)
    replant(d, case)
    for rel, data in dict(KEEP_ETC, **case["keep_etc"]).items():
        os.makedirs(os.path.dirname(os.path.join(d, "etc", rel)), exist_ok=True)
        open(os.path.join(d, "etc", rel), "wb").write(data)
    if not case["logd"]:
        os.unlink(os.path.join(d, "dev/log"))


def replant(d, case):
    """the older image's state a case starts from (the configuration, its prior record, its profiles) — also what a restore of
    the same backup brings back"""
    gp = os.path.join(d, "etc/config/gpon")
    open(gp, "w").write(case["gpon"])
    os.chmod(gp, 0o644)
    if case["prior"]:
        os.makedirs(os.path.join(d, "etc/omci-ng"), exist_ok=True)
        open(os.path.join(d, "etc", RECORD), "wb").write(case["prior"])
        os.chmod(os.path.join(d, "etc", RECORD), 0o600)
    for name, _, files in case["profiles"]:
        os.makedirs(os.path.join(d, "etc/omci-ng/profiles"), exist_ok=True)
        for e, data in files.items():
            open(os.path.join(d, "etc/omci-ng/profiles", "%s.%s" % (name, e)), "wb").write(data)


def reset_after_view(case, before):
    """the uci view the run must leave: the planted options gone, every other key as it was — K2b: and, when the case carries,
    the custom profile CARRY_SECTION with the kept value's cell and gpon.onu.persona naming it"""
    gone = {"gpon.onu." + o for o in case["planted"]}
    view = {c: {k: v for k, v in kv.items() if k not in gone} for c, kv in before.items()}
    if case.get("carry"):
        carried = [(k[len("carry:"):], case["planted"][o]) for k, o, *_ in EXPECTED_RESET
                   if k.startswith("carry:") and o in case["planted"]]
        view["gpon"].update(carry_keys(case["carry"], ["%s=%s" % (co, v[0]) for co, v in carried]))
    return view


def carry_keys(base, cells):
    """the uci view of what THE CARRY writes (`uci show` quoting): the section, its label, base and cells, persona naming it"""
    s = "gpon." + CARRY_SECTION
    return {s: "profile", s + ".label": "'%s'" % CARRY_LABEL, s + ".base": "'%s'" % base.replace("'", "'\\''"),
            s + ".cell": " ".join("'%s'" % c for c in cells), "gpon.onu.persona": "'%s'" % CARRY_SECTION}


def carry_model(g, removed=()):
    """THE CARRY on a gpon uci view g (before the run; an independent model of the script, for the corpus): -> (base or None,
    [COORD=VALUE…]). Kept when no section of type profile / named u_… exists and gpon.onu.persona is not a u_ name, and the row's
    option holds ONE value of the cell's form (CARRY_FORMS); base = persona as it is, `auto` when unset / auto / a removed name"""
    persona = uq(g.get("gpon.onu.persona")) or ""
    later = persona.startswith("u_") or any(re.fullmatch(r"gpon\.u_[^.]*", k) or (k.count(".") == 1 and v == "profile")
                                            for k, v in g.items())
    cells = []
    for kind, o, *_ in EXPECTED_RESET:
        raw = g.get("gpon.onu." + o)
        if kind.startswith("carry:") and raw is not None and not later:
            items, co = show_items(raw), kind[len("carry:"):]
            form = CARRY_FORMS[co]
            if len(items) == 1 and form.startswith("enum:") and items[0] in form[5:].split("|"):
                cells.append("%s=%s" % (co, items[0]))
    if not cells:
        return None, []
    return ("auto" if persona in ("", "auto") or persona in removed else persona), cells


def reset_tree_ok(case, before_t, after_t, boot=False):
    """F: the paths of /etc that differ besides the record, gpon and the once record: exactly the profiles' files gone (and
    their directory when nothing else is in it) — and, after a boot, the stub base-files removed (U checks it is) -> the
    unexpected ones"""
    pf = set(prof_paths(case))
    rest = [k for k in before_t if k.startswith("omci-ng/profiles/") and k != "omci-ng/profiles/" and k not in pf]
    allowed = pf | ({"omci-ng/profiles/"} if case["profiles"] and not rest else set())
    skip = (RECORD, "config/gpon", ONCE) + ((STUB[len("/etc/"):],) if boot else ())
    bad = sorted(k for k in set(before_t) | set(after_t) if k not in skip and
                 before_t.get(k, b"\0") != after_t.get(k, b"\0") and not (k in allowed and k not in after_t))
    return bad + sorted("%s still there" % k for k in allowed if k in after_t)


def boot_run(d):
    return run_box(d, "/boot.sh")


def one_reset(a, case, script_text, tag="", say_text=None, reader=None):
    """row 9 on an r682-shaped configuration (credentials, common cells and delivery options beside the old options, the
    installed profiles): the upgrade's first run (the stub, or the boot), a second run, the dismissal, a run after it, and a
    restore of the same configuration"""
    n = case["name"] + tag
    out = []
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    try:
        plant_reset(a, d, case, script_text, say_text, reader)
        before, before_t = show_box(d), etc_tree(d)
        r1 = boot_run(d) if case["boot"] else run_box(d, STUB)
        lp, kp = os.path.join(d, "tmp/logger.out"), os.path.join(d, "dev/kmsg")
        log1 = open(lp).read() if os.path.exists(lp) else ""
        kmsg1 = open(kp).read()
        if not case["logd"]:
            badk = [l for l in kmsg1.splitlines() if not re.match(r"<13>(config_onu|gpon): \S", l)]
            check(out, "%s L before logd: the kernel log only" % n, not log1 and not badk and kmsg1, (log1[-200:], kmsg1[-200:]))
            log1 = kmsg1
        after, after_t = show_box(d), etc_tree(d)
        if case["boot"]:
            # what marks the table done at an upgrade: base-files removes the stub once it ran (the whole step: then `uci commit`,
            # `sync`); a second boot finds nothing to run, a run of the table itself changes nothing
            check(out, "%s U the stub removed by the boot" % n, STUB[len("/etc/"):] not in after_t, sorted(after_t)[:5])
        nrc, nj, nerr = notice_json(d)
        st = box_sh(d, "busybox ls -ln /etc/%s\n" % RECORD).stdout.split()
        r2 = boot_run(d) if case["boot"] else run_box(d, STUB)
        if case["boot"]:
            check(out, "%s U a second boot runs nothing" % n, etc_tree(d) == after_t, "a file changed")
            r2 = run_box(d, TABLE)
        after2_t = etc_tree(d)
        log2 = open(lp).read() if os.path.exists(lp) else ""
        check(out, "%s X exit" % n, r1.returncode == 0 and r2.returncode == 0,
              "rc %d/%d %s" % (r1.returncode, r2.returncode, (r1.stderr + r2.stderr)[-300:]))
        # R: the table's options gone, every other key (the credentials, the common cells, the delivery options) unchanged
        want = reset_after_view(case, before)
        for c in CONFIGS:
            if want.get(c, {}) != after.get(c, {}):
                diff = sorted(set(want.get(c, {}).items()) ^ set(after.get(c, {}).items()))[:6]
                check(out, "%s R %s: only the table's options removed" % (n, c), False, diff)
        check(out, "%s C committed" % n, not pending(d), pending(d))
        # the record: exactly its lines, root's, 0600; the profiles' files gone; nothing else of /etc new or changed
        rec = after_t.get(RECORD)
        check(out, "%s V the record's lines" % n, rec == expected_record(case), "got %r" % (rec[:400] if rec else rec))
        check(out, "%s M the record 0600 root" % n, len(st) > 3 and st[0] == "-rw-------" and st[2] == "0" and st[3] == "0",
              "ls -ln: %s" % " ".join(st[:4]))
        bad = reset_tree_ok(case, before_t, after_t, case["boot"])
        check(out, "%s F the profiles removed, nothing else of /etc touched" % n, not bad, bad[:6])
        # the notice: every removed setting's row with its exact value, its label and its now / gone
        wrows, wmore = reader_model(expected_record(case))
        check(out, "%s N notice --json rc 0" % n, nrc == 0 and nj is not None, (nrc, nerr))
        if nj is not None:
            check(out, "%s N rows" % n, nj.get("rows") == wrows, "got %r want %r" % (nj.get("rows"), wrows))
            check(out, "%s N pending, more" % n, nj.get("pending") is True and nj.get("more") == wmore,
                  (nj.get("pending"), nj.get("more"), wmore))
        # L: ONE line naming every row's label, holding none of the planted values, no profile's own label, no credential
        check(out, "%s L the reset / kept lines" % n, log_lines_ok(case, log1), log1[-400:])
        if case.get("carry"):
            # K2b: what the carry wrote is taken by THE validator (`config_onu key_check`, the image's omng): the section's
            # label, its cells, persona naming it — and its base when it is a word (a device name is judged against the
            # installed library, which this box has not: it is the old gpon.onu.persona's own text, checked equal by R)
            sec = "gpon." + CARRY_SECTION
            kv = [(sec + ".label", CARRY_LABEL), ("gpon.onu.persona", CARRY_SECTION)]
            kv += [(sec + ".cell", c) for c in show_items(after["gpon"].get(sec + ".cell", ""))]
            if case["carry"] in ("auto", "generic"):
                kv.append((sec + ".base", case["carry"]))
            kc = box_sh(d, "/usr/sbin/omng config_onu key_check <<'EOF'\n%sEOF\n" % "".join("%s=%s\n" % x for x in kv))
            check(out, "%s K the carry's writes pass the validator" % n, kc.returncode == 0 and len(kv) >= 3,
                  (kc.returncode, kc.stdout[-300:], kc.stderr[-200:]))
        vals = [v for vs in case["planted"].values() for v in vs] + [rec_esc(v) for vs in case["planted"].values() for v in vs]
        vals += [l.split(b"\t")[-1].decode() for l in case["prior"].splitlines()]
        vals += [p[1] for p in case["profiles"] if p[1]] + [p[0] for p in case["profiles"]]
        leaked = sorted(set(v for v in vals if v and v in log1 + log2))
        check(out, "%s L no value in the log" % n, not leaked, leaked)
        creds = [uq(v) for c in before.values() for k, v in c.items() if k.rsplit(".", 1)[-1] in CRED_OPTS]
        check(out, "%s L no credential" % n, not [v for v in creds if v and len(v) >= 4 and v.lower() in log1.lower()])
        # I: a second run changes nothing and says nothing more
        check(out, "%s I idempotent" % n, after2_t == after_t and log2 == (log1 if case["logd"] else log2),
              "the second run changed a file or logged")
        # the dismissal: no file, nothing pending, a further run writes none; dismissing again is rc 0
        p = box_sh(d, NOTICE + " --dismiss; echo rc=$?; " + NOTICE + " --dismiss; echo rc=$?\n")
        check(out, "%s D --dismiss rc 0 twice" % n, p.stdout.split() == ["rc=0", "rc=0"], (p.stdout, p.stderr[-200:]))
        check(out, "%s D the record removed" % n, not os.path.exists(os.path.join(d, "etc", RECORD)))
        drc, dj, derr = notice_json(d)
        check(out, "%s D nothing pending" % n, drc == 0 and dj == {"pending": False, "rows": [], "more": 0}, (drc, dj, derr))
        r3 = run_box(d, TABLE if case["boot"] else STUB)      # (after a boot the stub is gone: the table itself)
        check(out, "%s D no notice again" % n, r3.returncode == 0 and not os.path.exists(os.path.join(d, "etc", RECORD)) and
              etc_tree(d) == {k: v for k, v in after_t.items() if k != RECORD})
        # the restore: the same old configuration and profiles brought back by a backup -> the table's other caller (`omng
        # unit_env restore`) brings the notice back and removes the profiles again
        replant(d, case)
        r4 = run_box(d, TABLE)
        rrc, rj, rerr = notice_json(d)
        rt = etc_tree(d)
        check(out, "%s B a restore brings the notice back" % n, r4.returncode == 0 and rrc == 0 and rj == nj and
              rt.get(RECORD) == rec and not [k for k in prof_paths(case) if k in rt], (r4.returncode, rrc, rj, rerr))
        if a.verbose:
            out.append("  %-34s %s  %s" % (n, "FAIL" if out else "ok", log1.strip().replace("\n", " | ")[:200]))
        return out
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)


# K2: A POWER CUT in the middle of the upgrade's run — the table killed at a point (`kill -9 $$` put before the named line of a
# copy), the RAM lost (/tmp/.uci: the uncommitted changes), the stub still in /etc/uci-defaults (base-files removes it only
# after it ran) — then the next boot: the end state must be the uninterrupted run's (the record's lines and the notice's rows as
# sets: lines kept from the interrupted run come first), no temporary left. Each cut first proves it was reached (the state at
# the cut), so a cut that never happened is a failure, not a pass.
CUTS = {
    "c0_before_rename": ') && mv -f "$tmp" "$IDENTITY_RECORD" ||',
    "c1_before_deletes": '\tfor opt in $opts; do\n\t\tuci -q delete "gpon.onu.$opt" && changed gpon\n',
    # K2b: between the deletes and THE CARRY's writes (both only in RAM: the commit below makes them one)
    "c1b_before_carry": '\tif [ -n "$carry" ] && uci -q set "gpon.$CARRY_SECTION=profile"',
    "c2_before_commit": 'case "$CHANGED" in *" gpon "*) uci -q commit gpon',
    "c3_before_files": "\nidentity_files\nfor w in $ONCE_NEW; do",
    "c4_one_file_removed": '\t\trm -f "$f"\n\t\td=${f%/*}\n',
}


def cut_text(script_text, point):
    needle = CUTS[point]
    if script_text.count(needle) != 1:
        return None
    if point == "c0_before_rename":
        return script_text.replace(needle, ') && kill -9 $$ && mv -f "$tmp" "$IDENTITY_RECORD" ||')
    if point == "c4_one_file_removed":
        return script_text.replace(needle, '\t\trm -f "$f"; kill -9 $$\n\t\td=${f%/*}\n')
    if point == "c3_before_files":
        return script_text.replace(needle, "\nkill -9 $$\nidentity_files\nfor w in $ONCE_NEW; do")
    return script_text.replace(needle, "kill -9 $$\n" + needle if not needle.startswith("\t") else "\tkill -9 $$\n" + needle)


def CUT(point, base):
    return dict(base, kind="cut", name="t_cut_%s" % point, point=point)


def delta(d, cfg="gpon"):
    """the uncommitted uci delta of a config in the box's savedir (/tmp/.uci), "" when none"""
    p = os.path.join(d, "tmp/.uci", cfg)
    return open(p).read() if os.path.isfile(p) else ""


def cut_cases():
    base = R("cut", R682_ONU, R682_PLANTED, profiles=R682_PROFILES, carry="auto")
    return [CUT(p, base) for p in CUTS]


def one_cut(a, case, script_text, tag="", say_text=None, reader=None):
    n = case["name"] + tag
    out = []
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    try:
        ct = cut_text(script_text, case["point"])
        if ct is None:
            return ["FAIL %s: the cut point's line is not in the script once (%r)" % (n, CUTS[case["point"]][:40])]
        plant_reset(a, d, case, ct, say_text, reader)
        before, before_t = show_box(d), etc_tree(d)
        cfg0 = before_t.get("config/gpon")
        r0 = run_box(d, TABLE)
        cut_t = etc_tree(d)
        tmps = [k for k in cut_t if k.startswith(RECORD + ".tmp")]
        npf = len([k for k in prof_paths(case) if k in cut_t])
        sec = "gpon.%s=" % CARRY_SECTION             # (K2b: the carry's section in the delta: its writes ran)
        reached = {"c0_before_rename": tmps and RECORD not in cut_t and cut_t.get("config/gpon") == cfg0,
                   "c1_before_deletes": RECORD in cut_t and cut_t.get("config/gpon") == cfg0 and not pending(d),
                   "c1b_before_carry": RECORD in cut_t and cut_t.get("config/gpon") == cfg0 and "-gpon.onu.tm_option" in delta(d)
                   and sec not in delta(d),
                   "c2_before_commit": RECORD in cut_t and cut_t.get("config/gpon") == cfg0 and pending(d) and
                   npf == len(prof_paths(case)) and sec in delta(d),
                   "c3_before_files": RECORD in cut_t and cut_t.get("config/gpon") != cfg0 and npf == len(prof_paths(case)),
                   "c4_one_file_removed": RECORD in cut_t and npf == len(prof_paths(case)) - 1}[case["point"]]
        check(out, "%s P the cut reached (killed, the state at the cut)" % n, r0.returncode != 0 and reached,
              "rc %d, record %s, tmp %s, profile files %d, pending %s" % (r0.returncode, RECORD in cut_t, tmps, npf, pending(d)))
        # K2b: what a power cut leaves IN FORCE (the committed file): the old option or the kept cell — exactly one, never neither,
        # never both
        if case.get("carry"):
            cf = (cut_t.get("config/gpon") or b"").decode()
            has_opt = re.search(r"^\s*option '?tm_option'? ", cf, re.M) is not None
            has_cell = re.search(r"^\s*list '?cell'? '256\.4=", cf, re.M) is not None
            check(out, "%s E at the cut: the old option or the kept cell, exactly one" % n, has_opt != has_cell,
                  "option %s, cell %s" % (has_opt, has_cell))
        # the power cut: the RAM is lost; the next boot runs what is left in /etc/uci-defaults, with the table as shipped
        shutil.rmtree(os.path.join(d, "tmp/.uci"), ignore_errors=True)
        open(os.path.join(d, TABLE.lstrip("/")), "w").write(script_text)
        r1 = boot_run(d)
        after, after_t = show_box(d), etc_tree(d)
        check(out, "%s X the next boot" % n, r1.returncode == 0, r1.stderr[-300:])
        check(out, "%s U the stub removed by it" % n, STUB[len("/etc/"):] not in after_t)
        want = reset_after_view(case, before)
        check(out, "%s R the configuration as the uninterrupted run's" % n, want.get("gpon") == after.get("gpon"),
              sorted(set(want.get("gpon", {}).items()) ^ set(after.get("gpon", {}).items()))[:6])
        check(out, "%s C committed" % n, not pending(d), pending(d))
        bad = reset_tree_ok(case, before_t, after_t, True)
        check(out, "%s F the profiles removed, no temporary left" % n, not bad and not [k for k in after_t if ".tmp" in k],
              (bad[:6], [k for k in after_t if ".tmp" in k]))
        rec = after_t.get(RECORD) or b""
        check(out, "%s V the record's lines (as a set)" % n, sorted(rec.splitlines()) == sorted(expected_record(case).splitlines()),
              "got %r" % rec[:400])
        nrc, nj, nerr = notice_json(d)
        wrows, _ = reader_model(expected_record(case))
        key = lambda r: json.dumps(r, sort_keys=True)  # noqa: E731
        check(out, "%s N the notice's rows (as a set)" % n, nrc == 0 and nj is not None and
              sorted(map(key, nj.get("rows", []))) == sorted(map(key, wrows)), (nrc, nj, nerr))
        return out
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)


def one_boot_corpus(a, case, script_text, tag="", say_text=None, reader=None):
    """K2: a tester's configuration (his report's `uci show`) through the FIRST BOOT of the upgrade (the image's uci_apply_defaults,
    the stub in /etc/uci-defaults): X, the stub removed, P (corpus_props), the record exactly the lines of the step 6 options his
    configuration holds (every value as uci held it), the notice's rows, a second boot and a run of the table change nothing"""
    n = case["name"] + tag
    out = []
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    try:
        build_box(a.rootfs, d, a.say_text)
        install_reader(a, d, reader)
        add_boot(a, d)
        open(os.path.join(d, TABLE.lstrip("/")), "w").write(script_text)
        os.chmod(os.path.join(d, TABLE.lstrip("/")), 0o755)
        shutil.copy2(a.stub, os.path.join(d, STUB.lstrip("/")))
        for c, text in case["configs"].items():
            with open(os.path.join(d, "etc/config", c), "wb" if isinstance(text, bytes) else "w") as fh:
                fh.write(text)
        before = show_box(d)
        r1 = boot_run(d)
        after, t1 = show_box(d), etc_tree(d)
        check(out, "%s X the boot" % n, r1.returncode == 0, r1.stderr[-300:])
        check(out, "%s U the stub removed" % n, STUB[len("/etc/"):] not in t1)
        for f in corpus_props(before, after):
            check(out, "%s P %s" % (n, f), False)
        g = before.get("gpon", {})
        planted = {o: show_items(g["gpon.onu." + o]) for k, o, *_ in EXPECTED_RESET
                   if (k == "option" or k.startswith("carry:")) and o != RESET_CONDITIONAL and "gpon.onu." + o in g}
        exp = expected_record(dict(planted=planted, profiles=(), prior=b"", carry=carry_model(g)[0]))
        check(out, "%s V the record" % n, t1.get(RECORD, b"") == exp, "got %r want %r" % (t1.get(RECORD), exp))
        if planted:
            nrc, nj, nerr = notice_json(d)
            check(out, "%s N the notice" % n, nrc == 0 and nj == dict(zip(("rows", "more"), reader_model(exp)), pending=True),
                  (nrc, nj, nerr))
        r2 = boot_run(d)
        r3 = run_box(d, TABLE)
        check(out, "%s I a second boot and a run of the table change nothing" % n, r2.returncode == 0 and r3.returncode == 0 and
              etc_tree(d) == t1)
        if not g:
            out.append("NOTE %s: uci cannot read its gpon file" % n)
        return out
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)


def show_items(raw):
    """a uci show value ('a' or 'a' 'b' …, a quote inside as '\\'') -> its items"""
    return [m.replace("'\\''", "'") for m in re.findall(r"'((?:[^']|'\\'')*)'", raw)]


def N(name, record, checks):
    """a reader case: record = the record's bytes (None: no record; b"\\0DIR" = /etc/omci-ng a plain file, so the path cannot be
    read or removed); checks = [(argv after `notice`, rc, the parsed JSON wanted or None, text wanted on stdout or None,
    text wanted on stderr or None)]"""
    return dict(kind="notice", name=name, record=record, checks=checks)


def notice_cases():
    import json  # noqa: F401
    L = []
    g = "gone: why it went"
    L.append(N("n_none", None, [(["--json"], 0, {"pending": False, "rows": [], "more": 0}, None, None),
                                ([], 0, None, "No identity settings were reset by this firmware.", None),
                                (["--dismiss"], 0, None, "", None)]))
    # the bounds: 64 rows shown at most, a row with a value past NOTICE_VALUE hidden whole (a value of exactly the bound shown),
    # a line that is not six fields counted — all in `more`, nothing cut
    lines = ["option\tL00\tP\t%s\t-\t%s" % (g, "a" * (RESET_LIMIT + 1)), "option\tL01\tP\t%s\t-\t%s" % (g, "b" * RESET_LIMIT)]
    lines += ["option\tL%02d\tP\t%s\t-\tv%02d" % (i, g, i) for i in range(2, 70)] + ["a line that is not six fields"]
    rows = [dict(kind="option", label="L01", was_on="P", now=None, gone="why it went", place=None, value="b" * RESET_LIMIT)]
    rows += [dict(kind="option", label="L%02d" % i, was_on="P", now=None, gone="why it went", place=None, value="v%02d" % i) for i in range(2, 64)]
    L.append(N("n_bounds", ("\n".join(lines) + "\n").encode(),
               [(["--json"], 0, {"pending": True, "rows": rows, "more": 1 + 6 + 1}, None, None),
                ([], 0, None, "(8 more not shown;", None)]))
    # consecutive lines of one setting are one row; the same setting later again is another row; now / gone split
    # (K2c: one place for A — a cell row — and none for B; a place differing between two lines of a setting makes another row)
    grp = ("option\tA\tP\tONU Configuration \u203a What the OLT sees \u203a Vendor ID\tcell:vendor_id\tv1\n"
           "option\tA\tP\tONU Configuration \u203a What the OLT sees \u203a Vendor ID\tcell:vendor_id\tv2\n"
           "option\tB\tP\t%s\t-\tw1\n"
           "option\tA\tP\tONU Configuration \u203a What the OLT sees \u203a Vendor ID\tcell:vendor_id\tv3\n"
           "option\tA\tP\tONU Configuration \u203a What the OLT sees \u203a Vendor ID\tgroup:values\tv4\n" % g)
    pv = {"kind": "cell", "id": "vendor_id"}
    va = "ONU Configuration \u203a What the OLT sees \u203a Vendor ID"
    L.append(N("n_group", grp.encode(), [(["--json"], 0, {"pending": True, "more": 0, "rows": [
        dict(kind="option", label="A", was_on="P", now=va, gone=None, place=pv, value=["v1", "v2"]),
        dict(kind="option", label="B", was_on="P", now=None, gone="why it went", place=None, value="w1"),
        dict(kind="option", label="A", was_on="P", now=va, gone=None, place=pv, value="v3"),
        dict(kind="option", label="A", was_on="P", now=va, gone=None, place={"kind": "group", "id": "values"}, value="v4")]},
        None, None),
        ([], 0, None, "  A (on P) was: 'v1' 'v2'\n    now on " + va, None)]))
    # every byte back: a quote, a backslash, a control byte, UTF-8, an empty value, a last line without its newline
    esc = 'q"\\x\x01\u00e9'
    L.append(N("n_escape", ("option\tE\tP\t%s\t-\t%s\noption\tF\tP\t%s\t-\t" % (g, rec_esc(esc), g)).encode(), [(["--json"], 0, {
        "pending": True, "more": 0, "rows": [dict(kind="option", label="E", was_on="P", now=None, gone="why it went", place=None,
                                                  value=esc),
                                             dict(kind="option", label="F", was_on="P", now=None, gone="why it went", place=None,
                                                  value="")]},
        None, None)]))
    # W1404: the reader's half of record_escape.json — every vector's record form one value of one setting (a list, in order);
    # each malformed field a line of its own beside a good one: counted in `more`, never shown
    L.append(N("n_vectors", "".join("option\tV\tP\t%s\t-\t%s\n" % (g, v["record"]) for v in ESCAPE["vectors"]).encode(),
               [(["--json"], 0, {"pending": True, "more": 0, "rows": [dict(kind="option", label="V", was_on="P", now=None,
                 gone="why it went", place=None, value=[v["value"] for v in ESCAPE["vectors"]])]}, None, None)]))
    mal = "".join("option\tM%d\tP\t%s\t-\t%s\n" % (i, g, m) for i, m in enumerate(ESCAPE["malformed"]))
    L.append(N("n_malformed", (mal + "option\tOK\tP\t%s\t-\tfine\n" % g + "option\tL\\x\tP\t%s\t-\tbad label\n" % g).encode(),
               [(["--json"], 0, {"pending": True, "more": len(ESCAPE["malformed"]) + 1, "rows": [dict(kind="option",
                 label="OK", was_on="P", now=None, gone="why it went", place=None, value="fine")]}, None, None)]))
    # K2c: THE PLACE — a place of another form is not the writer's (counted in `more`, never shown): another kind, no id, an id
    # holding another character, an escaped TAB in it; and a five-field line — the layout of an earlier r684 build, which no
    # released image wrote (r682, the last release, has no row 9): read strictly, counted, never shown
    bad = ["row:tm_option", "cell:", "cell:Tm", "cell:tm option", "group:a\\tb", "cell", ""]
    bp = "".join("option\tP%d\tP\tONT Profile \u203a x \u2014 y\t%s\tv\n" % (i, b) for i, b in enumerate(bad))
    old = "option\tOLD\tP\tONT Profile \u203a the custom profile \u2014 Card identity\tv\n"
    good = "option\tGOOD\tP\tONT Profile \u203a the custom profile \u2014 Answers\tgroup:answers\tv\n"
    good += "option\tOPT\tP\tONU Configuration \u2014 M\toption:gpon.onu.persona\tw\n"
    L.append(N("n_place", (bp + old + good).encode(), [(["--json"], 0, {"pending": True, "more": len(bad) + 1, "rows": [
        dict(kind="option", label="GOOD", was_on="P", now="ONT Profile \u203a the custom profile \u2014 Answers", gone=None,
             place={"kind": "group", "id": "answers"}, value="v"),
        dict(kind="option", label="OPT", was_on="P", now="ONU Configuration \u2014 M", gone=None,
             place={"kind": "option", "id": "gpon.onu.persona"}, value="w")]}, None, None),
        ([], 0, None, "  GOOD (on P) was: 'v'\n    now on ONT Profile \u203a the custom profile \u2014 Answers\n", None)]))
    # K2b: a KEPT setting (kind carried) — the JSON's kind as written; the text lists the kept rows first under their own heading,
    # "kept: now on", then the reset ones under theirs (the record's order is the JSON's)
    cp = "ONT Profile \u203a the custom profile \u2014 Traffic management option"
    kc = ("option\tR\tP\t%s\t-\tr1\ncarried\tK\tP\t%s\tcell:tm_option\t0\n" % (g, cp)).encode()
    L.append(N("n_carried", kc, [(["--json"], 0, {"pending": True, "more": 0, "rows": [
        dict(kind="option", label="R", was_on="P", now=None, gone="why it went", place=None, value="r1"),
        dict(kind="carried", label="K", was_on="P", now=cp, gone=None, place={"kind": "cell", "id": "tm_option"}, value="0")]},
        None, None),
        ([], 0, None, "Identity settings this firmware kept (they apply as before; each is set where named now):\n  K (on P) was: '0'\n"
         "    kept: now on " + cp + "\nIdentity settings this firmware reset (not carried over; set them again where named):\n"
         "  R (on P) was: 'r1'\n    no longer a setting: why it went\n", None)]))
    L.append(N("n_carried_only", kc.split(b"\n", 1)[1], [([], 0, None, "Identity settings this firmware kept (they apply as "
                                                    "before; each is set where named now):\n  K (on P) was: '0'\n    kept: now on "
                                                    + cp + "\nRemove this notice: omng config_onu notice --dismiss\n", None)]))
    # the command line
    L.append(N("n_usage", None, [(["--bogus"], 2, None, "", "'--bogus'"), (["--json", "x"], 2, None, "", "'x'"),
                                 (["--help"], 0, None, "usage: config_onu notice [--json|--dismiss]", None)]))
    # a record that cannot be read or removed (/etc/omci-ng a plain file): rc 1 and a reason, never an empty notice
    L.append(N("n_unreadable", b"\0DIR", [(["--json"], 1, None, "", "the notice cannot be read"),
                                          (["--dismiss"], 1, None, "", "the notice cannot be removed")]))
    return L


def one_notice(a, case, script_text, tag="", say_text=None, reader=None):
    import json
    n = case["name"] + tag
    out = []
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    try:
        build_box(a.rootfs, d, a.say_text)
        install_reader(a, d, reader)
        if case["record"] == b"\0DIR":
            open(os.path.join(d, "etc/omci-ng"), "w").write("not a directory\n")
        elif case["record"] is not None:
            os.makedirs(os.path.join(d, "etc/omci-ng"), exist_ok=True)
            open(os.path.join(d, "etc", RECORD), "wb").write(case["record"])
        for args, rc, wj, wout, werr in case["checks"]:
            p = box_sh(d, NOTICE + "".join(" '%s'" % x for x in args) + "\n")
            what = "%s %s" % (n, " ".join(args) or "(text)")
            check(out, "%s rc %d" % (what, rc), p.returncode == rc, (p.returncode, p.stdout[:200], p.stderr[-200:]))
            if wj is not None:
                try:
                    got = json.loads(p.stdout)
                except ValueError:
                    got = "not JSON: %r" % p.stdout[:200]
                check(out, "%s JSON" % what, got == wj, "got %r" % (got,))
                check(out, "%s one line" % what, p.stdout.count("\n") == 1)
            if wout == "":
                check(out, "%s stdout empty" % what, p.stdout == "", p.stdout[:200])
            elif wout is not None:
                check(out, "%s stdout %r" % (what, wout[:30]), wout in p.stdout, p.stdout[:400])
            if werr is not None:
                check(out, "%s stderr %r" % (what, werr[:30]), werr in p.stderr, p.stderr[-300:])
        if case["record"] not in (None, b"\0DIR"):
            check(out, "%s the record unchanged by a read" % n, open(os.path.join(d, "etc", RECORD), "rb").read() == case["record"])
        return out
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)


# row 9's mutants of the script — each must make at least one case fail (the static T check is not run for mutants); the
# only mutants that run row 9's cases (cases_of in main)
RESET_MUTANTS = [
    ("W1403 a credential option recorded and deleted",
     "\nIDENTITY_RESET='option\tpersona_stack\t", "\nIDENTITY_RESET='option\tomci_loid\tLOID\tGPON\tgone: x\noption\tpersona_stack\t"),
    ("W1403 a removed option left in UCI", '\t\tuci -q delete "gpon.onu.$opt" && changed gpon\n', "\t\t:\n"),
    ("W1403 the record world-readable", "\t\tumask 077   #", "\t\tumask 022   #"),
    ("W1403 a record written by a run that removed nothing (the notice back after its dismissal)",
     '\t[ -n "$lines" ] || return 0\n\tmkdir -p "${IDENTITY_RECORD%/*}" || return 0\n',
     '\tmkdir -p "${IDENTITY_RECORD%/*}" || return 0\n'),
    ("W1403 a value cut at its first blank", '\t\t\t\trec_esc "$item"\n', '\t\t\t\trec_esc "${item%% *}"\n'),
    ("W1404 a value written unescaped (a tab or a newline splits the line)", '\t\t\t\trec_esc "$item"\n', '\t\t\t\tesc=$item\n'),
    ("W1404 a backslash not escaped", '\tesc=${1//"$bs"/"$bs$bs"}\n', '\tesc=$1\n'),
    ("W1404 a tab not escaped", '\tesc=${esc//"$tab"/"${bs}t"}\n', '\t:\n'),
    ("W1404 a newline not escaped", '\tesc=${esc//"$nl"/"${bs}n"}\n', '\t:\n'),
    ("W1404 a carriage return not escaped", '\tesc=${esc//"$cr"/"${bs}r"}\n', '\t:\n'),
    ("W1404 the backslash escaped last", '\tesc=${1//"$bs"/"$bs$bs"}\n\tesc=${esc//"$tab"/"${bs}t"}\n'
     '\tesc=${esc//"$nl"/"${bs}n"}\n\tesc=${esc//"$cr"/"${bs}r"}\n',
     '\tesc=${1//"$tab"/"${bs}t"}\n\tesc=${esc//"$nl"/"${bs}n"}\n\tesc=${esc//"$cr"/"${bs}r"}\n'
     '\tesc=${esc//"$bs"/"$bs$bs"}\n'),
    ("W1403 a removed option without its row", '\t\t\t\trec_esc "$item"\n\t\t\t\tlines="$lines$l$tab$k$tab$esc$nl"',
     '\t\t\t\trec_esc "$item"\n\t\t\t\t: "$lines$l$tab$k$tab$esc$nl"'),
    ("W1403 a row with another option's value", 'shown=$(uci -q show "gpon.onu.$opt") || continue',
     'shown=$(uci -q show "gpon.onu.$opt") || continue; shown=$(uci -q show gpon.onu.nSerial)'),
    # (K2: `now` is escaped before the row's value is read, so the value that could choose it is the item's, where its line is made)
    ("W1403 a value read to choose now", '\t\t\t\trec_esc "$item"\n\t\t\t\tlines="$lines$l$tab$k$tab$esc$nl"',
     '\t\t\t\trec_esc "$item"\n\t\t\t\tlines="$lines$l$tab$k${item%%[!0-9]*}$tab$esc$nl"'),
    ("W1403 a setting's older lines kept beside its new ones", '\t\t\t\t\tcase "$own$nl" in *"$nl$k$nl"*) continue ;; esac',
     "\t\t\t\t\t:"),
    ("W1403 another setting's lines dropped", "\t\t\t\t\tprintf '%s\\n' \"$l\"\n", "\t\t\t\t\t:\n"),
    ("W1403 a value in the syslog line", "reset by this firmware: $labels.", "reset by this firmware: $labels $lines."),
    ("W1403 the line not said", '|| omng_say config_onu "Earlier identity settings were reset',
     '|| : "Earlier identity settings were reset'),
    ("W1403 the row not run", "uni_default\nidentity_reset\n", "uni_default\n"),
    ("W1403 the removal never committed (the row unmarked)", '"gpon.onu.$opt" && changed gpon', '"gpon.onu.$opt"'),
    # K2: the step 6 rows — the installed profiles and the conditional row
    ("K2 persona removed whatever it names", '\t\t\tif [ "$opt" = persona ]; then\n', '\t\t\tif false; then\n'),
    ("K2 persona never removed", '\t\t\t\tcase "$nl$names" in *"/$1$nl"*) ;; *) continue ;; esac',
     '\t\t\t\tcontinue'),
    ("K2 the profiles never listed", '\t\t[ "$kind" = profile ] || continue\n\t\tfor f in', '\t\tcontinue\n\t\tfor f in'),
    ("K2 a profile's files kept", "\nidentity_files\nfor w in $ONCE_NEW; do", "\nfor w in $ONCE_NEW; do"),
    ("K2 a profile's companions kept", '\t\t\t\tfor f in "$dir/$n.ini" "$dir/$n.use" "$dir/$n.json"; do',
     '\t\t\t\tfor f in "$dir/$n.json"; do'),
    ("K2 a profile listed by its name, not its label", '\t\t\t\trec_esc "${PL:-$n}"', '\t\t\t\trec_esc "$n"'),
    ("K2 a profile's own label in the syslog line", '\t\t*) labels="${labels:+$labels; }$label" ;;\n',
     '\t\t*) labels="${labels:+$labels; }$label$PL" ;;\n'),
    ("K2 another file of the profiles' directory removed", '"/etc/omci-ng/$opt"/x_*.json', '"/etc/omci-ng/$opt"/*.json'),
    ("K2 the directory removed with what it holds", '[ -z "$d" ] || rmdir "$d" 2>/dev/null', '[ -z "$d" ] || rm -rf "$d"'),
    ("K2 a profile row's value not the document's", '\t\t\t\tfor f in "$dir/$n.json" "$dir/$n.ini" "$dir/$n.use"; do\n',
     '\t\t\t\tfor f in "$dir/$n.ini" "$dir/$n.use" "$dir/$n.json"; do\n'),
    # K2b: THE CARRY
    ("K2b the cell not written", '\t\t\tuci -q add_list "gpon.$CARRY_SECTION.cell=$item"\n', '\t\t\t:\n'),
    ("K2b written but persona not pointed at the section", '\t\tuci -q set "gpon.onu.persona=$CARRY_SECTION" && changed gpon',
     '\t\tchanged gpon'),
    ("K2b written when the value is invalid (the validator not asked)",
     '\t\t\t\t\t/usr/sbin/omng config_onu key_check >/dev/null 2>&1; then', '\t\t\t\t\tcat >/dev/null; then'),
    ("K2b the old option left in place when kept", '\t\tuci -q delete "gpon.onu.$opt" && changed gpon\n',
     '\t\tcase "$carry" in *=*) [ "$opt" = tm_option ] && continue ;; esac; uci -q delete "gpon.onu.$opt" && changed gpon\n'),
    ("K2b kept on a configuration custom profiles exist on", '\tcarry_era && era=1\n', '\t:\n'),
    ("K2b a list kept (its first item)", '[ "$era" = 0 ] && [ "$#" = 1 ] &&', '[ "$era" = 0 ] &&'),
    ("K2b the kept value recorded as a reset", '\t\t\t\t\trk=carried\n', '\t\t\t\t\t:\n'),
    ("K2b a removed profile pinned as the base", '\tcase "$nl$names" in *"/$base$nl"*) base=auto ;; esac\n', '\t:\n'),
    ("K2b no base when the model was automatic", '\tcase "$base" in ""|auto) base=auto ;; esac\n', '\t:\n'),
    ("K2b the base pinned to a model the owner did not choose",
     '\tcase "$base" in ""|auto) base=auto ;; esac\n', '\tcase "$base" in ""|auto) base=fgw6 ;; esac\n'),
    ("K2b the kept line not said", "\t[ -z \"$kept\" ] || omng_say", "\t[ -z \"$kept\" ] || :"),
    ("K2b a value in the kept line", "on the ONT Profile page: $kept.", "on the ONT Profile page: $kept $carry."),
    ("K2b the reason not said", '*/carry:*) labels="${labels:+$labels; }$label ($CARRY_NOT_IN_USE)" ;;',
     '*/carry:*) labels="${labels:+$labels; }$label" ;;'),
    ("K2b an older reset line of the setting kept beside the kept one", '\t\t\t\town="$own${nl}option$tab$esc${nl}carried$tab$esc"\n',
     '\t\t\t\t:\n'),
]
MUTANTS += RESET_MUTANTS
# K2: the power-cut mutants — they run the cut cases only (cases_of in main): each must make a cut case fail
CUT_MUTANTS = [
    ("K2 a temporary an interrupted run left kept", '\trm -f "$IDENTITY_RECORD".tmp*', "\t:"),
    ("K2 the profiles' files removed before the commit", 'mac_home\ncase "$CHANGED" in *" gpon "*)',
     'mac_home\nidentity_files\ncase "$CHANGED" in *" gpon "*)'),
    ("K2 a profile's document removed first", '\t\t\t\tfor f in "$dir/$n.ini" "$dir/$n.use" "$dir/$n.json"; do',
     '\t\t\t\tfor f in "$dir/$n.json" "$dir/$n.ini" "$dir/$n.use"; do'),
    # K2b: the carry's writes and the deletes in two commits — a cut between them leaves neither, or both
    ("K2b a commit between the deletes and the carry (a cut leaves neither)", "\t# THE CARRY's writes — after the deletes",
     "\tuci -q commit gpon\n\t# THE CARRY's writes — after the deletes"),
    ("K2b the carry written and committed before the deletes (a cut leaves both)",
     '\tfor opt in $opts; do\n\t\tuci -q delete "gpon.onu.$opt" && changed gpon\n\tdone\n',
     '\t[ -z "$carry" ] || { uci -q set "gpon.$CARRY_SECTION=profile"; uci -q set "gpon.$CARRY_SECTION.base=$base"; '
     'uci -q add_list "gpon.$CARRY_SECTION.cell=${carry%%$nl*}"; uci -q set "gpon.onu.persona=$CARRY_SECTION"; uci -q commit gpon; }\n'
     '\tfor opt in $opts; do\n\t\tuci -q delete "gpon.onu.$opt" && changed gpon\n\tdone\n'),
]
MUTANTS += CUT_MUTANTS
# row 9's mutants of the READER (config_onu.c cmd_notice): omng rebuilt with the mutated copy (--plan, mutlib.Plan: the tree's
# own build, the steps config_onu.c reaches), in the box as /usr/sbin/omng; each must make a reset or notice case fail. The
# control: the plan's rebuild of the unmutated copy is the tree's omng byte for byte (the behaviour run's subject).
CO_MUTANTS = [
    ("W1403 --dismiss leaving the file", "\t\tif (unlink(OMNG_IDENTITY_RESET) == 0 || errno == ENOENT)\n",
     "\t\tif (1)\n"),
    ("W1403 a long value cut, not hidden", "\t\t\t\tif (strlen(f[5]) > NOTICE_VALUE || nval >= ARRAY_LEN(notice_val))\n"
     "\t\t\t\t\tcur->over = true;\n\t\t\t\telse\n",
     "\t\t\t\tif (strlen(f[5]) > NOTICE_VALUE)\n\t\t\t\t\tf[5][NOTICE_VALUE] = 0;\n"),
    ("W1403 a list shown as its first item", "\t\t\tif (r->nv == 1) {\n\t\t\t\tomng_json_str(&sb, notice_val[r->v0]);",
     "\t\t\tif (r->nv >= 1) {\n\t\t\t\tomng_json_str(&sb, notice_val[r->v0]);"),
    ("W1403 rows past the bound not counted", "\t\t\t\t\tcur = &past;            /* a row past the bound: counted once, its values not kept */\n"
     "\t\t\t\t\tmore++;\n", "\t\t\t\t\tcur = &past;\n"),
    ("W1403 a malformed line silently dropped", "\t\t\tmore++;                         /* a line that is not six fields",
     "\t\t\t;                         /* a line that is not six fields"),
    ("W1403 now and gone not split", "\t\t\tconst bool gone = !strncmp(r->now, \"gone: \", 6);\n\t\t\tif (r->over)\n\t\t\t\tcontinue;\n"
     "\t\t\tsb_puts(&sb, first", "\t\t\tconst bool gone = false;\n\t\t\tif (r->over)\n\t\t\t\tcontinue;\n\t\t\tsb_puts(&sb, first"),
    ("W1403 an unreadable record read as none", "\tif (n < 0 && n != -ENOENT) {", "\tif (0) {"),
    ("W1404 the record read raw (not decoded)", "\t\t\tok = notice_unesc(f[i]);\n", "\t\t\tok = true;\n"),
    ("W1404 a malformed escape shown", "\t\tdefault: return false;", "\t\tdefault: *o++ = '\\\\'; s--; break;"),
    ("W1404 a newline decoded as a blank", "\t\tcase 'n': *o++ = '\\n'; break;", "\t\tcase 'n': *o++ = ' '; break;"),
    # K2b: a kept setting shown as a reset one; the kept rows not listed first
    ("K2b a kept setting shown as reset", '\t\t\t\tconst bool kept = str_eq(r->kind, "carried"), gone',
     '\t\t\t\tconst bool kept = false, gone'),
    ("K2b the kept rows not listed first", "\t\t\t\tif (r->over || kept != (pass == 0))", "\t\t\t\tif (r->over || pass == 1)"),
    # K2c: the place
    ("K2c the place never shown", "\t\t\t\tif (pk) {\n\t\t\t\t\tsb_putc(&sb, '{');", "\t\t\t\tif (0) {\n\t\t\t\t\tsb_putc(&sb, '{');"),
    ("K2c a place of another form shown (an earlier layout read)", "\t\tok = ok && notice_place(f[4], &pk, &pid);\n",
     "\t\t(void)notice_place(f[4], &pk, &pid);\n"),
    ("K2c two places of one setting merged", " ||\n\t\t\t    !str_eq(cur->now, f[3]) || !str_eq(cur->place, f[4])) {",
     " ||\n\t\t\t    !str_eq(cur->now, f[3])) {"),
]
# K2c: the cleaner's table mutated where its place clause must see it (T, run on the mutated table in the box: each must fail a
# "T place" check — the clause itself, not only the table's equality with EXPECTED_RESET)
PLACE_MUTANTS = [
    ("K2c one label retyped in the table", "the custom profile — Card identity\tcell:card_identity",
     "the custom profile — Card Identity\tcell:card_identity"),
    ("K2c a row's place pointing at another row", "the custom profile — Dying Gasp\tcell:dying_gasp",
     "the custom profile — Dying Gasp\tcell:tm_option"),
    ("K2c a group's label retyped", "the custom profile — Answers: its evidence switches\tgroup:answers",
     "the custom profile — Evidence: its evidence switches\tgroup:answers"),
    ("K2c a place no row of the tables", "What the module cannot carry out\tcell:unsupported",
     "What the module cannot carry out\tcell:unsupported_policy"),
    ("K2c an option's label retyped", "What the OLT sees — The operator'\\''s ONT model\toption:gpon.onu.persona",
     "What the OLT sees — The operator'\\''s model\toption:gpon.onu.persona"),
    ("K2c a gone row naming a place", "choose a model of that family\t-", "choose a model of that family\tcell:tm_option"),
    ("W2 a group no row sits in, its label retyped", "ONT Profile — Custom profiles: make it again",
     "ONT Profile — Custom Profiles: make it again"),
]
CO_SRC = "src/config_onu/config_onu.c"


SCRIPT_REL, SAY_REL = NEEDLES_IN["MUTANTS"], NEEDLES_IN["SAY_MUTANTS"]


def mutant_table():
    """every mutant of the five tables as a mutlib.Mutant (TASKS #834 part BL6); row = its kind, which says the cases it runs:
      pw      MUTANTS' first list (W922, nPassword)            the nPassword cases first, then the table cases
      script  MUTANTS (the other rows, W927 / W1133 / W1189)   the table cases first, then the nPassword cases
      say     SAY_MUTANTS (the log helper)                     the same
      reset   RESET_MUTANTS (row 9)                            row 9's cases first, then the same
      cut     CUT_MUTANTS (the power cuts)                     the cut cases first, then the same
      place   PLACE_MUTANTS (the cleaner's table)              T on the mutated table: a "T place" check must fail
      reader  CO_MUTANTS (config_onu.c, the notice's reader)   the notice cases, then row 9's cases — omng rebuilt from the plan
    (the selection is the one the serial loop made, W1403: a script mutant never runs the reader's own cases, only row 9's
    mutants row 9's, only the cut mutants the cuts; the order inside it is the order only)"""
    reset, cut = {m[0] for m in RESET_MUTANTS}, {m[0] for m in CUT_MUTANTS}
    out = []
    for label, needle, repl in MUTANTS:
        out.append(mutlib.Mutant(label, [(SCRIPT_REL, needle, repl)],
                                 "reset" if label in reset else "cut" if label in cut else "pw" if label in PW_LABELS else "script"))
    out += [mutlib.Mutant(label, [(SAY_REL, needle, repl)], "say") for label, needle, repl in SAY_MUTANTS]
    out += [mutlib.Mutant(label, [(SCRIPT_REL, needle, repl)], "place") for label, needle, repl in PLACE_MUTANTS]
    out += [mutlib.Mutant(label, [(CO_SRC, needle, repl)], "reader") for label, needle, repl in CO_MUTANTS]
    return out


def mutant_cases(kind, cs):
    """the cases a mutant of `kind` runs, in the order it runs them (mutant_table)"""
    plain = [c for c in cs if c.get("kind") not in ("notice", "reset", "cut")]
    if kind != "pw":                                    # the table cases first (the nPassword cases are the ones without a kind)
        plain = [c for c in plain if c.get("kind")] + [c for c in plain if not c.get("kind")]
    if kind == "reader":
        return [c for c in cs if c.get("kind") == "notice"] + [c for c in cs if c.get("kind") == "reset"]
    if kind in ("reset", "cut"):
        return [c for c in cs if c.get("kind") == kind] + plain
    return plain


# ---- W1457 UC: THE REPORT MODE (`gpon_config_migrate --report-retired`; `config_onu init` starts it, detached, at EVERY start):
# each retired option still SET is said in one line — row 1's RETIRED rows and row 9's option rows, never the live
# gpon.onu.persona — and NOTHING changes: every file under /etc byte-identical, no uci delta, exit 0; with none, no line at all
REPORT_GPON = gpon_text(None, {"vendor_id": "HWTC", "omci_iop_mask": "16", "iopmask": "1", "persona": "u_x",
                               "omcc_version": "128"}, ploam_section=False)
REPORT_SFP = "config sfp_eeprom 'default'\n\toption serial_no 'x'\n\toption a0_vendor_sn 'y'\n"
REPORT_WANT = ["-t config_onu -p user.notice The setting gpon.onu.iopmask is set, but this firmware does not read it: the switch of the "
               "VLAN rules, a removed feature.",
               "-t config_onu -p user.notice The setting sfp_eeprom.default.serial_no is set, but this firmware does not read it: an "
               "EEPROM field no program used; sfp_eeprom.default.a0_vendor_sn sets the serial number.",
               "-t config_onu -p user.notice The setting gpon.onu.omci_iop_mask (Compatibility switches) is set, but this firmware "
               "does not read it. Now: ONT Profile \u203a the custom profile \u2014 Compatibility switches."]


def report_cases():
    return [dict(kind="report", name="t_report_retired", configs={"gpon": REPORT_GPON, "sfp_eeprom": REPORT_SFP}, want=REPORT_WANT),
            dict(kind="report", name="t_report_none", configs={"gpon": gpon_text(None, {"vendor_id": "HWTC",
                                                                                         "persona": "u_x"})}, want=[])]


def one_report(a, case, script_text, tag="", say_text=None):
    d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
    out, n = [], case["name"] + tag
    try:
        build_box(a.rootfs, d, a.say_text if say_text is None else say_text)
        sp = os.path.join(d, TABLE.lstrip("/"))
        open(sp, "w").write(script_text)
        os.chmod(sp, 0o755)
        for c, text in case["configs"].items():
            open(os.path.join(d, "etc/config", c), "w").write(text)

        def etc():
            o = {}
            for dp, _dns, fns in os.walk(os.path.join(d, "etc")):
                for f in fns:
                    o[os.path.relpath(os.path.join(dp, f), d)] = open(os.path.join(dp, f), "rb").read()
            return o
        before = etc()
        r = box_sh(d, "sh %s --report-retired\n" % TABLE)
        lp = os.path.join(d, "tmp/logger.out")
        log = open(lp, encoding="utf-8").read().splitlines() if os.path.exists(lp) else []
        check(out, "%s X exit" % n, r.returncode == 0, "rc %d %s" % (r.returncode, r.stderr[-300:]))
        check(out, "%s R nothing changed under /etc" % n, etc() == before)
        check(out, "%s C no uci delta" % n, not os.path.isdir(os.path.join(d, "tmp/.uci")) or not os.listdir(os.path.join(d, "tmp/.uci")))
        check(out, "%s L one line per retired option set, nothing else" % n, log == case["want"], log)
    finally:
        if not a.keep:
            shutil.rmtree(d, ignore_errors=True)
    return out


def one_any(a, c, script_text, tag="", say_text=None, reader=None):
    """one case of any kind -> its lines (FAIL … for a failed check)"""
    k = c.get("kind")
    if k == "report":
        return one_report(a, c, script_text, tag, say_text)
    if k == "reset":
        return one_reset(a, c, script_text, tag, say_text, reader)
    if k == "notice":
        return one_notice(a, c, script_text, tag, say_text, reader)
    if k == "cut":
        return one_cut(a, c, script_text, tag, say_text, reader)
    if k == "corpus_boot":
        return one_boot_corpus(a, c, script_text, tag, say_text, reader)
    return (one_table if k else one)(a, c, script_text, tag, say_text)


# the planted hang (MUTLIB_PLANT_HUNG=1): the script sleeps at its first line — the box's time limit (run_box) must end it
HANG_NEEDLE = "#!/bin/sh\n# SPDX-License-Identifier: GPL-2.0-only\n"


def run_mutants(a, text, cs):
    """--mutants (TASKS #834 part BL6, on tools/mutlib.py): every mutant side by side in the test pool, each in a directory of
    its own; a mutant's cases run one after another and the FIRST case that fails decides it (mutlib.FirstCatch — the case that
    caught it last runs first, --catch-file; one with none, the cases that caught the most of its kind; a mutant not caught runs
    every case); a reader mutant's omng is the tree's own build
    with its config_onu.c (mutlib.Plan over --plan: the steps that file reaches, over the tree's objects — no tree copy, no make).
    The controls: the behaviour run above (every case and T on the unmutated script, the tree's omng) and the plan's rebuild of
    the unmutated config_onu.c, which must be --omng byte for byte (so the behaviour run is its test)."""
    if not a.plan:
        raise Broken("migrate_test: BROKEN PROBE: --mutants needs --plan (build/mips/omng.plan: the reader mutants' omng)")
    tree = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(a.plan)), "..", ".."))
    try:
        plan = mutlib.Plan(tree, os.path.relpath(os.path.abspath(a.plan), tree))
    except mutlib.Broken as e:
        raise Broken("migrate_test: BROKEN PROBE: %s" % e)
    orig = {SCRIPT_REL: text, SAY_REL: a.say_text, CO_SRC: open(os.path.join(tree, CO_SRC)).read()}
    muts = mutant_table()
    for m in muts:                                      # every needle first: a broken one runs nothing
        try:
            mutlib.mutate_texts(m, orig.__getitem__)
        except mutlib.Broken as e:
            raise Broken("migrate_test: BROKEN PROBE: mutant %r: %s" % (m.name, e))
    fc = mutlib.FirstCatch(a.catch_file, groups={m.name: m.row for m in muts})   # (a new mutant: its kind's catches first)

    def sub(d):
        b = copy.copy(a)
        b.work = d
        return b

    def control_reader(d):
        prog = plan.rebuild({CO_SRC: orig[CO_SRC]}, d)
        if open(prog, "rb").read() != open(a.omng, "rb").read():
            return "the plan's rebuild of the unmutated config_onu.c is not --omng byte for byte (%s, %s)" % (prog, a.omng)
        return None

    def one_m(m, d):
        texts = mutlib.mutate_texts(m, orig.__getitem__)
        b, tag = sub(d), " [%s]" % m.name
        if m.row == "place":
            fails = [l for l in check_reset_static(b, texts[SCRIPT_REL]) if l.startswith("FAIL T place")]
            return mutlib.caught(fails[0]) if fails else mutlib.survived("no T place check failed")
        reader = None
        if m.row == "reader":
            # (-Wno-error as the standalone build had it: a mutant may leave a warning the tree's -Werror refuses — W1403's
            #  "a long value cut" a misleading indentation, "the record read raw" an unused function)
            reader = ("omng", plan.rebuild({CO_SRC: texts[CO_SRC]}, os.path.join(d, "build"), warnings_ok=True))
        script, say = texts.get(SCRIPT_REL, text), texts.get(SAY_REL)
        return fc.judge(m, mutant_cases(m.row, cs), key=lambda c: c["name"],
                        fails=lambda c: [l for l in one_any(b, c, script, tag, say, reader) if l.startswith("FAIL ")])

    def plant_broken(ms):
        return mutlib.Mutant("_planted_broken", [(CO_SRC, CO_MUTANTS[0][1], CO_MUTANTS[0][1] + "#error a planted build failure\n")],
                             "reader")

    def plant_hung(ms):
        return mutlib.Mutant("_planted_hang", [(SCRIPT_REL, HANG_NEEDLE, HANG_NEEDLE + "/bin/busybox sleep 100000\n")], "script")

    rc = mutlib.run("migrate_mut", muts, one_m, control=[("reader", control_reader)], work=os.path.join(a.work, "mut"),
                    rss_mb=MUT_RSS_MB, jobs=a.jobs, plant_key=lambda m: m.row, plant_broken=plant_broken,
                    plant_hung=plant_hung, cost_file=a.cost_file)
    fc.save()
    return rc


# a mutant's peak (MB): one case's box at a time (the cases' own rss_mb) plus a reader mutant's relink
MUT_RSS_MB = 150


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rootfs", required=True)
    ap.add_argument("--script", required=True)
    ap.add_argument("--stub", required=True)
    ap.add_argument("--say", required=True, help="the shared log helper (src/common/files/omng_say.sh)")
    ap.add_argument("--work", required=True)
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--only")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("-v", "--verbose", action="store_true")
    ap.add_argument("--jobs", type=int, default=None, help="at most this many cases at once (default: the machine-wide pool's size)")
    ap.add_argument("--corpus-testers", help="W927: tester reports (their BUILD*.scrubbed.txt `uci show`)")
    ap.add_argument("--corpus-configs", action="append", default=[], help="W927: trees holding etc/config/gpon (repeatable)")
    ap.add_argument("--omng", help="W1403: build/mips/omng — the notice's reader (`omng config_onu notice`) and `config_onu keys`")
    ap.add_argument("--plan", help="with --mutants: build/mips/omng.plan — a reader mutant's omng is the tree's build with its "
                    "config_onu.c (tools/mutlib.py Plan)")
    ap.add_argument("--catch-file", help="with --mutants: where the case that caught each mutant is kept; it runs first next time "
                    "(the order only — keep it in build/scratch)")
    ap.add_argument("--cost-file", help="with --mutants: each mutant's last run time; the dearest start first (the order only)")
    a = ap.parse_args()
    a.reader = ("omng", os.path.abspath(a.omng)) if a.omng else None
    try:
        for f in ("bin/busybox", "sbin/uci", "lib/libc.so"):
            if not os.path.exists(os.path.join(a.rootfs, f)):
                raise Broken("migrate_test: BROKEN PROBE: no %s in %s" % (f, a.rootfs))
        for f in (a.script, a.stub, a.say) + ((a.omng,) if a.omng else ()):
            if not os.path.isfile(f):
                raise Broken("migrate_test: BROKEN PROBE: no %s" % f)
        try:
            image_box.precheck()
        except image_box.BoxBroken as e:
            raise Broken("migrate_test: BROKEN PROBE: the image box: %s" % e)
        os.makedirs(a.work, exist_ok=True)
        a.work = os.path.abspath(a.work)
        text = open(a.script).read()
        a.say_text = open(a.say).read()
        if not a.omng:
            raise Broken("migrate_test: BROKEN PROBE: --omng is required (row 9's reader and `config_onu keys`)")
        check_escape_model()
        cs = [c for c in cases() + table_cases() + reset_cases() + cut_cases() + notice_cases() + report_cases()
              if not a.only or re.search(a.only, c["name"])]
        if not cs:
            raise Broken("migrate_test: BROKEN PROBE: zero cases")
        corpus = []
        if a.corpus_testers:
            got = corpus_testers(a.corpus_testers)
            if not got:
                raise Broken("migrate_test: BROKEN PROBE: no tester `uci show` of gpon under %s" % a.corpus_testers)
            # K2: every tester's configuration also through the FIRST BOOT of the upgrade (row 9's record and notice)
            corpus += got + [dict(c, kind="corpus_boot", name="boot:" + c["name"][len("tester:"):]) for c in got]
        for root in a.corpus_configs:
            got = corpus_configs(root)
            if not got:
                raise Broken("migrate_test: BROKEN PROBE: no etc/config/gpon under %s" % root)
            corpus += got
        corpus = [c for c in corpus if not a.only or re.search(a.only, c["name"])]
        # the instrument first: the box runs the image's uci and the fw_printenv stub at all
        d = tempfile.mkdtemp(prefix="gcm.", dir=a.work)
        build_box(a.rootfs, d, a.say_text)
        open(os.path.join(d, "etc/config/gpon"), "w").write(gpon_text(DEFAULT))
        open(os.path.join(d, "tmp/env.nPassword"), "w").write("probe\n")
        open(os.path.join(d, "probe.sh"), "w").write("uci -q get gpon.ploam.ploam_timeout_1; fw_printenv -n nPassword; "
                                                      "fw_printenv -n nothing || echo absent\n")
        p = run_box(d, "/probe.sh")
        shutil.rmtree(d, ignore_errors=True)
        if p.returncode or p.stdout.split() != ["10", "probe", "absent"]:
            raise Broken("migrate_test: BROKEN PROBE: the box did not answer (rc %d, %r %r)" %
                         (p.returncode, p.stdout[-200:], p.stderr[-200:]))

        def run_all(script_text, tag="", which=None, say_text=None):
            return test_slots.pmap(lambda c: one_any(a, c, script_text, tag, say_text), cs if which is None else which,
                                   jobs=a.jobs, rss_mb=100, label="migrate")
        res = [check_table_static(text), check_reset_static(a, text)] + run_all(text)
        nfail = 0
        for lines in res:
            for l in lines:
                print(l)
                nfail += l.startswith("FAIL ")
        print("migrate_test: %d cases, %d checks failed" % (len(cs), nfail))
        if corpus:
            cres = run_all(text, which=corpus)
            cfail = 0
            for lines in cres:
                for l in lines:
                    print(l)
                    cfail += l.startswith("FAIL ")
            unread = sum(1 for lines in cres for l in lines if l.startswith("NOTE "))
            print("migrate_test: corpus %d entries (%d tester reports, %d of them through the first boot, %d config trees; %d uci "
                  "cannot read), %d checks failed"
                  % (len(corpus), sum(c["name"].startswith("tester:") for c in corpus),
                     sum(c["name"].startswith("boot:") for c in corpus),
                     sum(c["name"].startswith("config:") for c in corpus), unread, cfail))
            nfail += cfail
        rc = 1 if nfail else 0
        if a.mutants and rc == 0:
            rc = run_mutants(a, text, cs)
            if rc == 1:
                print("migrate_test: a mutant survived")
            elif rc:
                print("migrate_test: BROKEN PROBE: the mutants could not all be judged (rc %d)" % rc)
                return 2
        print("migrate_test: %s" % ("PASS" if rc == 0 else "FAIL"))
        return rc
    except Broken as e:
        print(e)
        return 2
    except subprocess.TimeoutExpired as e:
        print("migrate_test: BROKEN PROBE: timeout %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
