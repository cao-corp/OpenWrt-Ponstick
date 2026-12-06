#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""corpus_run.py - TASKS #672 step 0 (W961): THE CORPUS RUNNER. Every recorded OLT session of the tester corpus (and the
household captures) replayed into OUR omcid under the fake GPON driver, and the END STATE the driver is left in - the GPE's VLAN
tables as `omng vlan_hw` reads them (its own walk and decoder, src/vlan_hw/vh.c, compiled for the host), plus every typed driver
request's last value - written as one normalised JSON per session. Calibrated against the unit's own read-back where a report
carries one (the vlan_hw documents of its slow ticks): a runner that cannot reproduce today is a BROKEN PROBE.

    corpus_run.py prepare  --trees DIR [--labels r660,r657,r653,head]       per image: its omci-utils-ng tree (git archive of the
                                                                            commit that built it), the CHIP STATE fake patch, its
                                                                            instrumented omcid (omcid_xdiff) and vh_host; `head` is
                                                                            the COMMIT (a working tree that differs is SAID)
    corpus_run.py prepare  --trees DIR --labels head --worktree              head from the WORKING TREE (COMMIT `<sha>+worktree`:
                                                                            corpus_gate.py pins no golden from a run of it)
    corpus_run.py inventory [--corpus DIR] [--household DIR] [--json OUT]   every session, its inputs, image, read-back
    corpus_run.py run      --trees DIR --out DIR [SESSION…] [--jobs N] [--image LABEL] [--recipe auto|recorded|live|off]
                           [--mutant NAME] [--config recorded|unit|identity] [--keep KEY]… [--set KEY=VALUE]…
                           [--unset KEY]… [--library FILE] [--local-profile FILE]… [--profile-item LIST=ITEM]…
                           [--omcc-run N] [--replay]
                                                                             end states (OUT/<session>.json + work dirs);
                                                                             --unset / --library / --local-profile (W1203): an
                                                                             option gone from the base file too, another
                                                                             persona library, an installed model (one file,
                                                                             /etc/omci-ng/models) — the replay of an imported
                                                                             profile (T1, T2); --profile-item: an item of the
                                                                             owner's custom profile (u_corpus, its base the
                                                                             replay's model setting) — profile_rebuild's rows
    corpus_run.py calibrate --out DIR [SESSION…] [--json OUT]               end state vs the unit's vlan_hw read-back
    corpus_run.py check    --out DIR --goldens DIR [SESSION…]               end states vs the stored goldens
    corpus_run.py selftest --trees DIR [--session S]                        a mutant must make calibration FAIL (no-serial
                                                                            excepted: the read-back cannot see a persona —
                                                                            corpus_gate.py's serial control and selftest do)

A SESSION is a report directory name under --corpus (port_scoping/tester_logs) or `household:<name>` for a capture under
--household (device_backup/; personal data: its products stay under --out, never the repository). A recording may hold RAW
records (`omci_trace --raw`, or tools/corpus/pcap2rec.py's conversion of another ONT's capture - W1062): their MIB resets, the
whole-ring test and the cut read them too, and the encoder feeds them verbatim (a Create's body included: no MIB snapshot needed).

THE PIPELINE (each step re-derived from the code, W961 §1):
  1. the image: the report's BUILD md5 of omcid -> the commit whose `make build/mips/omcid.stripped` gives those bytes (IMAGES:
     each pair measured by building it, W961 §2); its tree's OWN harness (tools/omcid_exec_diff/omcid_exec_diff.py) runs it.
  2. the feed: the recording (run-omci_trace) cut to [the last MIB reset before the read-back, the read-back's uptime] when
     the ring holds that reset — and when the only read-back predates the recording's FIRST MIB reset and there is no MIB
     snapshot (W1128, jpatriarca 11-05: tick 0 at 30 s, a reset loop from 67 s on), the read-back is refused (plan
     readback_refused: it shows the module before any of these provisionings) and the feed is the recording from its LAST MIB
     reset to its end; else the session mib2rec.py rebuilds from the MIB snapshot's per-ME history; else (no
     snapshot) the whole recording when it holds every record since the ring was created, #1 on (W992: an OLT that never
     resets the MIB). Values the text
     omits come from the report's MIB snapshot through omci_encode.py (the harness's phase-3 encoder). A Create's body: the
     recording's own values when it printed them (a decoder since W996 does), else the snapshot's (the END state); which one,
     per ME: <work>/create_bodies.txt and run.create_bodies. A feed needs a MIB document only when a TEXT Create in it prints
     no attribute line (bodiless_creates: a recording made before W996); a Create-free feed, a raw one, or one whose every
     Create prints its body runs without one (W1128). An attribute NAME the report's scrub masked as `<credential>` (a
     credential that is a common word, kytech 2026-11-05: "Default") is restored when exactly one name of omci_trace's decoder
     fits (W1127, restore_masked_name; the worker log counts them); a masked VALUE stays masked.
  3. the configuration: the report's `uci show` gpon.onu.* (credentials blanked by the scrub are left out; W1203: the owner's
     base choice gpon.onu.persona, which a no-consent `uci show` drops, comes back from omcid.json's persona option — `restored`
     in OUT; a tree whose omcid reads no mod_omcid replays the options the upgrade's migration leaves — `config.migrated`) AS IN
     FORCE WHEN THE REPLAYED EXCHANGE BEGAN (W1334 T37, settings_in_force): BUILD.txt is written once, ~60 s into the logger's
     run, so an owner's Save & Apply between it and the exchange's start is applied with the values the report records of it
     (config_onu's syslog lines: the identity texts, the serial's maker code; omcid's documents: the persona option, the retired
     mod_omcid; the Service Map: a delivery option left empty); a change recorded only as a FACT — or one that cannot be placed
     against the start — leaves BUILD's settings and OUT's `settings.state` "settings changed, not recorded" (corpus_gate /
     corpus_identity list the session apart, never counted); OUT's `settings` names the options, kinds and times, never a
     value, and `settings.during` the changes inside the exchange (not replayed: one configuration per replay) — and
     omci_rules.*,
     the image's shipped rule files + omci_rules.config; OUR omcid started with NO argv (it configures itself from UCI + the
     env since #619, as on the unit); the OMCC GEM port (PLOAM-assigned) from the report's read-back when it has one. The
     harness lays out the template omcid.json's mib.template names when it is a FILE name; a library device's own template
     (`persona:fgw6`, r679) is not a file of etc/mibs — omcid takes it from the library the box installs (harness_template).
     The box's etc/mibs and `identity`'s base gpon config are the IMAGE's (image_tree: $CORPUS_OWRT, else the main checkout's
     openwrt-build/openwrt — W1284), never stock2's copies; a template the image lacks is NOT RUN.
     --config (W1080, TASKS #685): `recorded` (default) sets those options over stock2's /etc/config/gpon, whose onu section
     supplies what the report lacks (stock2's identity trio, the retired iopmask / igmp_version); `unit` makes the onu section
     the report's options alone (what the unit ran); `identity` makes it the IMAGE's shipped one (IMAGE_GPON_CONFIG) + only the
     report's IDENTITY_KEYS — every other option, and the omci_rules options, left out and listed in OUT's `config.reset` (each
     with `omcid_reads`: does the tree's omcid read it at all). --keep KEY puts one recorded option back, --set KEY=VALUE sets one
     (tools/corpus/corpus_identity.py runs and scores both sides).
     THE SERIAL (W1095, every mode): omcid's persona STACK is chosen by the 4-letter maker code of the serial it registers with
     (src/omcid/omcid_config.c; TASKS #707: the stick's own factory serial too — no device is chosen by a serial). The report
     keeps only the code, so
     serial_of() reads it per session — BUILD's uci gpon.onu.nSerial, else its env nSerial, else gSerial (omcid's order), else (an
     older report) the driver's `serial_number=` — and the worker feeds a SYNTHETIC serial = the code + SERIAL_HEX_IN_USE in the place
     the report shows (uci nSerial / the env's nSerial), plus gSerial = its own code + SERIAL_HEX_FACTORY, or the serial in use
     when the report shows gSerial and no nSerial at all. A synthetic value found in the session's own files is refused
     (BROKEN). No code = no serial, as before W1095. OUT's run.serial = {code, where, factory_code, placed} (never a value);
     OUT's `persona` = what omcid.json said it made of it (device, stack, maker_code): corpus_gate.py's positive control.
  4. the recipe: `recorded` = the unit's own recipe.json writes injected through omcid's command line after the last frame
     at or before each run's end time, the in-process recipe switched off (gpon.onu.iopmask 0); `live` = iopmask as the report
     had it and omcid's own recipe runs (after the feed: the harness feeds lock-step, so MIB-quiet comes at its end); `auto` =
     recorded when the report's recipe.json has the runs, else live.
  5. the fake driver keeps the CHIP STATE (omcidev_core.h, opt-in /fix/state/chip): table rows of TABLE_ENTRY_SET/WRITE, the
     ext-VLAN rows of gpe_ext_vlan_set, the tagging filters of gpe_vlan_tagging_filter_create/delete, T-CONTs and GEM ports.
     A sentinel Get (ONU-G) after the feed (and the recipe) makes the model dump that state at its pop (out/state_pop.txt).
  6. the read-back: the driver's reply text for every command vlan_hw's walk can send (gpegpg / gpetr / gpevtfg: OUR driver's
     CLI wrappers' formats) -> vh_host (vh.c of the IMAGE's tree) -> the vlan_hw section; the other typed requests: the last
     in-bytes of each (request, first in-word) - `api` (QoS, LAN port, GEM, T-CONT …: what qos_hw would read is not modelled).

--replay (W1334 part T43, W1434 §7 — the landing walk's runs; the corpus gate never passes it, so no golden moves): a session
whose omcid RESTARTS ITS REGISTRATION BECAUSE THE OLT CHANGED (the model's mode follows the OLT it learned: omcid prints "the
OLT changed; the module restarts its registration as the stock ONT would" while it handles the request, then runs the queued
re-registration "olt-change" — its outcome line "MIB rebuilt in-process (by olt-change: …)") is fed the recorded session again
FROM ITS FIRST FRAME, ONCE, on the same daemon: after the answered frame the runner reads the syslog, waits for the outcome
before it releases another frame (nothing is drained), reads omcid's ledger of what the OLT asked from its memory (ubus omcid
olt_asked -> work/olt_asked.pass1.json) and splices the recorded frames in place of the ones not yet fed. Everything the end
state carries is then the SECOND pass's: `run`'s counts and `replies`, `api` (from the restart's build on: the request log's
line `run.replay.build_from`); `run.replay` = {after_k (the frame after which it restarted), at (the second pass's first
frame), teardown_from / build_from / pass2_from (request-log lines: the restart's teardown, its start-up, the second pass),
syslog_pass2, ledger_pass1, restarts (the OLT's change lines), second (one in the second pass: the mode does not settle),
other_causes (a re-registration for another cause: said, never replayed), ended (the first pass's counts)}. The daemon decides
the mode; the runner only feeds. BROKEN PROBE, never a reading of the first pass: an outcome that does not come within
REREG_WAIT_S, a restart the runner saw late (a frame drained, or its re-registration ran before the last frame was released:
the restart cannot be told from the session around it), a ledger ubus does not give, a harness without the frame hook.

OUTPUT (OUT/<session>.json): {"session", "image", "inputs", "config" (--config unit / identity only: mode, kept option NAMES,
reset options, set options), "recipe", "vlan_hw" (raw section), "canon" (index-free view),
"api", "service_map" (omcid's own Service Map document as the session's end left it, var/run/omci-ng/service_map.json, its
SERVICE_MAP_VOLATILE members dropped; null when omcid wrote none - W995, the corpus gate's service_map axis), "uncalibrated",
"notes"}. UNCALIBRATED (W1000, W991 G14 / §2): a recording made before W996 prints no Create body, so those values come from the
report's MIB snapshot - the END state, which also holds every write the old recipe layer made INTO the MIB; `uncalibrated.marks`
lists each (class, inst, attr) the feed took from the snapshot (SNAP / STALE parts, prior-filled zeros; not a pointer fed null,
never a printed TEXT value) whose value EQUALS the last recorded recipe `meads` write to it in the session's window (its MIB reset
to the next), `unattributed` counts the writes naming no attribute (`rmr`, printed as a byte count; `mec`), `in_map` the Service Map
members naming a marked ME (or the TP a marked ME 47 a3 / a4 selects). Each mark's `kind` is `recipe` (the above) or `masked`
(W1126, W1121's side finding: a value the report scrubbed - a no-consent recording's "[masked: personal, no consent]", a blanked
credential - that the encoder fed as zeros / 'X', SUBST; thaad's refused ME 78 Create was fed as zeros and ACCEPTED; the OLT-G
vendor id patch_olt_vendor restores from the labels is not marked). The OLT's own value is not recoverable; the mark is not an
axis (no golden moves); corpus_gate.py prints it. The run's line ends `UNCALIBRATED N value(s)`.
`volatile` lists what is normalised. Every child (a worker, and the harness's daemons through image_box) dies with its parent
(spawn_tied: PR_SET_PDEATHSIG), so a killed runner - or a killed corpus_gate.py above it - leaves no session running (W991 §0). Exit: 0 every compared session EQUAL / its golden · 1 a difference · 2 BROKEN
PROBE (a tree / binary / input missing, the daemon never reached its loop, no frame popped, the sentinel's state never dumped,
vh_host failed) · 3 usage. Every qemu run must be inside port_scoping/scripts/host_guard.sh (the caller's job).
LIMITS: the README of tools/corpus (W961_corpus_runner.md §LIMITATIONS)."""
import argparse, glob, hashlib, importlib.util, json, os, re, shlex, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))


def _status_check():
    """omci-utils-ng's src/common/status_check.py (the status documents' validator and THE host reader of a status directory's
    persona, W1408), loaded once"""
    m = sys.modules.get("status_check")
    if m is None:
        spec = importlib.util.spec_from_file_location("status_check", os.path.join(HERE, "..", "..", "src", "common",
                                                                                     "status_check.py"))
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        sys.modules["status_check"] = m
    return m
REPO_DEFAULT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.dont_write_bytecode = True

# omcid md5 (the report's BUILD line) -> (label, commit): each pair MEASURED — `git archive <commit> omci-utils-ng`, then
# `make build/mips/omcid.stripped` gives exactly these bytes (W961 §2, 2026-10-28)
IMAGES = {
    "f76445efe805d25691af65a050cb0e87": ("r660", "cfc03a9e"),
    "f9a59f1550d44b6f0cc45f3c55213f4e": ("r657", "a60faeb2"),
    "63728703df539335e77b1b545c8ba9ed": ("r653", "9d55621a"),
    "5e240bc17258f68aed9ef50ac82bce3a": ("r662", "9c6213c9"),      # (364aab69 builds the same bytes)
    "815f3f987962880c880e32de5ecbef2a": ("r674", "10b69af7"),      # (97386425 builds the same bytes; W1060, 2026-11-03)
    "e8b08712b6af410d58913a8a9f607abb": ("r677", "ae74f354"),      # (built_images/clone_r677.bin usr/sbin/omcid; W1128, 2026-11-05)
    "102cb278e4784909545a51707cd928b8": ("r682", "585cc71c"),      # (release_r682 src_main: `git archive` + make build/mips/omcid.stripped = these bytes, W1306 M3)
}
# an image whose own harness predates the pieces the runner needs (session()'s prep / steps / argv_mode, TASKS #620 2026-10-16)
# runs its omcid_xdiff under the nearest later tree's harness (the same fake-driver ABI: both rt/-era, W961 §2)
HARNESS_OF = {"r653": "r657"}
# how an image's omcid is started and where its recipe ran (DATA: r653's omcid reads /etc/mib.ini when started bare — it was
# configured by omcid.sh's argv until TASKS #619, and its recipe ran in vlan_injector under omci_ngd until TASKS #632 N2.2, so
# its recipe can only be the unit's RECORDED writes; r657 configures itself, but its recipe still ran in vlan_injector, spawned by
# omci_ngd (src/omci_ngd/omci_ngd.c:15 at a60faeb2), which the harness does not run; W961 §3.4)
START_OF = {"r653": {"argv": "stock2", "recipe": "recorded"}, "r657": {"recipe": "recorded"}}
NOT_OURS = {"5a40144bb68f036c68cf30a45bef1d79": "stock2's vendor omcid (+ lib_hook / vlan_injector)"}
HEAD_LABEL = "head"
COP_WORDS = {17: 2, 25: 4, 33: 2, 41: 2, 42: 2, 43: 2}       # cop_tbl_cfg entry_width / 32 (vh.c TBL[], W642 §2)
PE_WORDS = {65: 4, 67: 8}                                    # pe_tbl_cfg entry_width / 32
ROWS = {17: 128, 25: 256, 33: 256, 41: 128, 42: 1024, 43: 1024, 65: 88, 67: 8}
VOLATILE = ["vlan_hw.cost_ms (time)", "gem_ports[].idx (gpix: the driver's first free index, allocation order)",
            "tagging_filters[].idx + bridge_ports[].ingress_filter/egress_filter (the driver's first free header)",
            "ext_vlans[].idx / rule_ptr / dscp_ptr + the GEM / LAN references to them (omcid's own index allocation)",
            "the OMCC GEM port (PLOAM-assigned; from the report's read-back, else absent)",
            "api: T-CONT Alloc-IDs and egress port numbers as the PLOAM fixture placed them"]
SKIP_UCI = re.compile(r"(serial|password|passwd|loid|lpwd|goi|mac|ethaddr|^sn$|key)", re.I)

# ---- W1095 (TASKS #694 / #695): THE SERIAL'S MAKER CODE. omcid chooses its persona STACK by the 4-letter maker code of the serial
# it registers with (src/omcid/omcid_config.c: gpon.onu.nSerial, else the env's nSerial, else gSerial; omcid_persona.c
# omcid_persona_family_of — TASKS #707: whether that serial is the stick's own factory one no longer matters). A report keeps
# only the code (tester_report.py masks the rest), so every session is replayed with a SYNTHETIC serial = its code + one of these
# fixed 8-hex tails, placed where the report shows the unit held it. The tails are not derived from any report; G.984.3 reserves no
# serial value, so "never a real one" is held by refusing a session whose own files carry the synthetic text (serial_fixture).
SERIAL_HEX_IN_USE = "C0DE0001"      # the serial the module registers with
SERIAL_HEX_FACTORY = "C0DE0002"     # the factory key gSerial when the serial in use is another one (nSerial)
SERIAL_CODE = re.compile(r"^'?([A-Za-z]{4})")


MUTANT_WHY = {"no-chip": "the fake driver keeps no CHIP STATE (no ext-VLAN rows, no tagging filters)",
              "no-olt-vendor": "the OLT-G vendor id stays the scrub's XXXX",
              "no-unset": "a Create's superseded pointers keep the snapshot's end value",
              "no-recipe": "no recipe at all (neither the recorded writes nor omcid's own: gpon.onu.iopmask 0)",
              "no-serial": "no serial (W1095): omcid sees no maker code, so no persona stack"}
MUTANTS = tuple(MUTANT_WHY)

# ---- W1080: WHICH CONFIGURATION a session is replayed under (--config). The product model is "the user types the identity and
# the module works itself out" (TASKS #685); the recorded configuration replays the tester's own manual settings, so it never
# measures that. Three modes:
#   recorded  (default, the corpus gate's): stock2's /etc/config/gpon with the report's `uci show gpon.onu.*` set over it (its
#             onu section supplies what the report lacks: stock2's identity trio and the retired iopmask / igmp_version)
#   unit      the onu section is the report's own and nothing else: what the unit ran (its credentials excepted, SKIP_UCI)
#   identity  the onu section is the IMAGE's shipped one (IMAGE_GPON_CONFIG: no identity, by #559) plus ONLY the report's
#             IDENTITY_KEYS at their recorded values; every other option of the report is left out (each listed in the
#             result's `config.reset`), and the omci_rules options with them. --keep KEY puts one recorded option back (which
#             setting made the difference); --set KEY=VALUE overrides one (a selftest mutant). Values never printed.
# IDENTITY_KEYS — what a user who knows nothing types: the identity (gpon_keys.h's "identity (D17)" rows: the vendor / equipment /
# version texts) and the credentials (its "A · PLOAM credentials" rows and the LOID pair). W1334 §5.6 part O2 retired
# gpon.onu.ident_pad (a value is typed with its own padding; the model's padding fills the rest — omcid reads the option no more),
# so it left this list (part T18): an older report's ident_pad is now listed in `config.reset` with omcid_reads false, like any
# option omcid does not read. DATA: the credentials never reach a replay in ANY mode — the reports' scrub blanks
# them and SKIP_UCI drops the keys — so both sides of an identity-vs-unit comparison run without them alike.
# W1189 (§2 G4): the switch mod_omcid is gone from the registry; an older report's switch is consumed by migrate_onu() BEFORE a
# mode filters the options (the unit an upgrade leaves), so it needs no place here
IDENTITY_KEYS = ("vendor_id", "equipment_id", "ont_version", "omcid_version", "omcid_version2",
                 "nSerial", "ploam_password", "ploam_password_fmt", "omci_loid", "omci_lpwd")
CONFIG_MODES = ("recorded", "unit", "identity")
# the image's shipped /etc/config/gpon and MIB templates, in the OpenWrt tree the image is built from (image_tree(repo))
IMAGE_GPON_CONFIG = "package/gpon/gpon-stack-config/files/etc/config/gpon"
IMAGE_MIBS = "package/gpon/gpon-stack-config/files/etc/mibs"


def uci_section(text, section):
    """{option: value} of the NAMED section of a UCI file's text (comments and lists ignored; quotes stripped)"""
    out, cur = {}, None
    for l in text.splitlines():
        m = re.match(r"^\s*config\s+\S+\s+['\"]?([^'\"\s]+)['\"]?\s*$", l)
        if m:
            cur = m.group(1)
            continue
        m = re.match(r"^\s*option\s+(\S+)\s+(?:'([^']*)'|\"([^\"]*)\"|(\S+))\s*$", l)
        if m and cur == section:
            out[m.group(1)] = next(x for x in m.groups()[1:] if x is not None)
    return out


def omcid_reads(tree):
    """the gpon.onu options the tree's omcid reads (a "gpon.onu.<key>" literal in src/omcid/*.c) — None when the tree has no
    src/omcid (an option omcid never reads cannot move a replay: only omcid runs)"""
    d = os.path.join(tree, "omci-utils-ng", "src", "omcid")
    if not os.path.isdir(d):
        return None
    keys = set()
    for f in glob.glob(os.path.join(d, "*.c")):
        keys.update(re.findall(r'"gpon\.onu\.([A-Za-z0-9_]+)"', read(f)))
    return keys


def config_of(info, mode, keep=(), sets=(), image_onu=None, reads=None, unsets=()):
    """-> (the onu options the replay sets, the rules options, the record of what was kept / reset). `sets` are KEY=VALUE,
    `unsets` KEY (W1203: removed from the onu section — the base file's option too, in the worker's prep; T1's replay of an
    imported profile). The record names every option and never an identity value."""
    rec = {"mode": mode, "kept": [], "reset": [], "set": [], "unset": [], "base": "stock2" if mode == "recorded" else
           ("unit" if mode == "unit" else "image")}
    uci = migrate_onu(dict(info["uci"]), reads, rec)
    rules = info.get("rules_uci") or {}
    if mode == "identity":
        base = dict(image_onu or {})
        rec["image_defaults"] = sorted(base)
        for k in sorted(uci):
            if k in IDENTITY_KEYS or k in keep:
                base[k] = uci[k]
                rec["kept"].append(k)
            else:
                rec["reset"].append({"key": k, "value": uci[k], "omcid_reads": (k in reads) if reads is not None else None})
        rec["rules_dropped"] = sorted(rules)
        uci, rules = base, {}
    for k in unsets:
        uci.pop(k, None)
        rec["unset"].append(k)
    for kv in sets:
        k, _, v = kv.partition("=")
        uci[k] = v
        rec["set"].append(k)
    return uci, rules, rec


def migrate_onu(uci, reads, rec):
    """W1189 (§2 G4; C2's hand-over): a tree whose omcid no longer reads the switch of the software versions runs on a unit
    that has been through the upgrade's migration (src/config_onu/files/gpon_config_migrate): the switch is gone and, where it
    was set and not '1', the versions it held off went with it (they were never sent to the OLT). rec['migrated'] names what
    was dropped. Applied to the REPORT's options before any mode filters them (W1203: the identity mode then keeps the
    migrated versions, as the switch's old place in IDENTITY_KEYS did). reads None (no tree to ask) = nothing migrated."""
    if reads is not None and "mod_omcid" not in reads and "mod_omcid" in uci:
        rec["migrated"] = ["mod_omcid"]
        if uci["mod_omcid"] != "1":
            rec["migrated"] += [k for k in ("omcid_version", "omcid_version2") if k in uci]
            uci.pop("omcid_version", None)
            uci.pop("omcid_version2", None)
        del uci["mod_omcid"]
    return uci


def cell_in_force(pe, cid):
    """the value in force of the cells[] row `cid` of a persona (persona.json's `cells[]` by id: its in_force.value) -> the value
    (None = the row says none, or the persona has no such row), or False when the persona holds no cells[] at all (an older
    image's document: its own members say it)"""
    cells = pe.get("cells") if isinstance(pe, dict) else None
    if not isinstance(cells, list):
        return False
    row = next((r for r in cells if isinstance(r, dict) and r.get("id") == cid), None)
    return ((row or {}).get("in_force") or {}).get("value")


def persona_record(pe, ow=None):
    """what omcid's identity document says omcid made of the configuration — the run record's `persona` (corpus_gate.py's
    serial control reads maker_code; corpus_identity.py name / stack / local; profile_rebuild.py name / stack). pe = the status
    directory's persona as status_check.persona_of_dir reads it (persona.json's; an older image's: the member inside omcid.json),
    ow = its owner_of_dir. Each member, where it comes from — this image (persona.v 2 with cells[]) / an older one:
      name        persona.name — both
      unsupported THE ANSWER RULE IN FORCE: the cells[] row `unsupported`, its in_force.value (default | refuse | success). An
                  image whose persona has no cells[] (before W1334 part O5a) states it as `accept` (default | strict |
                  promiscuous): the record then carries `accept` as that image wrote it (recorded data keeps its words), and
                  no `unsupported`
      by, local   persona.base.by / base.local — both
      stack       the family layer's name: persona.family.name (an image older than W1334 step 5: persona.stack.name)
      stack_by    persona.family.by; "none" where persona.family is null (no family layer: W1334 §5.5.2 F2) — both
      maker_code  persona.serial_maker_code (before §5.5.2 F2: inside family / stack)
      model_key   persona.model_key (diagnostic: no label value in it) — both
      changes_n   the owner's applied changes: owner.json's owner.changes_n (an older image's: the persona's own, owner_of_dir)
    Version 1 (an older tree's omcid, before W1189): name, accept, rule as `by`, stack.name, serial.maker_code. Never the key (it
    covers the label values: D12 personal) nor a label value."""
    if not isinstance(pe, dict):
        return None
    st = pe.get("family") if isinstance(pe.get("family"), dict) else pe.get("stack") if isinstance(pe.get("stack"), dict) else {}
    nofam = "family" in pe and pe.get("family") is None   # (W1334 §5.5.2 F2: no family layer)
    if pe.get("v") == 2:
        base = pe.get("base") if isinstance(pe.get("base"), dict) else {}
        uns = cell_in_force(pe, "unsupported")
        rule = {"unsupported": uns} if uns is not False else {"accept": pe.get("accept")}   # (an older image: its own word)
        return dict({"v": 2, "name": pe.get("name"), "by": base.get("by"), "local": base.get("local"),
                     "stack": st.get("name"), "stack_by": "none" if nofam else st.get("by"),
                     "maker_code": pe.get("serial_maker_code") if "serial_maker_code" in pe else st.get("serial_maker_code"),
                     "model_key": pe.get("model_key"), "changes_n": (ow or {}).get("changes_n")}, **rule)
    return {"v": 1, "name": pe.get("name"), "accept": pe.get("accept"), "by": pe.get("rule"), "stack": st.get("name"),
            "maker_code": (pe.get("serial") or {}).get("maker_code")}


# W1334 part R3b: THE OWNER'S CUSTOM PROFILE in a replay (--profile-item LIST=ITEM): the section `config profile 'u_corpus'`,
# its base the replay's gpon.onu.persona (else auto) and gpon.onu.persona then naming it — the lists of the registry's
# gpon.@profile.* rows that hold items (gpon_keys.h; `label` and `base` are no list). profile_rebuild.py sets its rows so.
PROFILE_SECTION = "u_corpus"
PROFILE_LISTS = ("cell", "class", "attr", "answer", "policy", "fact")


def check_config_args(mode, keep, sets, unsets=(), items=()):
    """a usage problem (str) or None"""
    for it in items:
        lst, eq, v = it.partition("=")
        if not eq or lst not in PROFILE_LISTS or not v or "'" in v or "\n" in v:
            return "--profile-item wants LIST=ITEM, LIST one of %s, the item without a quote, not %r" % (
                ", ".join(PROFILE_LISTS), it)
    for k in unsets:
        if not re.match(r"^[A-Za-z0-9_]+$", k):
            return "--unset wants KEY (a gpon.onu option), not %r" % k
    if keep and mode != "identity":
        return "--keep needs --config identity (the other modes keep every recorded option)"
    for kv in sets:
        k, eq, _v = kv.partition("=")
        if not eq or not re.match(r"^[A-Za-z0-9_]+$", k):
            return "--set wants KEY=VALUE (a gpon.onu option), not %r" % kv
    for k in keep:
        if k in IDENTITY_KEYS or not re.match(r"^[A-Za-z0-9_]+$", k):
            return "--keep %r: an option name that is not an identity key (those are always kept)" % k
    return None


# the Service Map members that depend on WHEN the compile ran, not on what the session fed: dropped from OUT's service_map
SERVICE_MAP_VOLATILE = ("compiled_ms", "mib_gen", "pid", "updated_s")   # W1007: + the header (the writer's pid, the compile's second)


# TASKS #727 (W1136): a service's `traffic` is the run's frame counts (the tick's bridge-port reads every 10 s: whether one ran
# before the session ended, and what the chip state answered) — run-time evidence, not the OLT's provisioning: dropped too
SERVICE_VOLATILE = ("traffic",)
# W1444 CG: the service-level check's `since_s` is the CLOCK_MONOTONIC second it was armed (omcid_svc.c g_check_since_s) — the
# replaying host's uptime, a different number at every run (two runs of one commit: 405782 / 407322): dropped too
SERVICE_CHECK_VOLATILE = ("since_s",)


def service_map_view(doc):
    """the compared Service Map: omcid's document without its SERVICE_MAP_VOLATILE members, each service's SERVICE_VOLATILE
    ones and the service check's SERVICE_CHECK_VOLATILE ones; None stays None"""
    if not isinstance(doc, dict):
        return doc
    out = {k: v for k, v in doc.items() if k not in SERVICE_MAP_VOLATILE}
    if isinstance(out.get("service_check"), dict):
        out["service_check"] = {k: v for k, v in out["service_check"].items() if k not in SERVICE_CHECK_VOLATILE}
    if isinstance(out.get("services"), list):
        out["services"] = [{k: v for k, v in s.items() if k not in SERVICE_VOLATILE} if isinstance(s, dict) else s
                           for s in out["services"]]
    return out


def _tie_to_parent(ppid):
    """preexec_fn: SIGTERM this child when the process that started it dies (by any signal, SIGKILL included); a parent
    already gone before the prctl took effect ends the child at once"""
    def f():
        try:
            import ctypes, signal
            ctypes.CDLL("libc.so.6", use_errno=True).prctl(1, signal.SIGTERM, 0, 0, 0)     # PR_SET_PDEATHSIG = 1
        except Exception:
            pass
        if os.getppid() != ppid:
            os._exit(1)
    return f


def spawn_tied(argv, **kw):
    """subprocess.Popen whose child dies with this process (W991 §0: a killed corpus_gate.py left corpus_run.py finishing all
    39 sessions). Python's default SIGTERM action ends the child, whose own spawn_tied children then follow it."""
    return subprocess.Popen(argv, preexec_fn=_tie_to_parent(os.getpid()), **kw)


class Broken(Exception):
    pass


class NotRun(Exception):
    """the session's inputs cannot be replayed (not a probe failure): worker rc 3"""


def die(msg):
    print("corpus_run: BROKEN PROBE: %s" % msg, flush=True)
    sys.exit(2)


# ---------------------------------------------------------------------------------------------------------------- reports
def read(path):
    try:
        return open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        return ""


def docs_in(path, tool):
    """every omci-ng/1 document of `tool` in a pon_watch file: (line, document)"""
    out = []
    for i, l in enumerate(read(path).splitlines()):
        if l.startswith("{") and ('"tool":"%s"' % tool) in l[:120]:
            try:
                out.append((i + 1, json.loads(l)))
            except ValueError:
                pass
    return out


def tick_uptime(path):
    m = re.search(r"^# pon_watch snapshot \S+ tick=(\d+) uptime=([\d.]+)", read(path), re.M)
    return (int(m.group(1)), float(m.group(2))) if m else (None, None)


def build_file(d):
    for n in ("BUILD.scrubbed.txt", "BUILD.txt"):
        if os.path.isfile(os.path.join(d, n)):
            return os.path.join(d, n)
    b = sorted(glob.glob(os.path.join(d, "*BUILD*.txt")))
    return b[0] if b else None


def uci_show_value(v):
    """a value as `uci show` printed it between its outer quotes (uci_of: KEY='(.*)') -> what the unit holds: the ITEMS of a
    list, where `uci show` printed several quoted ('a' 'b' …), else the text unchanged (a quote inside one value is printed
    '\\'' and stays one value). TASKS #833: the ONE home of this rule (profile_roundtrip.py reads it from here)"""
    try:
        items = shlex.split("'%s'" % v)
    except ValueError:
        return v
    return items if len(items) > 1 else v


def uci_of(build_text, pkg):
    """{section: {option: value}} of a report's `uci show <pkg>` lines; a LIST option is its items (uci_show_value) — TASKS
    #833: kept as `uci show`'s printed line, it was written as ONE malformed `option` line, which libuci (UCI_FLAG_STRICT)
    refuses with the whole package ("too many arguments"): the replay ran with none of that file's options"""
    out = {}
    for l in build_text.splitlines():
        m = re.match(r"^%s\.([A-Za-z0-9_]+)\.([A-Za-z0-9_]+)='(.*)'$" % pkg, l)
        if m:
            out.setdefault(m.group(1), {})[m.group(2)] = uci_show_value(m.group(3))
    return out


def uci_put(m, path, section, option, value):
    """set one option of the NAMED section as the unit holds it: a scalar through the harness's uci_set (an `option` line); a
    list (uci_of's items) as `list` lines, every earlier `option` / `list` line of that name in the section removed first"""
    if not isinstance(value, list):
        m.uci_set(path, section, option, value)
        return
    if any("'" in it for it in value):
        raise Broken("the list option %s holds an item with a quote: not written as one UCI value" % option)
    keep, sec, start = [], None, None
    for l in read(path).split("\n"):
        h = re.match(r"^\s*config\s+\S+\s+['\"]?([^'\"\s]+)['\"]?\s*$", l)
        if h:
            sec = h.group(1)
            if sec == section:
                start = len(keep)
        elif sec == section and re.match(r"^\s*(?:option|list)\s+%s\s" % re.escape(option), l):
            continue
        keep.append(l)
    if start is None:
        raise Broken("no section %r in %s" % (section, path))
    keep[start + 1:start + 1] = ["\tlist %s '%s'" % (option, it) for it in value]
    open(path, "w").write("\n".join(keep))


# W1062: a RAW record (`omci_trace --raw`, and tools/corpus/pcap2rec.py's output from another ONT's capture): "seq clock_s
# up|down len 0xFLAGS <hex96>" (src/trace/rec_parse.c raw_line); a recording may hold text records, raw ones, or both
RAW_REC = re.compile(r"^(\d+) (\d+) (up|down) (\d+) 0x[0-9a-f]{2} ([0-9a-f]{96})(?: \[secret\])?$")


def raw_records(rec):
    """[(seq, t, dir, message type, class)] of every raw record of a recording"""
    out = []
    for l in read(rec).splitlines():
        m = RAW_REC.match(l)
        if m:
            b = bytes.fromhex(m.group(5)[:12])
            out.append((int(m.group(1)), int(m.group(2)), m.group(3), b[2], b[4] << 8 | b[5]))
    return out


def recording_resets(rec):
    """[(seq, t)] of every MIB reset request in a recording (text or raw records)"""
    out = []
    for l in read(rec).splitlines():
        m = re.match(r"^#(\d+) t=(\d+)s down OLT>ONU tci=0x[0-9a-f]+ MIB reset request", l)
        if m:
            out.append((int(m.group(1)), int(m.group(2))))
    out += [(s, t) for s, t, d, mt, cls in raw_records(rec) if d == "down" and mt & 0x1f == 15 and cls == 2]
    return sorted(out)


def recording_whole(rec):
    """the recording holds EVERY record since the ring was created: its records are #1..#N without a hole and the newest dump
    says N were written (omci_trace's header). Such a session is replayable from its first frame without a MIB reset: no OLT
    frame came before #1, so omcid's MIB was the template's, the state a MIB reset gives (W992: a CTC OLT that checks the LOID
    and deregisters never resets the MIB — 2026-10-24_daniil_friend_cn, 144 records, 0 skipped)"""
    t = read(rec)
    seqs = [int(m.group(1)) for m in re.finditer(r"^#(\d+) t=\d+s ", t, re.M)] + [r[0] for r in raw_records(rec)]
    hdr = re.findall(r"^# omci_trace: \d+ record\(s\) shown, (\d+) written since the ring was created", t, re.M)
    return bool(seqs and hdr and sorted(set(seqs)) == list(range(1, int(hdr[-1]) + 1)))


def bodiless_creates(rec, cut):
    """W1128: the TEXT Create requests of the cut whose record prints no attribute line - a recording made before W996 (the
    decoder prints a Create's set-by-create body since then): the only Creates whose body needs a MIB snapshot. [(seq, t)]"""
    out, cur = [], None
    for l in read(rec).splitlines():
        m = re.match(r"^#(\d+) t=(\d+)s ", l)
        if m:
            if cur:
                out.append(cur)
            cur = None
            if (re.match(r"^#\d+ t=\d+s down OLT>ONU \S+ Create request", l) and int(m.group(1)) >= cut["from_seq"] and
                    (cut["t_to"] is None or int(m.group(2)) <= cut["t_to"])):
                cur = (int(m.group(1)), int(m.group(2)))
        elif cur and re.match(r"^\s+attr \d+ ", l):
            cur = None
        elif not l.startswith(" "):
            if cur:
                out.append(cur)
            cur = None
    if cur:
        out.append(cur)
    return out


def recording_span(rec):
    seqs = sorted([(int(m.group(1)), int(m.group(2))) for m in re.finditer(r"^#(\d+) t=(\d+)s ", read(rec), re.M)] +
                  [(r[0], r[1]) for r in raw_records(rec)])
    return (seqs[0], seqs[-1]) if seqs else (None, None)


def serial_of(build_text, d=None):
    """W1095: the serial a session's unit registered with, as omcid would see it — its maker CODE only, never a value:
    {"code", "where" (uci | env | gserial | ploam | None), "factory_code" (gSerial's code; None = absent or masked whole),
    "how" (DATA / INFERENCE, why)}. omcid's order: uci gpon.onu.nSerial, else the env's nSerial, else gSerial (BUILD's `uci show
    gpon` and its env dump). A report without either (r517-r599) gives the code the driver held (`serial_number=` of gtcsng / the
    PLOAM ring in its snapshots), place unknown. Only the code chooses anything in omcid (its stack, TASKS #707)."""
    def code(rx):
        out = []
        for v in re.findall(rx, build_text or "", re.M):
            m = SERIAL_CODE.match(v)
            out.append(m.group(1).upper() if m else None)
        return out
    uci, env, gs = code(r"^gpon\.onu\.nSerial=(\S*)"), code(r"^nSerial=(\S*)"), code(r"^gSerial=(\S*)")
    fc = next((c for c in gs if c), None)
    r = {"code": None, "where": None, "factory_code": fc, "how": ""}
    for where, got in (("uci", uci), ("env", env)):
        if got:
            r["code"], r["where"] = got[0], where
            break
    if r["code"] is None and gs:
        r["code"], r["where"] = fc, "gserial"
        r["how"] = ("DATA: no nSerial in BUILD, gSerial %s: omcid registers the factory serial itself" % fc if fc else
                    "DATA: gSerial only, masked whole: no code")
        if fc is None:
            r["where"] = None
        return r
    if r["code"] is None and d:
        for f in sorted(glob.glob(os.path.join(d, "*.txt")))[:200]:
            if re.match(r"^\d+(\.scrubbed)?\.txt$", os.path.basename(f)) or "kernel" in os.path.basename(f):
                m = re.search(r"serial_number=([A-Za-z]{4})", read(f))
                if m:
                    r["code"], r["where"] = m.group(1).upper(), "ploam"
                    r["how"] = ("INFERENCE: BUILD shows no serial key (an older report); the driver's serial_number code %s, "
                                "taken as the serial in use (place unknown: fed as the env's nSerial)" % r["code"])
                    return r
        r["how"] = "no serial in the report: replayed without one"
        return r
    if r["code"] is None:
        r["how"] = "no serial in the report: replayed without one"
    else:
        r["how"] = "DATA: %s nSerial %s (gSerial %s)" % (r["where"], r["code"], fc or "not readable")
    return r


def serial_fixture(serial, texts=()):
    """W1095: the synthetic serial of a session -> ({uci onu option: value}, {env variable: value}); ({}, {}) for no code.
    Refuses (Broken) when a synthetic value occurs in one of the session's own texts: it would then be that unit's real serial."""
    if not serial or not serial.get("code"):
        return {}, {}
    use = serial["code"] + SERIAL_HEX_IN_USE
    uci, env = {}, {}
    if serial["where"] == "uci":
        uci["nSerial"] = use
    elif serial["where"] in ("env", "ploam"):
        env["nSerial"] = use
    if serial["where"] == "gserial":
        env["gSerial"] = use
    elif serial.get("factory_code"):
        env["gSerial"] = serial["factory_code"] + SERIAL_HEX_FACTORY
    for t in texts:
        for v in set(uci.values()) | set(env.values()):
            if t and v.lower() in t.lower():
                raise Broken("the synthetic serial %s occurs in the session's own files: pick another tail" % v[:4])
    return uci, env


def session_info(d, name):
    """everything the runner needs to know about one report directory (DATA, read from its files)"""
    info = {"session": name, "dir": d, "image": None, "image_why": None, "recording": None, "mib": None, "readbacks": [],
            "recipe_runs": [], "uci": {}, "rules_uci": {}, "template": None, "user_rules": [], "omcc_gem": None}
    b = build_file(d)
    bt = read(b) if b else ""
    m = re.search(r"^([0-9a-f]{32})  /(?:opt/lantiq/bin|usr/sbin)/omcid$", bt, re.M)
    md5 = m.group(1) if m else None
    info["omcid_md5"] = md5
    if md5 in IMAGES:
        info["image"], info["image_why"] = IMAGES[md5][0], "BUILD omcid md5 %s = %s's (commit %s)" % (md5, *IMAGES[md5])
    elif md5 in NOT_OURS:
        info["image_why"] = "BUILD omcid md5 %s = %s: not OUR omcid" % (md5, NOT_OURS[md5])
    else:
        info["image_why"] = "BUILD omcid md5 %s: no commit known to build it" % md5
    info["uci"] = {k: v for k, v in (uci_of(bt, "gpon").get("onu") or {}).items()
                   if not SKIP_UCI.search(k) and not any(x == "<blanked>" or "*" in x
                                                          for x in (v if isinstance(v, list) else [v]))}
    info["rules_uci"] = uci_of(bt, "omci_rules")
    info["serial"] = serial_of(bt, d)               # W1095: the maker code only
    lct = uci_of(bt, "network").get("lct") or {}
    info["lct_device"] = lct.get("device") or lct.get("ifname") or "lct0"     # the image's LCT netdev (our images: device)
    for n in ("run-omci_trace.scrubbed.txt", "run-omci_trace.txt", "omci_trace.log"):
        if os.path.isfile(os.path.join(d, n)):
            info["recording"] = os.path.join(d, n)
            break
    for n in ("run-mib.scrubbed.txt", "run-mib.txt", "mib.log"):
        if os.path.isfile(os.path.join(d, n)):
            info["mib"] = os.path.join(d, n)
            break
    ticks = sorted(f for f in glob.glob(os.path.join(d, "*.txt")) if re.match(r"^\d+(\.scrubbed)?\.txt$", os.path.basename(f)))
    for f in ticks:
        tick, up = tick_uptime(f)
        rdocs = docs_in(f, "recipe")
        for ln, doc in docs_in(f, "vlan_hw"):
            info["readbacks"].append({"file": f, "line": ln, "tick": tick, "uptime": up,
                                      "recipe_doc": bool(rdocs),       # the same snapshot's recipe.json: the runs it had seen
                                      "recipe_starts": [r.get("start_s") for _l, d in rdocs
                                                        for r in (d.get("recipe") or {}).get("runs") or []]})
            if info["omcc_gem"] is None:
                for g in (doc.get("vlan_hw") or {}).get("gem_ports") or []:
                    if g.get("is_omci"):
                        info["omcc_gem"] = g["id"]
        for _ln, doc in docs_in(f, "recipe"):
            for r in (doc.get("recipe") or {}).get("runs") or []:
                key = (r.get("start_s"), r.get("end_s"))
                if key not in [(x.get("start_s"), x.get("end_s")) for x in info["recipe_runs"]]:
                    info["recipe_runs"].append(r)
        for _ln, doc in docs_in(f, "omcid"):
            t = ((doc.get("omcid") or {}).get("mib") or {}).get("template")
            if t:
                info["template"] = t
        for _ln, doc in docs_in(f, "ngd_rules"):
            fl = (((doc.get("ngd_rules") or {}).get("load")) or {}).get("files") or []
            info["user_rules"] = [x for x in fl if x.get("origin") == "user"]
    # W1334 T37: the settings in force when the replayed exchange began (BUILD's, or the values the report records of a later
    # change); W1189's persona restore (a no-consent `uci show` drops gpon.onu.persona: omcid's persona — version 1:
    # persona.option, version 2: persona.base.option, a diagnostic member the scrub keeps; W1408: persona.json's line or an older
    # image's omcid.json, through status_check's one rule — names it; notjones r679) is part of it
    settings_in_force(info)
    return info


# W1189: a value that is a TEMPLATE FILE NAME (stock2's etc/mibs, or an owner's mib_file) is what the harness lays out in the box.
# Any other omcid.json mib.template — `persona:fgw6` (a device's own template from the persona library, r679), or however a later
# omcid names a library template — is chosen by OUR omcid itself from the library the box installs, never a file the harness
# copies (notjones r679: `--mib persona:fgw6` -> "MIB template …/etc/mibs/persona:fgw6 missing", a BROKEN PROBE)
TEMPLATE_FILE = re.compile(r"^[\w.-]+\.ini$")
HARNESS_DEFAULT_MIB = "data_1g_8q_us1280_ds512.ini"


def harness_template(info):
    """(the template the harness lays out, why) — the report's when it names a template file, else the harness's default"""
    t = info.get("template")
    if t and TEMPLATE_FILE.match(t):
        return t, "the report's omcid.json mib.template"
    if t:
        return HARNESS_DEFAULT_MIB, ("the harness's default: the report's template %r is no file of etc/mibs (our omcid takes a "
                                     "library device's template from the library itself)" % t)
    return HARNESS_DEFAULT_MIB, "the harness's default (the report names no template)"


def restore_persona(info, option):
    """W1189: put the owner's base choice back when the report's `uci show` lacks gpon.onu.persona and omcid's own document
    names it, not rejected — the configuration the unit ran; info['restored'] names it (the option, never a value of a
    credential or a label). `option`: the value omcid's documents give for the exchange's start (settings_in_force)"""
    if option and "persona" not in info["uci"] and re.match(r"^[a-z0-9_]{1,40}$", option):
        info["uci"]["persona"] = option
        info.setdefault("restored", []).append("persona")


# ---- W1334 part T37: THE SETTINGS IN FORCE WHEN THE REPLAYED EXCHANGE BEGAN. BUILD.txt (`uci show`) is written ONCE, ~60 s
# after the logger starts (pon_watch DEFER_START_S); an owner's Save & Apply after it — or between the exchange's start and it,
# when the exchange began first — is not in it (DATA, kytech 2026-11-14: the identity changed at 304 s, BUILD at ~99 s, the OLT's
# MIB reset at 559 s: the whole replayed provisioning ran under the NEW identity). The replay's settings are those in force when
# the exchange it replays began (plan(): the cut's MIB reset; a MIB-fed session: its MIB document's first Create / Set). What
# the report records of a change, and where (DATA: the logger's syslog.log and its omcid documents; never another reader):
#   WHEN and WHAT  syslog: unified_monitor's "SIGHUP: reloading gpon config" (a Save & Apply), omcid's "re-registered … (by X:
#                  OPTIONS)" / "Applied at once (by X): OPTIONS." and config_onu's "Settings omcid reads when it starts changed
#                  (OPTIONS)" / "Restart requested" / "omcid has no reload interface"; omcid.json's reregistrations.last and
#                  last_reload (exact seconds, options). A syslog line is placed in the window of the section it was read in
#                  (the lines under `# pon_watch tick=N uptime=S` arrived after the previous header, by S — DATA, kytech:
#                  omcid.json's 304 s is under the 307.25 header); the first section holds everything since the boot
#   THE VALUE      SETTINGS_VALUE_RX: config_onu prints the new identity texts and the serial's maker code; omcid.json gives
#                  persona's option (base.option) and, on an image that still read it, the retired switch mod_omcid (DATA,
#                  cfc03a9e omcid_config.c: a software version comes from uci only under mod_omcid "1"); omcid's Service Map
#                  gives a delivery option EMPTY when it compiled none of it and refused none (DATA, omng_intent.c: every
#                  non-empty group of uvlan / tvlan / mgmt_vlan is an entry or a refusal). Any other option: the fact only.
# A change the report records only as a FACT — or one whose time cannot be placed against the exchange's start — makes the session
# SETTINGS_APART: the replay runs BUILD's settings and corpus_gate / corpus_identity list it apart, never counted.
SETTINGS_APART = "settings changed, not recorded"
SETTINGS_KINDS = (("identity", set(IDENTITY_KEYS) | {"ident_pad", "mod_omcid"}),
                  ("persona", {"persona", "base", "cell", "class", "attr", "answer", "policy", "fact"}),
                  ("mode", {"uni_type", "veip_layout", "pon_slot", "ip_hosts", "mib_file", "omcc_version", "tm_option"}),
                  ("delivery", {"uvlan", "tvlan", "mgmt_vlan", "mc_vlan"}))
SETTINGS_TRIGGER_RX = (
    ("saved", re.compile(r"SIGHUP: reloading gpon config")),
    ("rereg", re.compile(r"\[omcid\] The ONU re-registered with the OLT in-process \(by ([^:)]+): ([^)]*)\)")),
    ("live", re.compile(r"\[omcid\] Applied at once \(by ([^)]+)\): ([^.]*)\.")),
    ("restart", re.compile(r"\[config_onu\] Settings omcid reads when it starts changed \(([^)]*)\): omcid restarted")),
    ("restart", re.compile(r"\[config_onu\] Restart requested")),
    ("unread", re.compile(r"\[config_onu\] omcid has no reload interface|\[vlan_injector\]: UCI Config changed")))
SETTINGS_VALUE_RX = (
    ("vendor_id", re.compile(r"\[config_onu\] Setting Vendor ID: (.*)$")),
    ("equipment_id", re.compile(r"\[config_onu\] Setting Equipment ID: (.*)$")),
    ("ont_version", re.compile(r"\[config_onu\] Anchoring ONT version in the U-Boot environment: (.*)$")),
    ("omcid_version", re.compile(r"\[config_onu\] Anchoring OMCI version in the U-Boot environment: (.*)$")),
    ("nSerial", re.compile(r"\[config_onu\] (?:Setting GPON SN: (.*)|Clearing GPON SN\.)$")))
SETTINGS_EMPTY_TEXT = ("(empty: omcid's default)", "(cleared)")
SETTINGS_EPISODE_S = 60       # one Save & Apply's lines: config_onu's, then omcid's reload, within a minute of the first
SETTINGS_PROFILE = SETTINGS_KINDS[1][1]
# the selftests' switch (corpus_gate / corpus_identity): "settings-at-build" = the start's settings again, "settings-boot-lines"
# = a boot line of config_onu read as a change — each must be caught
SETTINGS_MUTANT = ""


def settings_kind(opt):
    return next((k for k, s in SETTINGS_KINDS if opt in s or (k == "persona" and opt.startswith("u_"))), "other")


def syslog_of(d):
    for n in ("run-syslog.scrubbed.txt", "run-syslog.txt", "syslog.log"):
        if os.path.isfile(os.path.join(d, n)):
            return os.path.join(d, n)
    return None


def syslog_lines(path):
    """[(lo, hi, line)] — the uptime window each syslog line arrived in (see above); [] without a file"""
    out, prev, up = [], 0.0, None
    for l in read(path).splitlines() if path else []:
        m = re.match(r"^# pon_watch tick=\d+ uptime=([\d.]+)", l)
        if m:
            prev, up = (up if up is not None else 0.0), float(m.group(1))
            continue
        if up is not None:
            out.append((prev, up, l))
    return out


def build_time(d, sl):
    """(BUILD.txt's uptime, how): its header UTC placed by a snapshot's (UTC, uptime) pair when that lands in the first 15 minutes
    of the logger's run (a clock set later moves the snapshots' UTC, not BUILD's); else the run's start + DEFER_START_S, said"""
    b = build_file(d)
    m = re.search(r"^# pon_watch build info (\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ)", read(b), re.M) if b else None
    t0 = next((float(x.group(1)) for x in [re.match(r"^# pon_watch tick=0 uptime=([\d.]+)", l)
                                            for l in read(sl).splitlines()[:5]] if x), None) if sl else None
    if not m:
        return None, "no BUILD time"
    import datetime
    def utc(s):
        return datetime.datetime.strptime(s, "%Y-%m-%dT%H:%M:%SZ")
    cands = []
    for f in glob.glob(os.path.join(d, "*.txt")):
        if re.match(r"^\d+(\.scrubbed)?\.txt$", os.path.basename(f)):
            mm = re.search(r"^# pon_watch snapshot (\S+Z) tick=(\d+) uptime=([\d.]+)", read(f)[:4000], re.M)
            if mm:
                if mm.group(2) == "0" and t0 is None:
                    t0 = float(mm.group(3))
                cands.append(float(mm.group(3)) + (utc(m.group(1)) - utc(mm.group(1))).total_seconds())
    if t0 is None:
        return None, "the logger's start is not in the report"
    ok = [c for c in cands if t0 - 5 <= c <= t0 + 900]
    if ok:
        return round(min(ok, key=lambda c: abs(c - t0 - 60)), 1), "BUILD's clock, placed by a snapshot's"
    return round(t0 + 60, 1), "the logger's start + 60 s (BUILD's clock places it nowhere near: a clock set between)"


def exchange_start(info, p):
    """(uptime, why) of the start of the exchange the replay feeds"""
    if p.get("feed") == "recording":
        return float(p["cut"]["t_from"]), "the cut's start"
    if p.get("feed") == "mib":
        upto = (p.get("readback") or {}).get("uptime")
        docs = {b: v for b, v in mib_docs(info).items() if upto is None or b <= upto}
        if docs:
            mib = json.loads(docs[max(docs)][1])["mib"]
            ts = [h["t"] for e in mib.get("mes") or [] for h in e.get("history") or []
                  if h.get("type") in ("Create", "Set") and isinstance(h.get("t"), (int, float))]
            if ts:
                return float(min(ts)), "the MIB document's first Create / Set"
    return None, "no exchange start"


def settings_docs(d):
    """[(uptime, omcid document's `omcid`, its persona (status_check's one reader, W1408), Service Map document)] per tick file,
    in uptime order"""
    out = []
    for f in glob.glob(os.path.join(d, "*.txt")):
        if re.match(r"^\d+(\.scrubbed)?\.txt$", os.path.basename(f)):
            _t, up = tick_uptime(f)
            od = [doc for _l, doc in docs_in(f, "omcid")]
            om = next((doc["omcid"] for doc in reversed(od) if isinstance(doc.get("omcid"), dict)), None)
            pe = next((x for doc in reversed(od) for x in [_status_check().persona_of_doc(doc)] if isinstance(x, dict)), None)
            sm = [doc for _l, doc in docs_in(f, "service_map")]
            if up is not None and (om or pe or sm):
                out.append((up, om, pe, sm[-1] if sm else None))
    return sorted(out, key=lambda x: x[0])


def settings_episodes(info, sl):
    """every Save & Apply (or omcid reload) the report records after the boot: [{lo, hi, exact, options, values, cycles,
    unknown}] — options NAMED, values only where the report prints them (never logged by this tool)"""
    eps, cur = [], None
    for lo, hi, l in syslog_lines(sl):
        k, mm = next(((k, rx.search(l)) for k, rx in SETTINGS_TRIGGER_RX if rx.search(l)), (None, None))
        vk, vm = next(((k, rx.search(l)) for k, rx in SETTINGS_VALUE_RX if rx.search(l)), (None, None))
        if k is None and vk is None:
            continue
        opts = []
        if k in ("rereg", "live"):
            opts = [x.strip() for x in mm.group(2).split(",") if x.strip() not in ("", "-")]
            if k == "rereg" and not opts:          # (by luci / olt-fw-activate: the line cycled, no setting)
                continue
        elif k == "restart" and mm.groups():
            opts = [x.strip() for x in mm.group(1).split(",") if x.strip()]
        if k is not None and (k == "saved" or cur is None or lo - cur["hi"] > SETTINGS_EPISODE_S):
            cur = {"lo": lo, "hi": hi, "exact": None, "options": [], "values": {}, "cycles": False, "unknown": False}
            eps.append(cur)
        if cur is None or (k is None and lo - cur["hi"] > SETTINGS_EPISODE_S):
            if SETTINGS_MUTANT == "settings-boot-lines" and vk:
                cur = {"lo": lo, "hi": hi, "exact": None, "options": [], "values": {}, "cycles": False, "unknown": False}
                eps.append(cur)
            else:
                continue                            # config_onu's boot lines: the boot's own values, BUILD has them
        cur["hi"] = max(cur["hi"], hi)
        cur["options"] += [o for o in opts if o not in cur["options"]]
        cur["cycles"] = cur["cycles"] or k in ("rereg", "restart")
        cur["unknown"] = cur["unknown"] or k == "unread"
        if vk:
            v = vm.group(1) if vm.groups() and vm.group(1) is not None else ""
            v = v[:-1] if v.endswith(".") else v
            cur["values"][vk] = "" if v in SETTINGS_EMPTY_TEXT else v
            if vk not in cur["options"]:
                cur["options"].append(vk)
    return eps


def settings_in_force(info, mutant=None):
    """info['uci'] / info['serial'] made the settings in force when the replayed exchange began (W1334 T37), and the record
    info['settings'] (option NAMES, kinds and times — never a value): state unchanged / changed (the values the report
    records applied) / SETTINGS_APART (BUILD's settings replayed; corpus_gate and corpus_identity list the session apart)"""
    d = info["dir"]
    mutant = SETTINGS_MUTANT if mutant is None else mutant
    sl = syslog_of(d)
    tb, tb_how = build_time(d, sl)
    p = plan(info, "auto")
    tx, tx_how = exchange_start(info, p)
    trb = (p.get("readback") or {}).get("uptime") or (p.get("cut") or {}).get("t_to")
    docs = settings_docs(d)
    eps = settings_episodes(info, sl)
    # an image whose omcid names what each reload changed (omcid.json last_reload / interface, r660 on): a Save & Apply it names
    # nothing in changed nothing it reads (DATA, micallan 10-27: two saves, last_reload live [], not re-registered)
    named = any(om and ("last_reload" in om or "interface" in om) for _u, om, _pe, _s in docs)
    for _u, om, _pe, _s in docs:     # omcid's own record of its reloads: exact seconds, the options it named
        for key in ("reregistrations", "last_reload"):
            r = ((om or {}).get(key) or {})
            r = (r.get("last") or {}) if key == "reregistrations" else r
            if not isinstance(r.get("mono_s"), (int, float)):
                continue
            t = float(r["mono_s"])
            opts = [o for o in (r.get("reasons") if key == "reregistrations" else r.get("live")) or [] if o not in ("", "-")]
            ep = next((e for e in eps if e["lo"] - 1 <= t <= e["hi"] + 1), None)
            if ep is None:
                if not opts:
                    continue
                ep = {"lo": t, "hi": t, "exact": None, "options": [], "values": {}, "cycles": False, "unknown": False}
                eps.append(ep)
            ep["exact"] = t if ep["exact"] is None else min(ep["exact"], t)
            ep["options"] += [o for o in opts if o not in ep["options"]]
            ep["cycles"] = ep["cycles"] or key == "reregistrations" or bool(r.get("reregistered"))
    eps = sorted((e for e in eps if e["options"] or e["unknown"] or not named), key=lambda e: e["lo"])
    for e in eps:
        if e["unknown"] or not e["options"]:
            e["options"].append("(not named)")
    resets = [t for _s, t in recording_resets(info["recording"])] if info.get("recording") else []

    def at(e):
        return (e["exact"], e["exact"]) if e["exact"] is not None else (e["lo"], e["hi"])

    def where(e):
        """before (BUILD and the exchange's start both have it) · between (BUILD has it and the start not, or the reverse) ·
        during (after both, by the read-back) · after · unplaced (its window holds a boundary)"""
        lo, hi = at(e)
        if tx is None or tb is None:
            return "unplaced"
        if lo < tx < hi and e["cycles"] and not [t for t in resets if tx < t <= hi]:
            lo = hi = tx    # a line cycle is answered by the OLT's MIB reset; none later than the cut's: it caused it (INFERENCE)
        first, last = min(tb, tx), max(tb, tx)
        if hi <= first:
            return "before"
        if lo >= first and hi <= last:
            return "between"
        if lo >= last:
            return "after" if trb is not None and lo > trb else "during"
        return "unplaced"

    def after(i, o):
        """the documents that show option o as episode i left it: from the episode to the next one naming o"""
        t0 = at(eps[i])[1]
        same = SETTINGS_PROFILE if o in SETTINGS_PROFILE else {o}
        t1 = next((at(x)[0] for x in eps[i + 1:] if same & set(x["options"])), None)
        return [x for x in docs if x[0] >= t0 and (t1 is None or x[0] < t1)]

    uci, serial = dict(info["uci"]), info.get("serial")
    applied, apart, during, kinds, persona = [], [], [], set(), False
    for i, e in enumerate(eps):
        w = where(e)
        if w in ("before", "after"):
            continue
        if w == "during":
            during += [o for o in e["options"] if o not in during]
            continue
        if mutant == "settings-at-build":
            continue
        for o in e["options"]:
            kinds.add(settings_kind(o))
            val = None
            if w == "between" and tb <= tx:     # BUILD older than the start: the change's NEW value is the start's
                val = settings_value(o, e, after(i, o))
            if val is None:                     # (BUILD later than the start: the OLD value is in no record)
                apart += [o] if o not in apart else []
                continue
            if o == "nSerial":
                serial = serial_now(info, val)
            elif o == "persona":
                persona = val
            else:
                uci[o] = val
            applied += [o] if o not in applied else []
    rec = {"build_s": tb, "build_how": tb_how, "exchange_s": tx, "exchange_how": tx_how, "applied": sorted(applied),
           "not_recorded": sorted(apart), "kinds": sorted(kinds), "during": sorted(during)}
    rec["state"] = SETTINGS_APART if apart else ("changed" if applied else "unchanged")
    if not apart:
        info["uci"], info["serial"] = uci, serial
    if persona is not False and not apart:
        if persona:
            info["uci"]["persona"] = persona
        else:
            info["uci"].pop("persona", None)
    else:
        # W1189: a no-consent `uci show` drops gpon.onu.persona — omcid's documents name the option (the last that names one)
        restore_persona(info, next((v for _u, _om, pe, _s in reversed(docs) for v in [persona_option(pe)] if v), None))
    info["settings"] = rec
    return rec


def settings_value(o, e, later):
    """the value option `o` took in episode e, where the report records it (see SETTINGS_VALUE_RX above) — None = the fact only
    ('' = the option empty / removed)"""
    if o in e["values"]:
        v = e["values"][o]
        if o == "nSerial":
            return v if v == "" or SERIAL_CODE.match(v) else None
        return None if (v == "<blanked>" or "*" in v or re.search(r"<[^>]*>|\[masked", v)) else v
    if o == "persona":
        return next((("" if v is None else v) for _u, _om, pe, _s in later for v in [persona_option(pe)] if v is not False),
                    None)
    if o == "mod_omcid":       # (an image older than W1189: omcid_config.c gave a software version from uci only under "1")
        src = next(((om.get("identity") or {}).get("sources") for _u, om, _pe, _s in later
                    if om and isinstance((om.get("identity") or {}).get("sources"), dict)), None)
        return "1" if src and "uci" in (src.get("sw_version") or []) else None
    if settings_kind(o) == "delivery":
        t = at_s(e)
        return next((v for _u, _om, _pe, sm in later if sm and (sm.get("compiled_ms") or 0) / 1000.0 >= t
                     for v in [delivery_empty(sm, o)] if v is not None), None)
    return None


def at_s(e):
    return e["exact"] if e["exact"] is not None else e["hi"]


def settings_fixture(root, case):
    """W1334 T37: a synthetic report directory for the selftests (corpus_gate / corpus_identity): the logger started at 30 s, BUILD.txt at 90 s (vendor ALCL, serial
    ALCL, equipment G0 — invented, no unit's), the OLT's MIB reset at 400 s (case `unchanged`: at 25 s, before the logger
    started — the boot's own config_onu lines then share the first section's window with it), and per case
    the syslog of an owner's Save & Apply at ~300 s: `recorded` prints the new identity (config_onu's own lines), `fact` names
    only an option whose value no line prints, `unchanged` holds the boot's own lines alone"""
    d = os.path.join(root, case)
    os.makedirs(d)
    t_x = 25 if case == "unchanged" else 400
    open(os.path.join(d, "BUILD.txt"), "w").write(
        "# pon_watch build info 2026-01-01T00:01:00Z\ngpon.onu=onu\ngpon.onu.vendor_id='ALCL'\ngpon.onu.equipment_id='G0'\n"
        "gpon.onu.nSerial='ALCL********'\n")
    for tick, up, utc in ((0, 30.0, "2026-01-01T00:00:00Z"), (100, 530.0, "2026-01-01T00:08:20Z")):
        om = {"version": 1, "reregistrations": {"count": 1 if tick else 0,
                                                "last": {"mono_s": 304, "by": "config_onu", "reasons": (
                                                    ["vendor_id", "equipment_id", "nSerial"] if case == "recorded" else
                                                    ["omcid_version2"])} if tick and case != "unchanged" else None},
              "last_reload": None, "interface": {"reload": 1}}
        open(os.path.join(d, "%04d.txt" % tick), "w").write(
            "# pon_watch snapshot %s tick=%d uptime=%.2f\n===== omci-ng omcid.json (tool omcid) =====\n%s\n" % (
                utc, tick, up, json.dumps({"schema": "omci-ng/1", "tool": "omcid", "omcid": om}, separators=(",", ":"))))
    boot = ("Thu Jan  1 00:00:01 2026 user.notice syslog: [config_onu] Setting GPON SN: ALCL********.\n"
            "Thu Jan  1 00:00:01 2026 user.notice syslog: [config_onu] Setting Vendor ID: ALCL.\n")
    save = {"recorded": "x daemon.notice unified_monitor[9]: [unified_monitor] SIGHUP: reloading gpon config\n"
                        "x user.notice syslog: [config_onu] Setting GPON SN: ZTEG********.\n"
                        "x user.notice syslog: [config_onu] Setting Vendor ID: ZTEG.\n"
                        "x user.notice syslog: [config_onu] Setting Equipment ID: F601.\n"
                        "x daemon.info omcid[7]: [omcid] The ONU re-registered with the OLT in-process (by config_onu: vendor_id, "
                        "equipment_id, nSerial): the PON line was switched off and on\n",
            "fact": "x daemon.notice unified_monitor[9]: [unified_monitor] SIGHUP: reloading gpon config\n"
                    "x daemon.info omcid[7]: [omcid] The ONU re-registered with the OLT in-process (by config_onu: "
                    "omcid_version2): the PON line was switched off and on\n",
            "unchanged": ""}[case]
    open(os.path.join(d, "run-syslog.txt"), "w").write("# pon_watch tick=0 uptime=30.00\n" + boot +
                                                        "# pon_watch tick=50 uptime=280.00\n" +
                                                        "# pon_watch tick=55 uptime=305.00\n" + save +
                                                        "# pon_watch tick=60 uptime=330.00\n")
    open(os.path.join(d, "run-omci_trace.txt"), "w").write(
        "#1 t=%ds down OLT>ONU tci=0x0001 MIB reset request class 2 (ONT data) inst 0x0000\n" % t_x)
    return d


def persona_option(pe):
    """the persona's option in force (version 2: base.option, version 1: option): its value, None = not set, False = no such
    member"""
    if not isinstance(pe, dict):
        return False
    o = (pe.get("base") or {}).get("option") if isinstance(pe.get("base"), dict) else pe.get("option")
    if not isinstance(o, dict):
        return False
    return o["value"] if isinstance(o.get("value"), str) and o["value"] and not o.get("rejected") else None


def delivery_empty(sm, opt):
    """'' when omcid's Service Map (compiled) holds nothing of delivery option `opt` and refused nothing of it, else None"""
    loc = (sm or {}).get("local")
    if not isinstance(loc, dict) or not (sm or {}).get("compiled_ms"):
        return None
    if any(r.get("option") == opt for r in loc.get("refused") or []):
        return None
    held = {"uvlan": loc.get("untag"), "tvlan": loc.get("tvlan"), "mgmt_vlan": loc.get("mgmt_vid"),
            "mc_vlan": loc.get("tv")}.get(opt, True)
    return "" if not held else None


def serial_now(info, val):
    """the serial record after config_onu set (a maker code + mask) or cleared ('') gpon.onu.nSerial"""
    bt = read(build_file(info["dir"])) if build_file(info["dir"]) else ""
    bt = "\n".join(l for l in bt.splitlines() if not l.startswith("gpon.onu.nSerial="))
    m = SERIAL_CODE.match(val or "")
    if m:
        bt += "\ngpon.onu.nSerial='%s'" % val
    r = serial_of(bt, info["dir"])
    r["how"] = "DATA: the report's syslog: config_onu %s the GPON serial after BUILD — %s" % (
        "set" if m else "cleared", r["how"])
    return r


def inventory(corpus, household):
    out = []
    for d in sorted(glob.glob(os.path.join(corpus, "*"))):
        if os.path.isdir(d):
            i = session_info(d, os.path.basename(d))
            if i["recording"] or i["mib"]:
                out.append(i)
    for d in household or []:
        i = session_info(d, "household:" + os.path.basename(os.path.normpath(d)))
        if i["recording"] or i["mib"]:
            out.append(i)
    return out


def plan(info, recipe_mode):
    """the feed, the read-back to calibrate against and the recipe mode of a session (DATA from its files; the reasons kept)"""
    p = {"feed": None, "why": None, "cut": None, "readback": None, "recipe": None, "cli": []}
    rb = info["readbacks"][-1] if info["readbacks"] else None
    rec = info["recording"]
    resets = recording_resets(rec) if rec else []
    upto = rb["uptime"] if rb else None
    early = None
    if rb and resets and not info["mib"] and rb["uptime"] < resets[0][1]:
        # W1128: the only read-back predates every MIB reset the recording holds and there is no MIB snapshot (jpatriarca
        # 11-05: tick 0 at 30 s, the OLT's provisioning from 67 s on, a reset loop): it shows the module before any of these
        # provisionings, so it calibrates none of them — the feed is the recording from its LAST MIB reset to its end
        early = ("the only read-back (tick %s, %.0f s) predates the recording's first MIB reset (#%d t=%ds): it shows the "
                 "module before this provisioning" % (rb["tick"], rb["uptime"], resets[0][0], resets[0][1]))
        rb, upto = None, None
    last = [r for r in resets if upto is None or r[1] <= upto]
    if rec and last:
        p["feed"], p["cut"] = "recording", {"from_seq": last[-1][0], "t_from": last[-1][1], "t_to": upto}
        p["why"] = "the recording holds the last MIB reset before the read-back (#%d t=%ds)" % last[-1]
    elif info["mib"]:
        p["feed"] = "mib"
        p["why"] = ("the recording holds no MIB reset before the read-back" if rec else "no recording") + \
            ": the session rebuilt from the MIB snapshot's per-ME history (mib2rec.py)"
    elif rec and not resets and recording_whole(rec):
        first, _ = recording_span(rec)
        p["feed"], p["cut"] = "recording", {"from_seq": first[0], "t_from": first[1], "t_to": upto}
        p["why"] = ("the recording holds no MIB reset but every record since the ring was created (#%d t=%ds on), and there "
                    "is no MIB snapshot" % first)
    else:
        p["feed"], p["why"] = None, "neither a recording with a MIB reset nor a MIB snapshot"
    p["readback"] = rb
    if early:
        p["readback_refused"] = early
        p["why"] = "the recording from its last MIB reset (#%d t=%ds) to its end: %s" % (last[-1][0], last[-1][1], early)
    if rb and p["feed"] == "mib":
        built = sorted(mib_docs(info))
        if built and rb["uptime"] < built[0]:
            p["readback"], p["readback_refused"] = None, (
                "the only read-back (tick %s, %.0f s) predates every MIB document (first built %.0f s): it shows the module "
                "before this provisioning" % (rb["tick"], rb["uptime"], built[0]))
    runs = [r for r in info["recipe_runs"] if p["cut"] is None or
            (r.get("start_s") is not None and r["start_s"] >= p["cut"]["t_from"] and (upto is None or r["end_s"] <= upto))]
    # live by default: the unit's recipe.json names an injected OMCI message only as "rmr (N bytes)", so its writes cannot be
    # replayed whole (W961 §3.3: Wacke's runs create ME 171 65533 that way); the recorded writes CHECK the live run instead
    p["recipe"] = "live" if recipe_mode == "auto" else recipe_mode
    p["recipe_runs"] = runs
    # a read-back taken BEFORE the session's first recipe run shows the OLT's provisioning alone (Wacke hostdown 10-26: tick 0 at
    # 30 s, the recipe ran later): the recipe is left out, so the end state is the one that read-back saw
    seen = [x for x in (rb or {}).get("recipe_starts") or [] if x is not None and p["cut"] and x >= p["cut"]["t_from"]]
    if recipe_mode == "auto" and rb and rb.get("recipe_doc") and p["cut"] and not seen:
        p["recipe"], p["recipe_why"] = "off", ("the read-back's own recipe.json (tick %s, %.0f s) holds no run of this session: "
                                               "the unit had not run the recipe yet" % (rb["tick"], rb["uptime"]))
    elif recipe_mode == "auto" and rb and not rb.get("recipe_doc") and info.get("image") and info["image"] not in START_OF:
        # an in-process recipe (r660 on) writes recipe.json at its first run's end: a slow tick without one was taken before
        # that (Wacke hostdown 10-26: tick 0 at 30 s, its syslog's "Proceeding" 3 min later)
        p["recipe"], p["recipe_why"] = "off", ("the read-back's snapshot (tick %s, %.0f s) holds no recipe.json: the unit's "
                                               "in-process recipe had not finished a run yet" % (rb["tick"], rb["uptime"]))
    return p


# ---------------------------------------------------------------------------------------------------------------- prepare
def big_of(repo):
    """the checkout holding openwrt-build/ (the toolchain the omcid build needs): the repository itself, or — a git worktree
    has none (W1064: `prepare --repo <worktree>` handed make a BIG without a toolchain and the build failed) — the main
    checkout, the parent of git's common dir (the rule of omci-utils-ng/Makefile's own BIG)"""
    if os.path.isdir(os.path.join(repo, "openwrt-build", "openwrt")):
        return repo
    r = subprocess.run(["git", "-C", repo, "rev-parse", "--path-format=absolute", "--git-common-dir"], capture_output=True,
                       text=True)
    common = r.stdout.strip()
    return os.path.dirname(common) if r.returncode == 0 and common else repo


def image_tree(repo):
    """the OpenWrt tree whose gpon packages the image ships (its /etc/config/gpon, its MIB templates): $CORPUS_OWRT — a worktree
    of that tree whose payload is under test — else the main checkout's openwrt-build/openwrt (big_of). W1284: the box's
    templates are the IMAGE's, not stock2's copies (they differ since TASKS #690: the OLT-G line)"""
    return os.environ.get("CORPUS_OWRT") or os.path.join(big_of(repo), "openwrt-build", "openwrt")


def worktree_changes(repo):
    """the omci-utils-ng paths whose working-tree state is not the commit's (git status: modified, added, untracked)"""
    r = subprocess.run(["git", "-C", repo, "status", "--porcelain", "--untracked-files=all", "--", "omci-utils-ng"],
                       capture_output=True, text=True)
    return [l[3:] for l in r.stdout.splitlines() if l.strip()]


def prepare(a):
    """W1334 T12: `head` is the COMMIT (git archive) — an uncommitted edit is NOT in the build, and the prepare says so loudly
    when the working tree differs; `--worktree` builds the working tree instead (tracked + untracked files, as git sees them),
    its COMMIT marked `+worktree` so no golden is ever pinned from it (corpus_gate.py pin-* refuse it). Three coders in a row
    copied a working tree by hand to replay an uncommitted change: the runner offers it, and marks it."""
    repo = a.repo
    labs = a.labels.split(",")
    for lab in labs:
        commit = {v[0]: v[1] for v in IMAGES.values()}.get(lab) or ("HEAD" if lab == HEAD_LABEL else None)
        if not commit:
            die("no commit for image %s" % lab)
        t = os.path.join(a.trees, lab)
        top = os.path.join(t, "omci-utils-ng")
        rev = subprocess.run(["git", "-C", repo, "rev-parse", "--short", commit], capture_output=True, text=True).stdout.strip()
        if a.worktree and os.path.isdir(t):
            shutil.rmtree(t)                 # a working tree is never kept: it moves under the build
        if os.path.isdir(top):
            was = read(os.path.join(t, "COMMIT")).strip() if os.path.isfile(os.path.join(t, "COMMIT")) else "?"
            if lab == HEAD_LABEL and was != rev:
                print("corpus_run prepare: NOTE: %s is KEPT as it was prepared (%s); HEAD is %s now — remove it to rebuild"
                      % (t, was, rev))
        elif a.worktree:
            files = subprocess.run(["git", "-C", repo, "ls-files", "-co", "--exclude-standard", "-z", "--", "omci-utils-ng"],
                                   capture_output=True, text=True, check=True).stdout.split("\0")
            for f in [x for x in files if x and os.path.isfile(os.path.join(repo, x))]:
                os.makedirs(os.path.join(t, os.path.dirname(f)), exist_ok=True)
                shutil.copy2(os.path.join(repo, f), os.path.join(t, f))
            ch = worktree_changes(repo)
            open(os.path.join(t, "COMMIT"), "w").write("%s+worktree\n" % rev)
            print("corpus_run prepare: head = the WORKING TREE of %s (%s + %d changed file(s)); a run of it pins no golden"
                  % (repo, rev, len(ch)))
        else:
            os.makedirs(t, exist_ok=True)
            subprocess.run("git -C %s archive %s omci-utils-ng | tar -x -C %s" % (repo, commit, t), shell=True, check=True)
            # W995: the commit the tree IS (HEAD resolved when it was archived), for the goldens a run pins
            open(os.path.join(t, "COMMIT"), "w").write(rev + "\n")
            ch = worktree_changes(repo) if lab == HEAD_LABEL else []
            if ch:
                print("corpus_run prepare: NOTE: head = the COMMIT %s; %d file(s) of omci-utils-ng differ in the working tree "
                      "and are NOT in this build (%s%s) — prepare --worktree builds the working tree" % (
                          rev, len(ch), ", ".join(ch[:4]), ", …" if len(ch) > 4 else ""))
        core = os.path.join(top, "tools", "omcid_exec_diff", "omcidev_core.h")
        if "THE CHIP STATE (W961" not in read(core):
            r = subprocess.run(["patch", "-s", core, os.path.join(HERE, "chip_state.patch.txt")])
            if r.returncode != 0:
                die("%s: the chip-state patch does not apply" % lab)
        r = subprocess.run(["make", "-C", top, "-j4", "BIG=" + big_of(repo), "omcid-xdiff-bin"], stdout=subprocess.DEVNULL,
                           stderr=subprocess.STDOUT)
        if r.returncode != 0:
            die("%s: make omcid-xdiff-bin failed" % lab)
        mk = read(os.path.join(top, "Makefile"))
        m = re.search(r"^PURE_SRC\s*:=((?:.*\\\n)*.*)$", mk, re.M)
        pure = m.group(1).replace("\\\n", " ").split() if m else []
        cmd = ["gcc", "-std=gnu11", "-O1", "-w", "-Ilib", "-Irt", "-Isrc/vlan_hw", "-Isrc/qos_hw", "-Isrc/common",
               "-Isrc/omci_ngd", "-o", os.path.join(t, "vh_host"), os.path.join(HERE, "vh_host.c"), "src/vlan_hw/vh.c",
               "src/qos_hw/qh.c", "src/omci_ngd/ngd_live.c", "src/common/omng_status.c"] + pure
        r = subprocess.run(cmd, cwd=top)
        if r.returncode != 0:
            die("%s: vh_host did not build" % lab)
        print("prepared %s (%s): %s" % (lab, commit, t))
    return 0


# ---------------------------------------------------------------------------------------------------------------- the worker
def load_harness(tree):
    path = os.path.join(tree, "omci-utils-ng", "tools", "omcid_exec_diff", "omcid_exec_diff.py")
    if not os.path.isfile(path):
        raise Broken("no harness %s" % path)
    spec = importlib.util.spec_from_file_location("oxd", path)
    m = importlib.util.module_from_spec(spec)
    sys.modules["oxd"] = m
    spec.loader.exec_module(m)
    return m


def harness_args(m, argv):
    """the harness's own parser defaults + argv (main() builds the parser; its parse_args is caught)"""
    class _Cap(Exception):
        pass
    orig = argparse.ArgumentParser.parse_args

    def cap(self, args=None, namespace=None):
        raise _Cap(orig(self, args, namespace))
    argparse.ArgumentParser.parse_args = cap
    old = sys.argv
    sys.argv = ["omcid_exec_diff.py"] + argv
    try:
        m.main()
    except _Cap as e:
        return e.args[0]
    finally:
        argparse.ArgumentParser.parse_args = orig
        sys.argv = old
    raise Broken("the harness's main() returned before parsing its arguments")


def mib_docs(info):
    """{built_s: ((tick, uptime), line)} — every complete MIB document of the report (run-mib + every tick file's). The run-mib
    file alone lacks the documents pon_watch wrote after change.log filled (MEO: run-mib holds built_s 173 and 962, the
    read-back's session began at 12448)"""
    docs = {}
    files = ([info["mib"]] if info.get("mib") else []) + sorted(
        f for f in glob.glob(os.path.join(info["dir"], "*.txt")) if re.match(r"^\d+(\.scrubbed)?\.txt$", os.path.basename(f)))
    for f in files:
        tick = None
        for l in read(f).splitlines():
            m = re.match(r"^# pon_watch (?:snapshot \S+ )?tick=(\d+) uptime=([\d.]+)", l)
            if m:
                tick = (m.group(1), m.group(2))
                continue
            if l.startswith("{") and re.search(r'"tool": *"mib"', l[:80]):
                try:
                    j = json.loads(l)["mib"]
                except (ValueError, KeyError):
                    continue
                b = float(j.get("built_s") or 0)
                if j.get("complete") and b not in docs:
                    docs[b] = (tick or ("0", str(b)), l)
    return docs


def snapshot_file(info, dst, upto=None):
    """the MIB documents built at or before `upto` (all when None), oldest first, each after a `# pon_watch tick=` line
    (omci_encode.load_snapshots positions a document by its build time on the recording's clock; mib2rec reads the LAST one)"""
    docs = {b: v for b, v in mib_docs(info).items() if upto is None or b <= upto}
    with open(dst, "w") as o:
        for b in sorted(docs):
            (t, u), l = docs[b]
            o.write("# pon_watch tick=%s uptime=%s\n%s\n" % (t, u, l))
    return len(docs)


_TRACE_NAMES = None


def trace_attr_names():
    """every attribute NAME omci_trace's decoder prints (src/trace/trace_dec.c + trace_sbc.h: `{ size, kind, "name" }`)"""
    global _TRACE_NAMES
    if _TRACE_NAMES is None:
        names = set()
        for f in ("trace_dec.c", "trace_sbc.h"):
            p = os.path.join(HERE, "..", "..", "src", "trace", f)
            if os.path.isfile(p):
                names.update(re.findall(r'\{\s*\d+,\s*TRC_\w+,\s*"([^"]+)"\s*\}', read(p)))
        _TRACE_NAMES = names
    return _TRACE_NAMES


def restore_masked_name(line):
    """W1127: tester_report.py masks a credential's text wherever it occurs, so a credential that is a common word also masks it
    inside a G.988 attribute NAME (kytech 2026-11-05: `attr 12 <credential> P-bit assumption` for "Default P-bit assumption"),
    and the encoder's round trip then refuses the whole session. The NAME is the decoder's own public text: restored when
    exactly one decoder name matches with each `<credential>` standing for one word. A masked VALUE is never touched.
    -> (line, restored?)"""
    m = re.match(r"^(\s*attr \d+ )(.*<credential>.*?)( = .*)$", line)
    if not m:
        return line, False
    rx = re.compile("^" + re.escape(m.group(2)).replace(re.escape("<credential>"), r"[A-Za-z0-9_-]+") + "$")
    hit = sorted(n for n in trace_attr_names() if rx.match(n))
    if len(hit) != 1:
        return line, False
    return m.group(1) + hit[0] + m.group(3), True


def cut_recording(src, dst, from_seq, t_to, restored=None):
    """the records #from_seq.. up to uptime t_to (a text record's attribute lines follow it; a raw record is one line, W1062).
    A raw recording's `# omci_trace:` header is kept: the encoder reads its "credentials MASKED" (a masked dump's zeroed
    bytes are unknown, not zero). An attribute NAME the scrub masked is restored (restore_masked_name; each one appended to
    `restored`)"""
    keep, out, n, has_raw = False, [], 0, bool(raw_records(src))
    for l in read(src).splitlines():
        m = re.match(r"^#(\d+) t=(\d+)s ", l)
        r = RAW_REC.match(l)
        if m:
            keep = int(m.group(1)) >= from_seq and (t_to is None or int(m.group(2)) <= t_to)
            n += keep
        elif r:
            keep = False
            if int(r.group(1)) >= from_seq and (t_to is None or int(r.group(2)) <= t_to):
                out.append(l)
                n += 1
            continue
        elif has_raw and l.startswith("# omci_trace:") and not out:     # (a text recording's cut is unchanged)
            out.append(l)
            continue
        if keep:
            l, fixed = restore_masked_name(l) if "<credential>" in l else (l, False)
            if fixed and restored is not None:
                restored.append(l.strip().split(" = ")[0])
            out.append(l)
    open(dst, "w").write("\n".join(out) + "\n")
    return n


def pol_writes(root):
    """the writes omcid's in-process recipe executor made (xdiff.mk's --wrap=omcid_recipe_wnote: `N POL REQ <len> <hex>` in
    /out/cli.log), as request texts"""
    out = []
    for l in root.read("out/cli.log").decode("latin-1").splitlines():
        mm = re.match(r"^\d+ POL REQ \d+ ([0-9a-f]*)$", l)
        if mm:
            out.append(" ".join(bytes.fromhex(mm.group(1)).decode("latin-1").split()))
    return out


def rmr_len(text):
    """the byte count vlan_injector's recipe.json prints for an `rmr` (an injected OMCI message): the hex after the verb"""
    return len(text.split()) - 1


def unset_stale_creates(m, frames):
    """THE RUNNER'S FIX to the encoder's STALE fill of a CREATE (W961 §3.2, MEO's 802.1p mappers): the scrubbed text holds no
    Create body, so a set-by-create value the snapshot holds but a LATER Set of the feed overwrote is the end value, not the
    Create's; fed at the Create it makes that Set a no-op for omcid's change test (stock2's is_data_updated), and the update
    the Set drove on the unit never runs (MEO: the mapper's GEM rows never joined their bridge port). Such a value is fed
    UNSET instead - POINTERS ONLY, as 0xff bytes (G.988's null pointer): MEO's read-back shows its ME 84 Creates DID carry
    their TCI list (the filters' allocation order), so a non-pointer value keeps the snapshot. Returns what was changed."""
    out = []
    for f in frames:
        if f.get("act") != 4 or not f.get("frame") or not f.get("parts"):
            continue
        fr = bytearray(f["frame"])
        hit = []
        for pt in f["parts"]:
            if pt["src"] == "STALE" and re.search(r"superseded by #\d+ \(set\)", pt["what"]) and \
                    re.search(r"pointer|ptr", pt["what"].split(":")[0], re.I):
                fill = 0xff
                for k in range(pt["off"], pt["off"] + pt["len"]):
                    fr[k] = fill
                hit.append(pt["what"][:60])
        if not hit:
            continue
        nf = m.baseline(f["tci"], 4, f["cls"], f["inst"], bytes(fr[8:40]))
        if m.baseline(f["tci"], 4, f["cls"], f["inst"], bytes(f["frame"][8:40])) != bytes(f["frame"]):
            out.append({"seq": f.get("rec_seq"), "skipped": "the harness's baseline() does not rebuild this frame"})
            continue
        f["frame"] = nf
        out.append({"seq": f.get("rec_seq"), "cls": f["cls"], "inst": f["inst"], "unset": hit})
    return out


def prior_fill_creates(m, frames, recs, info):
    """THE RUNNER'S FIX to a Create the encoder fed ZERO because no MIB document was taken after it (W961 §3.2: Daniil run2's
    second session — no document after its MIB reset, its ME 171 0x5e01 Create zero-filled, answered 3 where the unit answered
    0, and every later write to it 5): the value from the LATEST document of the report that holds that attribute of that ME,
    i.e. an EARLIER session's — the encoder's own STALE inference (an OLT re-provisions the same way), applied across a MIB reset.
    A POINTER a later Set of the feed writes is still fed null (unset_stale_creates' rule). Returns what was filled."""
    vals, docs = {}, mib_docs(info)
    for b in sorted(docs):
        try:
            j = json.loads(docs[b][1])["mib"]
        except (ValueError, KeyError):
            continue
        for me in j.get("mes") or []:
            for n, at in (me.get("attrs") or {}).items():
                raw = at.get("raw")
                if isinstance(raw, str) and re.fullmatch(r"(?:[0-9a-f]{2})+", raw):
                    vals[(me["class"], me["inst"], int(n))] = bytes.fromhex(raw)
    later = []
    for r in recs:
        mm = re.match(r"^Set request class (\d+) .*inst 0x([0-9a-f]+) mask 0x([0-9a-f]+)", r["text"]) if r["dir"] == "down" else None
        if mm:
            mk = int(mm.group(3), 16)
            later.append((r["seq"], int(mm.group(1)), int(mm.group(2), 16), {i + 1 for i in range(16) if mk & (0x8000 >> i)}))
    out = []
    for f in frames:
        if f.get("act") != 4 or not f.get("frame") or not f.get("parts"):
            continue
        fr = bytearray(f["frame"])
        hit = []
        for pt in f["parts"]:
            mm = re.match(r"^attr (\d+) ", pt["what"])
            if pt["src"] != "ZERO" or not mm:
                continue
            n = int(mm.group(1))
            v = vals.get((f["cls"], f["inst"], n))
            if v is None or len(v) != pt["len"]:
                continue
            if re.search(r"pointer|ptr", pt["what"].split(":")[0], re.I) and any(
                    s > (f.get("rec_seq") or 0) and c == f["cls"] and i == f["inst"] and n in at for s, c, i, at in later):
                v = b"\xff" * pt["len"]
            fr[pt["off"]:pt["off"] + pt["len"]] = v
            hit.append(n)
        if not hit:
            continue
        if m.baseline(f["tci"], 4, f["cls"], f["inst"], bytes(f["frame"][8:40])) != bytes(f["frame"]):
            out.append({"seq": f.get("rec_seq"), "skipped": "baseline() does not rebuild it"})
            continue
        f["frame"] = m.baseline(f["tci"], 4, f["cls"], f["inst"], bytes(fr[8:40]))
        out.append({"seq": f.get("rec_seq"), "cls": f["cls"], "inst": f["inst"], "attrs": hit})
    return out


def create_bodies(frames, work):
    """W996 (W991 G13): where each fed Create's set-by-create body came from — `recorded` (the recording printed it: a decoder
    since W996 does; the encoder feeds those values as TEXT), `snapshot` (a recording made before W996: the report's MIB
    document, i.e. the END state, W961 limit 3 — which carries any write a recipe made later), `recorded+snapshot` (both:
    e.g. a scrubbed value, or ME 84's CFI bits), `none` (a class without a set-by-create attribute). One line per ME in
    <work>/create_bodies.txt and the list in the session's JSON (run.create_bodies). Read from the encoder's own parts, so
    an older image's harness (no TEXT Create values) reads `snapshot` everywhere."""
    out = []
    for f in frames:
        if f.get("act") != 4 or not f.get("frame"):
            continue
        rec = [pt["src"] == "TEXT" or "the recorded Create body" in pt["what"]
               for pt in f.get("parts") or [] if pt["what"].startswith("attr ")]
        body = "none" if not rec else "recorded" if all(rec) else "snapshot" if not any(rec) else "recorded+snapshot"
        out.append({"seq": f.get("rec_seq"), "cls": f["cls"], "inst": f["inst"], "body": body})
    with open(os.path.join(work, "create_bodies.txt"), "w") as fh:
        fh.write("# W996: each Create's set-by-create body: recorded (the recording's own values) / snapshot (the report's "
                 "MIB document, the END state) / recorded+snapshot / none\n")
        for x in out:
            fh.write("#%s class %d inst 0x%04x: %s\n" % (x["seq"], x["cls"], x["inst"], x["body"]))
    return out


# W1000 (W991 G14): a recorded recipe write, as the unit's recipe.json prints it: `meads <class> <inst> <attr> <hex bytes>`
MEADS = re.compile(r"^meads (\d+) (\d+) (\d+)((?: [0-9a-f]{2})+)\s*$")
UNCAL_WHY = ("UNCALIBRATED: the value was fed from the report's MIB snapshot (the END state) and equals what a recorded recipe "
             "write stored in that attribute before the snapshot was taken; the OLT's own value is not recoverable from the "
             "report (a recording made since W996 prints the Create body and needs no snapshot value)")


def recipe_writes(runs, t_from=None, t_until=None):
    """the recorded recipe writes that can be in this session's MIB snapshot: every run starting at or after t_from (the
    session's MIB reset; None = no bound) and before t_until (the next MIB reset; None = no bound) -> ({(class, inst, attr):
    (value bytes, the run's start_s)} of the LAST write to each, the number of writes that name no attribute: `rmr` (an
    injected OMCI message, printed as its byte count only) and `mec` (a Create of the recipe's own instance))"""
    last, other = {}, {"rmr": 0, "mec": 0}
    for r in sorted(runs or [], key=lambda r: (r.get("start_s") is None, r.get("start_s") or 0)):
        st = r.get("start_s")
        if st is not None and ((t_from is not None and st < t_from) or (t_until is not None and st >= t_until)):
            continue
        for w in r.get("writes") or []:
            q = (w.get("request") or "").strip()
            mm = MEADS.match(q)
            if mm:
                last[(int(mm.group(1)), int(mm.group(2)), int(mm.group(3)))] = (bytes.fromhex(mm.group(4).replace(" ", "")), st)
            elif q.split()[:1] and q.split()[0] in other:
                other[q.split()[0]] += 1
    return last, other


def snapshot_sourced(frames, unset, prior):
    """{(class, inst, attr): [(rec_seq, value bytes as fed)]} of every attribute value the feed took from the MIB snapshot: the
    encoder's SNAP / STALE parts (a Create body a recording made before W996 does not print, or a Set value the text omits),
    less the pointers unset_stale_creates fed null, plus the values prior_fill_creates took from an earlier document. A value
    the recording printed (TEXT: every Create body of a W996 recording) is never in it."""
    gone = {(u.get("seq"), int(mm.group(1))) for u in unset or [] if "unset" in u
            for h in u["unset"] for mm in [re.match(r"^attr (\d+) ", h)] if mm}
    filled = {(x.get("seq"), n) for x in prior or [] if "attrs" in x for n in x["attrs"]}
    out = {}
    for f in frames:
        if f.get("act") not in (4, 8) or not f.get("frame") or not f.get("parts"):
            continue
        for pt in f["parts"]:
            mm = re.match(r"^attr (\d+) ", pt["what"])
            if not mm:
                continue
            n, seq = int(mm.group(1)), f.get("rec_seq")
            if (pt["src"] in ("SNAP", "STALE") and (seq, n) not in gone) or (pt["src"] == "ZERO" and (seq, n) in filled):
                out.setdefault((f["cls"], f["inst"], n), []).append(
                    (seq, bytes(f["frame"][pt["off"]:pt["off"] + pt["len"]])))
    return out


def uncalibrated(frames, unset, prior, runs, t_from=None, t_until=None):
    """W1000 (W991 G14, §2): the (class, inst, attr) values a replay rests on that may be a RECIPE's, not the OLT's - fed from
    the snapshot AND equal to the last recorded recipe write to that attribute in the session's window. A snapshot value that
    differs from the recipe's write is not marked (something wrote after the recipe), and neither is a value the recording
    printed. -> {"marks": [{class, inst, attr, seq, fed, recipe_wrote, run_start}], "unattributed": {rmr, mec}, "why"}"""
    writes, other = recipe_writes(runs, t_from, t_until)
    marks = []
    for key, fed in sorted(snapshot_sourced(frames, unset, prior).items()):
        w = writes.get(key)
        if not w:
            continue
        for seq, v in fed:
            if v == w[0]:
                marks.append({"class": key[0], "inst": key[1], "attr": key[2], "seq": seq, "fed": v.hex(),
                              "recipe_wrote": w[0].hex(), "run_start": w[1]})
    for x in marks:
        x["kind"] = "recipe"
    return {"marks": marks, "unattributed": other, "why": UNCAL_WHY}


UNCAL_MASKED_WHY = ("UNCALIBRATED: the report masked the value (recorded without consent: an attribute the data-class table "
                    "classes personal, or the class is not in it) and the feed substituted zeros / 'X'; the OLT's own value is "
                    "not recoverable from the report, so an answer or a programming step resting on it is not the unit's")


def masked_marks(frames, patched=()):
    """W1126 (W1121's side finding): every attribute value the encoder SUBSTITUTED because the report scrubbed it (src SUBST:
    "[masked: personal, no consent]", "[blanked…]", "[masked]") -> UNCALIBRATED marks of kind `masked` - thaad's ME 78 Create was
    fed as zeros and accepted, where the unit, given the OLT's real values, answered 3. `patched` = patch_olt_vendor's list: the
    OLT-G vendor id it replaced from the labels is not marked. A raw dump's masked credential bytes (no attribute) are not
    marked either."""
    done = {x.get("seq") for x in patched or () if "vendor" in x}
    out = []
    for f in frames:
        if f.get("act") not in (4, 8, 29) or not f.get("frame") or not f.get("parts"):
            continue
        for pt in f["parts"]:
            mm = re.match(r"^attr (\d+) ", pt["what"])
            if pt["src"] != "SUBST" or not mm:
                continue
            n = int(mm.group(1))
            if f["cls"] == 131 and n == 1 and f.get("rec_seq") in done:
                continue
            out.append({"class": f["cls"], "inst": f["inst"], "attr": n, "seq": f.get("rec_seq"), "kind": "masked",
                        "fed": bytes(f["frame"][pt["off"]:pt["off"] + pt["len"]]).hex()})
    return out


# the Service Map members that name a managed entity: (path in corpus_gate's `map` syntax, ME class or None = the member's own
# `class`, the member holding the instance). ME 47 attributes 3 / 4 (TP type / TP pointer, G.988 9.3.4) choose the TP a bridge port
# serves, so the TP they point at (the router point, a service's ANI) is marked with them.
def uncalibrated_in_map(doc, marks):
    """-> sorted paths (corpus_gate's `map` path syntax) of the Service Map members that name an UNCALIBRATED managed entity, or
    the TP an uncalibrated ME 47 TP type / pointer selects, or a conflict whose text names one of them"""
    if not isinstance(doc, dict) or not marks:
        return []
    mes = {(x["class"], x["inst"]) for x in marks}
    by47 = {}                                              # ME 47 inst -> (TP type, TP pointer) as fed, when both marked
    for x in marks:
        if x["class"] == 47 and x["attr"] in (3, 4):
            by47.setdefault(x["inst"], {})[x["attr"]] = int(x["fed"], 16)
    tp_inst = {v[4] for v in by47.values() if 4 in v}
    out = set()

    def hit(cls, inst):
        return (cls, inst) in mes or (cls != 47 and inst in tp_inst)
    rp = doc.get("router_point")
    if isinstance(rp, dict) and hit(rp.get("class"), rp.get("inst")):
        out.add("router_point")
    lan = doc.get("lan")
    if isinstance(lan, dict):
        if hit(45, lan.get("bridge")):
            out.add("lan.bridge")
        if hit(47, lan.get("port")):
            out.add("lan.port")
    for s in doc.get("services") or []:
        if not isinstance(s, dict) or "id" not in s:
            continue
        sel = "services[id=%s]" % s["id"]
        if hit(45, s.get("bridge")):
            out.add(sel + ".bridge")
        ani = s.get("ani") if isinstance(s.get("ani"), dict) else {}
        if hit(47, ani.get("me47")) or hit(ani.get("class"), ani.get("inst")):
            out.add(sel + ".ani")
    names = {"0x%04x" % i for _c, i in mes} | {"0x%04x" % i for i in tp_inst}
    for k, c in enumerate(doc.get("conflicts") or []):
        t = c.get("text", "") if isinstance(c, dict) else str(c)
        if any(n in t for n in names) or ("router_point" in out and "router point" in t):
            out.add("conflicts[%d]" % k)
    return sorted(out)


def map_path_prefix(path):
    """a `map` path -> the prefix corpus_run.field_diff prints for it over corpus_gate's map_view (services keyed by id)"""
    return "." + re.sub(r"\[id=([^\]]+)\]", r".\1", path)


def patch_olt_vendor(m, frames, vendor):
    """the OLT-G Set's vendor id (ME 131 attr 1), masked by the scrub ("XXXX" fed), replaced by the OLT maker the labels give
    (corpus_labels.json, each with its source): omcid's ALCL arms (ME 84's TCI-0 append, the ALCL recipe) key on it"""
    out = []
    if not vendor:
        return out
    vb = vendor.encode()[:4].ljust(4, b"\0")
    for f in frames:
        if f.get("cls") != 131 or f.get("act") != 8 or not f.get("frame"):
            continue
        fr = bytearray(f["frame"])
        hit = False
        for pt in f.get("parts") or []:
            if pt["what"].startswith("attr 1 ") and pt["len"] == 4:
                fr[pt["off"]:pt["off"] + 4] = vb
                hit = True
        if hit:
            if m.baseline(f["tci"], 8, 131, f["inst"], bytes(f["frame"][8:40])) != bytes(f["frame"]):
                out.append({"seq": f.get("rec_seq"), "skipped": "baseline() does not rebuild it"})
                continue
            f["frame"] = m.baseline(f["tci"], 8, 131, f["inst"], bytes(fr[8:40]))
            out.append({"seq": f.get("rec_seq"), "vendor": vendor})
    return out


# ------------------------------------------------------------------------------------------ the OLT's change: the second pass
# W1334 part T43 (W1434 §7): A SIDE WHOSE omcid RESTARTS ITS REGISTRATION BECAUSE THE OLT CHANGED is fed the recorded session again
# FROM ITS FIRST FRAME, ONCE — on a line an ONU that registers again is provisioned again from the MIB reset, on the module in the
# mode it kept. The daemon decides: the base's mode follows the OLT it learned (omcid_olt.c: the kept record's mode differs from the
# build's), it prints REREG_OLT_LINE (omcid_main.c hook_olt_reregister) while it handles the request, answers it, and its loop
# then runs the queued re-registration "olt-change" (rq_run: the old MIB torn down, the FIFO drained — rr_drain —, the MIB built
# again in process) and prints its outcome (REREG_DONE). Only `run --replay` does it (the landing walk's runs): the corpus gate
# never passes it, so no golden moves.
REREG_OLT_LINE = "[omcid] the OLT changed; the module restarts its registration as the stock ONT would"
REREG_DONE = re.compile(r"\[omcid\] (?:MIB rebuilt in-process|The ONU re-registered with the OLT in-process|Re-registration) "
                        r"\(by ([^:)\s]+):")
REREG_DROP = re.compile(r"\[omcid\] re-registration: (\d+) OMCI message\(s\) (?:of the ended session|held by `pe 0`) dropped")
REREG_BY_OLT = "olt-change"        # omcid_main.c: rq_push(RQ_REREG, "olt-change", …)
REREG_WAIT_S = 30.0                # the outcome is due at the loop's next pass (its wake-up is at most 1 s); under load, more
EVENT_LINE = " onu EVENT "
REPLAY_MUT = set()                 # replay_cases' mutants (REPLAY_MUTANTS)
REPLAY_MUTANTS = {"no_second": "the OLT's change not acted on: the rest of the ended session fed, no second pass",
                  "second_appended": "the second pass appended after the ended session's frames not yet fed (those fed too)"}


def rereg_events(lines):
    """[(kind, value)] of syslog lines in order: ("olt", None) the OLT's change, ("done", cause) a re-registration's outcome,
    ("drop", n) frames a re-registration drained"""
    out = []
    for ln in lines:
        if REREG_OLT_LINE in ln:
            out.append(("olt", None))
            continue
        m = REREG_DONE.search(ln)
        if m:
            out.append(("done", m.group(1)))
            continue
        m = REREG_DROP.search(ln)
        if m:
            out.append(("drop", int(m.group(1))))
    return out


def restart_bounds(lines):
    """the request log (ioctl.log lines) up to the restart's outcome, before the second pass -> (teardown_from, build_from) line
    indexes, or None. After the last frame's pop come its handling, the loop's FIFO read that closes it (an EVENT line), then the
    restart: the old MIB's teardown, rr_drain's FIFO reads (EVENT lines) and the build. One EVENT line after the last pop: the
    restart ran BEFORE that frame was released — the runner saw it late (None)"""
    pops = [i for i, ln in enumerate(lines) if EVENT_LINE + "pop=" in ln]
    if not pops:
        return None
    ev = [i for i, ln in enumerate(lines) if EVENT_LINE in ln and i > pops[-1]]
    if len(ev) < 2:
        return None
    return ev[0] + 1, ev[-1] + 1


def splice_second_pass(frames, k, recorded):
    """the second pass spliced into the harness's feed after frame k (its sentinel last) -> (insert position, the frames to
    insert there, the index of the second pass's last frame when the harness's last step cannot land on it, else None). The
    frames not yet fed (frames[k+1:-1]: the ended session's) are not fed: their slots take the second pass's LAST frames in place
    and the rest is inserted before them — so the harness's step after the recorded session's last frame (moved by what is
    inserted) lands on the second pass's last frame"""
    p2 = [dict(f, k0=i, second=True) for i, f in enumerate(recorded)]
    for f in p2:
        f.pop("synthetic", None)
    d, n = len(frames) - 2 - k, len(p2)
    if "second_appended" in REPLAY_MUT:
        return k + 1, p2, None
    if 0 < d <= n:
        frames[k + 1:k + 1 + d] = p2[n - d:]
        return k + 1, p2[:n - d], None
    frames[k + 1:k + 1 + d] = p2 if d else []
    return k + 1, ([] if d else p2), k + n


class OltReplay:
    """the runner's half of the second pass: grow(k, frame, reply, frames) is the harness's hook after every answered frame (it
    hands every other frame on to `inner`, the upload tail); finish(frames) the record. The syslog is read after each answered
    frame: omcid prints the OLT's change while it handles the request, before the answer the harness waits for"""
    def __init__(self, work, recorded, inner, waiter):
        self.work, self.recorded, self.inner, self.waiter = work, recorded, inner, waiter
        self.root = None               # (set by the worker's prep)
        self.seen = 0                  # syslog lines read
        self.events = []               # {"kind", "value", "pass"}
        self.at = None                 # the harness's index of the second pass's first frame
        self.after_k = None
        self.error = None
        self.end_wait, self.end_waited = None, False
        self.kept_m = None             # the kept OLT record's mtime (omcid stores it just before the change line)
        self.rec = {}

    def _scan(self):
        lines = read(os.path.join(self.work, "ours.syslog")).splitlines()
        new = rereg_events(lines[self.seen:])
        self.seen = len(lines)
        p = 2 if self.at is not None else 1
        self.events += [{"kind": kd, "value": v, "pass": p} for kd, v in new]
        return [kd for kd, _v in new]

    def _ioctl(self):
        return read(os.path.join(self.root.R, "out", "ioctl.log")).splitlines()

    def _settle(self, path, s, cap):
        last, t_last, t0 = -1, time.time(), time.time()
        while time.time() - t_last < s and time.time() - t0 < cap:
            n = os.path.getsize(path) if os.path.exists(path) else 0
            if n != last:
                last, t_last = n, time.time()
            time.sleep(0.01)

    def _ledger(self):
        """omcid's ledger of what the OLT asked, from its memory (ubus: omcid olt_asked) as the second pass starts"""
        sys.path.insert(0, os.path.join(HERE, "..", "omcid_exec_diff"))
        import ubus_wire as uw
        try:
            c = uw.Client(os.path.join(self.root.R, "var", "run", "ubus.sock"), timeout=10)
            try:
                st, rep = c.call("omcid", "olt_asked", {}, timeout=10)
            finally:
                c.close()
        except (OSError, KeyError) as e:
            return None, "ubus: %s" % type(e).__name__
        if st != 0 or not isinstance(rep, dict) or not isinstance(rep.get("asked"), list):
            return None, "ubus status %s, %s" % (st, "no ledger in the reply" if isinstance(rep, dict) else "no reply")
        return rep, None

    def grow(self, k, fr, reply, frames):
        if self.root is not None:      # (the OLT record stored: the sink's last datagram written before the syslog is read)
            kp = os.path.join(self.root.R, "etc", "omci-ng", "olt_kept")
            km = os.path.getmtime(kp) if os.path.exists(kp) else None
            if km != self.kept_m:
                self.kept_m = km
                self._settle(os.path.join(self.work, "ours.syslog"), 0.05, 1.0)
        new = self._scan()
        if self.at is None and self.error is None and "olt" in new and "no_second" not in REPLAY_MUT:
            return self._second_pass(k, frames)
        if self.end_wait is not None and k == self.end_wait and self.waiter:
            self.waiter(self.root, None, None)
            self.end_waited = True
        return self.inner(k, fr, reply, frames) if self.inner else None

    def _second_pass(self, k, frames):
        t0, n_end = time.time(), None
        while n_end is None:
            self._scan()
            if any(e["kind"] == "done" and e["value"] == REREG_BY_OLT for e in self.events):
                n_end = len(self._ioctl())       # the build's end: the outcome is printed as the rebuild returns
                break
            if time.time() - t0 > REREG_WAIT_S:
                self.error = ("the OLT's change was printed and no outcome of its re-registration came within %d s: the second "
                              "pass was not fed" % REREG_WAIT_S)
                return None
            time.sleep(0.01)
        self._settle(os.path.join(self.root.R, "out", "ioctl.log"), 0.3, 5.0)
        drops = sum(e["value"] for e in self.events if e["kind"] == "drop")
        b = restart_bounds(self._ioctl()[:n_end])
        if drops or b is None:
            self.error = ("the runner saw the OLT's change late (%s): the restart cannot be told from the session around it — "
                          "the second pass was not fed" % ("%d frame(s) of the ended session drained" % drops if drops else
                                                          "its re-registration ran before the last frame was released"))
            return None
        snap, why = self._ledger()
        if snap is None:
            self.error = ("omcid's ledger at the restart could not be read (%s): the second pass's answers cannot be told from "
                          "the first's — the second pass was not fed" % why)
            return None
        with open(os.path.join(self.work, "olt_asked.pass1.json"), "w") as f:
            json.dump({"olt_asked": snap}, f, indent=1)
        at, new, self.end_wait = splice_second_pass(frames, k, self.recorded)
        self.at, self.after_k = at, k
        self.rec = {"teardown_from": b[0], "build_from": b[1], "pass2_from": n_end, "syslog_pass2": self.seen,
                    "ledger_pass1": "olt_asked.pass1.json"}
        return at, new

    def finish(self, frames, hooked=True):
        """-> (the record: worker.json `replay`, None when nothing restarted; the second pass's frames; the first pass's)"""
        self._scan()
        if not self.events and not self.error:
            return None, frames, []
        olt = [e for e in self.events if e["kind"] == "olt"]
        rec = dict(self.rec, restarts=len(olt), second=any(e["pass"] == 2 for e in olt), after_k=self.after_k, at=self.at,
                   other_causes=sorted({e["value"] for e in self.events if e["kind"] == "done" and e["value"] != REREG_BY_OLT}),
                   error=self.error)
        if self.end_wait is not None:
            rec["end_wait"] = "run" if self.end_waited else "not run: the second pass's last frame had no answer"
        if olt and self.at is None and not self.error:
            rec["error"] = ("the OLT's change restarted the registration and the second pass was not fed" +
                            ("" if hooked else ": this tree's harness has no frame hook (prepare it again)"))
        if self.at is None:
            return rec, frames, []
        return rec, [f for f in frames if f["k"] >= self.at], [f for f in frames if f["k"] < self.at]


def worker(a):
    spec = json.load(open(a.spec))
    info, p, tree, work = spec["info"], spec["plan"], spec["tree"], spec["work"]
    os.makedirs(work, exist_ok=True)
    m = load_harness(spec.get("harness_tree") or tree)
    big = big_of(a.repo)      # unpacked/ and openwrt-build/ are the main checkout's (a worktree has neither)
    stock2 = os.path.join(big, "unpacked", "stock2", "rootfs")
    cc = os.path.join(big, "openwrt-build/openwrt/staging_dir/toolchain-mips_24kc_gcc-15.3.0_musl/bin/mips-openwrt-linux-gcc")
    start = spec.get("start") or {}
    argv_mode = start.get("argv", "none")
    av = ["--stock2", stock2, "--cc", cc, "--ours", os.path.join(tree, "omci-utils-ng/build/mips/omcid_xdiff"),
          "--ours-argv", argv_mode, "--ext-vlan-state", "--in-cap", "1100", "--work", work, "--keep", "--max-silent", "0"]
    if argv_mode == "stock2":           # omcid.sh's argv (r653's pinned copy, omcid_config.c's header): -o = uci omcc_version
        av += ["--lct", "--omcc", str(info["uci"].get("omcc_version") or 160)]   # else 160; -g1 for network.lct lct0
    if spec.get("frame_quiet") is not None:
        av += ["--frame-quiet", str(spec["frame_quiet"])]
    xa = harness_args(m, av)
    if spec.get("omcc_run"):   # W1334 part O6e (2): the run on omcid's command line (the harness's argv mode "omcc": -o N alone)
        if argv_mode != "none" or "omcc" not in getattr(m, "OURS_ARGV_MODES", ()):
            raise NotRun("--omcc-run needs an image whose omcid configures itself (argv none, not %s) and a harness that starts "
                         "it with -o alone (prepare the tree again)" % argv_mode)
        argv_mode, xa.omcc = "omcc", spec["omcc_run"]
    xa.image_tree = image_tree(a.repo)        # W1334 T12: the box's library is laid as THIS tree's package recipe lays it
    xa.library = spec.get("library") or ""    # (--library: another index, its documents beside it — laid by the same install)
    if xa.library and not hasattr(m, "install_library"):
        raise Broken("--library needs a prepared tree whose harness lays the library by the image's recipe (W1334 T12): "
                     "prepare it again")
    xa.mib, mib_why = harness_template(info)
    image_mibs = sorted(glob.glob(os.path.join(image_tree(a.repo), IMAGE_MIBS, "*.ini")))
    if len(image_mibs) < 30 or xa.mib not in [os.path.basename(t) for t in image_mibs]:
        raise NotRun("the image's MIB templates (%s: %d files) hold no %s" % (os.path.join(image_tree(a.repo), IMAGE_MIBS),
                                                                             len(image_mibs), xa.mib))
    m.TT = m.TraceTable(xa.trace_dec)
    if hasattr(m, "ME_MODEL"):
        m.ME_MODEL = xa.model
    upto = (p.get("readback") or {}).get("uptime")
    # a MIB document is a valid source up to the NEXT MIB reset after the read-back (the encoder positions each document on the
    # recording's clock; a document of a later session would be read as this one's) — sudo_cig: its only documents of the
    # read-back's session were built AFTER the read-back (W961 §3)
    nxt = [t for _s, t in (recording_resets(info["recording"]) if info.get("recording") else []) if upto is not None and t > upto]
    snap = os.path.join(work, "feed.snapshots.txt")
    nsnap = snapshot_file(info, snap, (min(nxt) - 1) if nxt else (None if p["feed"] == "recording" else upto))
    snap_late = False
    if nsnap == 0 and upto is not None:          # every MIB document postdates the read-back: take them, and say so
        nsnap, snap_late = snapshot_file(info, snap, None), True
    if not nsnap and info.get("mib") and re.search(r"^===== omci-mib: dump", read(info["mib"]), re.M) and p["feed"] == "recording":
        # an older pon_watch (r604-r621 reports): `meg` dumps, not mib.json — the encoder reads those itself (load_snapshots)
        shutil.copyfile(info["mib"], snap)
        nsnap = len(re.findall(r"^===== omci-mib: dump", read(snap), re.M))
    # a feed without a Create needs no MIB document: a Get carries no value and a Set its values in the text (a scrubbed one
    # is substituted either way) — W992: the CTC session 2026-10-24_daniil_friend_cn, Gets and a Set of ME 65530 only
    # (a RAW record's Create is fed verbatim, body included — W1062: no snapshot needed, so only TEXT Creates count here;
    # W1128: nor does a TEXT Create whose record prints its set-by-create body — the decoder does since W996, and the encoder
    # feeds those values as TEXT — so only a Create record WITHOUT attribute lines needs one: jpatriarca 11-05, no MIB document)
    bodiless = None if p["feed"] != "recording" else bodiless_creates(info["recording"], p["cut"])
    if not nsnap and (bodiless is None or bodiless):
        raise NotRun("the report holds no complete MIB document: %s would be fed zero (Micallan 10-26)" % (
            "every Create body" if bodiless is None else
            "the body of %d Create record(s) the recording prints without one (first #%d)" % (len(bodiless), bodiless[0][0])))
    if p["feed"] == "recording":
        rec = os.path.join(work, "feed.recording.txt")
        restored = []
        n = cut_recording(info["recording"], rec, p["cut"]["from_seq"], p["cut"]["t_to"], restored)
        if restored:
            print("corpus_run: %d attribute name(s) the scrub masked restored from the decoder's names (%s)" % (
                len(restored), "; ".join(sorted(set(restored)))), flush=True)
        xa.recording, xa.snapshot, xa.start = rec, snap if nsnap else "", "first"
        if not nsnap:
            xa.no_snapshot = True
    elif p["feed"] == "mib":
        sys.path.insert(0, os.path.dirname(m.__file__))
        import mib2rec
        rec = os.path.join(work, "feed.from_mib.txt")
        if not nsnap or mib2rec.main([snap, rec, "--trace-dec", xa.trace_dec]) != 0:
            raise NotRun("mib2rec rebuilt no session from the report's MIB documents (%d): the ring had lost the provisioning"
                         % nsnap)
        xa.recording, xa.snapshot, xa.start = rec, snap, "first"
    else:
        raise Broken("no feed: %s" % p["why"])
    recs = m.parse_recording(xa.recording)
    frames, skipped, encmeta = m.frames_from_encoder(xa, recs, work)
    if not frames:
        raise Broken("no feedable request (%s)" % skipped)
    m.CTX["patches"] = []
    bodies = create_bodies(frames, work)          # (before the fixes below: they rewrite snapshot values only)
    unset = unset_stale_creates(m, frames) if spec.get("mutant") != "no-unset" else []
    oltv = patch_olt_vendor(m, frames, spec.get("olt_vendor")) if spec.get("mutant") != "no-olt-vendor" else []
    prior = prior_fill_creates(m, frames, recs, info) if spec.get("mutant") != "no-unset" else []
    # W1000 (W991 G14): the values the feed took from the snapshot that a recorded recipe write may have put there
    uncal = uncalibrated(frames, unset, prior, info.get("recipe_runs"), (p.get("cut") or {}).get("t_from"),
                         min(nxt) if nxt else None)
    # W1126: + every value the report masked and the feed substituted (a masked Create body is not zeros, it is unknown)
    uncal["marks"] += masked_marks(frames, oltv)
    uncal["why_masked"] = UNCAL_MASKED_WHY
    # the recipe: recorded writes through the command line, or omcid's own
    t_of = {r["seq"]: r["t"] for r in recs}
    xa.cli = []
    uci = dict(info["uci"])
    if p["recipe"] == "recorded":
        uci["iopmask"] = "0"
        seqs = sorted((f.get("rec_seq"), t_of.get(f.get("rec_seq"))) for f in frames if f.get("rec_seq") is not None)
        for r in p.get("recipe_runs") or []:
            due = [s for s, t in seqs if t is not None and t <= r["end_s"]]
            at = due[-1] if due else (seqs[0][0] if seqs else 0)
            for w in r.get("writes") or []:
                xa.cli.append("%d:%s" % (at, w["request"]))
    elif p["recipe"] == "off":
        uci["iopmask"] = "0"
    # W1095: the session's serial, synthetic (its maker code + a fixed tail), where the report shows the unit held it; a
    # --set nSerial=... of the caller wins
    s_uci, s_env = {}, {}
    if spec.get("mutant") != "no-serial":
        bf = build_file(info["dir"]) if info.get("dir") else None
        s_uci, s_env = serial_fixture(info.get("serial"), [read(x) for x in (bf, info.get("recording")) if x])
        if "nSerial" in uci:
            s_uci = {}
        uci.update(s_uci)
        for k, v in s_env.items():
            m.SH_MAP["fw_printenv %s 2>&-" % k] = "%s=%s\n" % (k, v)
    if spec.get("mutant") == "no-recipe":       # neither the recorded writes nor omcid's own recipe
        xa.cli = []
        uci["iopmask"] = "0"
    # the read-only tail (W961 §4): the frames after the last request that WRITES (Create, Delete, Set, Set table, MIB reset, Test,
    # Synchronize time, Reboot, the software-download family) are Gets / uploads / alarm reads; with --trim-tail they are not fed
    trimmed = 0
    if spec.get("trim_tail"):
        writes = [k for k, f in enumerate(frames) if f.get("act") in WRITE_ACTS]
        if writes and writes[-1] + 1 < len(frames):
            trimmed = len(frames) - writes[-1] - 1
            frames = frames[:writes[-1] + 1]
    # the sentinel: a Get of ONU-G attribute 1 (no state change) whose pop dumps the state the feed + recipe left
    used = {f["tci"] for f in frames}
    tci = next(t for t in range(0x7e00, 0x8000) if t not in used)
    import struct
    sentinel = {"tci": tci, "label": "corpus sentinel", "act": 9, "cls": 256, "inst": 0,
                "frame": m.baseline(tci, 9, 256, 0, struct.pack(">H", 0x8000))}
    last_k = len(frames) - 1
    frames = frames + [sentinel]
    rules_dir = os.path.join(tree, "omci-utils-ng", "src", "rules", "files")

    def prep(root):
        os.makedirs(root.p("fix/state"), exist_ok=True)
        open(root.p("fix/state/chip"), "w").write("1\n")
        if spec.get("mutant") == "no-chip":
            os.unlink(root.p("fix/state/chip"))
        if info.get("omcc_gem") is not None:
            open(root.p("fix/state/omcc_gem"), "w").write("%d\n" % info["omcc_gem"])
        if spec.get("gem_traffic"):          # W1334 part KF: every GEM port counts frames (FIO_GPE_GEM_COUNTER_GET 0xc02c042f:
            # 11 words, the counters from word 3, tx frames a u64 at word 7 — omcid_pm.h GEM_TX_FRAMES; the low word 8)
            b = bytearray(44)
            b[32:36] = struct.pack(">I", spec["gem_traffic"])
            os.makedirs(root.p("fix/ior"), exist_ok=True)
            open(root.p("fix/ior/c02c042f.bin"), "wb").write(bytes(b))
        for t in image_mibs:               # every template of the IMAGE (over the harness's stock2 copy): OUR omcid picks its own
            shutil.copyfile(t, root.p("etc/mibs/" + os.path.basename(t)))
        if spec.get("onu_replace"):         # W1080 --config unit / identity: the onu section is ONLY what uci holds
            for k in sorted(uci_section(read(root.p("etc/config/gpon")), "onu")):
                m.uci_set(root.p("etc/config/gpon"), "onu", k, "")
        for k, v in sorted(uci.items()):
            uci_put(m, root.p("etc/config/gpon"), "onu", k, v)
        for k in spec.get("unset") or []:      # W1203: gone from the base file too (stock2's identity trio, …)
            m.uci_set(root.p("etc/config/gpon"), "onu", k, "")
        if spec.get("profile_items"):         # W1334 part R3b: the owner's custom profile (PROFILE_SECTION)
            base = uci.get("persona") if uci.get("persona") and not str(uci["persona"]).startswith("u_") else "auto"
            m.uci_set(root.p("etc/config/gpon"), "onu", "persona", PROFILE_SECTION)
            with open(root.p("etc/config/gpon"), "a") as f:
                f.write("\nconfig profile '%s'\n\toption base '%s'\n" % (PROFILE_SECTION, base) + "".join(
                    "\tlist %s '%s'\n" % tuple(it.split("=", 1)) for it in spec["profile_items"]))
        # W1203 (W1189 §5 T1): local profiles (an import's ONE file each: its template inline, W1334 part O6b)
        # where the applet installs them (another persona library, --library, is laid by the harness's install_library)
        for lp in spec.get("local_profiles") or []:
            os.makedirs(root.p("etc/omci-ng/models"), exist_ok=True)
            shutil.copyfile(lp, root.p("etc/omci-ng/models/" + os.path.basename(lp)))
        # the chroot's /etc/config/network is stock2's (`option ifname 'lct0'`); our images say `device` — and omcid reads only
        # `device` since d75ab74f (W906): without this a HEAD run has no LCT (W961 §4: every r660 session's
        # GPE_LAN_EXCEPTION_CFG_SET missing from HEAD's api until then)
        m.uci_set(root.p("etc/config/network"), "lct", "device", info.get("lct_device") or "lct0")
        rdir = os.path.join(root.R, "usr/share/omci-ng/rules.d")
        os.makedirs(rdir, exist_ok=True)
        # (TASKS #672, W975: a tree without the rules engine has no src/rules/files — nothing to install)
        for n in sorted(os.listdir(rules_dir)) if os.path.isdir(rules_dir) else []:
            if n.endswith(".rules"):
                shutil.copyfile(os.path.join(rules_dir, n), os.path.join(rdir, n))
        cfg = os.path.join(rules_dir, "omci_rules.config")
        if os.path.isfile(cfg):
            shutil.copyfile(cfg, root.p("etc/config/omci_rules"))
            for sec, opts in (info.get("rules_uci") or {}).items():
                for k, v in opts.items():
                    uci_put(m, root.p("etc/config/omci_rules"), sec, k, v)
        os.makedirs(root.p("etc/omci-ng/rules.d"), exist_ok=True)
        os.makedirs(root.p("var/run/omci-ng"), exist_ok=True)

    # (TASKS #672, W975: a tree without the recipe executor — no src/vlan_me — has no in-process recipe to wait for)
    has_recipe = os.path.isdir(os.path.join(tree, "omci-utils-ng", "src", "vlan_me"))

    def wait_recipe(root, pr, res):
        if p["recipe"] != "live" or not has_recipe:
            # TASKS #672 (W973): omcid's placement compile runs once 1 s passes with no OMCI frame (omcid_svc.c tick): the
            # sentinel waits for the Service Map document to be rewritten (at most 4 s: a feed whose tail wrote nothing the
            # placement reads compiles nothing), then for the driver to go quiet
            sm = root.p("var/run/omci-ng/service_map.json")
            m0 = os.path.getmtime(sm) if os.path.exists(sm) else None
            t0 = time.time()
            while time.time() - t0 < 4.0:
                if os.path.exists(sm) and os.path.getmtime(sm) != m0:
                    break
                time.sleep(0.1)
            lp, last, t_last, t1 = root.p("out/ioctl.log"), -1, time.time(), time.time()
            while time.time() - t_last < 0.5 and time.time() - t1 < 10.0:
                n = os.path.getsize(lp) if os.path.exists(lp) else 0
                if n != last:
                    last, t_last = n, time.time()
                time.sleep(0.05)
            return
        rj, t0 = root.p("var/run/omci-ng/recipe.json"), time.time()
        while time.time() - t0 < spec.get("recipe_wait", 75):
            try:
                runs = (json.load(open(rj)).get("recipe") or {}).get("runs") or []
                if runs and all(r.get("outcome") for r in runs) and time.time() - t0 > 20:
                    break
            except (OSError, ValueError):
                pass
            time.sleep(1)
        time.sleep(2)

    # W1334 §5.2.1 F1: the build's MIB upload is asked to its end (upload_tail, the harness's `grow` hook). An image whose
    # harness predates the hook (`run` on a report's own image, the selftest's calibration) cannot be given it: its run keeps
    # the recorded count and SAYS so (`upload_tail` in its result and on its line), so nothing reads its upload as whole
    import inspect
    grow_ok = "grow" in inspect.signature(m.session).parameters
    kw = {"grow": lambda k, fr, rep, fs: upload_tail(k, fr, rep, fs, m.crc32_i363)} if grow_ok else {}
    # W1334 part T43: --replay — the OLT's change restarts the registration: the session again from its first frame, once
    rp, prep_run = None, prep
    if spec.get("replay"):
        rp = OltReplay(work, [dict(f) for f in frames[:last_k + 1]], kw.get("grow"), wait_recipe)
        if grow_ok:
            kw = {"grow": rp.grow}

        def prep_run(root):
            rp.root = root
            prep(root)
    root, res = m.session(xa, m.Build(xa.cc, os.path.join(work, "build")), work, frames, "ours",
                          ours=xa.ours, prep=prep_run, steps=[(last_k, wait_recipe)], argv_mode=argv_mode, **kw)
    replay, ended = None, []
    if rp:
        replay, res["frames"], ended = rp.finish(res["frames"], grow_ok)
        if replay and replay.get("at") is not None:
            replay["ended"] = {"frames": sum(1 for f in ended if not f.get("synthetic")), "popped": sum(1 for f in ended
                                                                                                       if f["popped"]),
                               "answered": sum(1 for f in ended if f["reply"]),
                               "cli": sum(1 for c in res.get("cli") or [] if c.get("after_k", 0) < replay["at"])}
            res["cli"] = [c for c in res.get("cli") or [] if c.get("after_k", 0) >= replay["at"]]
    fed = len(frames) - 1 - (replay["at"] if replay and replay.get("at") is not None else 0)
    result = {"loop": res.get("loop"), "frames": fed, "popped": sum(1 for f in res["frames"] if f["popped"]),
              "answered": sum(1 for f in res["frames"] if f["reply"]), "stopped": res.get("stopped"),
              "skipped": skipped, "encoder": {k: encmeta.get(k) for k in ("verdicts",)} if isinstance(encmeta, dict) else None,
              "cli": [{"cmd": c["cmd"], "reply": (c.get("reply") or "")[:200]} for c in res.get("cli") or []],
              "recipe": m.recipe_activity(root, os.path.join(work, "ours.syslog")) if hasattr(m, "recipe_activity") else None,
              "sentinel_popped": bool(res["frames"] and res["frames"][-1]["popped"] and res["frames"][-1]["label"] ==
                                      "corpus sentinel")}
    # per frame: the request header and the answer's result byte (OMCI baseline: content[0] of a Create/Set/Delete/Get answer)
    rec_w = [w["request"] for r in p.get("recipe_runs") or [] for w in r.get("writes") or []]
    live_w = [re.sub(r"^rmr\b.*$", lambda mm: "rmr (%d bytes)" % rmr_len(mm.group(0)), x) for x in pol_writes(root)]
    result["recipe_check"] = {"mode": p["recipe"], "recorded_runs": len(p.get("recipe_runs") or []),
                              "recorded_writes": rec_w, "live_writes": live_w,
                              "equal": (rec_w == live_w) if p["recipe"] == "live" and p.get("recipe_runs") else None}
    result["unset_creates"] = unset
    result["create_bodies"] = bodies
    result["olt_vendor_patched"] = oltv
    result["serial"] = dict({k: (info.get("serial") or {}).get(k) for k in ("code", "where", "factory_code")},
                            placed=sorted(["uci:" + k for k in s_uci] + ["env:" + k for k in s_env]))
    # W1095: what omcid made of it (its persona: the device, the stack in force, the serial's code as omcid read it) —
    # corpus_gate.py's positive control that the serial reached the daemon. W1408: read through status_check's ONE reader of a
    # status directory's persona (persona.json; an older image's tree: the member inside omcid.json)
    pe, _pid, _file = _status_check().persona_of_dir(root.p("var/run/omci-ng"))
    ow, _pid, _file = _status_check().owner_of_dir(root.p("var/run/omci-ng"))   # (W1419 P1: the owner's settings as read)
    result["persona"] = persona_record(pe, ow)
    result["harness_template"] = {"name": xa.mib, "why": mib_why}
    result["prior_filled_creates"] = prior
    result["uncalibrated"] = uncal
    result["trimmed_tail"] = trimmed
    result["snapshots"] = {"documents": nsnap, "all_after_the_readback": snap_late}
    want = {}
    for r in recs:
        mm = re.search(r"response .* result (\d+)", r["text"]) if r["dir"] == "up" else None
        if mm:
            want.setdefault(r["tci"], int(mm.group(1)))
    result["result_mismatch"] = [{"k": f.get("k0", f["k"]), "seq": f.get("rec_seq"), "label": f.get("label"),
                                  "ours": int(f["reply"][16:18], 16), "unit": want.get(f["tci"])} for f in res["frames"]
                                 if f.get("reply") and not f.get("synthetic") and f["tci"] in want and
                                 f["frame"][4:6] in ("44", "48", "46") and int(f["reply"][16:18], 16) != want.get(f["tci"])]
    # `reply` = the whole answer without its TCI (hex from byte 2): corpus_gate.py compares answers and reads the MIB upload's
    # (class, instance) pairs from it (W974); `result` stays the first content byte
    # (W1334 §5.2.1 F1: `k` is the frame's recorded index; a frame upload_tail fed carries `synthetic` and the index of the one
    # it follows)
    result["replies"] = [dict({"k": f.get("k0", f["k"]), "seq": f.get("rec_seq"), "req": f["frame"][4:16],
                               "result": (f["reply"] or "")[16:18], "reply": (f["reply"] or "")[4:]},
                              **({"synthetic": True} if f.get("synthetic") else {})) for f in res["frames"]]
    result["grown"] = res.get("grown") or []
    if replay:
        result["replay"] = replay   # (W1334 part T43: the restart and the second pass; every member above is the second's)
    result["upload_tail"] = UPLOAD_TAIL_ASKED if grow_ok else UPLOAD_TAIL_NOT_ASKED
    # omcid's Service Map as the session's end left it (W995: the corpus gate's service_map axis); read after the session, so
    # no compile is still rewriting it
    smt = root.read("var/run/omci-ng/service_map.json")
    try:
        result["service_map"] = json.loads(smt.decode("utf-8")) if smt else None
    except ValueError as e:
        result["service_map"] = {"unparseable": str(e)}
    st = root.read("out/state_pop.txt").decode("latin-1")
    result["state"] = st
    result["state_k"] = (re.match(r"# pop (\d+)", st) or [None, None])[1]
    result["ioctl_log"] = os.path.join(root.R, "out", "ioctl.log")
    result["ioctl_lines_at_term"] = res.get("ioctl_lines_at_term")
    json.dump(result, open(os.path.join(work, "worker.json"), "w"), indent=1, default=str)
    return 0


# ---------------------------------------------------------------------------------------------------------------- end state
def parse_state(text):
    st = {"tconts": {}, "gems": {}, "tbl": {}}
    for l in text.splitlines():
        f = l.split()
        if not f or l.startswith("#"):
            continue
        if f[0] == "tcont":
            st["tconts"][int(f[1])] = dict(x.split("=") for x in f[2:])
        elif f[0] == "gem":
            st["gems"][int(f[1])] = {k: int(v) for k, v in (x.split("=") for x in f[2:])}
        elif f[0] == "tbl":
            st["tbl"][(int(f[1], 16), int(f[2]))] = [int(x, 16) for x in f[3:]]
    return st


def trim_words(v):
    """a table entry's words without its trailing zero words (the store keeps 8; a row is 1-8 wide)"""
    v = list(v)
    while len(v) > 1 and v[-1] == 0:
        v.pop()
    return v


def reply_map(st):
    """the driver's reply text for every command vlan_hw's walk can send (OUR drv_onu_cli*.c formats, W961 §1.6)"""
    out = []
    for gid in range(4096):
        g = st["gems"].get(gid)
        if g:
            d = g["dir"] & 3
            om = g["omci"] if d & 2 else 0
            mc = 1 if (d & 2 and not g["omci"] and g["mc"]) else 0
            out.append("gpegpg %d\terrorcode=0 gem_port_id=%d gem_port_index=%d gem_port_is_omci=%d gem_port_is_mc=%d "
                       "data_direction=%d gem_port_enable=1 encryption_enable=%d " % (gid, gid, g["gpix"], om, mc, d, g["enc"]))
        else:
            out.append("gpegpg %d\terrorcode=-3011 gem_port_id=%d gem_port_index=0 gem_port_is_omci=0 gem_port_is_mc=0 "
                       "data_direction=0 gem_port_enable=0 encryption_enable=0 " % (gid, gid))
    for t, n in ROWS.items():
        w = COP_WORDS.get(t) or PE_WORDS[t]
        for r in range(n):
            d = (st["tbl"].get((t, r)) or [0] * 8)[:w]
            words = list(reversed(d)) if t in COP_WORDS else d
            out.append("gpetr %d %d\terrorcode=0 data=%s " % (t, r, " ".join("%08x" % x for x in words)))
    for k in range(128):
        h = st["tbl"].get((0x11, k)) or [0] * 8
        if not h[1] & 0x80000000:
            out.append('gpevtfg %d\terrorcode=-3011 index=0 vlan_count=0 vlan="" vlan_mask=0 pass_on_match_enable=0 '
                       'tagged_drop_enable=0 tagged_pass_enable=0 ' % k)
            continue
        seg, keys = (h[1] >> 16) & 0x3fff, []
        for i in range(seg, min(seg + 64, 0x400)):
            d0 = (st["tbl"].get((0x12, i)) or [0])[0]
            if not d0 & 0x80000000:
                break
            keys.append(d0 & 0xffff)
            if d0 & 0x40000000:
                break
        out.append('gpevtfg %d\terrorcode=0 index=%d vlan_count=%d vlan="%s" vlan_mask=%d pass_on_match_enable=%d '
                   'tagged_drop_enable=%d tagged_pass_enable=%d ' % (k, k, len(keys), "".join("%d " % x for x in keys),
                                                                    h[0] & 0xffff, (h[0] >> 19) & 1, (h[0] >> 18) & 1,
                                                                    (h[0] >> 17) & 1))
    return "\n".join(out) + "\n"


def run_vh(tree, st, work):
    mp = os.path.join(work, "vh_map.tsv")
    open(mp, "w").write(reply_map(st))
    r = subprocess.run([os.path.join(tree, "vh_host"), mp], capture_output=True, text=True)
    if r.returncode != 0:
        raise Broken("vh_host failed: %s" % r.stderr[-300:])
    return json.loads(r.stdout)


def api_state(ioctl_log, abi, n_term=None, n_from=None):
    """the last in-bytes of every WRITE-direction typed request (cut to the 7.5.1 size_in: bytes beyond never reach the
    driver), keyed (request name, its first in-word), up to the SIGTERM teardown (the ioctl.log line ioctl_lines_at_term) —
    from line n_from on where given (a second pass: from the restart's build, W1334 part T43)"""
    out = {}
    lines = read(ioctl_log).splitlines()
    for l in (lines[:n_term] if n_term else lines)[n_from or 0:]:
        m = re.match(r"^\d+ (onu|optic|sfp) req=0x([0-9a-f]+) size=(\d+) len=(\d+)(?: in=([0-9a-f]*))?", l)
        if not m or not m.group(5):
            continue
        req = int(m.group(2), 16)
        if (req >> 29) & 4 == 0 or req in API_IN_TABLES:
            continue
        name, size_in = abi.get(req, ("0x%08x" % req, 0))
        if re.search(r"_(GET|READ)$", name):     # an _IOWR getter: its in-bytes are the key it reads, not a configuration
            continue
        inb = m.group(5)[:2 * size_in] if size_in else m.group(5)
        key = "%s[%s]" % (name, inb[:8] or "-")
        out[key] = inb
    return dict(sorted(out.items()))


# requests whose effect is already in `tables` / `vlan_hw` (the chip state): TABLE_ENTRY_SET / WRITE, EXT_VLAN_SET, the tagging
# filter pair, and the OMCI send (not a configuration)
WRITE_ACTS = {4, 6, 8, 15, 18, 19, 20, 21, 22, 23, 24, 25, 29}   # G.988 message types that change the MIB or the ONU
API_IN_TABLES = {0x80540500, 0x80540505, 0x84120509, 0xc118055b, 0x8004055c, 0x87c00424}


def load_abi(repo):
    """{request id: (name, size_in)} from the ORACLE-derived ABI tables (port_scoping/oracle_751/abi_{onu,optic}_751.json)"""
    abi = {}
    for n in ("abi_onu_751.json", "abi_optic_751.json"):
        try:
            d = json.load(open(os.path.join(repo, "port_scoping", "oracle_751", n)))
        except (OSError, ValueError):
            continue
        for tbl in d.values():
            for e in (tbl or {}).get("entries") or []:
                try:
                    abi[int(e["idHex"], 16)] = (e["name"], e.get("size_in") or 0)
                except (KeyError, ValueError, TypeError):
                    pass
    return abi


def canon(vh):
    """the vlan_hw section without the indexes the driver / omcid allocate: tagging filters and ext-VLAN sets named by their
    CONTENT, GEM ports by their GEM port ID (VOLATILE)"""
    def h(x):
        return hashlib.sha1(json.dumps(x, sort_keys=True).encode()).hexdigest()[:10]
    tf = {f["idx"]: "tf:" + h({k: v for k, v in f.items() if k != "idx"}) for f in vh.get("tagging_filters") or []}
    ev = {}
    for e in vh.get("ext_vlans") or []:
        body = {"valid": e["valid"], "input_tpid": e["input_tpid"], "output_tpid": e["output_tpid"],
                "rules": [{k: v for k, v in r.items() if k != "row"} for r in e.get("rules") or []]}
        ev[e["idx"]] = "ev:" + h(body)
    gpix = {g["idx"]: g["id"] for g in vh.get("gem_ports") or []}

    def evr(x):
        return None if x is None else dict(x, index=ev.get(x["index"], "ev:?%d" % x["index"]))
    out = {"gem_ports": [], "lan_ports": [], "bridge_ports": [], "tagging_filters": {}, "ext_vlans": {}}
    for g in vh.get("gem_ports") or []:
        c = {k: v for k, v in g.items() if k != "idx"}
        if c.get("us"):
            c["us"] = dict(c["us"], ext_vlan=evr(c["us"].get("ext_vlan")))
        if c.get("ds"):
            c["ds"] = dict(c["ds"], ext_vlan=evr(c["ds"].get("ext_vlan")))
        out["gem_ports"].append(c)
    for lp in vh.get("lan_ports") or []:
        c = dict(lp)
        for k in ("ingress", "egress", "egress2", "mc_ingress", "mc_egress"):
            c[k] = evr(c.get(k))
        out["lan_ports"].append(c)
    for bp in vh.get("bridge_ports") or []:
        c = dict(bp)
        for k in ("ingress_filter", "egress_filter"):
            if c.get(k) is not None:
                c[k] = tf.get(c[k], "tf:?%d" % c[k])
        if c.get("tp_type") == 3 and c.get("tp") in gpix:   # a GEM IWTP port: tp = the gpix (omcid bp_tp_modify(bp, 3, gpix),
            c["tp"] = "gem:%d" % gpix[c["tp"]]              # omcid_api_bridge.c) — named by its GEM port ID
        out["bridge_ports"].append(c)
    for f in vh.get("tagging_filters") or []:
        out["tagging_filters"][tf[f["idx"]]] = {k: v for k, v in f.items() if k != "idx"}
    for e in vh.get("ext_vlans") or []:
        out["ext_vlans"][ev[e["idx"]]] = {"valid": e["valid"], "input_tpid": e["input_tpid"], "output_tpid": e["output_tpid"],
                                         "used_by": sorted(json.dumps(u, sort_keys=True) for u in e.get("used_by") or []),
                                         "rules": [{k: v for k, v in r.items() if k not in ("row",)} for r in e["rules"]]}
    return out


def strip_volatile(vh):
    v = dict(vh)
    v.pop("cost_ms", None)
    return v


# ---------------------------------------------------------------------------------------------------------------- compare
def diff_sections(ours, unit):
    """row-level differences of two vlan_hw sections: [(section, key, ours, unit)]"""
    out = []
    keys = {"gem_ports": "id", "lan_ports": "idx", "bridge_ports": "idx", "tagging_filters": "idx", "ext_vlans": "idx"}
    for sec, k in keys.items():
        a = {x[k]: x for x in ours.get(sec) or []}
        b = {x[k]: x for x in unit.get(sec) or []}
        for key in sorted(set(a) | set(b)):
            if a.get(key) != b.get(key):
                out.append((sec, key, a.get(key), b.get(key)))
    for sec in ("errors",):
        if ours.get(sec) != unit.get(sec):
            out.append((sec, None, ours.get(sec), unit.get(sec)))
    return out


def field_diff(x, y, path=""):
    if isinstance(x, dict) and isinstance(y, dict):
        out = []
        for k in sorted(set(x) | set(y)):
            out += field_diff(x.get(k), y.get(k), path + "." + str(k))
        return out
    if isinstance(x, list) and isinstance(y, list) and len(x) == len(y):
        out = []
        for i, (p, q) in enumerate(zip(x, y)):
            out += field_diff(p, q, "%s[%d]" % (path, i))
        return out
    return [] if x == y else ["%s: ours %s unit %s" % (path or ".", json.dumps(x)[:160], json.dumps(y)[:160])]


def unit_readback(rb):
    for ln, doc in docs_in(rb["file"], "vlan_hw"):
        if ln == rb["line"]:
            return doc["vlan_hw"]
    raise Broken("the read-back %s:%d is gone" % (rb["file"], rb["line"]))


# ---------------------------------------------------------------------------------------------------------------- run
def run(a):
    inv = {i["session"]: i for i in inventory(a.corpus, a.household)}
    names = a.sessions or sorted(inv)
    abi = load_abi(a.repo)
    labels = load_labels(a.labels_file)
    os.makedirs(a.out, exist_ok=True)
    image_onu = None
    if a.config == "identity":
        ip = os.path.join(image_tree(a.repo), IMAGE_GPON_CONFIG)
        image_onu = uci_section(read(ip), "onu")
        if not os.path.isfile(ip) or not image_onu:
            die("the image's shipped gpon config %s holds no onu section (the identity mode's base)" % ip)
    todo, rc = [], 0
    for n in names:
        if n not in inv:
            die("no session %s" % n)
        info = inv[n]
        lab = a.image or info["image"]
        # W1080: the configuration the replay runs under (recorded = as before; the record lists what each mode left out)
        uci, rules, cfg = config_of(info, a.config, a.keep, a.set, image_onu,
                                    omcid_reads(os.path.join(a.trees, lab)) if lab and a.trees else None, a.unset)
        info = dict(info, uci=uci, rules_uci=rules)
        p = plan(info, (START_OF.get(lab) or {}).get("recipe", a.recipe) if a.recipe == "auto" else a.recipe)
        res = {"session": n, "image": lab, "image_why": info["image_why"], "plan": p, "volatile": VOLATILE,
               "inputs": {k: info[k] for k in ("recording", "mib", "template", "omcc_gem", "user_rules", "uci", "rules_uci")}}
        if a.config != "recorded" or a.set or a.unset:
            res["config"] = cfg
        if info.get("restored"):
            res["restored"] = info["restored"]
        res["settings"] = info.get("settings")     # W1334 T37: which settings, and whether the report recorded them
        if a.library or a.local_profile or a.profile_item or a.omcc_run:
            res["profile_inputs"] = {"library": a.library or None, "local_profiles": [os.path.basename(x) for x in a.local_profile],
                                     "profile_items": list(a.profile_item), "omcc_run": a.omcc_run or None}
        if not lab or not p["feed"]:
            res["verdict"] = "NOT RUN: %s" % (info["image_why"] if not lab else p["why"])
            json.dump(res, open(os.path.join(a.out, safe(n) + ".json"), "w"), indent=1, default=str)
            print("%-44s %s" % (n, res["verdict"]))
            continue
        tree = os.path.join(a.trees, lab)
        if not os.path.isfile(os.path.join(tree, "vh_host")):
            die("image tree %s not prepared (corpus_run.py prepare --labels %s)" % (tree, lab))
        work = os.path.join(a.out, "work", safe(n))
        lab_row = label_for(n, labels)
        res["label"] = lab_row
        spec = {"info": info, "plan": p, "tree": tree, "work": work, "trim_tail": not a.no_trim,
                "harness_tree": os.path.join(a.trees, HARNESS_OF[lab]) if lab in HARNESS_OF else None,
                "start": START_OF.get(lab), "mutant": a.mutant, "frame_quiet": a.frame_quiet,
                "olt_vendor": (lab_row or {}).get("olt_vendor"), "onu_replace": a.config != "recorded",
                "unset": list(a.unset), "library": a.library or None, "local_profiles": list(a.local_profile),
                "profile_items": list(a.profile_item), "omcc_run": a.omcc_run or None, "gem_traffic": a.gem_traffic or None}
        if a.gem_traffic:
            res["gem_traffic"] = a.gem_traffic
        if a.replay:
            spec["replay"] = True    # (W1334 part T43: the landing walk's runs only — the corpus gate never passes --replay)
        sp = os.path.join(a.out, "work", safe(n) + ".spec.json")
        os.makedirs(os.path.dirname(sp), exist_ok=True)
        json.dump(spec, open(sp, "w"), indent=1, default=str)
        todo.append((n, res, sp, work, tree))
    procs, i = [], 0
    while i < len(todo) or procs:
        while i < len(todo) and len(procs) < a.jobs:
            n, res, sp, work, tree = todo[i]
            lg = open(sp.replace(".spec.json", ".log"), "w")
            t0 = time.time()
            pr = spawn_tied([sys.executable, "-I", os.path.abspath(__file__), "_worker", "--spec", sp, "--repo", a.repo],
                            stdout=lg, stderr=subprocess.STDOUT)
            procs.append((pr, n, res, work, tree, t0))
            i += 1
        time.sleep(1)
        for x in list(procs):
            pr, n, res, work, tree, t0 = x
            if pr.poll() is None:
                continue
            procs.remove(x)
            res["run_s"] = round(time.time() - t0, 1)
            try:
                if pr.returncode == 3:
                    raise NotRun(read(os.path.join(work, "notrun.txt")))
                if pr.returncode != 0:
                    raise Broken("worker rc %d (log %s)" % (pr.returncode, work + ".log"))
                w = json.load(open(os.path.join(work, "worker.json")))
                if not w["loop"]:
                    raise Broken("our omcid never reached its loop")
                rpl = w.get("replay") or {}
                if rpl.get("error"):
                    raise Broken(rpl["error"])
                if not w["sentinel_popped"] or not w["state"]:
                    raise Broken("the sentinel's state was never dumped (popped %d of %d, stopped %s)"
                                 % (w["popped"], w["frames"], w["stopped"]))
                st = parse_state(w["state"])
                vh = run_vh(tree, st, work)
                res["run"] = {k: w.get(k) for k in ("frames", "popped", "answered", "stopped", "skipped", "cli", "recipe",
                                                    "trimmed_tail", "recipe_check", "prior_filled_creates",
                                                    "unset_creates", "olt_vendor_patched", "result_mismatch",
                                                    "create_bodies", "serial", "harness_template", "upload_tail")}
                if w.get("replay"):
                    res["run"]["replay"] = w["replay"]   # (W1334 part T43: the restart; `run`'s counts are the second pass's)
                res["persona"] = w.get("persona")
                res["vlan_hw"] = strip_volatile(vh)
                res["canon"] = canon(vh)
                # (a second pass: the driver's state since the restart's build — the ended session's writes are not its)
                res["api"] = api_state(w["ioctl_log"], abi, w.get("ioctl_lines_at_term"), rpl.get("build_from"))
                res["service_map"] = service_map_view(w.get("service_map"))
                res["uncalibrated"] = dict(w.get("uncalibrated") or {"marks": []},
                                           in_map=uncalibrated_in_map(res["service_map"],
                                                                      (w.get("uncalibrated") or {}).get("marks")))
                res["tconts"] = {str(k): v for k, v in st["tconts"].items()}
                res["gems"] = {str(k): v for k, v in sorted(st["gems"].items())}
                res["tables"] = {"0x%02x:%d" % k: " ".join("%08x" % x for x in trim_words(v))
                                 for k, v in sorted(st["tbl"].items())}
                res["verdict"] = "RUN"
            except NotRun as e:
                res["verdict"] = "NOT RUN: %s" % e
            except (Broken, OSError, ValueError, KeyError) as e:
                res["verdict"] = "BROKEN PROBE: %s" % e
                rc = 2
            json.dump(res, open(os.path.join(a.out, safe(n) + ".json"), "w"), indent=1, default=str, sort_keys=True)
            nu = len((res.get("uncalibrated") or {}).get("marks") or [])
            ut = (res.get("run") or {}).get("upload_tail")
            rpl = (res.get("run") or {}).get("replay") or {}
            print("%-44s %-6s %s (%.0f s)%s%s%s" % (n, res["image"], res["verdict"][:90], res["run_s"],
                                                    " UNCALIBRATED %d value(s)" % nu if nu else "",
                                                    " upload tail %s" % ut if ut and ut != UPLOAD_TAIL_ASKED else "",
                                                    " — the OLT's change restarted the registration after frame %s: fed again "
                                                    "from the first frame" % rpl.get("after_k") if rpl.get("at") is not None
                                                    else ""), flush=True)
    return rc


def load_labels(path):
    try:
        return json.load(open(path))
    except (OSError, ValueError) as e:
        die("labels %s: %s" % (path, e))


def label_for(session, labels):
    """the tester row whose `sessions` pattern matches the session name (first match)"""
    for row in labels.get("testers") or []:
        if re.search(row["sessions"], session):
            return row
    return None


def safe(n):
    return n.replace(":", "_").replace("/", "_")


def calibrate(a):
    outs = sorted(glob.glob(os.path.join(a.out, "*.json")))
    rows, rc, nb = [], 0, 0
    for f in outs:
        r = json.load(open(f))
        if a.sessions and r["session"] not in a.sessions:
            continue
        rb = (r.get("plan") or {}).get("readback")
        if r.get("verdict", "").startswith("BROKEN"):
            rows.append((r["session"], "BROKEN PROBE", r["verdict"], []))
            nb += 1
            continue
        if r.get("verdict") != "RUN":
            rows.append((r["session"], "NOT CALIBRATABLE", r.get("verdict"), []))
            continue
        if not rb:
            rows.append((r["session"], "NOT CALIBRATABLE", (r.get("plan") or {}).get("readback_refused") or
                         "the report carries no vlan_hw read-back", []))
            continue
        unit = strip_volatile(unit_readback(rb))
        d = diff_sections(r["vlan_hw"], unit)
        det = []
        for sec, key, x, y in d:
            det += ["%s[%s]%s" % (sec, key, s) for s in field_diff(x, y)] if (x and y) else \
                ["%s[%s]: %s" % (sec, key, "ours only" if x else "unit only")]
        cd = field_diff(r["canon"], canon(unit)) if d else []
        verdict = "EQUAL" if not d else ("EQUAL-CANON" if not cd else "DIFFERS")
        if cd:
            rc = max(rc, 1)
        mism = ((r.get("run") or {}).get("result_mismatch")) or []
        recw = [w["request"] for x in (r.get("plan") or {}).get("recipe_runs") or [] for w in x.get("writes") or []]
        if (r.get("plan") or {}).get("recipe") == "recorded" and any(w.startswith("rmr") for w in recw):
            det = ["NOTE the recorded recipe is incomplete: recipe.json names %d injected OMCI message(s) only by size (rmr)"
                   % sum(1 for w in recw if w.startswith("rmr"))] + det
        rows.append((r["session"], verdict, "%s tick %s (%d raw rows differ, %d canonical; %d answers differ from the "
                     "recording's)" % (r["image"], rb["tick"], len(d), len(cd), len(mism)), det + ["canon " + x for x in cd]))
    res = [{"session": s, "verdict": v, "what": w, "rows": det} for s, v, w, det in rows]
    if a.json:
        json.dump(res, open(a.json, "w"), indent=1)
    for s, v, w, det in rows:
        print("%-44s %-16s %s" % (s, v, w))
        for x in det[:a.show]:
            print("      %s" % x)
        if len(det) > a.show:
            print("      … %d more" % (len(det) - a.show))
    cnt = {}
    for _s, v, _w, _d in rows:
        cnt[v] = cnt.get(v, 0) + 1
    print("corpus_run calibrate: %s" % ", ".join("%s %d" % kv for kv in sorted(cnt.items())))
    if nb:
        return 2
    return rc


def check(a):
    rc, n = 0, 0
    for g in sorted(glob.glob(os.path.join(a.goldens, "*.json"))):
        gold = json.load(open(g))
        if a.sessions and gold["session"] not in a.sessions:
            continue
        p = os.path.join(a.out, os.path.basename(g))
        if not os.path.isfile(p):
            print("%-44s MISSING (no end state in %s)" % (gold["session"], a.out))
            rc = 2
            continue
        cur = json.load(open(p))
        n += 1
        if cur.get("verdict") != "RUN":
            print("%-44s %s" % (gold["session"], cur.get("verdict")))
            rc = 2 if "BROKEN" in str(cur.get("verdict")) else max(rc, 1)
            continue
        keys = ("canon",) if a.canon_only else ("canon", "api", "tables", "gems", "tconts")
        dd = field_diff({k: cur.get(k) for k in keys}, {k: gold.get(k) for k in keys})
        print("%-44s %s" % (gold["session"], "SAME" if not dd else "DIFFERS (%d)" % len(dd)))
        for x in dd[:a.show]:
            print("      %s" % x)
        if dd:
            rc = max(rc, 1)
    if n == 0 and rc == 0:
        die("no golden compared")
    return rc


# the session each mutant is tried on: one whose unmutated run calibrates EQUAL AND where the mutated input matters (DATA, W961 §4:
# MEO's two recipe writes leave every driver table as it was — its no-recipe run stays EQUAL —, Wacke r660's recipe builds the
# LAN-port ext-VLAN sets and the management bridge port)
SELFTEST_SESSIONS = {"no-chip": "2026-10-28_r660_meo_jpatriarca", "no-olt-vendor": "2026-10-28_r660_meo_jpatriarca",
                     "no-unset": "2026-10-28_r660_meo_jpatriarca", "no-recipe": "2026-10-23_r660_wacke_veip"}


UPLOAD_TAIL_ASKED = "asked"
UPLOAD_TAIL_NOT_ASKED = "not asked: this image's harness has no feed hook"


def upload_tail(k, fr, reply, frames, mic):
    """W1334 §5.2.1 F1: THE REPLAY ASKS WHAT THE OLT WOULD ASK. A recording's OLT asked as many MIB upload-next as the
    RECORDED module announced; a build that announces more (frame k: a baseline MIB upload, `reply` its answer) is fed the
    missing requests right after the recorded ones of that upload (those before the next MIB upload / reset) — the recording's
    last upload-next frame with the next sequence numbers, a TCI that is neither the previous frame's nor the next recorded
    one's (never 0 in its 15 bits), its MIC recomputed (`mic`: the harness's crc32_i363) where the recorded one was valid,
    marked `synthetic` (corpus_gate.answer_rows / oem_answer_diff take their records into the upload and compare no answer of
    theirs). -> (position, [frames]) | None (the build announces no more, the recording asked none, or its last one is not a
    baseline frame: not synthesised)"""
    b = fr["frame"]
    if len(b) < 8 or b[2] & 0x1F != 13 or not reply or len(reply) < 10 or reply[3] != 0x0A:
        return None
    n = reply[8] << 8 | reply[9]
    rec = []
    for j in range(k + 1, len(frames)):
        act = frames[j]["frame"][2] & 0x1F
        if act in (13, 15):
            break
        if act == 14 and not frames[j].get("synthetic"):
            rec.append(j)
    if not rec or n <= len(rec):
        return None
    j = rec[-1]
    last = frames[j]["frame"]
    if len(last) != 48 or last[3] != 0x0A:
        return None
    nxt = frames[j + 1]["tci"] if j + 1 < len(frames) else None
    seq0 = last[8] << 8 | last[9]
    mic_ok = mic(last[:44]) == int.from_bytes(last[44:48], "big")
    out, prev = [], frames[j]["tci"]
    for i in range(n - len(rec)):
        tci = prev
        while True:
            tci = (tci & 0x8000) | ((tci + 1) & 0x7FFF)
            if tci != prev and tci != nxt and tci & 0x7FFF:
                break
        body = tci.to_bytes(2, "big") + last[2:8] + ((seq0 + 1 + i) & 0xFFFF).to_bytes(2, "big") + last[10:44]
        out.append({"tci": tci, "label": "synthetic upload next", "act": 14, "cls": last[4] << 8 | last[5],
                    "inst": last[6] << 8 | last[7], "synthetic": True, "k0": frames[j].get("k0", j),
                    "frame": body + (mic(body).to_bytes(4, "big") if mic_ok else last[44:48])})
        prev = tci
    return j + 1, out


def upload_tail_cases():
    """upload_tail on synthetic frames (no qemu): [(name, ok)]"""
    def crc(b):
        return sum(b) & 0xFFFFFFFF

    def fr(tci, act, cls=2, inst=0, seq=0):
        body = tci.to_bytes(2, "big") + bytes([0x40 | act, 0x0A]) + cls.to_bytes(2, "big") + inst.to_bytes(2, "big") + \
            seq.to_bytes(2, "big") + bytes(30) + bytes([0, 0, 0, 0x28])
        return {"tci": tci, "act": act, "frame": body + crc(body).to_bytes(4, "big")}

    def ans(count):
        return bytes([0x01, 0x00, 0x2D, 0x0A, 0, 2, 0, 0, count >> 8, count & 0xFF]) + bytes(38)
    feed = [fr(0x10, 13), fr(0x11, 14, seq=0), fr(0x12, 14, seq=1), fr(0x13, 9, 256)]
    got = upload_tail(0, feed[0], ans(4), feed, crc)
    new = got[1] if got else []
    return [("a build announcing 4 where the recording asked 2 is fed 2, after the recorded ones",
             bool(got) and got[0] == 3 and len(new) == 2),
            ("each a copy of the last recorded one: the next sequence numbers, a fresh TCI, its MIC recomputed, marked",
             len(new) == 2 and [x["frame"][8:10] for x in new] == [b"\x00\x02", b"\x00\x03"] and
             [x["tci"] for x in new] == [0x14, 0x15] and all(crc(x["frame"][:44]) == int.from_bytes(x["frame"][44:], "big")
                                                               and x["synthetic"] for x in new)),
            ("a TCI is never the next recorded frame's", upload_tail(0, feed[0], ans(4), [feed[0], feed[1], feed[2],
                                                                                          fr(0x13, 9, 256)], crc)[1][0]["tci"]
             == 0x14),
            ("a build announcing no more than the recording asked is fed nothing",
             upload_tail(0, feed[0], ans(2), feed, crc) is None and upload_tail(0, feed[0], ans(1), feed, crc) is None),
            ("a recording that asked none is fed nothing", upload_tail(0, feed[0], ans(4), [feed[0], feed[3]], crc) is None)]


def persona_record_cases():
    """persona_record over the tree's persona.json fixtures (tests/persona_cells: the renderer's own form) and an older image's
    omcid.json member (no cells[]), each read through status_check's one reader (no qemu): [(name, ok)]"""
    fx = os.path.join(HERE, "..", "..", "tests", "persona_cells")
    out = []
    for n in ("custom", "model", "no_model", "fullest"):
        try:
            doc = json.load(open(os.path.join(fx, "persona.%s.json" % n)))
        except (OSError, ValueError) as e:
            return out + [("BROKEN PROBE: the fixture persona.%s.json cannot be read (%s)" % (n, e), False)]
        pe = _status_check().persona_of_doc(doc)
        row = next((r for r in (pe or {}).get("cells") or [] if r.get("id") == "unsupported"), None)
        rec = persona_record(pe, _status_check().owner_of_doc(doc)) or {}
        out.append(("%s: the record's answer rule is the cells[] row unsupported in force (%s), no `accept` member" % (
            n, ((row or {}).get("in_force") or {}).get("value")),
            row is not None and rec.get("unsupported") == row["in_force"]["value"] and "accept" not in rec and
            rec.get("name") == pe.get("name") and rec.get("local") is (pe.get("base") or {}).get("local")))
    old = {"tool": "omcid", "omcid": {"persona": {"v": 2, "name": "fgw6", "accept": "promiscuous", "base": {"by": "owner"},
                                                  "family": None, "serial_maker_code": "PTIN"}}}
    rec = persona_record(_status_check().persona_of_doc(old)) or {}
    out.append(("an older image's omcid.json member (no cells[]): its own `accept` word, kept as it was written",
                rec.get("accept") == "promiscuous" and "unsupported" not in rec and rec.get("stack_by") == "none" and
                rec.get("maker_code") == "PTIN"))
    return out


def _sim_session(frames, steps, grow, daemon):
    """the harness's feed loop as omcid_exec_diff.session runs it — its grow rule (frames inserted at `at`, the list mutated in
    place, every step at or after `at` moved by what is inserted) and its steps after frame k; daemon(k, frame) plays omcid's
    side of frame k (its log lines) -> (the frames fed, the indexes after which a step ran)"""
    steps, fed, fired = list(steps), [], []
    for k, fr in enumerate(frames):
        daemon(k, fr)
        fed.append(fr)
        add = grow(k, fr, b"answer", frames)
        if add:
            at, new = add
            frames[at:at] = new
            steps = [(sk + len(new) if sk >= at else sk, fn) for sk, fn in steps]
        for sk, fn in steps:
            if sk == k:
                fn()
                fired.append(k)
    return fed, fired


def replay_cases():
    """the second pass on a simulated harness and daemon (no qemu) -> [(name, ok)], then each REPLAY_MUTANTS caught"""
    import tempfile

    class FakeRoot:
        def __init__(self, r):
            self.R = r

    def one(n_rec, restart_at, twice=False, late=False, other=None, synthetic=0):
        with tempfile.TemporaryDirectory(prefix="corpus_replay.") as td:
            os.makedirs(os.path.join(td, "ours", "out"))
            os.makedirs(os.path.join(td, "ours", "etc", "omci-ng"))
            syslog, ioctl = os.path.join(td, "ours.syslog"), os.path.join(td, "ours", "out", "ioctl.log")
            open(syslog, "w").close()
            rec = [{"tci": i + 1, "label": "r%d" % i, "frame": b"f%d" % i} for i in range(n_rec)]
            frames = [dict(f) for f in rec] + [{"label": "s%d" % j, "synthetic": True, "frame": b"s"} for j in range(synthetic)]
            frames.append({"label": "sentinel", "frame": b"z"})
            waits, seq = [], [0]
            rp = OltReplay(td, [dict(f) for f in rec], None, lambda r, p, s: waits.append(len(fed_now)))
            rp.root = FakeRoot(os.path.join(td, "ours"))
            rp._ledger = lambda: ({"asked": []}, None)
            fed_now = []

            def log(path, *lines):
                with open(path, "a") as f:
                    for ln in lines:
                        seq[0] += 1
                        f.write(("%d %s\n" % (seq[0], ln)) if path == ioctl else ln + "\n")

            def daemon(k, fr):
                fed_now.append(fr["label"])
                log(ioctl, "onu EVENT pop=%d elem=60" % k, "onu req=0x80200401 size=4 len=4", "onu EVENT empty")
                second = fr.get("second")
                if late and fr["label"] == "r%d" % (restart_at + 1) and not second:
                    log(syslog, "omcid[1]: " + REREG_OLT_LINE)      # (the change's line read only after the next frame)
                if fr["label"] == "r%d" % restart_at and (not second or twice):
                    if other:
                        log(syslog, "[omcid] MIB rebuilt in-process (by %s: -) in 5 ms" % other)
                        return
                    if not late:
                        log(syslog, "omcid[1]: " + REREG_OLT_LINE)
                    if second:
                        return
                    log(ioctl, "onu req=0x40200402 size=4 len=4", "onu EVENT empty", "onu req=0x80200401 size=4 len=4")
                    log(syslog, "omcid[1]: [omcid] MIB rebuilt in-process (by olt-change: -) in 30 ms, but the ONU does not "
                        "re-register: the PON line is not enabled")
            fired_at = []
            fed, fired = _sim_session(frames, [(n_rec - 1 + synthetic, lambda: fired_at.append(len(fed_now)))], rp.grow,
                                      daemon)
            rec_out, p2, ended = rp.finish([{"k": i} for i in range(len(fed))])
            return [f["label"] for f in fed], fired_at, waits, rec_out, len(p2), len(ended)
    R = ["r%d" % i for i in range(6)]
    out = []
    try:
        fed, fired, waits, rec, n2, n1 = one(6, 3)
        out.append(("a restart after frame 3 of 6: the ended session's frames 4-5 not fed, the session fed again from its first "
                    "frame, then the sentinel; the last step after the second pass's last frame; the record's bounds",
                    fed == R[:4] + R + ["sentinel"] and fired == [10] and not waits and rec["at"] == 4 and rec["after_k"] == 3
                    and not rec["second"] and not rec["error"] and n2 == 7 and n1 == 4 and rec["teardown_from"] == 12
                    and rec["build_from"] == 14))
        fed, fired, waits, rec, _n2, _n1 = one(6, 5)
        out.append(("a restart after the LAST frame: the whole session again; the wait after the second pass's last frame run "
                    "by the hook", fed == R + R + ["sentinel"] and waits == [12] and rec.get("end_wait") == "run"))
        fed, fired, waits, rec, _n2, _n1 = one(6, 3, twice=True)
        out.append(("a second restart at the OLT's change in the second pass: recorded (`second`), never a third pass",
                    fed == R[:4] + R + ["sentinel"] and rec["second"] and rec["restarts"] == 2))
        fed, fired, waits, rec, n2, n1 = one(6, 99)
        out.append(("no restart: the session fed once, no record", fed == R + ["sentinel"] and rec is None and n1 == 0))
        fed, fired, waits, rec, _n2, _n1 = one(6, 3, other="olt-fw-activate")
        out.append(("a re-registration for another cause: said (`other_causes`), not replayed",
                    fed == R + ["sentinel"] and rec["other_causes"] == ["olt-fw-activate"] and rec["at"] is None and
                    not rec["error"]))
        fed, fired, waits, rec, _n2, _n1 = one(6, 3, late=True)
        out.append(("the change read late (its re-registration ran before the next frame was released): an error, nothing "
                    "replayed — the restart cannot be told from the session around it", fed == R + ["sentinel"] and
                    "late" in (rec["error"] or "") and rec["at"] is None))
        fed, fired, waits, rec, _n2, _n1 = one(3, 0, synthetic=5)
        out.append(("more frames pending than the session holds (the upload tail's): all replaced, the hook's wait at the end",
                    fed == ["r0", "r0", "r1", "r2", "sentinel"] and rec.get("end_wait") == "run"))
        lines = ["1 onu EVENT pop=0", "2 onu req=0x1", "3 onu EVENT empty", "4 onu req=0x2", "5 onu EVENT empty", "6 onu req=0x3"]
        out.append(("the restart's bounds: after the closing read the teardown, after rr_drain's reads the build",
                    restart_bounds(lines) == (3, 5) and restart_bounds(lines[:3]) is None and restart_bounds(lines[1:]) is None))
        ev = rereg_events(["x " + REREG_OLT_LINE, "[omcid] re-registration: 2 OMCI message(s) of the ended session dropped",
                           "[omcid] The ONU re-registered with the OLT in-process (by olt-change: -): the PON line",
                           "[omcid] Re-registration (by ubus: x) FAILED: the MIB rebuild returned -1"])
        out.append(("the syslog's restart lines read (the change, a drop, two outcomes and their causes)",
                    ev == [("olt", None), ("drop", 2), ("done", "olt-change"), ("done", "ubus")]))
    except Exception as e:   # noqa: BLE001 — a broken case is a failed case
        out.append(("the replay cases ran (%s: %s)" % (type(e).__name__, e), False))
    return out


def replay_mutants():
    """[(mutant, why, caught)] — every REPLAY_MUTANTS must fail a replay case"""
    res = []
    for m, why in REPLAY_MUTANTS.items():
        REPLAY_MUT.clear()
        REPLAY_MUT.add(m)
        try:
            caught = not all(ok for _n, ok in replay_cases())
        finally:
            REPLAY_MUT.clear()
        res.append((m, why, caught))
    return res


def selftest(a):
    """every runner mutant must make the calibration of a session that is EQUAL unmutated FAIL (a runner that never failed is
    not evidence); rc 0 all bite, 1 a mutant passed, 2 an unmutated run is not EQUAL / BROKEN. A session argument runs every
    mutant on that one session instead of SELFTEST_SESSIONS. First (no qemu): upload_tail's cases (W1334 §5.2.1 F1) and the
    run record's persona (persona_record_cases, W1334 part R3b)."""
    bad = 0
    for name, ok in upload_tail_cases() + persona_record_cases() + replay_cases():
        print("selftest %-100s %s" % (name, "ok" if ok else "FAIL"))
        bad += not ok
    for m, why, caught in replay_mutants():
        print("selftest replay mutant %-20s %s — %s" % (m, "caught" if caught else "NOT CAUGHT", why))
        bad += not caught
    if bad:
        print("corpus_run selftest: FAIL (upload_tail, persona_record)")
        return 1
    base = os.path.join(a.out, "selftest")
    me = [sys.executable, "-I", os.path.abspath(__file__)]
    hh = sum((["--household", h] for h in a.household), [])
    com = ["--repo", a.repo, "--trees", a.trees, "--corpus", a.corpus, "--jobs", "1", "--frame-quiet", str(a.frame_quiet)] + hh
    # (no-serial is not a calibration mutant: the read-back cannot see the persona; corpus_gate.py's persona control catches it)
    pairs = [(m, a.sessions[0] if a.sessions else SELFTEST_SESSIONS[m]) for m in MUTANTS if m in SELFTEST_SESSIONS]
    rc = 0

    def one(s, mu):
        out = os.path.join(base, safe(s), mu or "unmutated")
        subprocess.run(me + ["run", s, "--out", out] + com + (["--mutant", mu] if mu else []), stdout=subprocess.DEVNULL)
        js = os.path.join(out, "calibrate.json")
        subprocess.run(me + ["calibrate", s, "--out", out, "--repo", a.repo, "--corpus", a.corpus, "--json", js] + hh,
                       stdout=subprocess.DEVNULL)
        try:
            return json.load(open(js))[0]["verdict"], json.load(open(os.path.join(out, safe(s) + ".json")))
        except (OSError, ValueError, IndexError, KeyError):
            return "BROKEN PROBE", {}
    for s in sorted({x[1] for x in pairs}):
        v, _r = one(s, "")
        ok = v in ("EQUAL", "EQUAL-CANON")
        print("selftest %-44s %-14s %-16s %s" % (s, "unmutated", v, "ok" if ok else "FAIL: must calibrate EQUAL unmutated"))
        if not ok:
            return 2
        for mu in [m for m, ss in pairs if ss == s]:
            v, r = one(s, mu)
            bites = v == "DIFFERS"
            print("selftest %-44s %-14s %-16s %s — %s" % (s, mu, v, "bites" if bites else "FAIL: calibration still passes",
                                                          MUTANT_WHY[mu]))
            if not bites:
                rc = 1
    print("corpus_run selftest: %s" % ("PASS" if rc == 0 else "FAIL"))
    return rc


def golden_of(r):
    """the stored golden: the session's canonical end state + its API state + the inputs that made it"""
    return {k: r.get(k) for k in ("session", "image", "image_why", "plan", "inputs", "label", "canon", "vlan_hw", "api",
                                  "tables", "gems", "tconts", "volatile")}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("cmd", choices=("prepare", "inventory", "run", "calibrate", "check", "goldens", "selftest", "_worker"))
    ap.add_argument("sessions", nargs="*")
    ap.add_argument("--repo", default=REPO_DEFAULT)
    ap.add_argument("--corpus", default=None)
    ap.add_argument("--household", action="append", default=[])
    ap.add_argument("--trees", default=None)
    ap.add_argument("--labels", default="r660,r657,r653,head")
    ap.add_argument("--worktree", action="store_true", help="prepare: build head from the WORKING TREE of --repo (its COMMIT "
                    "marked +worktree: no golden is pinned from it), not from the commit")
    ap.add_argument("--out", default=None)
    ap.add_argument("--goldens", default=None)
    ap.add_argument("--image", default=None, help="run every session on this image's tree (e.g. head) instead of its own")
    ap.add_argument("--recipe", choices=("auto", "recorded", "live", "off"), default="auto")
    ap.add_argument("--mutant", choices=("",) + MUTANTS, default="", help="a runner mutant (selftest): " + "; ".join(
        "%s = %s" % kv for kv in MUTANT_WHY.items()))
    ap.add_argument("--config", choices=CONFIG_MODES, default="recorded", help="W1080: recorded = stock2's gpon config + "
                    "the report's options (the corpus gate's) · unit = the report's options alone · identity = the image's "
                    "shipped config + only the report's identity and credentials (every other option listed in config.reset)")
    ap.add_argument("--keep", action="append", default=[], help="--config identity: put this recorded option back (repeatable)")
    ap.add_argument("--set", action="append", default=[], help="KEY=VALUE: set this gpon.onu option over the mode's "
                    "configuration (repeatable; a selftest mutant)")
    ap.add_argument("--unset", action="append", default=[], help="KEY: remove this gpon.onu option, from the mode's base "
                    "file too (W1203: T1's replay of an imported profile; repeatable)")
    ap.add_argument("--library", default="", help="a persona library file installed in place of the tree's "
                    "build/personas.json (W1203, T1: the shipped library without the device under test)")
    ap.add_argument("--local-profile", action="append", default=[], help="a local profile file installed under "
                    "/etc/omci-ng/models (one file: its template inline)")
    ap.add_argument("--profile-item", action="append", default=[], help="LIST=ITEM: an item of the owner's custom profile "
                    "(the section u_corpus, gpon.onu.persona naming it, its base the replay's model setting; repeatable)")
    ap.add_argument("--omcc-run", type=int, default=0, metavar="N", help="OUR omcid started with -o N on its command line — "
                    "the OMCC version it runs handed to the daemon, never an option of the configuration (W1334 part O6e (2): "
                    "profile_roundtrip.py's corpus half, the import replayed under the exporting unit's run); 128-255")
    ap.add_argument("--gem-traffic", type=int, default=0, metavar="N", help="every GEM port's counter answers N frames sent, "
                    "the current and the previous interval (the fake driver counts nothing otherwise: a hold of the router "
                    "point by traffic is never seen in a replay; W1334 part KF) — a probe's option, never the gate's")
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--frame-quiet", type=float, default=0.1, help="the harness's --frame-quiet (0.1: MEO's end state identical to 0.3, W961 §4)")
    ap.add_argument("--replay", action="store_true", help="run: a session whose omcid restarts its registration because the "
                    "OLT changed is fed again from its first frame, once, and read from that second pass (the landing walk's "
                    "runs; the corpus gate never passes it)")
    ap.add_argument("--show", type=int, default=12)
    ap.add_argument("--no-trim", action="store_true", help="feed the read-only tail too (every Get after the last write; "
                    "default: not fed — MEO / Wacke r660: the same end state either way, W961 §4)")
    ap.add_argument("--canon-only", action="store_true", help="check: compare only the index-free view (the rework's "
                    "behaviour gate: allocation order may move), not the raw tables / API state")
    ap.add_argument("--json", default="")
    ap.add_argument("--spec", default="")
    ap.add_argument("--labels-file", default=os.path.join(HERE, "corpus_labels.json"))
    def usage_error(msg):              # the documented usage code is 3 (argparse's own is 2 = BROKEN PROBE here)
        ap.print_usage(sys.stderr)
        print("corpus_run: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    a = ap.parse_intermixed_args(argv)    # sessions may follow the options
    # W979: absolute — prepare's `make -C <tree> BIG=<repo>` reads it from inside the tree (a relative --repo failed that build)
    a.repo = os.path.abspath(a.repo)
    a.corpus = a.corpus or os.path.join(a.repo, "port_scoping", "tester_logs")
    a.jobs = max(1, min(a.jobs, 4))
    bad = check_config_args(a.config, a.keep, a.set, a.unset, a.profile_item)
    if not bad and a.omcc_run and not 128 <= a.omcc_run <= 255:
        bad = "--omcc-run wants an OMCC version, 128-255, not %d" % a.omcc_run
    if bad:
        ap.error(bad)
    for k in ("trees", "out", "goldens"):
        if getattr(a, k):
            setattr(a, k, os.path.abspath(getattr(a, k)))
    a.library = os.path.abspath(a.library) if a.library else ""
    a.local_profile = [os.path.abspath(x) for x in a.local_profile]
    for f in ([a.library] if a.library else []) + a.local_profile:
        if not os.path.isfile(f):
            ap.error("no such file: %s" % f)
    if a.cmd == "_worker":
        try:
            return worker(a)
        except Broken as e:
            print("worker: BROKEN PROBE: %s" % e)
            return 2
        except NotRun as e:
            print("worker: NOT RUN: %s" % e)
            open(os.path.join(json.load(open(a.spec))["work"], "notrun.txt"), "w").write(str(e))
            return 3
    if a.worktree and (a.cmd != "prepare" or a.labels != HEAD_LABEL):
        ap.error("--worktree is prepare's, and builds the working tree as the label head alone (--labels head)")
    if a.cmd == "prepare":
        if not a.trees:
            ap.error("--trees DIR is required for %s" % a.cmd)
        return prepare(a)
    if a.cmd == "inventory":
        inv = inventory(a.corpus, a.household)
        for i in inv:
            p = plan(i, a.recipe)
            print("%-44s %-5s feed=%-9s recipe=%-8s readbacks=%d %s" % (i["session"], i["image"] or "-", p["feed"], p["recipe"],
                                                                     len(i["readbacks"]), (i["image_why"] or "")[:60]))
        if a.json:
            json.dump([dict(i, plan=plan(i, a.recipe)) for i in inv], open(a.json, "w"), indent=1, default=str)
        return 0
    if not a.out:
        ap.error("--out DIR is required for %s" % a.cmd)
    if a.cmd == "run":
        if not a.trees:
            ap.error("--trees DIR is required for %s" % a.cmd)
        return run(a)
    if a.cmd == "calibrate":
        return calibrate(a)
    if a.cmd == "selftest":
        if not a.trees:
            ap.error("--trees DIR is required for %s" % a.cmd)
        return selftest(a)
    if a.cmd == "goldens":
        if not a.goldens:
            ap.error("--goldens DIR is required for %s" % a.cmd)
        os.makedirs(a.goldens, exist_ok=True)
        for f in sorted(glob.glob(os.path.join(a.out, "*.json"))):
            r = json.load(open(f))
            if r.get("verdict") == "RUN" and (not a.sessions or r["session"] in a.sessions):
                json.dump(golden_of(r), open(os.path.join(a.goldens, os.path.basename(f)), "w"), indent=1, sort_keys=True)
        return 0
    if a.cmd == "check":
        if not a.goldens:
            ap.error("--goldens DIR is required for %s" % a.cmd)
        return check(a)
    return 3


if __name__ == "__main__":
    sys.exit(main())
