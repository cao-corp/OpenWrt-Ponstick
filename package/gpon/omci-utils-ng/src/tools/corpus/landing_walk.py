#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""landing_walk.py — A LANDING'S WALK, ONE TOOL (W1334 parts T31-T34, T36; W1427 V8, W1431 §6 — the recipe's step 8): a model
landed in the persona library is replayed on recorded OLT sessions and compared, by SIX READINGS, with the same sessions under no
device (B),
under the model as it ships before the landing (BASE), under a sibling device (CONTROL) and under the unit's own settings (C);
every difference is either matched by a row of the landing's DECLARATION (written before the run, each row with its reason) or
reported NOT DECLARED.

    landing_walk.py prepare --trees T [--commit C]          a corpus tree (T/head): the WORKING TREE (corpus_run prepare --worktree)
                                                            or, with --commit, that commit's omci-utils-ng (git archive) — BASE's
    landing_walk.py run --trees T --out OUT [--device D] [--base-trees TB [--base-device D]] [--control D] [--own] [--decl FILE]
                        [--unset KEY]… [--no-trim] [--frame-quiet S] [--config unit|recorded|identity] [--corpus DIR]
                        [--household DIR]… [--jobs N] SESSION…
    landing_walk.py judge --out OUT [--device D] [--base-device D] [--control D] [--decl FILE] [--side NAME=DIR]… SESSION…
    landing_walk.py landed --out OUT [--household DIR]… [--jobs N] [--only FILE]…
                                                            EVERY LANDED WALK re-run and judged at this tree (below)
    landing_walk.py --selftest
    landing_walk.py --time-sites                            prints the TIME_DRIVEN rows src/omcid gives (writes nothing)

THE RUNS (each `corpus_run.py run --image head --config CFG --replay`, OUT/<side>/): A = the tree T with gpon.onu.persona=D (the model by
name) · B = T with no device (only with --device) · BASE = the tree TB (prepare --commit <the landing's start>) with the persona
--base-device (default D) — the model as it ships · CONTROL = T with the sibling device · C (--own) = T with the session's own
settings: no persona set, nothing unset — judged as B is. --unset KEY (repeatable) removes that gpon.onu option on A, B, BASE and
CONTROL ("nothing else typed": the session's identity lines taken out); --no-trim feeds every side the read-only tail (each Get
after the last write: the answers pair more Gets); --frame-quiet S is the runner's per-frame quiet wait (default the runner's 0.1 s;
above omcid's 1-s wake-up an OLT-change re-registration runs before the next frame, so no frame is drained). Without --device, A
is T with no device and BASE (or CONTROL) is required. `judge` reads runs already made (`--side NAME=DIR` points one side at
another corpus_run --out). POSITIVE CONTROL: A's end state must name D as its persona (BASE the base device, CONTROL the sibling)
and B none — else the device was never in force: BROKEN PROBE. C's persona is printed, not checked (the unit's settings may name
one).

THE READINGS, A against each other side, per session (each side's files under OUT/<side>/: the end state <session>.json and
work/<session>/: worker.json, ours.syslog, ours/out/ioctl.log, ours/fix/ior/, ours/var/run/omci-ng/olt_asked.json and omcid.json —
a missing one is BROKEN PROBE; ours/etc/omci-ng/olt_type and olt_kept are read where the run wrote them):
  walk   the frame walk (tools/frame_walk, this tree's) of each end state, its ext-VLAN sets taken in the CANONICAL form below:
         its frame classes per service kind (unicast / multicast) and direction (up: frame -> GEM frame; down: frame -> LAN
         frame): a class the other side delivers and A does not is LOST — never declarable, rc 1; a class only A delivers is
         `walk:gained KIND DIR`; equal classes with another full text `walk:text`; another findings count `walk:findings`. An
         empty walk (no service) or the walk's own BROKEN on a side is BROKEN PROBE. The texts are written to
         OUT/walk/<side>/<session>.walk.txt (the compared, canonical one) and .raw.walk.txt (the tables' own indices) — PRIVATE:
         VLAN and GEM ids of the line; nothing of them is printed.
  end    the end state member by member and, for a dict member, key by key: `end:MEMBER` or `end:MEMBER.KEY`, a key printed with
         its bracketed word masked (`api.FIO_GPE_CFG_SET[*]`) and a numeric key as `#` (GEM and T-CONT ids are the line's). THE
         EXT-VLAN STATE IS READ BY ROLE, NOT BY TABLE INDEX: `canon` is corpus_run's index-free view recomputed over the CANONICAL
         sets — a set named by its content and by the roles that point at it (LAN port L's ingress / egress / egress2 /
         mc_ingress / mc_egress, GEM G's upstream / downstream); a rule without its row and without the end bit (rule table 0x2a
         w1[30], which the driver sets on a set's LAST rule: a position, not a rule — W642 §3); the rules of a set in a canonical
         order that keeps the relative order of every pair whose order decides (both can match one frame and the chip compares
         them in one pass: the frame walk's H-EXT-ORDER, non-default rows first, then default rows) and sorts the rest by content.
         So the same rules per role at other table indices, or in another order where order cannot decide, read EQUAL; another
         rule, another role's set, or another order where it decides reads `end:canon.ext_vlans` / `end:canon.lan_ports` /
         `end:canon.gem_ports`, with one value-free line per role saying what moved. `end:ext_vlan_order`: equal under the walk's
         model, but a default row and a non-default row that can match one frame are in another order — it decides if the chip
         searches every row in row order (H-EXT-ORDER's alternative). `service_map` is compared with its services keyed by id
         (corpus_gate.map_view: their order is no difference). REPRESENTATION — printed under that heading, never a difference,
         never matched by a row: `vlan_hw.*`, the stored `canon.*` and the `tables` the canonical view covers (corpus_gate.COVERED:
         0x11 0x12 0x19 0x21 0x29 0x2a 0x2b 0x41 0x43 0x4c); every other table stays a member. THE RUNS' OWN members are not
         differences (said once per comparison): `run_s` (wall time); against B / CONTROL / C `config`, `inputs.uci` (the option
         the run set) and `persona` (the identity under test); against BASE `persona.model_key` (the model is what moved), and
         `config` / `inputs.uci` / `persona.name` where --base-device differs from D.
         THE OLT AS THE ENGINE LEARNED IT is judged with the end state, from the side's run files (corpus_run's end state holds
         none of it): omcid.json's `olt` (ours/var/run/omci-ng/omcid.json — OLT-G attributes 1-3 as the engine knows them,
         omcid_olt.c omcid_olt_facts_render), the OLT type (ours/etc/omci-ng/olt_type, omcid_equip.h) and the kept OLT
         (ours/etc/omci-ng/olt_kept, the identification record of omcid_olt.h: written only under a persona that states
         modes). VALUE-FREE lines: `end:olt.known` (known or not), `end:olt.vendor_id` / `end:olt.equipment_id` /
         `end:olt.version` (not known / blank — every byte a space or zero / named, or "<kind> on both sides, other values"),
         `end:olt_type` (written or not, or other values), `end:kept_olt` (none / held / a line of another form, which omcid
         reads as no record), `end:kept_olt.vendor` / `.version` (as the facts) and `.by` (the event that made it: olt_g, set N,
         create N). The time of the Set (set_mono_ms) is the run's own. No omcid.json, or one without its `olt` member, is
         BROKEN PROBE.
  asked  omcid's own record of what the OLT asked (olt_asked.json): per (class, action) the set of (answer, result, why) — another
         set is `asked:moved CLASS ACTION`; counts alone moving (the upload's length) are printed, never a difference. A STOP
         (V8) is `asked:stop CLASS ACTION`: a WRITE (create, delete, set, set_table — omcid_asked.c is_write) of a class THE
         MODULE KEEPS (mib_rows.keeps, the product's one predicate) that A answers without carrying it out (kept / as_oem / owner)
         more often than the other side while the other side carries it out more often than A; it passes only on a declaration
         row that carries `stock`: the data that the stock ONT does not carry it out either. AN ABSENT INSTANCE IS NO STOP
         (W1431 §6: V8's stop is a write the class in force did not take on an instance the module HOLDS): where EVERY such
         write of A — each of A's not-carried-out ledger rows of that class and action, by its `instances` (omcid_asked.c: the
         first OMCID_ASKED_INST ids) — names an instance A does not hold and the other side holds, it is `asked:absent CLASS
         ACTION`, an ordinary difference, declared with a `why` naming the model's row (its ids, or `not_created`) and NO
         `stock`. A side HOLDS an instance its MIB upload carries (the `upload` reading's records) or a Create it carried out
         made. It stays `asked:stop` — its text says which — on a write naming an instance A holds or the other side does not,
         on a cut instance list (`instances_more`: on one of those rows, or on A's carried-out Creates of the class, which
         then cannot say what A holds), and on a Create (the instance a Create names is the one it makes: held before it by
         no side).
  req    the driver requests by kind (ours/out/ioctl.log, every request line; named by the oracle-derived ABI tables
         port_scoping/oracle_751/abi_*_751.json, else its hex code): another count is `req:count NAME` (A n, the other side m).
         TIME-DRIVEN requests (TIME_DRIVEN below) are split by WHERE in the log they were issued: BETWEEN OLT FRAMES (after the
         daemon loop's first wait — the log's SELECT-WAIT — outside an OLT frame's handling — from its `EVENT pop` to the next
         `EVENT` line — and outside a `cli` request — its cli.log REQ .. REP seq) they are the daemon's periodic work, whose runs
         depend on the wall time the replay took: printed "time-driven: counted, not judged — NAME: A n, X m between OLT frames"
         where they differ, never a difference; their start-up, frame and `cli` issues are judged as `req:count NAME`. Every other
         request's whole count is judged.
  upload every MIB-upload-next answer (worker.json replies, the runner's fed tail included; corpus_gate.answer_rows: the volatile
         attributes — SysUpTime, a PM interval end time — zeroed, records past the announced count dropped), by ME: a class
         whose instances differ is `upload:instances CLASS`, an attribute whose bytes differ in some instance
         `upload:moved CLASS.ATTR` — an attribute carried on one side only is that attribute's move; `.rest` (the bytes past the
         last attribute carried) only where they can be content: non-zero on a side, an attribute the descriptor table does not
         size in the record, or the same attributes on both sides — the zero padding of a shorter record is no move. NOT MEASURED, never
         "equal": an attribute whose value omcid's getter reads from the driver by a request the fake driver answers with zeros
         (LIVE below; no whole-request fixture in that side's ours/fix/ior), when its bytes are equal — printed per class and
         attribute with its request; its bytes moving is still `upload:moved`.
  drain  the frames a re-registration drains (the side's syslog "re-registration: N OMCI message(s) of the ended session
         dropped" and its N acknowledged requests with no answer): the ENDED SESSION'S on every side — on a side that answered
         the same frame, its olt_asked row (class, message type, instance, result) and its `run.answered` are set aside before
         the comparison; printed per frame (its position, class and message type). A drop count that does not equal the
         unanswered requests is printed and nothing is set aside. Only the drops of the pass a side is judged on are read.

THE SESSION THE OLT WOULD RUN (W1334 part T43, W1434 §7): on a line an ONU that registers again is provisioned again from the MIB
reset. Every side runs with corpus_run's --replay: a side whose daemon RESTARTS ITS REGISTRATION BECAUSE THE OLT CHANGED (the
model's mode follows the OLT it learned) is fed the recorded session again FROM ITS FIRST FRAME, once, on the same daemon, and
EVERY READING OF THAT SIDE IS THE SECOND PASS'S (worker.json `replay`): the end state and the upload are the runner's second
pass; the requests are read from the restart's build on (the build judged in full as that side's start-up, the second pass as
any run; the first pass and the restart's teardown counted, never judged); the ledger is the end's less the ledger at the
restart (the runner's copy, olt_asked.pass1.json: per row (class, action, answer, result, why, owner row) n less the first
pass's; a row the second pass did not add leaves; a first-pass row the end lacks is BROKEN PROBE); only the drops after the
second pass began are read. For every side of a session on which one side restarted, the restart's line — the frame after which,
the ended session's counts (frames fed, answered, driver requests, the teardown's) "counted, not judged" — and the MODE IN FORCE
at the side's end (persona.json's persona.mode) are printed; a re-registration for another cause is said, not replayed. A SECOND
RESTART at the OLT's change in the second pass is `STOP replay:unsettled side X` — the mode does not settle: a stop of the
landing, counted with the stops, which no row declares (a `replay:` row is refused). The daemon decides the mode; the tool
only reads. A replay the runner could not make (an outcome that did not come, a change read late, the ledger not read) is the
runner's BROKEN PROBE, never a first-pass reading.

THE PORT TYPE IN FORCE AND WHOSE WORD IT IS (W1435 §3.1, part T46 (2)): per session, every side's port type at its end and its
layer, read from its persona document (persona.json's persona.cells[] row shape.uni_type: `in_force` {value, from}, `model`
{value, source}): "the session's own setting" (from unit, or profile: the owner's word on that run — the session's recorded
settings), "the model's service point" (model; family: the model's family's), "the module's default" (module) — with what lies
under it. Where EVERY side of a session runs the session's own port type, the session says it confirms NO service point (the walk
reads the same whatever the model states); where every judged session does, the verdict line says so. A side with no persona
document or no such row reads "not read" (nothing confirmed). Printed, never compared: no verdict and no exit code moves.

LIVE (the getters whose bytes come from a driver read; omcid's own sources, cited per row — a getter site in src/omcid the table
does not name fails the selftest): 277 attributes 2, 3 FIO_GPE_EGRESS_QUEUE_CFG_GET (pq_data_read / pq_get) · 256 attribute 3 and
6 attribute 3 FIO_GTC_SERIAL_NUMBER_GET (omcid_equip_volatile_read) · 263 attribute 13 FIO_GTC_STATUS_GET (the same) · 11 attributes
2, 6 FIO_LAN_PORT_CFG_GET (pptp_refresh; the harness's fixture answers port 0 only, so it stays NOT MEASURED).

TIME_DRIVEN (the requests the daemon's periodic work can issue; a table in this file, each row with its issuing functions and the
periodic loop calls reaching them; `--time-sites` prints what the sources give): found by a STATED, MECHANICAL METHOD over
src/omcid/*.[ch] — the daemon loop's calls (omcid_main.c `while (!quit) {`) each classified in LOOP_CALLS (periodic: an interval,
a debounce on quiet, a timer — the alarm / PM / multicast / service-map / TV ticks and the document ticks; armed: one run per OLT
or ubus request — the OLT's tests at their deadline, a queued reload; event; request; plumbing); from each periodic call, every
function reachable by NAME (a call, or a function handed on as a value, in a function body) and every function a call through a
POINTER can reach, resolved by the pointer's NAME — a member (`->update(`, `.notify(`) or a variable (`g_tx(`) reaches every
function assigned to that name anywhere (`.update = fn`, `h->mem_kb = fn`, `g_tx = fn`, a positional struct initialiser, a setter
handed a function that stores its parameter); an issue site is a call of the driver primitives (omci_api_issue / _optic / _fd,
dev_ctl) or of a function passing its parameter on to one, with a request macro or hex literal. The selftest fails on a loop call
not classified, a reachable request the table lacks (named with its site), a row no periodic call reaches, a row citing other
sites. BLIND SPOTS: a pointer reached by a means the method does not read — `(*p)()`, `t[i]()`, a pointer copied from another
pointer — is not followed (`--time-sites` lists the functions on a periodic path holding such a call: today JSON, log and ubus
writers); a macro that calls a function is not expanded (no macro in src/omcid calls an issue primitive). The pointer resolution
by NAME is wide on purpose (an `->update(` reaches every `.update =` of every struct): 107 of the 138 requests with an issue
site; a request in the table loses only its BETWEEN-FRAME judgement, never its frame and start-up one.

THE LANDED WALKS (`landed`, W1334 part T42): every declaration port_scoping/a4_specs/W1334_parts/*_walk*.json says, beside its
rows, HOW its walk runs — its `walk` member: {"devices": [D…] (one judgement per device, the same rows), "sides": ["A", …] (A and
at least one of B BASE CONTROL C), "base_commit": C (BASE's tree: prepare --commit C), "base_device", "control", "unset": [KEY…],
"no_trim", "config", "frame_quiet", "sessions": [S…], "per_side": {SIDE: {"by": "name" | "identity", "unset": [KEY…]}}} — or
the declarations that replace it ("superseded_by": [FILE…]: said, not run). `per_side` states a side AS IT RAN (W1334 part T43):
its own `unset` replaces the recipe's for that side; `by` (A and BASE only) is "name" (the default: gpon.onu.persona = the device)
or "identity" (no persona set: the session's own settings choose the model — the judge still checks the device was in force); an
unknown side, a side not in `sides`, C, an unknown key or value is BROKEN PROBE. A recipe without it runs every side as before. `landed` prepares this tree (the WORKING tree, as `prepare` without --commit) and each base commit once, runs each side
once (a side two declarations or two devices need with the same shape runs once: the household model's A is M25's), then judges
every declaration as it stands, one log a declaration and device (OUT/judge_<file>_<device>.log) and one line each on stdout.
A declaration with neither member, or a malformed one, is BROKEN PROBE — never skipped. The HOUSEHOLD sessions (`household:`)
run only with --household DIR (its holder's; OUT then outside the repository, D12); without it they are not run and their rows
are SET ASIDE, counted on the declaration's line — never judged, never UNUSED. Exit: 0 every declaration PASS · 1 one FAILS · 2
BROKEN PROBE (a tree that did not prepare, a recipe the check cannot run, a judge's own) · 3 usage (OUT not empty included).
It runs at every merge of a part that can move an engine answer: an engine part that moves a landed walk restates the walk's
declaration in its own commit (the row's part and reason), or the check FAILS.

THE DECLARATION (--decl FILE, JSON, written BEFORE the run — never after it):
    {"format": "landing-walk-1", "landing": "<words>", "rows": [
      {"against": "B" | "BASE" | "CONTROL" | "C" | "*", "session": "<name>" (optional: every session), "diff": "<difference id>",
       "device": "<name>" (optional: a declaration judged on several devices — the row is that device's judgement's alone),
       "why": "<the reason>", "stock": "<asked:stop only: the data that the stock ONT does not carry it out>"}]}
A row's `diff` is a difference id as printed, or a prefix ending `.*` (`end:run.*` = every key of `run`). Refused (rc 3): a row
without `why`, an unknown `against`, an `asked:stop` row without `stock`, an `asked:absent` row WITH `stock` (the tool measured
the absence: no hand text stands there), a row naming `walk:lost`. A row no difference uses is
UNUSED (rc 1): a declaration says what moved, never what might — a row naming a representation member is UNUSED too.

OUTPUT: per session and comparison, the walk's value-free counts (services, frame classes per kind and direction), the drained
frames set aside, then each difference DECLARED (row N) / NOT DECLARED / LOST / STOP, the NOT MEASURED attributes and the
representation lines; then UNUSED rows and ONE verdict line. Values of a recording are never printed: kinds, counts, member and
key names, class and attribute numbers, request names, actions, frame and row positions.
EXIT: 0 every difference declared, nothing lost, no row unused · 1 a difference NOT DECLARED, a frame class LOST, an undeclared
STOP or an UNUSED row · 2 BROKEN PROBE (a replay that did not run or is missing, a side's file missing, an empty or broken frame
walk, the device not in force) · 3 usage (a malformed declaration included). NOT MEASURED and representation lines never move the
exit code. --selftest: 0 / 1. --time-sites: 0, or 1 when the method found nothing or a request argument it cannot resolve.
LIMITATIONS: THE SECOND PASS runs on the same daemon after its in-process rebuild (what the module runs on a line: what the rebuild
leaves behind is judged); the build's end is the request log's length when the runner read the outcome line (a periodic request
issued in those few ms is read as start-up); a second-pass ledger row keeps the row's whole instance list (first-pass ids
included). A replay is the OLT's recorded requests fed to our omcid: the OLT's REACTION to another answer (a retry, a MIB reset,
a provisioning it would have sent) is not seen — a session recorded under another identity shows what that OLT asked THAT ONT,
not what it would ask this model. The end state is corpus_run's (the LAST request per key: a start-up value that moved and came
back reads equal). The frame walk sees the GPE tables, not the queues, shapers or timing; `walk:text` names that the text moved,
not where. Only the ext-VLAN allocation is made index-free: a GEM port's gpix, a bridge port's and a tagging filter's index stay
as corpus_run's canon names them (GEM id, content) and as the walk prints them; the DSCP pointer of a set is not compared (an
index of another table); a table row the vlan_hw walk does not reach (a rule row no set points at) is seen only in the
representation. The order rule is conservative: two rules can both match unless a filter field (tag count, Ethertype, VID,
priority, DE) proves they cannot — the TPID filters are not used to prove it. olt_asked counts per (class, action, answer): two
moves inside one row cancel; a STOP is read per class and action, not per attribute — per instance only to tell an absent
instance, and then from what each side's record keeps: a ledger row's first four ids (more is a cut list, a STOP), and the
instances a side held at SOME time (its upload, its carried-out Creates; a Delete is not read), not at the write's instant — an
instance A deleted before the write still reads held (a STOP: the conservative side). The request counts are per kind,
not per frame. TIME-DRIVEN: the replay's pacing is wall time on both ends (the runner's quiet waits, the fake driver's 20-ms poll
slices, omcid's monotonic clock in every tick), so the periodic work runs as often as the replay took: its between-frame counts
are no fact of the model and are not judged — a model change that moves only them (a second multicast service polled, a compile
the debounce ran once more) is seen in the end state, not in `req`. A TIME_DRIVEN request issued between frames by work that is
NOT periodic (a queued reload or re-registration, a ubus call other than `cli`, frames drained after `pe 1`) is counted with the
periodic issues, not judged — the shutdown teardown after the last frame among them; a request outside the table issued by a
periodic path the method cannot see (its blind spots) stays judged and its run-to-run spread can still read as a difference. The windows assume one thread (omcid's loop: a
frame's handling runs from its pop to the next pop). A pinned clock was not built: making the counts reproducible needs the
runner and the daemon on one simulated clock (the runner's waits and the 1-s quiet compile included), which moves every corpus
golden. NOT MEASURED covers
the driver reads of LIVE only: an attribute taken from the system (IP host / IPv6 host interfaces, the image files) is the
harness's environment, and Get answers are read by `asked`, not byte by byte. The OLT the engine learned is read as the run left
it: omcid.json as its last write had it (a fact that moved and came back reads equal), the two files as stored; the mode in force
(persona.json's persona.mode) is printed where a side restarted, never compared; the port type in force is read at the run's
end only (a port type that moved during the run and came back reads as the end's) — what it moves is the MIB, read by `upload`. A drained frame's effect on the end state
of the side that answered it (what its handler wrote) is not set aside — only its answer. The household sessions need --household
and an --out outside the repository (D12); `landed` without --household leaves them out of its reach (their rows set aside: the
household walk's re-judgement is its holder's, `landed --household DIR --out OUT` with OUT outside the repository). `landed`
judges A on the WORKING tree against BASE on a COMMIT: what it reads is the tree as it stands, uncommitted edits included; a
base commit the repository lacks is BROKEN. Each run's own end state is compared, never a golden (corpus_gate.py is the golden's
instrument)."""
import argparse
import copy
import glob
import importlib.util
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_DEFAULT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
FW_DIR = os.path.join(HERE, "..", "frame_walk")
PRESETS = os.path.join(HERE, "..", "..", "src", "presets")
OMCID_SRC = os.path.join(HERE, "..", "..", "src", "omcid")
RUNNER = os.path.join(HERE, "corpus_run.py")
# every side the walk runs is fed the session again from its first frame where the OLT's change restarts its registration
# (corpus_run --replay, W1334 part T43) — the corpus gate's runs never are
RUN_REPLAY = ["--replay"]
FORMAT = "landing-walk-1"
SIDES = ("A", "B", "BASE", "CONTROL", "C")
AGAINST = ("B", "BASE", "CONTROL", "C")
WRITES = ("create", "delete", "set", "set_table")      # omcid_asked.c is_write
NOT_CARRIED = ("kept", "as_oem", "owner")               # omcid_asked.h: answered, nothing carried out
ASKED_DOC = os.path.join("ours", "var", "run", "omci-ng", "olt_asked.json")
IOCTL_LOG = os.path.join("ours", "out", "ioctl.log")
CLI_LOG = os.path.join("ours", "out", "cli.log")
IOR_DIR = os.path.join("ours", "fix", "ior")
OMCID_DOC = os.path.join("ours", "var", "run", "omci-ng", "omcid.json")   # its omcid section's `olt`: omcid_olt_facts_render
OLT_TYPE = os.path.join("ours", "etc", "omci-ng", "olt_type")             # omcid_equip.h OMCID_OLT_TYPE_PATH
OLT_KEPT = os.path.join("ours", "etc", "omci-ng", "olt_kept")             # omcid_olt.h OMCID_OLT_KEPT_PATH (the kept record)
OLT_FACTS = ("vendor_id", "equipment_id", "version")                      # OLT-G attributes 1-3 as the engine knows them
KEPT_LINE = re.compile(r"([0-9a-fA-F]{8})([0-9a-fA-F]{28}) (olt_g|set [1-9][0-9]{0,4}|create [1-9][0-9]{0,4})\n?\Z")
DRAIN = re.compile(r"re-registration: (\d+) OMCI message\(s\) of the ended session dropped")   # omcid_main.c rr_drain's say()
PERSONA_DOC = os.path.join("ours", "var", "run", "omci-ng", "persona.json")   # its persona.mode: the mode in force
END_BIT = 0x40000000                                    # rule table 0x2a w1[30] (W642 §1.2, §3): on a set's LAST valid rule
REF_KEYS = ("ingress", "egress", "egress2", "mc_ingress", "mc_egress")
sys.dont_write_bytecode = True
MUT = set()   # the selftest's mutants (names in MUTANTS)

# THE GETTERS WHOSE BYTES COME FROM A DRIVER READ the fake driver answers with zeros (tools/omcid_exec_diff/README.md: a typed read
# answers its fixture, else zeros; T-CONT / GEM-port / GPE-table reads are modelled). (class, attributes, request, the getter)
LIVE = (
    (277, (2, 3), "FIO_GPE_EGRESS_QUEUE_CFG_GET", "omcid_me_qos.c pq_data_read / pq_get -> omci_api_priority_queue_alloc_size_get"),
    (256, (3,), "FIO_GTC_SERIAL_NUMBER_GET", "omcid_me_equip.c omcid_equip_volatile_read -> omci_api_onu_g_serial_number_get"),
    (6, (3,), "FIO_GTC_SERIAL_NUMBER_GET", "omcid_me_equip.c omcid_equip_volatile_read -> omci_api_onu_g_serial_number_get"),
    (263, (13,), "FIO_GTC_STATUS_GET", "omcid_me_equip.c omcid_equip_volatile_read -> omci_api_ani_g_response_time_get"),
    (11, (2, 6), "FIO_LAN_PORT_CFG_GET", "omcid_me_uni.c pptp_refresh -> omci_api_pptp_ethernet_uni_sensed_type_get / "
     "omci_api_pptp_ethernet_uni_oper_state_get"),
)
# the other getter sites' classes, each with why no byte of it is a zero-answered driver read
NOT_LIVE = {
    257: "attribute 2 the OMCC version (a constant or the persona's), 10 SysUpTime (volatile: zeroed before the compare)",
    263: "attribute 1 a constant (omci_api_ani_g_sr_indication_get answers 1), 7 / 9 zero in the upload without a read",
    266: "attribute 6 by omci_api_gem_interworking_tp_op_state_get: a GEM-port read and a table read, both modelled",
    281: "the operational state by omci_api_gem_interworking_tp_op_state_get: modelled reads",
    311: "omcid's own multicast monitor counters (omci_mcc_port_monitor_data_get): no driver read",
    46: "the bridge-port count by GPE table reads (omci_api_bridge_port_count_get): modelled",
    7: "the image files (swimage_present): no driver read",
    134: "the system's interfaces and resolver (iph_refresh): the harness's environment, no driver read",
    347: "the system's interface and UCI (ip6h_refresh): the harness's environment, no driver read",
}

# THE DAEMON LOOP'S CALLS (omcid_main.c main, the `while (!quit)` body): every function it calls, by what makes it run. PERIODIC =
# work whose runs depend on how much wall time passed (an interval, a debounce on quiet, a timer): its requests are the TIME-DRIVEN
# ones. A call of the loop this dict does not name fails the selftest (a new tick must be classified).
LOOP_CALLS = {
    "omcid_alarm_tick": ("periodic", "the alarm / ARC / loop-detection timers (loop detection sends a frame every interval)"),
    "omcid_pm_tick": ("periodic", "the PM collection, once a second (pm_last + 1000 ms)"),
    "rxlow_tick": ("periodic", "the 1490 nm reading logged once a second while the low-Rx alarm stays raised, at most 30 lines: three "
                   "optic CLI gets that only copy driver state"),
    "omcid_swimage_tick": ("periodic", "the OLT-image capture's memory check, a read every 5 s at most"),
    "mib_copy_expire": ("periodic", "the MIB upload copy's timeout"),
    "omci_mcc_tick": ("periodic", "the multicast core's due timers (aging, the 1-s refresh)"),
    "doc_tick": ("periodic", "omcid.json's coalesced rewrite"),
    "omcid_det_tick": ("periodic", "the provisioned / stall detectors' decisions"),
    "omcid_stats_tick": ("periodic", "omci_stats.json's rate-limited rewrite"),
    "omcid_svc_tick": ("periodic", "the service map: its compile once 1 s passes with no OLT frame (or 10 s with no write), the "
                       "multicast and placed-nowhere traffic polls every 10 s, the router-frame observer's timers"),
    "omcid_tv_tick": ("periodic", "tv.json, after the map this pass compiled"),
    "omcid_asked_tick": ("periodic", "olt_asked.json, at most every 5 s"),
    "omcid_soe_tick": ("periodic", "the upstream timing keeper (W1447 USO), each second: a read of the driver's gtc_alarm text and, at a "
                       "change, the hint file — no driver request"),
    "omcid_api_cli_tick": ("periodic", "the kept rest of a long `cli` reply expires"),
    "omio_counters_clock": ("periodic", "the OMCI counters' stamps, once per pass"),
    "tests_run": ("armed", "a test the OLT asked for, run at its deadline: one run per request, whatever the elapsed time"),
    "rq_run": ("armed", "a queued reload / re-registration (a frame, a signal, a ubus call queued it): one run per request"),
    "omcid_core_drain": ("event", "frames queued while `pe 0` held them"),
    "frame_in": ("event", "one OLT frame"),
    "omci_rx_event": ("event", "the ONU event FIFO"),
    "omci_rx_optic_event": ("event", "the optic event FIFO"),
    "omcid_alarm_onu_event": ("event", "a link / SD-SF / LAN-port event"),
    "omcid_alarm_optic_event": ("event", "an optic event"),
    "omcid_pm_interval_end_event": ("event", "the driver's 15-min interval-end event"),
    "omci_mcc_sys_rx": ("event", "one IGMP / MLD frame"),
    "omcid_det_rx": ("event", "the detectors see one OLT frame"),
    "omcid_ubus_sys_service": ("request", "ubusd: a client's call (the runner's `cli` commands in a replay)"),
    "omcid_sys_swstream_service": ("request", "the image stream's socket: a reader attaching, its report, bytes due to it (no driver "
                                   "request: omcid_swstream.c is pure, the SYS side sends and receives on unix sockets)"),
    "omcid_sys_swstream_pollfds": ("plumbing", "the image stream's descriptors"),
    "omcid_ubus_api_step": ("request", "one deferred API request"),
    "omcid_glue_ubus_take": ("request", "a reload / re-register a ubus call asked for"),
    "rq_push": ("plumbing", "queues a request"), "rq_pop": ("plumbing", "takes a queued request"),
    "omcid_cli_quit_requested": ("plumbing", "a flag"), "omcid_glue_ubus_object": ("plumbing", "a flag"),
    "doc_write": ("plumbing", "writes omcid.json"), "mono_ms": ("plumbing", "the clock"), "poll": ("plumbing", "the wait"),
    "say": ("plumbing", "a log line"), "selfpipe_fd": ("plumbing", "the signal pipe"),
    "selfpipe_next": ("plumbing", "the signal pipe"), "omcid_alarm_next_deadline": ("plumbing", "a deadline"),
    "tests_next_due": ("plumbing", "a deadline"), "omci_mcc_next_due_ms": ("plumbing", "a deadline"),
    "omcid_api_cli_due": ("plumbing", "a deadline"), "omcid_ubus_sys_next_due": ("plumbing", "a deadline"),
    "omcid_ubus_sys_pollfd": ("plumbing", "a descriptor"), "omcid_core_queued": ("plumbing", "a flag"),
    "omcid_notify_enabled": ("plumbing", "a flag"), "omcid_mib_origin": ("plumbing", "a flag"),
}
# THE TIME-DRIVEN REQUESTS: every driver request a PERIODIC loop call can reach in src/omcid (the static method below), with the
# function that issues it and the periodic calls that reach it. Between OLT frames (after the daemon's first wait, outside an OLT
# frame's handling and outside a `cli` request), these requests are counted, never judged. Regenerate the rows with
# `landing_walk.py --time-sites` (it prints them; nothing is written); the selftest fails while they differ from the sources.
# (request, the issuing functions "file function", the periodic loop calls reaching them)
TIME_DRIVEN = (
    ('0x4016cf01', ('omcid_api_equip.c omci_api_ani_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('0x4018cf0d', ('omcid_api_equip.c omci_api_ani_g_update', 'omcid_api_equip.c tx_power_get'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('0x4020cf0c', ('omcid_api_equip.c rx_power_get',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('0x4022cf03', ('omcid_api_equip.c omci_api_ani_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('0x8016cf00', ('omcid_api_equip.c omci_api_ani_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('0x8022cf02', ('omcid_api_equip.c omci_api_ani_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_AGE_GET', ('omcid_api_misc.c omci_api_mac_bridge_port_bridge_table_data_bridge_table_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_AGING_TIME_SET', ('omcid_api_bridge.c omci_api_mac_bridge_service_profile_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_ANI_EXCEPTION_CFG_GET', ('omcid_api_qos.c omci_api_ani_exception_setup', 'omcid_untag.c obs_ready'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_ANI_EXCEPTION_CFG_SET', ('omcid_api_qos.c omci_api_ani_exception_setup',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_BRIDGE_COUNTER_GET', ('omcid_api_pm.c omci_api_mac_bridge_pmhd_cnt_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_BRIDGE_PORT_COUNTER_GET', ('omcid_api_pm.c omci_api_mac_bridge_port_pmhd_cnt_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_BRIDGE_PORT_TOTAL_COUNTER_GET', ('omcid_api_pm.c omci_api_mac_bridge_port_total_get',), ('omcid_svc_tick',)),
    ('FIO_GPE_CFG_GET', ('omcid_api_equip.c omci_api_ani_g_update', 'omcid_api_equip.c omci_api_onu2_g_update', 'omcid_api_gem.c omci_api_gal_ethernet_profile_update', 'omcid_api_qos.c omci_api_priority_scale_get', 'omcid_api_uni.c pptp_config'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_CFG_SET', ('omcid_api_equip.c omci_api_ani_g_update', 'omcid_api_equip.c omci_api_onu2_g_update', 'omcid_api_uni.c pptp_config'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EGRESS_PORT_ENABLE', ('omcid_api_qos.c omci_api_traffic_scheduler_create',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EGRESS_QUEUE_CFG_GET', ('omcid_api_gem.c omci_api_gem_port_network_ctp_update', 'omcid_api_qos.c omci_api_priority_queue_alloc_size_get', 'omcid_api_qos.c omci_api_priority_queue_update'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EGRESS_QUEUE_CFG_SET', ('omcid_api_qos.c omci_api_priority_queue_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EGRESS_QUEUE_CREATE', ('omcid_api_qos.c omci_api_priority_queue_create',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EGRESS_QUEUE_DELETE', ('omcid_api_qos.c omci_api_priority_queue_destroy',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EGRESS_QUEUE_GET', ('omcid_api_qos.c omci_api_priority_queue_destroy',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EGRESS_QUEUE_PATH_GET', ('omcid_api_gem.c omci_api_gem_port_network_ctp_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EXCEPTION_PROFILE_CFG_GET', ('omcid_api_qos.c omci_api_ani_exception_setup', 'omcid_me_lct.c omci_api_lan_exception_setup'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EXCEPTION_PROFILE_CFG_SET', ('omcid_api_qos.c omci_api_ani_exception_setup', 'omcid_me_lct.c omci_api_lan_exception_setup'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EXCEPTION_QUEUE_CFG_GET', ('omcid_untag.c obs_ready',), ('omcid_svc_tick',)),
    ('FIO_GPE_EXT_VLAN_CUSTOM_GET', ('omcid_api_vlan.c ev_custom_ety',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EXT_VLAN_CUSTOM_SET', ('omcid_api_vlan.c ev_custom_ety',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EXT_VLAN_GET', ('omcid_api_mcast.c omci_api_mcast_ext_vlan_set', 'omcid_api_mcast.c omci_api_mcast_zte_ext_vlan_set', 'omcid_api_vlan.c ev_get'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_EXT_VLAN_SET', ('omcid_api_mcast.c omci_api_mcast_ext_vlan_set', 'omcid_api_mcast.c omci_api_mcast_zte_ext_vlan_set', 'omcid_api_vlan.c ev_set'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_FWD_TABLES_CLEANUP', ('omcid_startup.c omci_api_mib_destroy_tail',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_COUNTER_GET', ('omcid_api_pm.c omci_api_gem_port_pmhd_cnt_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_COUNTER_RESET', ('omcid_api_pm.c omci_api_gem_port_pmhd_cnt_reset',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_LOOP_CFG_SET', ('omcid_api_gem.c gem_port_loop_modify',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_PORT_ADD', ('omcid_api_gem.c omci_api_gem_port_network_ctp_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_PORT_DELETE', ('omcid_api_gem.c omci_api_gem_port_network_ctp_destroy',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_PORT_GET', ('omcid_api_bridge.c omci_api_mac_bridge_port_config_data_update', 'omcid_api_gem.c omci_api_gem_interworking_tp_update', 'omcid_api_gem.c omci_api_gem_port_network_ctp_update', 'omcid_api_mcast.c omci_api_gem_interworking_tp_op_state_get'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_PORT_SET', ('omcid_api_bridge.c omci_api_mac_bridge_port_config_data_update', 'omcid_api_gem.c omci_api_gem_port_network_ctp_update'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_GEM_TOTAL_COUNTER_GET', ('omcid_api_pm.c gem_total_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_LAN_EXCEPTION_CFG_GET', ('omcid_me_lct.c omci_api_lan_exception_meter_setup', 'omcid_me_lct.c omci_api_lan_exception_setup', 'omcid_untag.c obs_ready'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_LAN_EXCEPTION_CFG_SET', ('omcid_me_lct.c omci_api_lan_exception_meter_setup', 'omcid_me_lct.c omci_api_lan_exception_setup'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_LONG_FWD_IPV6_MC_FILTER_ADD', ('omcid_mcc.c dev_fwd_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_LONG_FWD_IPV6_MC_PORT_ADD', ('omcid_mcc.c dev_port_ctrl',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_LONG_FWD_IPV6_MC_PORT_DELETE', ('omcid_mcc.c dev_port_ctrl',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY', ('omcid_api_bridge.c wk_entries_add',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_MAC_FILTER_ADD', ('omcid_api_misc.c omci_api_mac_bridge_port_filter_table_entry_add',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_MAC_FILTER_DELETE', ('omcid_api_misc.c omci_api_mac_bridge_port_filter_table_entry_remove',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_METER_CFG_GET', ('omcid_api_mcast.c exc_meter_get',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_METER_CFG_SET', ('omcid_api_mcast.c omci_api_ani_exception_meter_rate_update', 'omcid_api_mcast.c omci_api_ani_exception_meter_reset', 'omcid_api_qos.c omci_api_meter_set', 'omcid_me_lct.c omci_api_pptp_lct_uni_create'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_METER_CREATE', ('omcid_api_qos.c omci_api_meter_create',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_METER_DELETE', ('omcid_api_qos.c omci_api_meter_delete', 'omcid_startup.c omci_api_mib_destroy_tail'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_OMCI_SEND', ('omcid_api.c omci_tx', 'omcid_cli.c c_rms'), ('doc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_OMCI_WINDOW_SET', ('omcid_cli.c swiu_upgrade',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_PARSER_CFG_GET', ('omcid_api_vlan.c omci_api_ext_vlan_cfg_data_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_PARSER_CFG_SET', ('omcid_api_vlan.c omci_api_ext_vlan_cfg_data_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCE_CONSTANTS_GET', ('omcid_api_qos.c omci_api_ani_pcp_set', 'omcid_mcc.c dev_vlan_unaware', 'omcid_startup.c omci_api_mib_destroy_tail'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCE_CONSTANTS_SET', ('omcid_api_qos.c omci_api_ani_pcp_set', 'omcid_mcc.c dev_vlan_unaware', 'omcid_startup.c omci_api_mib_destroy_tail'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCE_COUNTER_GET', ('omcid_api_pm.c sce_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCHEDULER_CFG_GET', ('omcid_api_qos.c omci_api_traffic_scheduler_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCHEDULER_CFG_SET', ('omcid_api_qos.c omci_api_traffic_scheduler_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCHEDULER_CREATE', ('omcid_api_qos.c omci_api_traffic_scheduler_create',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCHEDULER_DELETE', ('omcid_api_qos.c omci_api_traffic_scheduler_create', 'omcid_api_qos.c omci_api_traffic_scheduler_destroy'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SCHEDULER_GET', ('omcid_api_qos.c omci_api_traffic_scheduler_create',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SHORT_FWD_IPV4_MC_FILTER_ADD', ('omcid_mcc.c dev_fwd_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SHORT_FWD_IPV4_MC_PORT_ADD', ('omcid_mcc.c dev_port_ctrl',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SHORT_FWD_IPV4_MC_PORT_DELETE', ('omcid_mcc.c dev_port_ctrl',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY', ('omcid_api_bridge.c wk_ipv4_port_modify',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY', ('omcid_api_misc.c omci_api_mac_mc_port_modify',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TABLE_ENTRY_GET', ('omcid_api_bridge.c omci_api_table_read',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TABLE_ENTRY_READ', ('omcid_api_misc.c omci_api_mac_bridge_port_bridge_table_data_bridge_table_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TABLE_ENTRY_SET', ('omcid_api_bridge.c omci_api_table_write',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TCONT_CREATE', ('omcid_api_gem.c omci_api_tcont_create',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TCONT_DELETE', ('omcid_api_qos.c omci_api_tcont_delete',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TCONT_GET', ('omcid_api_qos.c omci_api_tcont_set',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TCONT_SET', ('omcid_api_qos.c omci_api_tcont_set',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TMU_COUNTER_GET', ('omcid_api_pm.c tmu_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TOD_SYNC_GET', ('omcid_api_equip.c omci_api_olt_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TOD_SYNC_SET', ('omcid_api_equip.c omci_api_olt_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TOKEN_BUCKET_SHAPER_CFG_SET', ('omcid_api_qos.c omci_api_shaper_clean', 'omcid_api_qos.c omci_api_shaper_set'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TOKEN_BUCKET_SHAPER_CREATE', ('omcid_api_qos.c omci_api_priority_queue_create', 'omcid_api_qos.c omci_api_traffic_scheduler_create'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_TOKEN_BUCKET_SHAPER_DELETE', ('omcid_api_qos.c omci_api_priority_queue_destroy', 'omcid_api_qos.c omci_api_traffic_scheduler_destroy'), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_VLAN_FID_ADD', ('omcid_mcc.c dev_fid_get',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_VLAN_TAGGING_FILTER_CREATE', ('omcid_api_vlan.c omci_api_vlan_tagging_filter_data_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GPE_VLAN_TAGGING_FILTER_DELETE', ('omcid_api_vlan.c omci_api_vlan_tagging_filter_data_destroy', 'omcid_api_vlan.c omci_api_vlan_tagging_filter_data_update'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GTC_CFG_GET', ('omcid_api_equip.c omci_api_ani_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GTC_CFG_SET', ('omcid_api_equip.c omci_api_ani_g_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GTC_COUNTER_GET', ('omcid_api_pm.c omci_api_fec_pmhd_cnt_get', 'omcid_api_pm.c omci_api_gal_ethernet_pmhd_cnt_get', 'omcid_api_pm.c omci_api_gem_port_pmhd_cnt_get'), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GTC_COUNTER_RESET', ('omcid_api_pm.c omci_api_gem_port_pmhd_cnt_reset',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GTC_SERIAL_NUMBER_GET', ('omcid_api_equip.c omci_api_onu_g_serial_number_get',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_GTC_STATUS_GET', ('omcid_api_equip.c omci_api_ani_g_response_time_get', 'omcid_api_equip.c omci_api_onu_id_get',
                           'omcid_api_pm.c omci_api_fec_pmhd_cnt_get'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_COUNTER_GET', ('omcid_api_pm.c lan_counter_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_COUNTER_RESET', ('omcid_api_pm.c lan_counter_reset',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_LOOP_CFG_GET', ('omcid_api_uni.c pptp_config',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_LOOP_CFG_SET', ('omcid_api_uni.c pptp_config',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_802_1X_AUTH_CFG_SET', ('omcid_api_misc.c omci_api_dotx_port_ext_pkg_pptp_eth_uni_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_CAPABILITY_CFG_GET', ('omcid_api_uni.c pptp_config',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_CAPABILITY_CFG_SET', ('omcid_api_uni.c pptp_config',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_CFG_GET', ('omcid_api_uni.c lan_cfg_get',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_CFG_SET', ('omcid_api_uni.c omci_api_lan_frame_extra_set', 'omcid_api_uni.c omci_api_pptp_ethernet_uni_destroy', 'omcid_api_uni.c pptp_config'), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_DISABLE', ('omcid_api_uni.c omci_api_pptp_ethernet_uni_disabled',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_ENABLE', ('omcid_api_uni.c omci_api_pptp_ethernet_uni_enabled',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_LOOP_DETECTION_CFG_SET', ('omcid_me_loopdet.c ld_api_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_PORT_LOOP_DETECTION_PACKET_SEND', ('omcid_me_loopdet.c ld_api_packet_send',), ('omcid_alarm_tick',)),
    ('FIO_LAN_PORT_STATUS_GET', ('omcid_api_uni.c lan_status_get',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_LAN_TOTAL_COUNTER_GET', ('omcid_api_pm.c lan_total_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_ONU_VERSION_GET', ('omcid_cli.c c_vig',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_PSM_CFG_SET', ('omcid_api_equip.c omci_api_onu_dyn_pwr_mngmt_ctrl_update',), ('doc_tick', 'omci_mcc_tick', 'omcid_alarm_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
    ('FIO_PSM_COUNTER_GET', ('omcid_api_pm.c omci_api_energy_consumption_pmhd_cnt_get',), ('doc_tick', 'omcid_pm_tick', 'omcid_svc_tick', 'omcid_tv_tick')),
)
ISSUE_PRIMS = {"omci_api_issue": 1, "omci_api_issue_optic": 1, "omci_api_issue_fd": 2, "dev_ctl": 2}   # (the request's argument)


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


_MODS = {}


def mod(name):
    """corpus_run / corpus_gate / fw_input / frame_walk / mib_rows of THIS tree, loaded once"""
    if name not in _MODS:
        if name in ("fw_input", "frame_walk") and FW_DIR not in sys.path:
            sys.path.insert(0, FW_DIR)
        path = {"corpus_run": RUNNER, "corpus_gate": os.path.join(HERE, "corpus_gate.py"),
                "fw_input": os.path.join(FW_DIR, "fw_input.py"), "frame_walk": os.path.join(FW_DIR, "frame_walk.py"),
                "mib_rows": os.path.join(PRESETS, "mib_rows.py")}[name]
        _MODS[name] = _load("lw_" + name, path)
    return _MODS[name]


_ABI = {}


def abi(repo=REPO_DEFAULT):
    """{request id: name} from the oracle-derived ABI tables (corpus_run.load_abi)"""
    if repo not in _ABI:
        _ABI[repo] = {k: v[0] for k, v in mod("corpus_run").load_abi(repo).items()}
    return _ABI[repo]


class Broken(Exception):
    pass


class Usage(Exception):
    pass


# ------------------------------------------------------------------------------------------------------------ the declaration
def load_decl(path):
    """the declaration's rows (list of dicts, each with its 1-based `n`); Usage on a malformed one"""
    if not path:
        return []
    try:
        with open(path, encoding="utf-8") as f:
            d = json.load(f)
    except (OSError, ValueError) as e:
        raise Usage("declaration %s: %s" % (path, e))
    if not isinstance(d, dict) or d.get("format") != FORMAT or not isinstance(d.get("rows"), list):
        raise Usage('declaration %s: {"format": "%s", "landing": …, "rows": [...]} expected' % (path, FORMAT))
    rows = []
    for i, r in enumerate(d["rows"], 1):
        if not isinstance(r, dict) or set(r) - {"against", "session", "device", "diff", "why", "stock"}:
            raise Usage("declaration row %d: members against, session, device, diff, why, stock only" % i)
        if r.get("against") not in AGAINST + ("*",):
            raise Usage("declaration row %d: against is one of %s or *" % (i, ", ".join(AGAINST)))
        if not isinstance(r.get("diff"), str) or not r["diff"].strip():
            raise Usage("declaration row %d: no diff" % i)
        if not isinstance(r.get("why"), str) or not r["why"].strip():
            raise Usage("declaration row %d: no why — every row says its reason" % i)
        if r["diff"].startswith("walk:lost"):
            raise Usage("declaration row %d: a lost frame class is never declared — a service the other side delivers and "
                        "the model does not is a stop of the landing" % i)
        if r["diff"].startswith("replay:"):
            raise Usage("declaration row %d: a mode that does not settle (the registration restarted again in the second "
                        "pass) is never declared — it is a stop of the landing" % i)
        if r["diff"].startswith("asked:stop") and not (isinstance(r.get("stock"), str) and r["stock"].strip()):
            raise Usage("declaration row %d: an asked:stop row carries `stock`: the data that the stock ONT does not carry "
                        "the write out either" % i)
        if r["diff"].startswith("asked:absent") and "stock" in r and "absent_stock_ok" not in MUT:
            raise Usage("declaration row %d: an asked:absent row carries no `stock` — the tool measured that the instance is "
                        "absent; its `why` names the model's row" % i)
        if "session" in r and not isinstance(r["session"], str):
            raise Usage("declaration row %d: session is one session's name" % i)
        if "device" in r and not (isinstance(r["device"], str) and r["device"]):
            raise Usage("declaration row %d: device is one device's name" % i)
        rows.append(dict(r, n=i))
    return rows


def rows_for(rows, device):
    """the rows a judgement of `device` reads: a row naming another device (a declaration judged on several, its `device`
    member) is not that judgement's — neither used nor UNUSED there"""
    return [r for r in rows if "device_ignored" in MUT or r.get("device", device) == device]


def row_matches(r, against, session, diff):
    if r["against"] not in ("*", against) or r.get("session", session) != session:
        return False
    p = r["diff"]
    return diff == p or (p.endswith(".*") and diff.startswith(p[:-1]))


# ------------------------------------------------------------------------------------------------------------ the sides
def work_dir(d, session):
    return os.path.join(d, "work", mod("corpus_run").safe(session))


def load_side(d, session):
    """(end state, olt_asked section | None); Broken when the replay is missing or did not run"""
    ep = os.path.join(d, mod("corpus_run").safe(session) + ".json")
    ap = os.path.join(work_dir(d, session), ASKED_DOC)
    try:
        with open(ep, encoding="utf-8") as f:
            res = json.load(f)
    except (OSError, ValueError) as e:
        raise Broken("%s: no end state (%s)" % (session, e))
    if res.get("verdict") != "RUN":
        raise Broken("%s: the replay did not run (%s)" % (session, str(res.get("verdict"))[:80]))
    asked = None
    if "asked_missing_empty" in MUT and not os.path.exists(ap):
        asked = {"asked": []}
    elif os.path.exists(ap):
        try:
            with open(ap, encoding="utf-8") as f:
                asked = json.load(f).get("olt_asked")
        except (OSError, ValueError) as e:
            raise Broken("%s: olt_asked.json unreadable (%s)" % (session, e))
    return res, asked


def load_work(d, session, repo):
    """the side's run files: {"counts": {request name: n}, "replies": [...], "drained": {k: (class, mt, inst)} | None (the
    count did not match), "drop_n": N, "unanswered": M, "fixtures": {file name}}; Broken when a file is missing"""
    w = work_dir(d, session)
    names = abi(repo)
    counts, between = {}, {}
    cli = []   # the seq ranges of the `cli` requests (cli.log REQ .. REP: the request's ioctls fall between, omcidev_wrap.c)
    try:
        with open(os.path.join(w, CLI_LOG), encoding="utf-8", errors="replace") as f:
            for line in f:
                m = re.match(r"(\d+) CLI (REQ|REP) ", line)
                if m and m.group(2) == "REQ":
                    cli.append([int(m.group(1)), None])
                elif m and cli and cli[-1][1] is None:
                    cli[-1][1] = int(m.group(1))
    except OSError:
        pass   # (no `cli` request in this run)
    if "cli_as_tick" in MUT:
        cli = []
    try:
        with open(os.path.join(w, "worker.json"), encoding="utf-8") as f:
            wk = json.load(f)
    except (OSError, ValueError) as e:
        raise Broken("%s: no worker.json (%s)" % (session, e))
    rp = wk.get("replay") if isinstance(wk.get("replay"), dict) else None
    # W1334 part T43: a SECOND PASS (the OLT's change restarted the registration: corpus_run --replay) — the request log is
    # read from the restart's build on (its start-up, judged in full as a start-up), the ended session and the teardown counted
    second = rp if rp and rp.get("at") is not None and "replay_off" not in MUT else None
    if second and not all(isinstance(second.get(k), int) for k in ("teardown_from", "build_from", "pass2_from",
                                                                      "syslog_pass2")):
        raise Broken("%s: worker.json's replay record names no request-log or syslog bounds" % session)
    started, in_frame = "start_as_tick" in MUT, False
    ended_n, teardown_n = 0, 0
    try:
        with open(os.path.join(w, IOCTL_LOG), encoding="utf-8", errors="replace") as f:
            for idx, line in enumerate(f):
                if second:
                    if idx < second["build_from"]:
                        if re.match(r"\d+ \S+ req=0x", line):
                            if idx < second["teardown_from"]:
                                ended_n += 1
                            else:
                                teardown_n += 1
                        continue
                    started = idx >= second["pass2_from"] or "start_as_tick" in MUT
                if " SELECT-WAIT " in line:            # the daemon loop's first wait: start-up is over
                    started = True
                    continue
                if " onu EVENT " in line:              # a frame popped opens its handling; the next pop (or empty) closes it
                    in_frame = " onu EVENT pop=" in line and "window_off" not in MUT
                    continue
                m = re.match(r"(\d+) \S+ req=0x([0-9a-f]+)", line)
                if m:
                    rq = int(m.group(2), 16)
                    n = names.get(rq, "0x%08x" % rq)
                    counts[n] = counts.get(n, 0) + 1
                    seq = int(m.group(1))
                    if started and not in_frame and not any(a < seq and (b is None or seq < b) for a, b in cli):
                        between[n] = between.get(n, 0) + 1
    except OSError as e:
        raise Broken("%s: no driver request log (%s)" % (session, e))
    replies = wk.get("replies")
    if not isinstance(replies, list):
        raise Broken("%s: worker.json carries no replies" % session)
    drop_n = 0
    try:
        with open(os.path.join(w, "ours.syslog"), encoding="utf-8", errors="replace") as f:
            for idx, line in enumerate(f):
                if second and idx < second["syslog_pass2"]:
                    continue                           # (the ended session's: the first pass)
                m = DRAIN.search(line)
                if m:
                    drop_n += int(m.group(1))
    except OSError as e:
        raise Broken("%s: no ours.syslog (%s)" % (session, e))
    unans = {}
    for r in replies:
        q = r.get("req") or ""
        if len(q) >= 12 and not r.get("reply") and not r.get("synthetic") and int(q[:2], 16) & 0x40:
            unans[r["k"]] = (int(q[4:8], 16), int(q[:2], 16) & 0x1f, int(q[8:12], 16))
    drained = unans if drop_n and len(unans) == drop_n else ({} if not drop_n else None)
    fx = set(os.listdir(os.path.join(w, IOR_DIR))) if os.path.isdir(os.path.join(w, IOR_DIR)) else set()
    return {"counts": counts, "between": between, "replies": replies, "drained": drained, "drop_n": drop_n,
            "unanswered": len(unans), "fixtures": fx, "olt": load_olt(w, session), "replay": rp, "second": bool(second),
            "ended_req": ended_n, "teardown_req": teardown_n, "mode": load_mode(w), "port": load_port(w)}


def load_mode(w):
    """the mode in force at the run's end (persona.json's persona.mode.name): a name, "" (the persona states no modes) or
    None (no persona document)"""
    try:
        with open(os.path.join(w, PERSONA_DOC), encoding="utf-8") as f:
            m = (json.load(f).get("persona") or {}).get("mode")
    except (OSError, ValueError, AttributeError):
        return None
    return (m.get("name") or "") if isinstance(m, dict) else ""


PORT_ROW = "shape.uni_type"   # persona.cells[]'s row of the port type (profile_fields.h: its one home)
OWNERS = {"unit": "the session's own setting", "profile": "the session's own setting (its custom profile)",
          "model": "the model's service point", "family": "the model's family's service point",
          "module": "the module's default"}


def load_port(w):
    """W1435 §3.1 (part T46 (2)): the PORT TYPE IN FORCE at the run's end and WHOSE WORD it is — persona.json's persona.cells[]
    row shape.uni_type (omcid_profile.c cell_shape): `in_force` {value, from} (from: unit | profile = the session's own setting,
    model | family = the model's service point, module = the module's default), `model` {value, source} (what the layers under
    the owner give) and `owner` (his statement, null = none). -> {"in", "from", "model", "model_src", "owner"} or None (no
    persona document, or no such row: "not read" — never a guess)"""
    try:
        with open(os.path.join(w, PERSONA_DOC), encoding="utf-8") as f:
            cells = (json.load(f).get("persona") or {}).get("cells")
    except (OSError, ValueError, AttributeError):
        return None
    row = next((c for c in cells if isinstance(c, dict) and c.get("id") == PORT_ROW), None) if isinstance(cells, list) else None
    if not row or not isinstance(row.get("in_force"), dict):
        return None
    m, o = row.get("model") or {}, row.get("owner")
    return {"in": row["in_force"].get("value"), "from": row["in_force"].get("from"), "model": m.get("value"),
            "model_src": m.get("source"), "owner": o.get("value") if isinstance(o, dict) else None}


def own_port(port):
    """the side's port type in force is the session's own setting (the owner's word on that run: unit or profile)"""
    if "port_own_any" in MUT:
        return bool(port)
    return bool(port) and port["from"] in ("unit", "profile")


def port_lines(got, say):
    """W1435 §3.1 (part T46 (2)): per side, the port type in force and whose word it is; where it is the session's own setting on
    EVERY side, the session confirms NO service point (the walk reads the same whatever the model states). -> True (every side
    the session's own), False (a side the model's or the module's), None (a side not read)"""
    ports = {}
    for side in sorted(got, key=SIDES.index):
        pt = got[side][3].get("port")
        ports[side] = pt
        if not pt:
            say("  side %s: the port type in force: not read (no persona document, or no %s row)" % (side, PORT_ROW))
            continue
        say("  side %s: the port type in force: %s — %s (under it: %s, %s)" % (
            side, pt["in"] or "none", OWNERS.get(pt["from"], "from %s" % pt["from"]), pt["model"] or "none",
            OWNERS.get(pt["model_src"], "from %s" % pt["model_src"])))
    if any(p is None for p in ports.values()):
        return None
    if all(own_port(p) for p in ports.values()):
        say("  the port type in force is the session's own setting on every side: this session confirms NO service point")
        return True
    return False


def second_pass_asked(asked, w, session, name):
    """the second pass's answers: omcid's ledger at the end less its ledger as the second pass started (the runner's copy, read
    from omcid's memory): per row (class, action, answer, result, why, owner row) the count n less the first pass's — a row
    the second pass did not add leaves. Its `instances` stay the row's whole list (the record keeps the first ids it saw)"""
    p = os.path.join(w, name or "olt_asked.pass1.json")
    try:
        with open(p, encoding="utf-8") as f:
            snap = json.load(f).get("olt_asked") or {}
    except (OSError, ValueError, AttributeError) as e:
        raise Broken("%s: the ledger at the restart (%s) is unreadable (%s): the second pass's answers cannot be told" % (
            session, os.path.basename(p), type(e).__name__))
    key = lambda r: tuple(r.get(k) for k in ("class", "action", "answer", "result", "why", "row"))   # noqa: E731
    before = {}
    for r in snap.get("asked") or []:
        before[key(r)] = before.get(key(r), 0) + int(r.get("n") or 0)
    out = copy.deepcopy(asked)
    rows = []
    for r in out.get("asked") or []:
        n = int(r.get("n") or 0) - before.pop(key(r), 0)
        if n > 0:
            rows.append(dict(r, n=n))
    if before:
        raise Broken("%s: the ledger at the restart holds %d row(s) its end does not: the second pass's answers cannot be told"
                     % (session, len(before)))
    out["asked"] = rows
    return out


def load_olt(w, session):
    """THE OLT AS THE ENGINE LEARNED IT, from the side's run files (corpus_run's end state holds none of it): {"facts": omcid.json's
    omcid.olt (known, vendor_id, equipment_id, version — hex or null), "olt_type": the OLT type file's text | None (not written),
    "kept": None (no record) | "another form" (a line omcid reads as no record) | {"vendor", "version", "by"}}; Broken when
    omcid.json is missing, unreadable or holds no `olt` member"""
    p = os.path.join(w, OMCID_DOC)
    try:
        with open(p, encoding="utf-8") as f:
            o = (json.load(f).get("omcid") or {}).get("olt")
    except (OSError, ValueError, AttributeError) as e:
        if "omcid_missing_ok" in MUT and not os.path.exists(p):
            o = {"known": False}
        else:
            raise Broken("%s: no readable omcid.json (omcid's status document: %s) — the OLT the engine learned cannot be "
                         "read" % (session, type(e).__name__))
    if not isinstance(o, dict) or "known" not in o:
        raise Broken("%s: omcid.json holds no `olt` member — the OLT the engine learned cannot be read" % session)
    facts = {"known": bool(o.get("known"))}
    facts.update({k: o.get(k) for k in OLT_FACTS})
    ot = None
    if os.path.isfile(os.path.join(w, OLT_TYPE)):
        with open(os.path.join(w, OLT_TYPE), encoding="utf-8", errors="replace") as f:
            ot = f.read().strip()
    kept = None
    if os.path.isfile(os.path.join(w, OLT_KEPT)):
        with open(os.path.join(w, OLT_KEPT), encoding="ascii", errors="replace") as f:
            t = f.read(128)
        m = KEPT_LINE.match(t)
        n = m.group(3).split()[-1] if m else ""
        kept = ({"vendor": m.group(1).lower(), "version": m.group(2).lower(), "by": m.group(3)}
                if m and (not n.isdigit() or int(n) <= 65535) else "another form")
    return {"facts": facts, "olt_type": ot, "kept": kept}


def persona_name(res):
    return (res.get("persona") or {}).get("name")


# ------------------------------------------------------------------------------------------------------------ the ext-VLAN state by role
def rule_content(r):
    """a rule as it acts: its row dropped, the end bit cleared from its raw words (the driver sets it on the set's last rule)"""
    c = {k: v for k, v in r.items() if k != "row"}
    raw = c.get("raw")
    if isinstance(raw, str) and "end_bit_kept" not in MUT:
        w = raw.split()
        if len(w) == 4 and all(re.fullmatch(r"[0-9a-f]{8}", x) for x in w):
            c["raw"] = "%s %08x %s %s" % (w[0], int(w[1], 16) & ~END_BIT, w[2], w[3])
    return c


def can_both_match(f1, f2):
    """whether one frame can match both rule filters: unless a field proves they cannot (the tag count, the Ethertype, and per
    tag the VID / priority / DE both rules filter on, with other values) — conservative: the TPID filters prove nothing"""
    counts = set(f1.get("tags") or []) & set(f2.get("tags") or [])
    if not counts:
        return False
    e1, e2 = set(f1.get("ethertype") or []), set(f2.get("ethertype") or [])
    if e1 and e2 and not e1 & e2:
        return False
    for n in counts:
        ok = True
        for side in (("outer",) if n >= 1 else ()) + (("inner",) if n >= 2 else ()):
            for fld in ("vid", "prio", "de"):
                a, b = (f1.get(side) or {}).get(fld), (f2.get(side) or {}).get(fld)
                if a is not None and b is not None and a != b:
                    ok = False
        if ok:
            return True
    return False


def order_decides(r1, r2, one_pass=False):
    """whether two rules' relative order can change what a frame gets: both can match one frame and the chip compares them in
    ONE pass (the frame walk's H-EXT-ORDER: non-default rows first, then default rows; one_pass = its alternative, every row in
    row order)"""
    f1, f2 = r1.get("filter") or {}, r2.get("filter") or {}
    if not one_pass and bool(f1.get("default")) != bool(f2.get("default")):
        return False
    return can_both_match(f1, f2)


def canon_rules(rules, one_pass=False):
    """the rules in their canonical order: the smallest-by-content rule whose every earlier rule it must follow is placed — the
    relative order of every pair whose order decides kept, the rest sorted by content (two lists read equal exactly when every
    such pair is in the same order)"""
    items = [(json.dumps(rule_content(r), sort_keys=True), r) for r in rules]
    if "order_free" in MUT:
        return [json.loads(k) for k, _ in sorted(items, key=lambda t: t[0])]
    n = len(items)
    preds = [{j for j in range(i) if order_decides(items[j][1], items[i][1], one_pass)} for i in range(n)]
    done, out = set(), []
    while len(out) < n:
        i = min((i for i in range(n) if i not in done and preds[i] <= done), key=lambda i: (items[i][0], i))
        done.add(i)
        out.append(json.loads(items[i][0]))
    return out


def set_content(e, one_pass=False):
    return {"valid": e.get("valid"), "input_tpid": e.get("input_tpid"), "output_tpid": e.get("output_tpid"),
            "rules": canon_rules(e.get("rules") or [], one_pass)}


def set_roles(vh):
    """{set idx: [role…]} — the LAN ports' and GEM ports' pointers into the ext-VLAN table"""
    roles = {}
    for lp in vh.get("lan_ports") or []:
        for k in REF_KEYS:
            x = lp.get(k)
            if isinstance(x, dict) and x.get("index") is not None:
                roles.setdefault(x["index"], []).append("lan_port[%s].%s" % (lp.get("idx"), k))
    for g in vh.get("gem_ports") or []:
        for k in ("us", "ds"):
            x = (g.get(k) or {}).get("ext_vlan")
            if isinstance(x, dict) and x.get("index") is not None:
                roles.setdefault(x["index"], []).append("gem[%s].%s" % (g.get("id"), k))
    return {i: sorted(v) for i, v in roles.items()}


def canon_vh(vh, one_pass=False):
    """vlan_hw with its ext-VLAN sets RENUMBERED by role and content and their rules in the canonical order (rows, rule
    pointers and the LAN / GEM pointers rewritten to match): what the walk and the end reading compare"""
    if not isinstance(vh, dict) or "index_bound" in MUT:
        return vh
    sets = [e for e in vh.get("ext_vlans") or [] if isinstance(e, dict) and "idx" in e]
    roles = set_roles(vh)
    cont = {e["idx"]: set_content(e, one_pass) for e in sets}
    order = sorted(sets, key=lambda e: (roles.get(e["idx"], ["~"]), json.dumps(cont[e["idx"]], sort_keys=True)))
    new = {e["idx"]: n for n, e in enumerate(order)}
    out = dict(vh)
    out["ext_vlans"] = [dict(e, idx=new[e["idx"]], rule_ptr=new[e["idx"]] * 64,
                             rules=[dict(r, row=new[e["idx"]] * 64 + i) for i, r in enumerate(cont[e["idx"]]["rules"])])
                        for e in order]

    def ref(x):
        return dict(x, index=new.get(x["index"], x["index"])) if isinstance(x, dict) and x.get("index") is not None else x
    out["lan_ports"] = [dict(lp, **{k: ref(lp.get(k)) for k in REF_KEYS if k in lp}) for lp in vh.get("lan_ports") or []]
    gems = []
    for g in vh.get("gem_ports") or []:
        g = dict(g)
        for k in ("us", "ds"):
            if isinstance(g.get(k), dict) and "ext_vlan" in g[k]:
                g[k] = dict(g[k], ext_vlan=ref(g[k]["ext_vlan"]))
        gems.append(g)
    out["gem_ports"] = gems
    return out


def role_lines(vha, vhx, xname, one_pass=False):
    """value-free, per role whose set differs: what moved (rule counts, the same rules or not, the fields that differ)"""
    def by_role(vh):
        sets = {e["idx"]: e for e in vh.get("ext_vlans") or []}
        return {r: set_content(sets[i], one_pass) for i, rs in set_roles(vh).items() if i in sets for r in rs}

    def flat(d, p=""):
        o = {}
        for k, v in d.items():
            o.update(flat(v, p + k + ".")) if isinstance(v, dict) else o.__setitem__(p + k, v)
        return o
    a, x = by_role(vha or {}), by_role(vhx or {})
    out = []
    for role in sorted(set(a) | set(x)):
        ca, cx = a.get(role), x.get(role)
        if ca == cx:
            continue
        if ca is None or cx is None:
            out.append("%s: a set on %s only" % (role, "A" if cx is None else xname))
            continue
        ra, rx = ca["rules"], cx["rules"]
        same = sorted(json.dumps(r, sort_keys=True) for r in ra) == sorted(json.dumps(r, sort_keys=True) for r in rx)
        what = "the same rules, another order where it decides" if same else "other rules"
        fields = set()
        if not same:
            for r in ra:
                fr = flat(r)
                best = min(rx, key=lambda q: sum(fr.get(k) != v for k, v in flat(q).items()), default=None)
                if best is not None:
                    fq = flat(best)
                    fields |= {k for k in set(fr) | set(fq) if fr.get(k) != fq.get(k)}
        other = [k for k in ("valid", "input_tpid", "output_tpid") if ca.get(k) != cx.get(k)]
        out.append("%s: rules A %d, %s %d; %s%s%s" % (role, len(ra), xname, len(rx), what,
                                                      "; fields that differ: %s" % ", ".join(sorted(fields)) if fields else "",
                                                      "; set members that differ: %s" % ", ".join(other) if other else ""))
    return out


# ------------------------------------------------------------------------------------------------------------ reading 1: walk
def walk_of(res, canonical=True):
    """(the frame walk's result, its full text) of one end state, by this tree's frame walk — over the canonical ext-VLAN
    sets (canonical=True) or the tables' own"""
    cg, fi, fw = mod("corpus_gate"), mod("fw_input"), mod("frame_walk")
    st = dict(res, vlan_hw=canon_vh(res.get("vlan_hw"))) if canonical and isinstance(res.get("vlan_hw"), dict) else res
    r = fw.run(fi.normalise(cg.walk_state(st)), sensitivity=False)
    return r, fw.text(r, all_classes=True)


def classes_of(fw):
    """{(kind, dir): {class key}} — kind UC / MC, dir up (frame -> GEM frame) / down (frame -> LAN frame)"""
    out = {}
    for s in fw.get("services") or []:
        kind = "MC" if s.get("is_mc") else "UC"
        for u in s.get("up") or []:
            out.setdefault((kind, "up"), set()).add(json.dumps([u.get("frame"), u.get("gem_frame"), u.get("other_vid")]))
        for d in s.get("down") or []:
            out.setdefault((kind, "down"), set()).add(json.dumps([d.get("frame"), d.get("lan_frame"), d.get("other_vid")]))
    return out


def walk_shape(fw):
    c = classes_of(fw)
    kinds = {}
    for s in fw.get("services") or []:
        k = "MC" if s.get("is_mc") else "UC"
        kinds[k] = kinds.get(k, 0) + 1
    return "%d service(s) (%s); classes %s" % (
        len(fw.get("services") or []), ", ".join("%s %d" % kv for kv in sorted(kinds.items())) or "-",
        ", ".join("%s %s %d" % (k, d, len(v)) for (k, d), v in sorted(c.items())) or "-")


def _text_lines(ta, tx):
    return sum(1 for p, q in zip(ta.splitlines(), tx.splitlines()) if p != q) + abs(len(ta.splitlines()) - len(tx.splitlines()))


def cmp_walk(a, x, xname):
    """[(id, text, lost)] — A's walk (a = (fw, text)) against side x's"""
    (fa, ta), (fx, tx) = a, x
    ca, cx = classes_of(fa), classes_of(fx)
    out = []
    for key in sorted(set(ca) | set(cx)):
        lost = len(cx.get(key, set()) - ca.get(key, set()))
        gained = len(ca.get(key, set()) - cx.get(key, set()))
        if "count_only" in MUT:   # (mutant: the class counts compared, not the classes)
            lost = max(0, len(cx.get(key, ())) - len(ca.get(key, ())))
            gained = max(0, len(ca.get(key, ())) - len(cx.get(key, ())))
        if lost and "lost_off" not in MUT:
            out.append(("walk:lost %s %s" % key, "%d frame class(es) %s delivers and A does not (%s %d, A %d)" % (
                lost, xname, xname, len(cx.get(key, ())), len(ca.get(key, ()))), True))
        if gained:
            out.append(("walk:gained %s %s" % key, "%d frame class(es) A delivers and %s does not" % (gained, xname), False))
    if not out and ta != tx:
        out.append(("walk:text", "the same frame classes, the full text differs in %d line(s)" % _text_lines(ta, tx), False))
    if len(fa.get("findings") or []) != len(fx.get("findings") or []):
        out.append(("walk:findings", "findings A %d, %s %d" % (len(fa.get("findings") or []), xname,
                                                             len(fx.get("findings") or [])), False))
    return out


# ------------------------------------------------------------------------------------------------------------ reading 2: end
_BR = re.compile(r"\[[^\]]*\]")


def key_name(k):
    k = str(k)
    if re.fullmatch(r"\d+", k):
        return "#"
    return _BR.sub("[*]", k)


def covered(k):
    """a `tables` key the canonical view covers (corpus_gate.COVERED)"""
    try:
        return int(str(k).split(":")[0], 16) in mod("corpus_gate").COVERED
    except ValueError:
        return False


def end_view(res, one_pass=False):
    """(the compared end state, its representation): the ext-VLAN state by role (canon over canon_vh), the Service Map's services
    by id, the tables the canonical view does not cover — and, apart, the index-bound members"""
    cr, cg = mod("corpus_run"), mod("corpus_gate")
    if "index_bound" in MUT:
        return dict(res), {}
    v = {k: x for k, x in res.items() if k not in ("canon", "vlan_hw", "tables", "service_map")}
    vh = res.get("vlan_hw")
    v["canon"] = cr.canon(canon_vh(vh, one_pass)) if isinstance(vh, dict) else res.get("canon")
    if "service_map" in res:
        v["service_map"] = cg.map_view(res.get("service_map"))
    tb = res.get("tables")
    rep = {"vlan_hw": vh, "canon": res.get("canon")}
    if isinstance(tb, dict):
        v["tables"] = {k: x for k, x in tb.items() if not covered(k)}
        rep["tables"] = {k: x for k, x in tb.items() if covered(k)}
    elif "tables" in res:
        v["tables"] = tb
    return v, rep


def own_members(against, a, x):
    """the runs' own members of this comparison: {member or member.key: why}"""
    own = {"run_s": "the replay's wall time"}
    if any(isinstance(r.get("run"), dict) and r["run"].get("replay") for r in (a, x)):
        own["run.replay"] = "the restart's record (the second pass, its bounds)"
    if against in ("B", "CONTROL", "C"):
        own.update({"config": "the option the run set", "inputs.uci": "the configuration the run fed",
                    "persona": "the identity under test"})
    else:
        own["persona.model_key"] = "the model is what the landing moves"
        if persona_name(a) != persona_name(x):
            own.update({"config": "the base device's name", "inputs.uci": "the base device's name",
                        "persona.name": "the base device's name"})
    return own


def member_diffs(a, x, own, prefix):
    """[(id, text)] member by member (a dict member key by key), minus the runs' own"""
    out = []
    for m in sorted(set(a) | set(x)):
        if m in own:
            continue
        va, vx = a.get(m), x.get(m)
        if va == vx:
            continue
        if "member_only" in MUT:   # (mutant: only which members exist is compared, not their values)
            if (m in a) != (m in x):
                out.append(("%s%s" % (prefix, m), "present on one side"))
            continue
        if isinstance(va, dict) and isinstance(vx, dict):
            names = {}
            for k in set(va) | set(vx):
                if "%s.%s" % (m, k) in own or va.get(k) == vx.get(k):
                    continue
                n = "%s.%s" % (m, key_name(k))
                names[n] = names.get(n, 0) + 1
            for n, c in sorted(names.items()):
                out.append(("%s%s" % (prefix, n), "differs%s" % (" (%d keys)" % c if c > 1 else "")))
        else:
            out.append(("%s%s" % (prefix, m), "differs"))
    return out


def cmp_end(a, x, against, xname="X"):
    """([(id, text, False)], [representation (id, text)]) — the compared end state, then the index-bound members"""
    own = own_members(against, a, x)
    va, ra = end_view(a)
    vx, rx = end_view(x)
    out = [(i, t, False) for i, t in member_diffs(va, vx, own, "end:")]
    for i, t, _ in list(out):
        if i in ("end:canon.ext_vlans", "end:canon.lan_ports", "end:canon.gem_ports"):
            for ln in role_lines(canon_vh(a.get("vlan_hw")), canon_vh(x.get("vlan_hw")), xname):
                out.append(("  " + ln, None, None))   # (detail lines, not differences)
            break
    if (va.get("canon") == vx.get("canon") and isinstance(a.get("vlan_hw"), dict) and isinstance(x.get("vlan_hw"), dict)
            and "index_bound" not in MUT):
        ca, cx = (mod("corpus_run").canon(canon_vh(r.get("vlan_hw"), True)) for r in (a, x))
        if ca != cx:
            out.append(("end:ext_vlan_order", "equal under the walk's model; a default row and a non-default row that can match "
                        "one frame are in another order — it decides if the chip searches every row in row order", False))
    rep, rows = [], {}
    for i, t in member_diffs(ra, rx, {}, ""):
        m = re.match(r"tables\.(0x[0-9a-f]+):", i)
        if m:
            rows[m.group(1)] = rows.get(m.group(1), 0) + 1
        else:
            rep.append((i, t))
    rep += [("tables.%s" % k, "%d row(s) differ" % n) for k, n in sorted(rows.items())]
    return out, rep


def fact_kind(v):
    """a fact's kind, never its value: not known (null) / blank (every byte a space or zero: an OLT that names none) / named"""
    if v is None:
        return "not known"
    try:
        b = bytes.fromhex(v)
    except (TypeError, ValueError):
        return "unreadable"
    if "blank_named" in MUT:
        return "named"
    return "blank" if all(c in (0x20, 0) for c in b) else "named"


def _kinds(ida, va, vx, xname, kind=fact_kind):
    """[(id, text, False)] when va and vx differ: their kinds, or that they are of one kind with other values"""
    if va == vx or ("olt_kind_only" in MUT and kind(va) == kind(vx)):
        return []
    ka, kx = kind(va), kind(vx)
    return [(ida, "A %s, %s %s" % (ka, xname, kx) if ka != kx else "%s on both sides, other values" % ka, False)]


def cmp_olt(oa, ox, xname):
    """[(id, text, False)] — THE OLT AS THE ENGINE LEARNED IT, A (oa) against side ox (load_olt), value-free: omcid.json's facts
    (end:olt.known, end:olt.vendor_id / .equipment_id / .version), the OLT type (end:olt_type: written or not) and the kept OLT
    (end:kept_olt: none / held / another form; end:kept_olt.vendor / .version as the facts, .by the event that made it)"""
    if "olt_off" in MUT:
        return []
    fa, fx = oa["facts"], ox["facts"]
    out = []
    if fa["known"] != fx["known"]:
        out.append(("end:olt.known", "A %s, %s %s" % ("known" if fa["known"] else "not known", xname,
                                                      "known" if fx["known"] else "not known"), False))
    for k in OLT_FACTS:
        out += _kinds("end:olt." + k, fa.get(k), fx.get(k), xname)
    if "olt_type_off" not in MUT:
        out += _kinds("end:olt_type", oa["olt_type"], ox["olt_type"], xname,
                      lambda v: "not written" if v is None else "written")
    if "kept_off" in MUT:
        return out
    ka, kx = oa["kept"], ox["kept"]

    def held(k):
        return "none" if k is None else "held" if isinstance(k, dict) else "a line of another form (omcid reads no record)"
    if not (isinstance(ka, dict) and isinstance(kx, dict)):
        out += _kinds("end:kept_olt", ka, kx, xname, held)
        return out
    out += _kinds("end:kept_olt.vendor", ka["vendor"], kx["vendor"], xname)
    out += _kinds("end:kept_olt.version", ka["version"], kx["version"], xname)
    if ka["by"] != kx["by"]:
        out.append(("end:kept_olt.by", "the event that made it: A %s, %s %s" % (ka["by"], xname, kx["by"]), False))
    return out


# ------------------------------------------------------------------------------------------------------------ reading 3: asked
def asked_rows(sec):
    """{(class, action): {(answer, result, why): n}}"""
    out = {}
    for r in (sec or {}).get("asked") or []:
        k = (r.get("class"), r.get("action"))
        t = (r.get("answer"), r.get("result"), r.get("why"))
        out.setdefault(k, {})
        out[k][t] = out[k].get(t, 0) + int(r.get("n") or 0)
    return {k: {t: n for t, n in v.items() if n} for k, v in out.items() if any(v.values())}


def ledger_rows(sec, cls, action, answers):
    """the ledger rows of class cls and action whose answer is in `answers`, each still counting (a drained answer set aside
    leaves its row at 0)"""
    return [r for r in (sec or {}).get("asked") or [] if r.get("class") == cls and r.get("action") == action
            and r.get("answer") in answers and int(r.get("n") or 0) > 0]


def held(sec, up, cls, creates=True):
    """(the instance ids a side HOLDS of class cls, whole?) — the ids its MIB upload's records carry and those its carried-out
    Creates made (a Create row's `instances`); not whole when such a Create row's list is cut (`instances_more`)"""
    ids = {i for (c, i) in up or {} if c == cls}
    whole = True
    if creates:
        for r in ledger_rows(sec, cls, "create", ("carried_out",)):
            ids |= set(r.get("instances") or [])
            whole = whole and not r.get("instances_more")
    return ids, whole


def not_absent(sa, sx, ua, ux, c, act, xname):
    """None where EVERY write of class c and action `act` that A answered without carrying it out names an instance A does not
    hold and side x holds (W1431 §6: `asked:absent`), else the words that keep it a STOP"""
    if act == "create" and "absent_create" not in MUT:
        return "a Create (the instance it names is the one it makes: held by no side before it)"
    rows = ledger_rows(sa, c, act, NOT_CARRIED)
    if not rows:
        return "no ledger row of A names its instances"
    if any(r.get("instances_more") or not r.get("instances") for r in rows) and "absent_cut_ok" not in MUT:
        return "a cut instance list (more instances than the record keeps): which instance a write named cannot be said"
    ha, wa = held(sa, ua, c, creates="absent_a_created_ignored" not in MUT)
    if not wa and "absent_create_cut_ok" not in MUT:
        return "a cut list of A's carried-out Creates of the class: what A holds cannot be said"
    hx, _wx = held(sx, ux, c)   # (side x's list cut: it holds at least those — the absent reading can only lose)
    ids = [i for r in rows for i in r.get("instances")]
    a_holds = [i for i in ids if i in ha and "absent_a_ignored" not in MUT]
    x_lacks = [i for i in ids if i not in hx and "absent_x_ignored" not in MUT]
    if "absent_any" in MUT:   # (the mutant: one write on an absent instance suffices)
        return None if any(i not in a_holds and i not in x_lacks for i in ids) else "an instance A holds"
    if a_holds:
        return "%d of the %d instance(s) the writes name A holds" % (len(set(a_holds)), len(set(ids)))
    if x_lacks:
        return "%d of the %d instance(s) the writes name %s does not hold" % (len(set(x_lacks)), len(set(ids)), xname)
    return None


def cmp_asked(sa, sx, xname, ua=None, ux=None):
    """[(id, text, False)] and the count-only moves (printed, never a difference). ua / ux: each side's MIB upload (upload_of) —
    what it holds, read to tell an absent instance (asked:absent) from a write not taken (asked:stop)"""
    keeps = mod("mib_rows").keeps
    if "keeps_any" in MUT:
        keeps = lambda c: True   # noqa: E731
    ra, rx = asked_rows(sa), asked_rows(sx)
    out, counts = [], []
    for k in sorted(set(ra) | set(rx), key=lambda t: (t[0] if isinstance(t[0], int) else -1, str(t[1]))):
        da, dx = ra.get(k, {}), rx.get(k, {})
        if da == dx:
            continue
        c, act = k
        na = sum(n for t, n in da.items() if t[0] in NOT_CARRIED)
        nx = sum(n for t, n in dx.items() if t[0] in NOT_CARRIED)
        ca = sum(n for t, n in da.items() if t[0] == "carried_out")
        cx = sum(n for t, n in dx.items() if t[0] == "carried_out")
        if (act in WRITES and isinstance(c, int) and keeps(c) and na > nx and cx > ca and "stop_off" not in MUT):
            why = not_absent(sa, sx, ua, ux, c, act, xname) if "absent_off" not in MUT else "the reading off"
            if why is None:
                n_i = len({i for r in ledger_rows(sa, c, act, NOT_CARRIED) for i in r.get("instances")})
                out.append(("asked:absent %s %s" % (c, act), "a write of a kept class A answers %d time(s) without carrying it "
                            "out (%s %d), every one on an instance A does not hold and %s holds (%d instance(s)); %s carries "
                            "out %d time(s) (A %d)" % (na, xname, nx, xname, n_i, xname, cx, ca), False))
                continue
            out.append(("asked:stop %s %s" % (c, act), "a write of a kept class A answers %d time(s) without carrying it out "
                        "(%s %d) and %s carries out %d time(s) (A %d); not an absent instance: %s" % (
                            na, xname, nx, xname, cx, ca, why), False))
        elif set(da) != set(dx):
            sh = lambda d: ", ".join("%s %s%s" % (t[0], t[1], " " + t[2] if t[2] else "") for t in sorted(d, key=str)) or "-"  # noqa
            out.append(("asked:moved %s %s" % (c, act), "answers A {%s}, %s {%s}" % (sh(da), xname, sh(dx)), False))
        else:
            counts.append("%s %s" % (c, act))
    return out, counts


# ------------------------------------------------------------------------------------------------------------ reading 4: req
def time_names():
    if "time_judged" in MUT:
        return set()
    return {r[0] for r in TIME_DRIVEN}


def cmp_req(wa, wx, xname):
    """([(id, text, False)], [time-driven line]) — the request counts: a TIME_DRIVEN request's issues between OLT frames are
    counted and printed, never judged (its start-up, frame and `cli` issues are); every other request's whole count is judged"""
    if "counts_off" in MUT:
        return [], []
    tn = time_names()
    ba, bx = wa.get("between") or {}, wx.get("between") or {}

    def judged(w, b, n):
        return w["counts"].get(n, 0) - (b.get(n, 0) if n in tn or "time_all" in MUT else 0)
    out = [("req:count %s" % n, "A %d, %s %d%s" % (judged(wa, ba, n), xname, judged(wx, bx, n),
                                                  " (outside the daemon's periodic work)" if n in tn else ""), False)
           for n in sorted(set(wa["counts"]) | set(wx["counts"])) if judged(wa, ba, n) != judged(wx, bx, n)]
    roots = {r[0]: r[2] for r in TIME_DRIVEN}
    lines = ["time-driven: counted, not judged — %s: A %d, %s %d between OLT frames (the daemon's periodic work: %s)" % (
        n, ba.get(n, 0), xname, bx.get(n, 0), ", ".join(roots.get(n, ()))) for n in sorted(tn & (set(ba) | set(bx)))
        if ba.get(n, 0) != bx.get(n, 0)]
    return out, lines


# ------------------------------------------------------------------------------------------------------------ reading 5: upload
def upload_of(replies):
    """{(class, inst): {field: bytes}} of every MIB-upload-next answer in the announced count (the runner's fed tail included)"""
    cg = mod("corpus_gate")
    fed = []
    try:
        rows, _ = cg.answer_rows(replies, fed)
    except ValueError as e:
        raise Broken("the replies carry no whole answer (%s)" % e)
    recs = [f for r in rows if r[1][:2] in ("4e", "0e") for f in r[4]] + [f for _k, fs in fed for f in fs]
    out = {}
    for cls, inst, fields in recs:
        out.setdefault((cls, inst), {}).update(fields)
    # which instances carry an attribute the descriptor table does not size (their `rest` holds that attribute's bytes, so it is
    # content): an extended record emits `rest` only then; a baseline record's mask is read here (every upload-next reply,
    # synthetic ones included — a flag more only makes `rest` compared, never less)
    lay = cg.me_layout()
    unknown = set()
    for r in replies:
        rep = r.get("reply") or ""
        if (r.get("req") or "")[:2] not in ("4e", "0e") or len(rep) < 24:
            continue
        b = bytes.fromhex(cg.normalise_answer(rep)[0])
        if b[1] == 0x0b:
            continue
        cls, inst, mask = (int.from_bytes(b[i:i + 2], "big") for i in (6, 8, 10))
        if any(mask & (0x8000 >> (n - 1)) and n not in (lay.get(cls) or {}) for n in range(1, 17)):
            unknown.add((cls, inst))
    for (cls, inst), f in out.items():
        f["\0unknown"] = (cls, inst) in unknown
    return out


def rest_is_move(fa, fx):
    """W1334 part T32 follow-up: the bytes after the last attribute a record carries are compared as a move only when they can be
    content — non-zero on a side, an attribute the descriptor table does not size in either record (its bytes are in `rest`), or
    the same attributes on both sides (the same layout, so equal-length padding that differs is not padding). An attribute present
    on one side only is that attribute's move (its own field): the zero padding that moves with it is not a second one"""
    ra, rx = fa.get("rest"), fx.get("rest")
    if ra == rx:
        return False
    if "rest_padding" in MUT:
        return True
    if "rest_ignored" in MUT:
        return False
    keys = lambda f: {k for k in f if k.isdigit()}   # noqa: E731
    return (any(ra or b"") or any(rx or b"") or fa.get("\0unknown") or fx.get("\0unknown") or keys(fa) == keys(fx))


def live_measured(fixtures, repo):
    """{(class, attr): (request, measured?)} — measured when that side's fake driver answers the request from a whole-request
    fixture (/fix/ior/<req>.bin), else zeros"""
    ids = {v: k for k, v in abi(repo).items()}
    out = {}
    for cls, attrs, req, _g in LIVE:
        rq = ids.get(req)
        meas = rq is not None and ("%x.bin" % rq) in fixtures
        for a in attrs:
            out[(cls, a)] = (req, meas)
    return out


def cmp_upload(ua, ux, la, lx, xname):
    """([(id, text, False)], [NOT MEASURED line]) — A's upload against side x's, by ME"""
    if "upload_off" in MUT:
        return [], []
    out, nm = [], {}
    cls_a, cls_x = {}, {}
    for (c, i) in ua:
        cls_a.setdefault(c, set()).add(i)
    for (c, i) in ux:
        cls_x.setdefault(c, set()).add(i)
    for c in sorted(set(cls_a) | set(cls_x)):
        sa, sx = cls_a.get(c, set()), cls_x.get(c, set())
        if sa != sx:
            out.append(("upload:instances %d" % c, "A %d, %s %d instance(s); %d on one side only" % (
                len(sa), xname, len(sx), len(sa ^ sx)), False))
    moved = {}
    for key in sorted(set(ua) & set(ux)):
        fa, fx = ua[key], ux[key]
        for f in sorted((set(fa) | set(fx)) - {"\0unknown"}, key=lambda s: (not s.isdigit(), int(s) if s.isdigit() else 0, s)):
            if f == "rest":
                if rest_is_move(fa, fx):
                    moved[(key[0], f)] = moved.get((key[0], f), 0) + 1
                continue
            live = f.isdigit() and ((key[0], int(f)) in la or (key[0], int(f)) in lx)
            meas = live and la.get((key[0], int(f)), ("", True))[1] and lx.get((key[0], int(f)), ("", True))[1]
            if fa.get(f) != fx.get(f):
                moved[(key[0], f)] = moved.get((key[0], f), 0) + 1
            elif live and not meas and "live_equal" not in MUT:
                req = (la.get((key[0], int(f))) or lx.get((key[0], int(f))))[0]
                nm.setdefault((key[0], f, req), 0)
                nm[(key[0], f, req)] += 1
    for (c, f), n in sorted(moved.items(), key=lambda t: (t[0][0], str(t[0][1]))):
        live = f.isdigit() and ((c, int(f)) in la)
        out.append(("upload:moved %d.%s" % (c, f), "%d instance(s)%s" % (
            n, " (a value omcid reads from the driver: both sides' come from the fake driver's answer)" if live else ""), False))
    lines = ["NOT MEASURED %d.%s — %d instance(s): its bytes are the fake driver's answer to %s (zeros), equal on both sides; "
             "on a unit the value is read live" % (c, f, n, req) for (c, f, req), n in sorted(nm.items())]
    return out, lines


# ------------------------------------------------------------------------------------------------------------ reading 6: drain
def set_aside(side_name, res, asked, work, frames, say):
    """the answers of `frames` ({k: (class, mt, inst)}, drained on another side) that this side gave, taken out of a COPY of its
    olt_asked and of its run.answered -> (res, asked)"""
    if not frames or "drain_off" in MUT:
        return res, asked
    # `frames` holds RECORDED indexes (load_work: answers to recorded frames only). A frame the runner fed (corpus_run
    # upload_tail: `synthetic`) carries the k of the recorded frame it follows, so it is kept out — or its reply, later in the
    # list, would stand in for that recorded frame's answer (W1440 TD item 2)
    by_k = {r.get("k"): r for r in work["replies"] if not r.get("synthetic")}
    asked = copy.deepcopy(asked)
    res = copy.deepcopy(res)
    for k, (cls, mt, inst) in sorted(frames.items()):
        r = by_k.get(k)
        if not r or not r.get("reply"):
            continue
        res_b = int(r["result"], 16) if r.get("result") else None
        rows = [x for x in (asked or {}).get("asked") or [] if x.get("class") == cls and x.get("mt") == mt and int(x.get("n") or 0)
                and (inst in (x.get("instances") or []) or x.get("instances_more"))]
        pick = [x for x in rows if x.get("result") == res_b] or rows
        if pick:
            pick[0]["n"] = int(pick[0]["n"]) - 1
        run = res.get("run")
        if isinstance(run, dict) and isinstance(run.get("answered"), int):
            run["answered"] -= 1
        say("    drained: frame %d (class %d, message type %d) — the ended session's; %s's answer set aside (%s)" % (
            k, cls, mt, side_name, "its olt_asked row and run.answered" if pick else "run.answered; no olt_asked row matched"))
    return res, asked


# ------------------------------------------------------------------------------------------------------------ the restart
def restart_lines(got, say):
    """W1334 part T43 (W1434 §7): per side, a restart of its registration and the mode in force at its end — printed for every
    side of a session on which one side restarted. -> the STOPs (a second restart at the OLT's change in the second pass: the
    mode does not settle)"""
    if not any(g[3]["replay"] for g in got.values()):
        return 0
    stops = 0
    for side in sorted(got, key=SIDES.index):
        w = got[side][3]
        rp = w["replay"] or {}
        if w["second"]:
            e = rp.get("ended") or {}
            say("  side %s: the OLT's change restarted its registration after frame %s — the ended session (the first pass: %s "
                "frame(s) fed, %s answered, %d driver request(s), %d in the restart's teardown) counted, not judged; every "
                "reading of this side is the second pass's (the session again from its first frame)" % (
                    side, rp.get("after_k"), e.get("frames", "?"), e.get("answered", "?"), w["ended_req"], w["teardown_req"]))
        if rp.get("second") and "second_passed" not in MUT:
            stops += 1
            say("  STOP replay:unsettled side %s — its registration restarted again at the OLT's change in the second pass: "
                "the mode does not settle (never declared: a stop of the landing)" % side)
        for c in rp.get("other_causes") or []:
            say("  side %s: a re-registration by %s — not replayed (only the OLT's change is)" % (side, c))
        say("  side %s: the mode in force at its end: %s" % (side, w["mode"] or ("none (its persona states no modes)" if
                                                                                 w["mode"] == "" else "not read")))
    return stops


# ------------------------------------------------------------------------------------------------------------ the judge
def judge(sides, sessions, decl, device=None, base_device=None, control=None, walk_dir=None, fw_hook=None, say=print,
          repo=REPO_DEFAULT):
    """sides {name: run dir}. -> (rc, summary dict). fw_hook(side, session, fw) may change a walk (the selftest's plants)"""
    if "A" not in sides or len(sides) < 2:
        raise Usage("a comparison needs A and at least one of %s" % ", ".join(AGAINST))
    want = {"A": device, "B": None, "BASE": base_device or device, "CONTROL": control}
    used, n_diff, n_decl, n_not, n_lost, n_stop, n_nm, n_rep, n_drain, n_time = set(), 0, 0, 0, 0, 0, 0, 0, 0, 0
    broken, own_sessions = [], []
    for s in sessions:
        got = {}
        try:
            for side, d in sides.items():
                res, asked = load_side(d, s)
                if asked is None:
                    raise Broken("%s: side %s has no olt_asked.json (omcid's record): the third reading cannot run" % (s, side))
                if side in want and persona_name(res) != want[side] and "control_off" not in MUT:
                    raise Broken("%s: side %s ran persona %s, not %s — the device was not in force" % (
                        s, side, persona_name(res) or "none", want[side] or "none"))
                work = load_work(d, s, repo)
                if work["second"] and "ledger_off" not in MUT:
                    asked = second_pass_asked(asked, work_dir(d, s), s, work["replay"].get("ledger_pass1"))
                fw = walk_of(res)
                if fw_hook:
                    fw = fw_hook(side, s, fw)
                if fw[0].get("broken"):
                    raise Broken("%s: side %s: the frame walk's own BROKEN PROBE" % (s, side))
                if not fw[0].get("services") and "empty_walk_ok" not in MUT:
                    raise Broken("%s: side %s: an empty frame walk (no service) — nothing to compare" % (s, side))
                raw = walk_of(res, canonical=False)[1] if isinstance(res.get("vlan_hw"), dict) else fw[1]
                if walk_dir:
                    os.makedirs(os.path.join(walk_dir, side), exist_ok=True)
                    base = os.path.join(walk_dir, side, mod("corpus_run").safe(s))
                    with open(base + ".walk.txt", "w") as f:
                        f.write(fw[1] + "\n")
                    with open(base + ".raw.walk.txt", "w") as f:
                        f.write(raw + "\n")
                got[side] = (res, asked, fw, work, raw)
        except Broken as e:
            broken.append(str(e))
            say("%s BROKEN PROBE: %s" % (s, e))
            continue
        ra0, aa0, fa, wa, rawa = got["A"]
        say("%s: A %s" % (s, walk_shape(fa[0])))
        n_stop += restart_lines(got, say)
        own_sessions.append(port_lines(got, say))
        for side, g in sorted(got.items(), key=lambda t: SIDES.index(t[0])):
            w = g[3]
            if w["drop_n"] and w["drained"] is None:
                say("  side %s: a re-registration dropped %d frame(s), %d acknowledged request(s) unanswered: not attributed, "
                    "nothing set aside" % (side, w["drop_n"], w["unanswered"]))
        ua = upload_of(wa["replies"])
        la = live_measured(wa["fixtures"], repo)
        for x in AGAINST:
            if x not in got:
                continue
            rx0, ax0, fx, wx, rawx = got[x]
            say("  A against %s (%s): walk %s" % (x, persona_name(rx0) or ("its own settings" if x == "C" else "no device"),
                                                 walk_shape(fx[0])))
            own = own_members(x, ra0, rx0)
            say("    the runs' own (not differences): %s" % ", ".join(sorted(own)))
            da, dx = wa["drained"] or {}, wx["drained"] or {}
            n_drain += len(set(da) | set(dx))
            ra, aa = set_aside("A", ra0, aa0, wa, {k: v for k, v in dx.items() if k not in da}, say)
            rx, ax = set_aside(x, rx0, ax0, wx, {k: v for k, v in da.items() if k not in dx}, say)
            ux = upload_of(wx["replies"])
            asked_d, counts = cmp_asked(aa, ax, x, ua, ux)
            end_d, rep = cmp_end(ra, rx, x, x)
            end_d += cmp_olt(wa["olt"], wx["olt"], x)
            up_d, nm = cmp_upload(ua, ux, la, live_measured(wx["fixtures"], repo), x)
            req_d, timed = cmp_req(wa, wx, x)
            diffs = cmp_walk(fa, fx, x) + end_d + asked_d + req_d + up_d
            if counts:
                say("    olt_asked counts alone moved (no difference): %s" % "; ".join(counts))
            for did, text, lost in diffs:
                if text is None:
                    say("    " + did)
                    continue
                n_diff += 1
                if lost:
                    n_lost += 1
                    say("    LOST %s — %s" % (did, text))
                    continue
                hit = [r for r in decl if row_matches(r, x, s, did)]
                if hit:
                    n_decl += 1
                    used.update(r["n"] for r in hit)
                    say("    DECLARED (row %s) %s — %s" % (",".join(str(r["n"]) for r in hit), did, text))
                elif did.startswith("asked:stop"):
                    n_stop += 1
                    say("    STOP %s — %s: NOT DECLARED (W1427 V8)" % (did, text))
                else:
                    n_not += 1
                    say("    NOT DECLARED %s — %s" % (did, text))
            for ln in nm:
                n_nm += 1
                say("    " + ln)
            for ln in timed:
                n_time += 1
                say("    " + ln)
            if rawa != rawx and fa[1] == fx[1]:
                rep = rep + [("walk text over the tables' own indices", "differs in %d line(s)" % _text_lines(rawa, rawx))]
            if rep:
                n_rep += len(rep)
                say("    representation (index-bound; decides nothing): %s" % "; ".join("%s %s" % t for t in rep))
    unused = [r for r in decl if r["n"] not in used]
    if "unused_ok" not in MUT:
        for r in unused:
            say("UNUSED row %d (%s against %s%s): no difference uses it" % (
                r["n"], r["diff"], r["against"], " " + r["session"] if "session" in r else ""))
    else:
        unused = []
    rc = 2 if broken else 1 if (n_not or n_lost or n_stop or unused) else 0
    # (W1435 §3.1: a walk whose every judged session ran the session's own port type on every side confirms no service point)
    port_own = bool(own_sessions) and all(x is True for x in own_sessions)
    say("landing_walk: %d session(s), sides %s; %d difference(s): %d declared, %d NOT DECLARED, %d lost, %d stop(s) not "
        "declared; %d row(s) UNUSED; %d NOT MEASURED attribute line(s); %d drained frame(s) set aside; %d representation "
        "line(s); %d time-driven count line(s); %d BROKEN%s — %s" % (
            len(sessions), ",".join(sorted(sides, key=SIDES.index)), n_diff, n_decl, n_not, n_lost, n_stop, len(unused), n_nm,
            n_drain, n_rep, n_time, len(broken),
            "; the port type in force is the session's own on every side of every session: the walk confirms NO service point"
            if port_own else "", {0: "PASS", 1: "FAIL", 2: "BROKEN PROBE"}[rc]))
    return rc, {"port_own": port_own, "diffs": n_diff, "declared": n_decl, "not": n_not, "lost": n_lost, "stops": n_stop, "unused": len(unused),
                "broken": len(broken), "not_measured": n_nm, "drained": n_drain, "representation": n_rep, "time": n_time}


# ------------------------------------------------------------------------------------------------------------ the runs
def _runner(args, log):
    os.makedirs(os.path.dirname(log), exist_ok=True)
    with open(log, "w") as lg:
        pr = mod("corpus_run").spawn_tied([sys.executable, "-I", RUNNER] + args, stdout=lg, stderr=subprocess.STDOUT)
        pr.wait()
    return pr.returncode


def inside_repo(path, repo):
    p, r = os.path.realpath(path), os.path.realpath(repo)
    return p == r or p.startswith(r + os.sep)


def cmd_prepare(a):
    t = os.path.abspath(a.trees)
    head = os.path.join(t, "head")
    if a.commit:
        if os.path.isdir(head):
            raise Usage("%s exists: remove it to prepare another commit" % head)
        os.makedirs(head)
        rev = subprocess.run(["git", "-C", a.repo, "rev-parse", "--short", a.commit], capture_output=True, text=True)
        if rev.returncode != 0:
            raise Usage("no commit %s in %s" % (a.commit, a.repo))
        r = subprocess.run("git -C %s archive %s omci-utils-ng | tar -x -C %s" % (a.repo, a.commit, head), shell=True)
        if r.returncode != 0:
            raise Broken("git archive %s failed" % a.commit)
        with open(os.path.join(head, "COMMIT"), "w") as f:
            f.write(rev.stdout.strip() + "\n")
        args = ["prepare", "--trees", t, "--labels", "head", "--repo", a.repo]
    else:
        args = ["prepare", "--trees", t, "--labels", "head", "--worktree", "--repo", a.repo]
    rc = _runner(args, os.path.join(t, "prepare.log"))
    print("landing_walk prepare: corpus_run prepare rc %d (%s)" % (rc, os.path.join(t, "prepare.log")))
    return 0 if rc == 0 else 2


def cmd_run(a):
    if not a.device and not (a.base_trees or a.control):
        raise Usage("without --device, A has no device: give --base-trees (BASE) or --control to compare it with")
    if any(s.startswith("household:") for s in a.sessions) and inside_repo(a.out, a.repo):
        raise Usage("--out %s is inside the repository and the run holds household sessions (D12: their results stay out of "
                    "the repository)" % a.out)
    for k in a.unset:
        if not re.fullmatch(r"[A-Za-z0-9_]+", k):
            raise Usage("--unset %r: a gpon.onu option name" % k)
    if a.frame_quiet is not None and not 0 < a.frame_quiet <= 10:
        raise Usage("--frame-quiet %s: seconds, above 0 and at most 10" % a.frame_quiet)
    decl = load_decl(a.decl)   # (read BEFORE the replays: a malformed declaration costs no run)
    com = ["--image", "head", "--config", a.config, "--repo", a.repo, "--jobs", str(a.jobs)] + RUN_REPLAY
    com += ["--corpus", a.corpus] if a.corpus else []
    com += ["--no-trim"] if a.no_trim else []
    com += ["--frame-quiet", str(a.frame_quiet)] if a.frame_quiet is not None else []
    for h in a.household:
        com += ["--household", h]
    uns = [x for k in a.unset for x in ("--unset", k)]
    runs = [("A", a.trees, a.device, uns)]
    if a.device:
        runs.append(("B", a.trees, None, uns))
    if a.base_trees:
        runs.append(("BASE", a.base_trees, a.base_device or a.device, uns))
    if a.control:
        runs.append(("CONTROL", a.trees, a.control, uns))
    if a.own:
        runs.append(("C", a.trees, None, []))
    sides = {}
    for side, trees, dev, extra in runs:
        out = os.path.join(a.out, side)
        args = ["run", "--trees", os.path.abspath(trees), "--out", out] + com + extra + (["--set", "persona=" + dev] if dev else [])
        rc = _runner(args + list(a.sessions), os.path.join(a.out, side + ".log"))
        print("landing_walk: side %s (%s, %s): corpus_run rc %d (%s)" % (side, dev or ("its own settings" if side == "C" else
                                                                                       "no device"), os.path.abspath(trees),
                                                                         rc, os.path.join(a.out, side + ".log")), flush=True)
        sides[side] = out
    rc, _ = judge(sides, a.sessions, rows_for(decl, a.device), a.device, a.base_device, a.control, os.path.join(a.out, "walk"),
                  repo=a.repo)
    return rc


def cmd_judge(a):
    decl = load_decl(a.decl)
    sides = {s: os.path.join(a.out, s) for s in SIDES if os.path.isdir(os.path.join(a.out, s))} if a.out else {}
    for kv in a.side:
        k, eq, v = kv.partition("=")
        if not eq or k not in SIDES or not os.path.isdir(v):
            raise Usage("--side NAME=DIR: NAME one of %s, DIR a corpus_run --out" % ", ".join(SIDES))
        sides[k] = os.path.abspath(v)
    wd = os.path.join(a.out, "walk") if a.out else None
    rc, _ = judge(sides, a.sessions, rows_for(decl, a.device), a.device, a.base_device, a.control, wd, repo=a.repo)
    return rc


# ------------------------------------------------------------------------------------------------------------ the landed walks
# THE LANDED WALKS, RE-JUDGED AT THE TREE (W1334 part T42): every declaration under WALKS_DIR states, beside its rows, HOW its walk
# runs — its `walk` member (RECIPE_KEYS) — or the declarations that replace it (`superseded_by`). `landed` prepares the trees once
# (this tree and every base commit named), runs each side once (a side shared by two declarations runs once) and judges each
# declaration as it stands. One home of a recipe: the declaration itself.
WALKS_DIR = os.path.join("port_scoping", "a4_specs", "W1334_parts")
WALKS_GLOB = "*_walk*.json"
RECIPE_KEYS = ("devices", "sides", "base_commit", "base_device", "control", "unset", "no_trim", "config", "frame_quiet",
               "sessions", "per_side")
HOUSEHOLD = "household:"
PER_SIDE_KEYS = ("by", "unset")      # walk.per_side.<SIDE>: how that side ran (W1334 part T43)
PER_SIDE_BY = ("name", "identity")    # by name: gpon.onu.persona = the device (the default) · by identity: no persona set
LANDED_MUTANTS = ("landed_", "device_")   # (the selftest's mutants of this mode and of a row's `device`)


def load_recipe(path):
    """-> ("run", recipe) | ("superseded", [paths]) for one declaration; Broken where the check cannot run it (no recipe, a
    malformed one, a replacement that is no file) — never skipped in silence"""
    try:
        with open(path, encoding="utf-8") as f:
            d = json.load(f)
    except (OSError, ValueError) as e:
        raise Broken("%s: %s" % (path, e))
    name = os.path.basename(path)
    if "superseded_by" in d and "landed_superseded_any" not in MUT:
        sb = d["superseded_by"]
        if "walk" in d or not isinstance(sb, list) or not sb or not all(isinstance(x, str) for x in sb):
            raise Broken("%s: superseded_by is a list of the declarations that replace it, and then it states no walk" % name)
        got = [os.path.join(os.path.dirname(path), x) for x in sb]
        miss = [x for x in got if not os.path.isfile(x)]
        if miss:
            raise Broken("%s: superseded_by names %s, which is no file" % (name, ", ".join(os.path.basename(x) for x in miss)))
        return "superseded", got
    w = d.get("walk")
    if not isinstance(w, dict):
        if "landed_skip_norecipe" in MUT:
            return "superseded", []
        raise Broken("%s: states no `walk` (how its walk runs) and no `superseded_by`: the check cannot run it" % name)
    bad = sorted(set(w) - set(RECIPE_KEYS))
    if bad:
        raise Broken("%s: walk: unknown member(s) %s" % (name, ", ".join(bad)))
    devs, sides, sess = w.get("devices"), w.get("sides"), w.get("sessions")
    if not (isinstance(devs, list) and devs and all(isinstance(x, str) and x for x in devs)):
        raise Broken("%s: walk.devices is a list of the device names A runs" % name)
    if not (isinstance(sides, list) and "A" in sides and set(sides) <= set(SIDES) and len(set(sides)) == len(sides) > 1):
        raise Broken("%s: walk.sides holds A and at least one of %s" % (name, ", ".join(AGAINST)))
    if ("BASE" in sides) != bool(w.get("base_commit")) or ("CONTROL" in sides) != bool(w.get("control")):
        raise Broken("%s: walk: BASE needs base_commit and CONTROL needs control (and neither without its side)" % name)
    if not (isinstance(sess, list) and sess and all(isinstance(x, str) and x for x in sess)):
        raise Broken("%s: walk.sessions is a list of session names" % name)
    if not all(isinstance(k, str) and re.fullmatch(r"[A-Za-z0-9_]+", k) for k in w.get("unset") or []):
        raise Broken("%s: walk.unset is a list of gpon.onu option names" % name)
    if w.get("config", "unit") not in ("unit", "recorded", "identity"):
        raise Broken("%s: walk.config is unit, recorded or identity" % name)
    ps = w.get("per_side", {})
    if not isinstance(ps, dict):
        raise Broken("%s: walk.per_side is {SIDE: {\"by\": \"name\" | \"identity\", \"unset\": [KEY…]}}" % name)
    for sd, v in ps.items():
        if sd not in sides or sd == "C":
            raise Broken("%s: walk.per_side.%s: not a side of walk.sides that runs a model (C runs its own settings)" % (name, sd))
        if not isinstance(v, dict) or set(v) - set(PER_SIDE_KEYS) or not v:
            raise Broken("%s: walk.per_side.%s holds %s only" % (name, sd, " / ".join(PER_SIDE_KEYS)))
        if "by" in v and (v["by"] not in PER_SIDE_BY or sd not in ("A", "BASE")):
            raise Broken("%s: walk.per_side.%s.by is %s, and only on A or BASE (the sides that run the model)" % (
                name, sd, " or ".join(PER_SIDE_BY)))
        if "unset" in v and not (isinstance(v["unset"], list) and
                                 all(isinstance(k, str) and re.fullmatch(r"[A-Za-z0-9_]+", k) for k in v["unset"])):
            raise Broken("%s: walk.per_side.%s.unset is a list of gpon.onu option names" % (name, sd))
    return "run", dict({"unset": [], "no_trim": False, "config": "unit", "frame_quiet": None, "base_device": None,
                        "control": None, "base_commit": None}, **w)


def side_spec(recipe, side, device):
    """(trees label, device, unset, no_trim, config, frame_quiet, own) — the run a side needs; equal specs run once. A side AS
    IT RAN (per_side, W1334 part T43): its own `unset` replaces the recipe's for that side; `by: identity` sets no persona (the
    session's own settings choose the model; the judge still checks the device was in force)"""
    own = (recipe.get("per_side") or {}).get(side) or {}
    if "landed_side_unset_all" in MUT:
        own = dict(own, unset=next((v["unset"] for v in (recipe.get("per_side") or {}).values() if "unset" in v),
                                   own.get("unset", recipe["unset"])))
    uns = tuple(own.get("unset", recipe["unset"]))
    named = own.get("by", "name") == "name" or "landed_identity_named" in MUT
    com = (bool(recipe["no_trim"]), recipe["config"], recipe["frame_quiet"])
    if side == "A":
        return ("head", device if named else None, uns) + com + (False,)
    if side == "B":
        return ("head", None, uns) + com + (False,)
    if side == "BASE":
        return (recipe["base_commit"], (recipe["base_device"] or device) if named else None, uns) + com + (False,)
    if side == "CONTROL":
        return ("head", recipe["control"], uns) + com + (False,)
    return ("head", None, ()) + com + (True,)   # C: the sessions' own settings


def landed_plan(paths, household):
    """-> (jobs [(declaration name, device, {side: spec}, sessions, rows kept, rows set aside)], superseded [(name, by)],
    {spec: sessions}) — the household sessions run only with --household (D12); their rows are otherwise SET ASIDE, said"""
    jobs, sup, specs = [], [], {}
    for p in paths:
        kind, v = load_recipe(p)
        name = os.path.basename(p)
        if kind == "superseded":
            sup.append((name, [os.path.basename(x) for x in v]))
            continue
        rows = load_decl(p)
        sess = [s for s in v["sessions"] if household or not s.startswith(HOUSEHOLD)]
        if not sess:
            raise Broken("%s: every session it names is a household session and no --household was given" % name)
        keep = [r for r in rows if "landed_rows_all" in MUT or r.get("session") is None or r["session"] in sess]
        aside = len(rows) - len(keep)
        for dev in v["devices"]:
            sp = {s: side_spec(v, s, dev) for s in v["sides"]}
            for x in sp.values():
                specs.setdefault(x, set()).update(sess)
            jobs.append((name, dev, sp, sess, rows_for(keep, dev), aside))
    return jobs, sup, specs


def _run_spec(spec, sessions, trees, out, repo, jobs, household):
    """one corpus_run of a side (as cmd_run runs it) -> its rc"""
    label, dev, uns, no_trim, config, fq, own = spec
    args = ["run", "--trees", trees[label], "--out", out, "--image", "head", "--config", config, "--repo", repo, "--jobs",
            str(jobs)] + RUN_REPLAY + (["--no-trim"] if no_trim else []) + (["--frame-quiet", str(fq)] if fq is not None else [])
    for h in household:
        args += ["--household", h]
    args += [x for k in uns for x in ("--unset", k)] + (["--set", "persona=" + dev] if dev else [])
    return _runner(args + sorted(sessions), out + ".log")


def landed(repo, out, household=(), jobs=2, only=None, say=print, prepare=None, run_spec=None):
    """every landed walk declaration re-run and judged at this tree -> rc (0 every one PASS · 1 a FAIL · 2 BROKEN)"""
    paths = sorted(glob.glob(os.path.join(repo, WALKS_DIR, WALKS_GLOB)))
    if only:
        paths = [p for p in paths if os.path.basename(p) in only]
        if len(paths) != len(set(only)):
            raise Usage("--only: no declaration %s under %s" % (", ".join(sorted(set(only) - {os.path.basename(p) for p in
                                                                                             paths})), WALKS_DIR))
    if not paths:
        raise Broken("no walk declaration under %s (%s): nothing measured" % (WALKS_DIR, WALKS_GLOB))
    jobs_, sup, specs = landed_plan(paths, household)
    for name, by in sup:
        say("SUPERSEDED %s — replaced by %s: not run" % (name, ", ".join(by) or "nothing"))
    labels = sorted({s[0] for s in specs})
    trees = {}
    for lb in labels:
        t = os.path.join(out, "trees_" + lb)
        if prepare:
            rc = prepare(lb, t)
        else:
            pa = argparse.Namespace(trees=t, commit=None if lb == "head" else lb, repo=repo)
            rc = cmd_prepare(pa)
        if rc != 0:
            raise Broken("the tree %s did not prepare (rc %d, %s)" % (lb, rc, os.path.join(t, "prepare.log")))
        trees[lb] = t
    dirs = {}
    for i, (spec, sess) in enumerate(sorted(specs.items(), key=lambda t: json.dumps(t[0]))):
        d = os.path.join(out, "run%02d" % i)
        rc = (run_spec or _run_spec)(spec, sess, trees, d, repo, jobs, household)
        say("run%02d: %s, device %s%s%s: corpus_run rc %d" % (i, spec[0], spec[1] or ("its own settings" if spec[6] else "none"),
                                                            ", unset %d option(s)" % len(spec[2]) if spec[2] else "",
                                                            ", no-trim" if spec[3] else "", rc))
        dirs[spec] = d
    worst, table = 0, []
    for name, dev, sp, sess, keep, aside in jobs_:
        log = os.path.join(out, "judge_%s_%s.log" % (name[:-5], dev))
        lines = []
        try:
            rc, sm = judge({s: dirs[x] for s, x in sp.items()}, sess, keep, dev, sp["BASE"][1] if "BASE" in sp else None,
                           sp["CONTROL"][1] if "CONTROL" in sp else None, None, say=lines.append, repo=repo)
        except Usage as e:
            rc, sm = 2, None
            lines.append("landing_walk: usage: %s" % e)
        with open(log, "w") as f:
            f.write("\n".join(lines) + "\n")
        verdict = {0: "PASS", 1: "FAIL", 2: "BROKEN PROBE"}[rc]
        worst = rc if "landed_rc_last" in MUT else max(worst, rc)
        txt = ("%d difference(s): %d declared, %d NOT DECLARED, %d lost, %d stop(s); %d row(s) UNUSED; %d BROKEN" % (
            sm["diffs"], sm["declared"], sm["not"], sm["lost"], sm["stops"], sm["unused"], sm["broken"]) if sm else lines[-1])
        say("%-12s %s %s (sides %s, %d session(s)%s): %s — %s" % (verdict, name, dev, ",".join(sp), len(sess),
                                                                  "; %d household row(s) set aside" % aside if aside else "",
                                                                  txt, log))
        table.append((name, dev, verdict, sm))
    say("landing_walk landed: %d declaration run(s) of %d file(s), %d superseded; %d PASS, %d FAIL, %d BROKEN — %s" % (
        len(jobs_), len(paths), len(sup), sum(t[2] == "PASS" for t in table), sum(t[2] == "FAIL" for t in table),
        sum(t[2] == "BROKEN PROBE" for t in table), {0: "PASS", 1: "FAIL", 2: "BROKEN PROBE"}[worst]))
    return worst


def landed_checks(tmp, A, B, BASE, asked, dev):
    """the `landed` mode's selftest (W1334 part T42): planted declarations in a scratch repository, the runs answered by fixture
    run directories (A / BASE naming the device, B / C none) -> [(name, ok, why)]"""
    out = []
    shutil = __import__("shutil")
    fx = {}

    def fixture(key, res):
        if key not in fx:
            fx[key] = _fixture(os.path.join(tmp, "fx"), key, res, asked)
        return fx[key]
    other = dict(A, persona={"name": "dev_y", "model_key": "k3"}, config={"set": ["persona=dev_y"]})
    other_base = dict(other, persona={"name": "dev_y", "model_key": "k4"})
    a_moved = dict(A, run=dict(A["run"], answered=A["run"]["answered"] + 1))

    def repo_with(n, decls):
        r = os.path.join(tmp, "repo%d" % n)
        os.makedirs(os.path.join(r, WALKS_DIR))
        for name, d in decls.items():
            with open(os.path.join(r, WALKS_DIR, name), "w") as f:
                json.dump(d, f)
        return r

    def decl(rows, **walk):
        d = {"format": FORMAT, "landing": "selftest", "rows": rows}
        if walk:
            d["walk"] = walk
        return d

    def go(n, decls, household=(), moved_a=False):
        r = repo_with(n, decls)
        o = os.path.join(tmp, "out%d" % n)
        os.makedirs(o)
        seen = {"prepared": [], "runs": []}

        def prep(lb, t):
            seen["prepared"].append(lb)
            return 0

        def run(spec, sess, trees, d, repo, jobs, hh):
            seen["runs"].append(spec)
            label, device, _u, _n, _c, _f, own = spec
            if own or device is None:
                src = fixture("none", B)
            elif label == "head":
                src = fixture(device + ("_moved" if moved_a and device == dev else ""), {dev: a_moved if moved_a else A,
                                                                                       "dev_y": other}[device])
            else:
                src = fixture(device + "_base", {dev: BASE, "dev_y": other_base}[device])
            shutil.copytree(src, d)
            return 0
        lines = []
        try:
            rc = landed(r, o, household, 1, None, say=lines.append, prepare=prep, run_spec=run)
        except Broken as e:
            rc = 2
            lines.append("BROKEN PROBE: %s" % e)
        return rc, lines, seen
    hh_row = {"against": "B", "session": "household:h1", "diff": "end:run.answered", "why": "planted: the household's"}
    w_ab = dict(devices=[dev], sides=["A", "B"], sessions=[SESSION, "household:h1"])
    rc, lines, seen = go(1, {"a_walk.json": decl([hh_row], **w_ab),
                             "old_walk.json": {"format": FORMAT, "landing": "selftest", "rows": [],
                                               "superseded_by": ["a_walk.json"]}})
    out.append(("landed: a clean declaration PASS, a household row SET ASIDE without --household (not UNUSED), a superseded "
                "declaration said and not run; only this tree prepared", rc == 0 and seen["prepared"] == ["head"] and
                any(ln.startswith("SUPERSEDED old_walk.json") for ln in lines) and
                any("1 household row(s) set aside" in ln for ln in lines), "rc %d, %s" % (rc, lines[-1:])))
    rc, lines, _ = go(2, {"a_walk.json": decl([])})
    out.append(("landed: a declaration stating no walk and no superseded_by is BROKEN PROBE (never skipped)", rc == 2,
                "rc %d" % rc))
    rc, lines, _ = go(3, {"a_walk.json": decl([], **dict(w_ab, sessions=[SESSION])),
                          "b_walk.json": decl([], **dict(w_ab, sessions=[SESSION]))}, moved_a=True)
    out.append(("landed: an undeclared difference FAILS its declaration and the run (rc 1)", rc == 1 and
                sum(ln.startswith("FAIL") for ln in lines) == 2, "rc %d" % rc))
    rc, lines, _ = go(4, {"a_walk.json": decl([], **dict(w_ab, sessions=[SESSION])),
                          "z_walk.json": decl([], devices=["dev_y"], sides=["A", "BASE"], base_commit="c1",
                                              sessions=[SESSION])}, moved_a=True)
    out.append(("landed: the first declaration FAILS and the last PASSES — the run FAILS (the worst verdict, not the last)",
                rc == 1 and lines[-1].endswith("FAIL"), "rc %d" % rc))
    uns = ["vendor_id"]
    dev_rows = [{"against": "BASE", "device": dev, "diff": "end:run.answered", "why": "planted: this device's alone"}]
    n_rows = [{"against": x, "diff": "end:run.answered", "why": "planted"} for x in ("B", "C")]
    rc, lines, seen = go(5, {"m_walk.json": decl(dev_rows, devices=[dev, "dev_y"], sides=["A", "BASE"], base_commit="c1",
                                                 unset=uns, no_trim=True, sessions=[SESSION]),
                             "n_walk.json": decl(n_rows, devices=[dev], sides=["A", "B", "C"], unset=uns, no_trim=True,
                                                 sessions=[SESSION])}, moved_a=True)
    out.append(("landed: one declaration over two devices (a row naming one device read in that device's judgement alone) and "
                "a second sharing A's run: 6 distinct runs (A dev x2, BASE x2, B, C), trees head and the base commit, 3 PASS",
                rc == 0 and len(seen["runs"]) == 6 and len(set(seen["runs"])) == 6 and
                sorted(seen["prepared"]) == ["c1", "head"] and sum(ln.startswith("PASS") for ln in lines) == 3,
                "rc %d, runs %d, prepared %s, %s" % (rc, len(seen["runs"]), seen["prepared"], lines[-1:])))
    bad = [("sides without A", dict(w_ab, sides=["B", "BASE"], base_commit="c1")), ("BASE without base_commit",
           dict(w_ab, sides=["A", "BASE"])), ("an unknown member", dict(w_ab, devic=["x"])), ("no device", dict(w_ab, devices=[]))]
    for i, (why, w) in enumerate(bad):
        rc, lines, _ = go(10 + i, {"a_walk.json": decl([], **w)})
        out.append(("landed: a recipe with %s is BROKEN PROBE" % why, rc == 2, "rc %d" % rc))
    # ---- per_side (W1334 part T43): each side AS IT RAN — the F601's walks on the session that runs it by identity
    def plan_of(n, w):
        r = repo_with(n, {"k_walk.json": decl([], **w)})
        return {s: sp[:3] for s, sp in landed_plan([os.path.join(r, WALKS_DIR, "k_walk.json")], ())[0][0][2].items()}
    w_k = dict(devices=[dev], sides=["A", "B", "BASE"], base_commit="c1", sessions=[SESSION])
    two = ["vendor_id", "equipment_id"]
    got = plan_of(30, dict(w_k, per_side={"A": {"by": "identity"}, "BASE": {"by": "identity"}, "B": {"unset": two}}))
    out.append(("landed: per_side — A and BASE by identity, B alone unsets: A no persona and nothing unset, BASE the same on the "
                "base commit, B the two options unset", got == {"A": ("head", None, ()), "BASE": ("c1", None, ()),
                                                               "B": ("head", None, tuple(two))}, "specs %s" % got))
    got = plan_of(31, dict(w_k, per_side={"B": {"unset": two}}))
    out.append(("landed: per_side — by name with B alone unsetting: A and BASE name the device, nothing unset",
                got == {"A": ("head", dev, ()), "BASE": ("c1", dev, ()), "B": ("head", None, tuple(two))}, "specs %s" % got))
    got = plan_of(32, dict(w_k, unset=two))
    out.append(("landed: no per_side — every side as before (the recipe's unset on each, A and BASE by name)",
                got == {"A": ("head", dev, tuple(two)), "BASE": ("c1", dev, tuple(two)), "B": ("head", None, tuple(two))},
                "specs %s" % got))
    for i, (why, ps) in enumerate((("an unknown side", {"Z": {"unset": two}}), ("a side not in walk.sides", {"CONTROL": {"unset": two}}),
                                   ("an unknown key", {"A": {"bye": "identity"}}), ("an unknown `by`", {"A": {"by": "serial"}}),
                                   ("`by` on B", {"B": {"by": "identity"}}), ("an unset not a list of names",
                                                                               {"B": {"unset": "vendor_id"}}))):
        try:
            plan_of(40 + i, dict(w_k, per_side=ps))
            ok = False
        except Broken:
            ok = True
        out.append(("landed: per_side with %s is BROKEN PROBE" % why, ok, "accepted"))
    rcs = [main(["landed"]), main(["landed", "--out", os.path.join(tmp, "u"), SESSION]),
           main(["judge", "--only", "x", "--out", tmp, SESSION])]
    out.append(("landed: without --out, with a session, and --only outside landed: usage (rc 3)", rcs == [3, 3, 3],
                "rcs %s" % rcs))
    return out


def cmd_landed(a):
    out = os.path.abspath(a.out)
    if os.path.isdir(out) and os.listdir(out):
        raise Usage("--out %s is not empty: the check runs every side afresh" % out)
    if a.household and inside_repo(out, a.repo):
        raise Usage("--out %s is inside the repository and the run holds household sessions (D12)" % out)
    os.makedirs(out, exist_ok=True)
    return landed(a.repo, out, a.household, a.jobs, a.only or None)


# ------------------------------------------------------------------------------------------------------------ the selftest
MUTANTS = {
    "port_own_any": "port type: a side whose port type is the model's or the module's read as the session's own (no service "
                    "point confirmed where one is)",
    "stop_off": "asked: the STOP rule off — a write not carried out reads as a moved answer",
    "keeps_any": "asked: the kept-class predicate dropped — a non-kept class's write reads as a STOP",
    "asked_missing_empty": "asked: a missing olt_asked.json read as an empty record",
    "absent_off": "asked: the absent-instance reading off — a write on an instance A lacks reads as a STOP",
    "absent_a_ignored": "asked: what A holds not read — a write on an instance A holds reads absent",
    "absent_x_ignored": "asked: what the other side holds not read — a write on an instance neither holds reads absent",
    "absent_any": "asked: one write on an absent instance suffices, not every one",
    "absent_cut_ok": "asked: a cut instance list read as whole",
    "absent_create": "asked: a Create read absent (the instance it makes taken for one the other side held)",
    "absent_a_created_ignored": "asked: A's carried-out Creates not counted among what A holds",
    "absent_create_cut_ok": "asked: a cut list of A's carried-out Creates read as whole",
    "absent_stock_ok": "declaration: an asked:absent row carrying `stock` accepted",
    "count_only": "walk: the frame classes' counts compared, not the classes (one class swapped for another unseen)",
    "lost_off": "walk: a lost frame class not reported",
    "empty_walk_ok": "walk: an empty frame walk compared",
    "member_only": "end: only which members exist compared, not their values",
    "unused_ok": "declaration: an unused row not refused",
    "control_off": "the positive control off: a side that ran another persona compared",
    "index_bound": "end: the ext-VLAN state compared by table index (vlan_hw, tables and canon as stored decide)",
    "order_free": "end: a set's rules sorted by content, their order never compared",
    "end_bit_kept": "end: the end bit left in a rule's raw words",
    "counts_off": "req: the request counts not compared",
    "upload_off": "upload: the MIB upload not compared",
    "live_equal": "upload: a live-read attribute's equal bytes read as equal (no NOT MEASURED line)",
    "drain_off": "drain: a drained frame's answer on the other side not set aside",
    "rest_padding": "upload: the zero padding after the last attribute compared as content",
    "rest_ignored": "upload: the bytes after the last attribute never compared",
    "time_judged": "req: a time-driven request's issues between OLT frames judged like any count",
    "time_all": "req: every request's issues between OLT frames left unjudged, the table not consulted",
    "window_off": "req: an OLT frame's handling not told apart (its issues read as between frames)",
    "start_as_tick": "req: start-up issues read as between frames",
    "cli_as_tick": "req: a `cli` request's issues read as between frames",
    "olt_off": "olt: the OLT the engine learned not compared",
    "olt_kind_only": "olt: a fact compared by its kind alone (named against named reads equal)",
    "blank_named": "olt: a blank fact (four spaces) read as named",
    "olt_type_off": "olt: the OLT type file not compared",
    "kept_off": "olt: the kept OLT not compared",
    "omcid_missing_ok": "olt: a missing omcid.json read as an OLT not known",
    "landed_skip_norecipe": "landed: a declaration stating no walk skipped in silence",
    "landed_superseded_any": "landed: superseded_by not read (a replaced declaration run as if it stated a walk)",
    "landed_rows_all": "landed: the household sessions' rows judged without their session (read UNUSED)",
    "landed_rc_last": "landed: the last declaration's verdict taken for the run's",
    "device_ignored": "declaration: a row naming another device read in every device's judgement",
    "landed_side_unset_all": "landed: a side's own unset (per_side) applied to every side",
    "landed_identity_named": "landed: a side run by identity still given the persona by name",
    "replay_off": "replay: the restart off — a side fed the session twice read whole (the first pass judged with the second)",
    "ledger_off": "replay: the first pass's answers not taken out of the side's ledger",
    "second_passed": "replay: a second restart at the OLT's change in the second pass passed (the mode that does not settle)",
}
OLT_ID = {"known": True, "vendor_id": "41424344", "equipment_id": None, "version": None, "set_mono_ms": 5}   # (planted: "ABCD")
SESSION = "2026-10-23_r660_wacke_pptp"   # a standing session (W1427 V8); its golden is the fixture's end state


def _upload_replies(serial=b"\0" * 8, vendor=b"ABCD", pq=b"\0\0\0\0", uptime=b"\0\0\0\1", onug=None, extra=()):
    """worker.json replies: a MIB upload announcing 3 (+ the extra records), then three upload-next answers (baseline, TCI
    dropped): ONU-G 0 attributes 1 + 3 (3 LIVE), priority queue 0x8000 attributes 2 + 3 (LIVE), ONU2-G 0 attribute 10 (SysUpTime,
    volatile); then each extra record (class, instance, mask, values)"""
    def nxt(k, cls, inst, mask, vals):
        body = cls.to_bytes(2, "big") + inst.to_bytes(2, "big") + mask.to_bytes(2, "big") + vals
        return {"k": k, "seq": k, "req": "4e0a00020000", "result": "", "reply": ("2e0a00020000" + body.ljust(32, b"\0").hex())}
    return [{"k": 0, "seq": 0, "req": "4d0a00020000", "result": "00",
             "reply": "2d0a00020000" + ("%04x" % (3 + len(extra))).ljust(64, "0")},
            nxt(1, 256, 0, *(onug or (0xa000, vendor + serial))), nxt(2, 277, 0x8000, 0x6000, pq),
            nxt(3, 257, 0, 0x0040, uptime)] + [nxt(4 + j, *e) for j, e in enumerate(extra)]


def _fixture(tmp, name, res, asked, verdict="RUN", work=None):
    """a corpus_run --out of one session: OUT/<session>.json + work/<session>/: olt_asked.json, ioctl.log, worker.json,
    ours.syslog, ours/fix/ior/, omcid.json, olt_type, olt_kept (work: {"reqs": [request id…], "replies": [...], "syslog": [line…],
    "replay": worker.json's record, "ledger1": the first pass's ledger, "mode": persona.json's mode name ("" none),
    "ior": [file…], "olt": omcid.json's `olt` (None: no omcid.json; "no member": a document without it; default OLT_ID),
    "olt_type": the file's text (None: not written; default "0"), "kept": the kept record's line (default none)})"""
    d = os.path.join(tmp, name)
    w = os.path.join(d, "work", SESSION)
    os.makedirs(w, exist_ok=True)
    with open(os.path.join(d, SESSION + ".json"), "w") as f:
        json.dump(dict(res, verdict=verdict), f)
    if asked is not None:
        p = os.path.join(w, ASKED_DOC)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            json.dump({"olt_asked": asked}, f)
    work = work or {}
    os.makedirs(os.path.join(w, "ours", "out"), exist_ok=True)
    reqs = work.get("reqs", [0x80200401, 0x40200402, 0x40200402])
    if reqs is not None:   # (None: no request log — the BROKEN case)
        cli = []
        with open(os.path.join(w, IOCTL_LOG), "w") as f:   # (the words: the loop's first wait, a frame popped, the FIFO
            f.write("0 BACKEND selftest\n1 OPEN fd=9 dev=onu\n")   # empty, a `cli` request and its reply — as omcidev writes them)
            for i, rq in enumerate(reqs, 2):
                if rq == "wait":
                    f.write("%d SELECT-WAIT fds=11:onu,12:optic tmo=999(ms)\n" % i)
                elif rq == "pop":
                    f.write("%d onu EVENT pop=0 elem=60 frame=00\n" % i)
                elif rq == "empty":
                    f.write("%d onu EVENT empty\n" % i)
                elif rq in ("cli", "clirep"):
                    cli.append("%d CLI %s 2 6d64\n" % (i, "REQ" if rq == "cli" else "REP"))
                else:
                    f.write("%d onu req=0x%08x size=4 len=4\n" % (i, rq))
        if cli:
            with open(os.path.join(w, CLI_LOG), "w") as f:
                f.write("".join(cli))
    with open(os.path.join(w, "worker.json"), "w") as f:
        json.dump(dict({"replies": work.get("replies") or _upload_replies()},
                       **({"replay": work["replay"]} if work.get("replay") else {})), f)
    if work.get("ledger1") is not None:
        with open(os.path.join(w, "olt_asked.pass1.json"), "w") as f:
            json.dump({"olt_asked": work["ledger1"]}, f)
    if "mode" in work or "port" in work:
        pdoc = {"mode": {"name": work["mode"]} if work.get("mode") else None}
        if "port" in work:   # (in force, its layer, the model's half and its source: persona.cells[]'s shape.uni_type row)
            i_, f_, m_, ms_ = work["port"]
            pdoc["cells"] = [{"id": PORT_ROW, "model": {"value": m_, "hex": None, "state": "value", "source": ms_},
                              "owner": {"value": i_, "hex": None, "store": f_} if f_ in ("unit", "profile") else None,
                              "in_force": {"value": i_, "hex": None, "from": f_}, "same": None, "runs": None}]
        os.makedirs(os.path.dirname(os.path.join(w, PERSONA_DOC)), exist_ok=True)
        with open(os.path.join(w, PERSONA_DOC), "w") as f:
            json.dump({"persona": pdoc}, f)
    with open(os.path.join(w, "ours.syslog"), "w") as f:
        f.write("".join(x + "\n" for x in work.get("syslog", [])))
    os.makedirs(os.path.join(w, IOR_DIR), exist_ok=True)
    for x in work.get("ior", []):
        open(os.path.join(w, IOR_DIR, x), "wb").close()
    olt = work.get("olt", OLT_ID)
    if olt is not None:
        os.makedirs(os.path.dirname(os.path.join(w, OMCID_DOC)), exist_ok=True)
        with open(os.path.join(w, OMCID_DOC), "w") as f:
            json.dump({"omcid": {"version": "selftest"} if olt == "no member" else {"olt": olt}}, f)
    os.makedirs(os.path.dirname(os.path.join(w, OLT_TYPE)), exist_ok=True)
    for p, v in ((OLT_TYPE, work.get("olt_type", "0")), (OLT_KEPT, work.get("kept"))):
        if v is not None:
            with open(os.path.join(w, p), "w") as f:
                f.write(v + "\n")
    return d


def _asked(*rows):
    """an olt_asked section: rows (class, action, answer, result, n[, instance or [ids][, instances_more]])"""
    return {"requests": sum(r[4] for r in rows), "asked": [
        {"class": c, "action": a, "mt": {"create": 4, "set": 8, "mib_upload_next": 14}.get(a, 0), "answer": k, "result": rs,
         "why": None, "n": n, "instances": inst if isinstance(inst, list) else [inst], "instances_more": more}
        for c, a, k, rs, n, inst, more in [tuple(r) + (0, False)[len(r) - 5:] for r in rows]]}


def getter_sites():
    """{class: the site} of every getter site in src/omcid: the equipment group's volatile read (its cases), the classes whose
    me_class carries .data_read, the UNI group's refresh table rows with a refresh"""
    out, defs = {}, {}
    texts = {}
    for p in sorted(glob.glob(os.path.join(OMCID_SRC, "*.[ch]"))):
        with open(p, encoding="utf-8", errors="replace") as f:
            texts[os.path.basename(p)] = f.read()
    for t in texts.values():
        defs.update({k: int(v) for k, v in re.findall(r"#define\s+(\w+)\s+\(?(\d+)u?\)?\s", t)})
    for name, t in texts.items():
        for m in re.finditer(r"static const struct me_class (\w+) = \{(.*?)\n\};", t, re.S):
            if ".data_read" in m.group(2):
                c = re.search(r"\.class_id\s*=\s*(\w+)", m.group(2))
                tok = c.group(1) if c else "?"
                out[int(tok) if tok.isdigit() else defs.get(tok, tok)] = "%s %s .data_read" % (name, m.group(1))
        m = re.search(r"omcid_equip_volatile_read\(struct.*?\n\}", t, re.S)
        if m:
            for c in re.findall(r"case (\d+):", m.group(0)):
                out[int(c)] = "%s omcid_equip_volatile_read" % name
        m = re.search(r"uni_ops_tab\[\] = \{(.*?)\n\};", t, re.S)
        if m:
            for c, fn in re.findall(r"\{ (\d+), \w+, \w+, \w+, (\w+),", m.group(1)):
                if fn != "NULL":
                    out[int(c)] = "%s %s" % (name, fn)
    return out, texts


def _c_strip(t):
    """C text with comments, strings and character literals blanked (line count kept)"""
    t = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), t, flags=re.S)
    t = re.sub(r"//[^\n]*", "", t)
    t = re.sub(r'"(\\.|[^"\\\n])*"', '""', t)
    return re.sub(r"'(\\.|[^'\\\n])'", "''", t)


def _close(t, i, op="{", cl="}"):
    """the index of the bracket closing the one at t[i]"""
    d = 0
    for j in range(i, len(t)):
        if t[j] == op:
            d += 1
        elif t[j] == cl:
            d -= 1
            if not d:
                return j
    return len(t) - 1


def _args(s):
    out, d, cur = [], 0, ""
    for c in s:
        d += c in "([{"
        d -= c in ")]}"
        if c == "," and not d:
            out.append(cur.strip())
            cur = ""
        else:
            cur += c
    return out + ([cur.strip()] if cur.strip() else [])


def _calls(body):
    """(callee, [argument text]) of every `name(` in a function body"""
    for m in re.finditer(r"\b(\w+)\s*\(", body):
        j = _close(body, m.end() - 1, "(", ")")
        yield m.group(1), _args(body[m.end():j])


def omcid_sources(src=None):
    """{file: stripped text} of src/omcid/*.[ch]"""
    out = {}
    for p in sorted(glob.glob(os.path.join(src or OMCID_SRC, "*.[ch]"))):
        with open(p, encoding="utf-8", errors="replace") as f:
            out[os.path.basename(p)] = _c_strip(f.read())
    return out


def loop_calls(texts):
    """the functions the daemon loop calls (omcid_main.c, the `while (!quit) {` body) — None when the loop is not found"""
    t = texts.get("omcid_main.c", "")
    m = re.search(r"while \(!quit\) \{", t)
    if not m:
        return None
    body = t[m.end() - 1:_close(t, m.end() - 1) + 1]
    return {n for n in re.findall(r"\b([a-z_]\w*)\s*\(", body)} - {"if", "for", "while", "switch", "return", "sizeof"}


def time_sites(texts, loop=None):
    """THE STATIC METHOD over src/omcid: function definitions at column 0 (a C file's or a header's), an edge from a function to
    every function its body NAMES (a call or a function handed on as a value); an ISSUER is ISSUE_PRIMS or a function that hands
    one of its parameters on as an issuer's request argument; an issue site is an issuer called with a request macro (resolved
    by its #define to a hex code) or a hex literal. From each PERIODIC loop call, every reachable issue site.
    -> ({request id: {(issuer "file function", root)}}, [indirect-call sites "file function" on a periodic path], [problem])"""
    loop = LOOP_CALLS if loop is None else loop
    macros, funcs, names = {}, {}, {}
    for fn, t in texts.items():
        for k, v in re.findall(r"^\s*#\s*define\s+(\w+)\s+\(?(0x[0-9a-fA-F]+)[uUlL]*\)?", t, re.M):
            macros[k] = int(v, 16)
        for m in re.finditer(r"^([A-Za-z_][^\n;#=]*?)\b(\w+)\s*\(([^;{}]*)\)\s*\{", t, re.M | re.S):
            if m.group(2) in ("if", "for", "while", "switch", "return", "sizeof"):
                continue
            i = m.end() - 1
            body = t[i:_close(t, i) + 1]
            params = [(re.findall(r"(\w+)\s*(?:\[[^\]]*\])?\s*$", x.strip()) or [""])[0] for x in m.group(3).split(",")]
            funcs[(fn, m.group(2))] = (params, body, "static" in m.group(1).split())
            names.setdefault(m.group(2), []).append(fn)

    def resolve(caller, n):
        fs = names.get(n) or []
        if caller in fs:
            return (caller, n)
        g = [f for f in fs if not funcs[(f, n)][2]] or [f for f in fs if f.endswith(".h")]
        return (g[0], n) if g else None
    issuers = dict(ISSUE_PRIMS)
    grew = True
    while grew:
        grew = False
        for (fn, n), (params, body, _st) in funcs.items():
            if n in issuers:
                continue
            for cn, av in _calls(body):
                if cn in issuers and issuers[cn] < len(av) and av[issuers[cn]] in params:
                    issuers[n] = params.index(av[issuers[cn]])
                    grew = True
                    break
    sites, problems = {}, []
    for (fn, n), (params, body, _st) in funcs.items():
        for cn, av in _calls(body):
            if cn == n or cn not in issuers or issuers[cn] >= len(av):
                continue
            a = av[issuers[cn]]
            if n in issuers and a in params:
                continue
            vals = [macros.get(x) if not x.startswith("0x") else int(x.rstrip("uUlL"), 16)
                    for x in re.findall(r"\b0x[0-9a-fA-F]+[uUlL]*\b|\b[A-Z][A-Z0-9_]+\b", a)]
            vals = [v for v in vals if v is not None and v > 0xffff]
            if not vals:
                problems.append("%s %s: a request argument the method cannot resolve (%s(… %s …))" % (fn, n, cn, a))
            for v in vals:
                sites.setdefault((fn, n), set()).add(v)
    members = {}   # a function-pointer MEMBER -> every function assigned to it (`.update = fn`, `x.update = fn;`, or by position)

    def assign(fn, mem, f):
        r = resolve(fn, f) if f in names else None
        if r:
            members.setdefault(mem, set()).add(r)
    layouts = {}   # struct name -> its members in order (a positional initialiser's element i is member i)
    setters = {}   # a function storing one of its parameters into a pointer: {name: [(parameter index, member or variable)]}
    for (fn, n), (params, body, _st) in funcs.items():
        for mem, p in re.findall(r"(?:\.|->|\b)\s*(\w+)\s*=\s*(\w+)\s*;", body):
            if p in params and p:
                setters.setdefault(n, []).append((params.index(p), mem))
    for fn, t in texts.items():
        for mem, f in re.findall(r"(?:\.|->|\b)\s*(\w+)\s*=\s*&?\s*(\w+)\s*[;,}\n]", t):   # a member or a pointer variable
            assign(fn, mem, f)
        for cn, av in _calls(t):                                      # a setter handed a function
            for i, mem in setters.get(cn, ()):
                if i < len(av):
                    assign(fn, mem, av[i].lstrip("&").strip())
        for m in re.finditer(r"\bstruct\s+(\w+)\s*\{", t):
            body = t[m.end():_close(t, m.end() - 1)]
            mems = []
            for decl in body.split(";"):
                fp = re.search(r"\(\s*\*\s*(\w+)\s*\)", decl)
                mems += [fp.group(1)] if fp else re.findall(r"(\w+)\s*(?:\[[^\]]*\])?\s*(?:,|$)", decl.strip())
            layouts.setdefault(m.group(1), mems)
    for fn, t in texts.items():
        for m in re.finditer(r"\bstruct\s+(\w+)\s+\w+\s*(\[[^\]]*\])?\s*=\s*\{", t):
            mems = layouts.get(m.group(1)) or []
            inner = t[m.end():_close(t, m.end() - 1)]
            for el in (_args(inner) if not m.group(2) else [e[1:-1] for e in _args(inner) if e.startswith("{")]):
                for i, a in enumerate(_args(el)):
                    if i < len(mems) and not a.startswith("."):
                        assign(fn, mems[i], a.lstrip("&").strip())
    edges = {}
    for (fn, n), (_p, body, _st) in funcs.items():
        edges[(fn, n)] = {r for r in (resolve(fn, x) for x in set(re.findall(r"\b([A-Za-z_]\w*)\b", body))
                                      if x != n and x in names) if r}
        if "pointer_off" not in MUT:   # a call through a member or a pointer variable: every function assigned to that name
            for mem in set(re.findall(r"(?:->|\.)\s*(\w+)\s*\(", body)) | {
                    x for x in re.findall(r"\b(\w+)\s*\(", body) if x not in names}:
                edges[(fn, n)] |= members.get(mem, set())
    out, indirect = {}, set()
    for root, (kind, _why) in sorted(loop.items()):
        if kind != "periodic":
            continue
        r = resolve("omcid_main.c", root)
        if not r:
            problems.append("periodic loop call %s: no definition in src/omcid" % root)
            continue
        seen, todo = {r}, [r]
        while todo:
            x = todo.pop()
            for y in edges.get(x, ()):
                if y not in seen:
                    seen.add(y)
                    todo.append(y)
        for f in seen:   # an indirect call the method cannot resolve: a member nothing is assigned to by name, (*p)(), t[i]()
            b = funcs[f][1]
            if any(m not in members for m in re.findall(r"(?:->|\.)\s*(\w+)\s*\(", b)) or re.search(
                    r"\(\s*\*\s*\w+\s*\)\s*\(|\]\s*\(", b):
                indirect.add("%s %s" % f)
            for v in sites.get(f, ()):
                out.setdefault(v, set()).add(("%s %s" % f, root))
    return out, sorted(indirect), problems


def time_rows(texts=None, repo=REPO_DEFAULT, loop=None):
    """the TIME_DRIVEN rows the sources give: ((request name, (issuers…), (roots…)), …) sorted by name"""
    found, _ind, problems = time_sites(omcid_sources() if texts is None else texts, loop)
    names = abi(repo)
    rows = []
    for v, s in found.items():
        rows.append((names.get(v, "0x%08x" % v), tuple(sorted({i for i, _r in s})), tuple(sorted({r for _i, r in s}))))
    return tuple(sorted(rows)), problems


def time_check(table, texts=None, loop=LOOP_CALLS, repo=REPO_DEFAULT, given=None):
    """[problem] — every loop call classified, and the table equal to what the sources give (each missing row named with its
    issuing functions and periodic calls; each stale row named). given: time_rows' answer, already computed"""
    texts = omcid_sources() if texts is None else texts
    calls = loop_calls(texts)
    if calls is None:
        return ["the daemon loop (omcid_main.c `while (!quit) {`) was not found: the method did not run"]
    out = ["loop call %s: not classified in LOOP_CALLS" % c for c in sorted(calls - set(loop))]
    want, problems = given or time_rows(texts, repo, loop)
    out += problems
    if not want:
        out.append("no periodic loop call reaches any request: the method did not run")
    have = {r[0]: r for r in table}
    for r in want:
        if r[0] not in have:
            out.append("missing row %s — issued by %s, reached from %s" % (r[0], ", ".join(r[1]), ", ".join(r[2])))
        elif have[r[0]] != r:
            out.append("row %s cites %s / %s; the sources give %s / %s" % (r[0], have[r[0]][1], have[r[0]][2], r[1], r[2]))
    for n in sorted(set(have) - {r[0] for r in want}):
        out.append("stale row %s: no periodic loop call reaches it" % n)
    return out


def _vh_sets(res):
    return res["vlan_hw"]["ext_vlans"]


def _relayout(res, perm, reorder=None):
    """the same sets at other table indices: set idx i -> perm[i] (rule pointer, rows and LAN / GEM pointers rewritten), and
    optionally a set's rules in another order (reorder {old idx: [positions]}), the end bit moved to the new last rule — as
    gpe_ext_vlan_set writes it"""
    r = copy.deepcopy(res)
    vh = r["vlan_hw"]
    for e in vh["ext_vlans"]:
        rules = e["rules"]
        if reorder and e["idx"] in reorder:
            rules = [rules[j] for j in reorder[e["idx"]]]
        n = perm[e["idx"]]
        for i, q in enumerate(rules):
            w = q["raw"].split()
            w1 = int(w[1], 16) & ~END_BIT | (END_BIT if i == len(rules) - 1 else 0)
            q["raw"] = "%s %08x %s %s" % (w[0], w1, w[2], w[3])
            q["row"] = n * 64 + i
        e.update(idx=n, rule_ptr=n * 64, rules=rules)
    for lp in vh["lan_ports"]:
        for k in REF_KEYS:
            if lp.get(k):
                lp[k]["index"] = perm[lp[k]["index"]]
    for g in vh["gem_ports"]:
        for k in ("us", "ds"):
            if (g.get(k) or {}).get("ext_vlan"):
                g[k]["ext_vlan"]["index"] = perm[g[k]["ext_vlan"]["index"]]
    tb = r.get("tables") or {}
    for e in res["vlan_hw"]["ext_vlans"]:   # (the raw rows move with the sets: representation)
        for k in ["0x29:%d" % e["idx"]] + ["0x2%s:%d" % (t, e["rule_ptr"] + i) for t in "ab" for i in range(len(e["rules"]))]:
            if k in tb:
                tb[k] = "moved " + str(tb[k])
    return r


def _add_rule(res, set_idx, at, rule):
    """a rule inserted at position `at` of set `set_idx` (rows renumbered, the end bit on the last rule)"""
    r = copy.deepcopy(res)
    for e in r["vlan_hw"]["ext_vlans"]:
        if e["idx"] == set_idx:
            e["rules"].insert(at, copy.deepcopy(rule))
            for i, q in enumerate(e["rules"]):
                w = q["raw"].split()
                q["raw"] = "%s %08x %s %s" % (w[0], int(w[1], 16) & ~END_BIT | (END_BIT if i == len(e["rules"]) - 1 else 0),
                                              w[2], w[3])
                q["row"] = e["rule_ptr"] + i
            e["rule_count"] = len(e["rules"])
    return r


def selftest():
    with open(os.path.join(HERE, "goldens", SESSION + ".json"), encoding="utf-8") as f:
        g = json.load(f)
    base = dict(g, run={"frames": 10, "popped": 10, "answered": 10}, run_s=1.0, config={"set": []}, inputs=dict(
        g.get("inputs") or {}, uci="u"), persona={"name": None, "model_key": "k0"}, service_map={"router_point": 1})
    dev = "dev_x"
    A = dict(base, persona={"name": dev, "model_key": "k1"}, run_s=2.0, config={"set": ["persona=" + dev]},
             inputs=dict(base["inputs"], uci="u2"))
    BASE = dict(A, persona={"name": dev, "model_key": "k2"}, run_s=3.0)
    std = _asked((2, "mib_upload_next", "carried_out", 0, 200), (171, "set", "carried_out", 0, 6))
    stop_a = _asked((2, "mib_upload_next", "carried_out", 0, 230), (171, "set", "as_oem", 0, 5),
                    (171, "set", "carried_out", 0, 1))
    nonkept_a = _asked((2, "mib_upload_next", "carried_out", 0, 200), (171, "set", "carried_out", 0, 6),
                       (350, "set", "as_oem", 0, 2))
    nonkept_b = _asked((2, "mib_upload_next", "carried_out", 0, 200), (171, "set", "carried_out", 0, 6),
                       (350, "set", "carried_out", 0, 2))
    walk = walk_of(base)
    vals = set()   # the line's values the output must never show (VIDs and GEM ids of 2+ digits)
    vals |= {str(v) for v in walk[0].get("vids") or [] if isinstance(v, int) and v >= 10}
    vals |= {k for k in (base.get("gems") or {}) if len(k) >= 2}
    ids = {v: k for k, v in abi().items()}

    def drop_one_down(side, s, fw):
        if side != "A":
            return fw
        f = json.loads(json.dumps(fw[0]))   # (one downstream class gone from A: every entry of it, in every service)
        first = next(sv["down"][0] for sv in f["services"] if sv["down"])
        k = (first.get("frame"), first.get("lan_frame"), first.get("other_vid"))
        for sv in f["services"]:
            sv["down"] = [d for d in sv["down"] if (d.get("frame"), d.get("lan_frame"), d.get("other_vid")) != k]
        return f, fw[1]

    def swap_one_down(side, s, fw):
        if side != "A":
            return fw
        f = json.loads(json.dumps(fw[0]))   # (one downstream class turned into another: every entry of it)
        first = next(sv["down"][0] for sv in f["services"] if sv["down"])
        k = (first.get("frame"), first.get("lan_frame"), first.get("other_vid"))
        for sv in f["services"]:
            for d in sv["down"]:
                if (d.get("frame"), d.get("lan_frame"), d.get("other_vid")) == k:
                    d["lan_frame"] = "planted"
        return f, fw[1]

    def empty_a(side, s, fw):
        return (dict(fw[0], services=[]), fw[1]) if side == "A" else fw
    api_key = sorted(base.get("api") or {})[0] if base.get("api") else None
    A_api = dict(A, api=dict(A.get("api") or {}, **{api_key: "planted"})) if api_key else A
    cases = []   # (name, sides {name: (res, asked[, verdict[, work]])}, decl rows, fw_hook, want rc[, check(lines)])

    def row(against, diff, why="planted", **kw):
        return dict({"against": against, "diff": diff, "why": why}, **kw)

    def has(*words):
        return lambda lines: all(any(w in ln for ln in lines) for w in words)

    def lacks(*words):
        return lambda lines: not any(w in ln for ln in lines for w in words)
    cases.append(("clean: A against B and BASE, the runs' own members only", {"A": (A, std), "B": (base, std),
                  "BASE": (BASE, std)}, [], None, 0))
    cases.append(("olt_asked counts alone moving are no difference", {"A": (A, _asked(
        (2, "mib_upload_next", "carried_out", 0, 230), (171, "set", "carried_out", 0, 6))), "B": (base, std)}, [], None, 0))
    cases.append(("a planted write of kept class 171 answered and not carried out under A, carried out under B: STOP",
                  {"A": (A, stop_a), "B": (base, std)}, [], None, 1))
    cases.append(("the same STOP declared with its stock data: pass", {"A": (A, stop_a), "B": (base, std)},
                  [row("B", "asked:stop 171 set", stock="planted: the stock ONT's handler ignores attribute 6")], None, 0))
    cases.append(("a write of non-kept class 350 moved to as_oem: a moved answer, not a STOP (declared: pass)",
                  {"A": (A, nonkept_a), "B": (base, nonkept_b)}, [row("B", "asked:moved 350 set")], None, 0))
    # ---- W1431 §6 (part T36): an absent instance is no STOP. Class 133 (kept) as the F601's ONU power shedding: A's MIB upload
    # lacks the instance the OLT's Set names (the model's rows make none), B's holds it and carries the Set out
    up_none, up_133 = _upload_replies(), _upload_replies(extra=[(133, 0, 0x8000, b"\0\0")])
    up_133x = _upload_replies(extra=[(133, i, 0x8000, b"\0\0") for i in (0, 1, 2, 3, 4)])
    up_133_1 = _upload_replies(extra=[(133, 1, 0x8000, b"\0\0")])
    up_171 = _upload_replies(extra=[(171, 5, 0x8000, b"\0\0")])
    base_rows = ((2, "mib_upload_next", "carried_out", 0, 200), (171, "set", "carried_out", 0, 6))
    a133 = _asked(*base_rows + ((133, "set", "kept", 0, 1, 0),))
    b133 = _asked(*base_rows + ((133, "set", "carried_out", 0, 1, 0),))
    a133_2 = _asked(*base_rows + ((133, "set", "kept", 0, 2, [0, 1]),))
    b133_2 = _asked(*base_rows + ((133, "set", "carried_out", 0, 2, [0, 1]),))
    a133_cut = _asked(*base_rows + ((133, "set", "kept", 0, 5, [1, 2, 3, 4], True),))
    b133_cut = _asked(*base_rows + ((133, "set", "carried_out", 0, 5, [1, 2, 3, 4], True),))
    absent_row = row("B", "asked:absent 133 set", why="planted: the model's rows make no instance of 133 (not_created)")
    up_row = row("B", "upload:instances 133", why="planted: the model's rows make no instance of 133")
    cases.append(("a planted Set of kept 133 on an instance A's MIB lacks and B's holds: asked:absent, NOT DECLARED, no STOP",
                  {"A": (A, a133, "RUN", {"replies": up_none}), "B": (base, b133, "RUN", {"replies": up_133})}, [up_row], None,
                  1, lambda ls: has("NOT DECLARED asked:absent 133 set", "every one on an instance A does not hold")(ls) and
                  lacks("STOP")(ls)))
    cases.append(("the same declared by a row with a `why` alone (no stock): pass",
                  {"A": (A, a133, "RUN", {"replies": up_none}), "B": (base, b133, "RUN", {"replies": up_133})},
                  [absent_row, up_row], None, 0, has("DECLARED (row 1) asked:absent 133 set")))
    cases.append(("the same write on an instance A HOLDS: a STOP, which an asked:absent row does not pass",
                  {"A": (A, a133, "RUN", {"replies": up_133}), "B": (base, b133, "RUN", {"replies": up_133})}, [absent_row],
                  None, 1, has("STOP asked:stop 133 set", "1 of the 1 instance(s) the writes name A holds", "UNUSED row 1")))
    cases.append(("two instances, one A holds: not EVERY write is on an absent instance — a STOP",
                  {"A": (A, a133_2, "RUN", {"replies": up_133_1}), "B": (base, b133_2, "RUN", {"replies": up_133x})},
                  [row("B", "upload:instances 133")], None, 1, has("STOP asked:stop 133 set", "1 of the 2 instance(s)")))
    cases.append(("a cut instance list (instances_more): which instance a write named cannot be said — a STOP",
                  {"A": (A, a133_cut, "RUN", {"replies": up_none}), "B": (base, b133_cut, "RUN", {"replies": up_133x})},
                  [dict(absent_row, why="planted"), up_row], None, 1, has("STOP asked:stop 133 set", "a cut instance list")))
    cases.append(("a write on an instance neither side's MIB holds: a STOP (B does not hold it)",
                  {"A": (A, stop_a), "B": (base, std)}, [], None, 1,
                  has("STOP asked:stop 171 set", "the writes name B does not hold")))
    cases.append(("a Create not carried out, the instance in B's upload (an upload after it): a STOP, never absent",
                  {"A": (A, _asked(*base_rows + ((171, "create", "kept", 0, 1, 5),)), "RUN", {"replies": up_none}),
                   "B": (base, _asked(*base_rows + ((171, "create", "carried_out", 0, 1, 5),)), "RUN", {"replies": up_171})},
                  [row("B", "upload:instances 171")], None, 1, has("STOP asked:stop 171 create", "a Create")))
    c171 = (171, "create", "carried_out", 0, 1, 5)
    cases.append(("a Set on an instance A's own carried-out Create made (absent from its upload): A holds it — a STOP",
                  {"A": (A, _asked(*base_rows[:1] + (c171, (171, "set", "kept", 0, 1, 5))), "RUN", {"replies": up_none}),
                   "B": (base, _asked(*base_rows[:1] + (c171, (171, "set", "carried_out", 0, 1, 5))), "RUN",
                         {"replies": up_171})},
                  [row("B", "upload:instances 171")], None, 1, has("STOP asked:stop 171 set", "the writes name A holds")))
    c171cut = (171, "create", "carried_out", 0, 5, [1, 2, 3, 4], True)
    cases.append(("A's carried-out Creates of the class cut: what A holds cannot be said — a STOP",
                  {"A": (A, _asked(*base_rows[:1] + (c171cut, (171, "set", "kept", 0, 1, 5))), "RUN", {"replies": up_none}),
                   "B": (base, _asked(*base_rows[:1] + (c171cut, (171, "set", "carried_out", 0, 1, 5))), "RUN",
                         {"replies": up_171})},
                  [row("B", "upload:instances 171")], None, 1, has("STOP asked:stop 171 set", "a cut list of A's")))
    cases.append(("an asked:absent row carrying `stock` is refused (usage, rc 3)",
                  {"A": (A, a133, "RUN", {"replies": up_none}), "B": (base, b133, "RUN", {"replies": up_133})},
                  [dict(absent_row, stock="planted"), up_row], None, 3))
    cases.append(("no olt_asked.json on A: BROKEN PROBE", {"A": (A, None), "B": (base, std)}, [], None, 2))
    cases.append(("a replay that did not run: BROKEN PROBE", {"A": (A, std, "NOT RUN: planted"), "B": (base, std)}, [], None,
                  2))
    cases.append(("an empty frame walk on A: BROKEN PROBE", {"A": (A, std), "B": (base, std)}, [], empty_a, 2))
    cases.append(("a lost downstream frame class: LOST", {"A": (A, std), "B": (base, std)}, [], drop_one_down, 1))
    cases.append(("a lost frame class with a row trying to declare its other differences: still LOST",
                  {"A": (A, std), "B": (base, std)}, [row("*", "walk:text")], drop_one_down, 1))
    cases.append(("one downstream frame class swapped for another (the same count): LOST", {"A": (A, std), "B": (base, std)},
                  [], swap_one_down, 1))
    cases.append(("A ran another persona than --device: BROKEN PROBE (the positive control)",
                  {"A": (dict(A, persona={"name": "other", "model_key": "k1"}), std), "B": (base, std)}, [], None, 2))
    if api_key:
        cases.append(("a moved end-state member (one api key planted): NOT DECLARED", {"A": (A_api, std), "B": (base, std)},
                      [], None, 1))
        cases.append(("the same member declared: pass", {"A": (A_api, std), "B": (base, std)},
                      [row("B", "end:api." + key_name(api_key))], None, 0))
        cases.append(("a prefix row end:api.* covers it", {"A": (A_api, std), "B": (base, std)}, [row("B", "end:api.*")],
                      None, 0))
    cases.append(("a declaration row no difference uses: UNUSED", {"A": (A, std), "B": (base, std)},
                  [row("B", "end:tables.*")], None, 1))
    # ---- (A) the ext-VLAN state by role: four plants on the golden's sets (set 0 = LAN 0 ingress, 4 rules: one non-default
    # single-tagged VID rule, then the untagged / single / double default rows)
    sets = _vh_sets(base)
    n_sets = len(sets)
    perm = {e["idx"]: (e["idx"] + 1) % n_sets for e in sets}
    A_perm = _relayout(A, perm, {0: [0, 3, 1, 2]})   # (+ the defaults of three tag counts in another order: order cannot decide)
    cases.append(("the same rules at PERMUTED table indices, the defaults in another order (the end bit moved): PASS, the "
                  "tables / vlan_hw only as representation", {"A": (A_perm, std), "B": (base, std)}, [], None, 0,
                  has("representation (index-bound", "vlan_hw.ext_vlans")))
    anyone = copy.deepcopy(sets[0]["rules"][0])          # (a non-default single-tagged rule with no VID filter: overlaps rule 0)
    anyone["filter"]["outer"]["vid"] = None
    anyone["treatment"]["discard"] = True
    B_two = _add_rule(base, 0, 1, anyone)
    A_two = dict(_add_rule(A, 0, 1, anyone))
    A_swap = _relayout(A_two, {e["idx"]: e["idx"] for e in sets}, {0: [1, 0, 2, 3, 4]})
    cases.append(("control: the overlapping pair in the same order on both sides: PASS", {"A": (A_two, std), "B": (B_two, std)},
                  [], None, 0))
    cases.append(("a SWAPPED pair of rules within one role where order decides: FAIL (end:canon.ext_vlans)",
                  {"A": (A_swap, std), "B": (B_two, std)}, [], None, 1,
                  has("NOT DECLARED end:canon.ext_vlans", "another order where it decides")))
    A_field = copy.deepcopy(A)
    A_field["vlan_hw"]["ext_vlans"][0]["rules"][1]["treatment"]["discard"] = not \
        A_field["vlan_hw"]["ext_vlans"][0]["rules"][1]["treatment"]["discard"]
    cases.append(("one rule's field changed: FAIL", {"A": (A_field, std), "B": (base, std)}, [], None, 1,
                  has("NOT DECLARED end:canon.ext_vlans", "treatment.discard")))
    A_role = copy.deepcopy(A)
    lp0 = A_role["vlan_hw"]["lan_ports"][0]
    lp0["egress"] = dict(lp0["egress"], index=lp0["ingress"]["index"])
    cases.append(("a role's table pointing at another role's set: FAIL", {"A": (A_role, std), "B": (base, std)}, [], None, 1,
                  has("NOT DECLARED end:canon.lan_ports")))
    # ---- the row's own readings: a moved count, a moved upload byte, a live-read attribute, a drained frame
    cfgset = ids["FIO_GPE_CFG_SET"]
    w_more = {"reqs": [cfgset, cfgset, 0x40200402, 0x40200402]}
    cases.append(("a moved driver request count (one more FIO_GPE_CFG_SET): NOT DECLARED req:count",
                  {"A": (A, std, "RUN", w_more), "B": (base, std)}, [], None, 1, has("NOT DECLARED req:count FIO_GPE_CFG_SET")))
    cases.append(("the same count declared: pass", {"A": (A, std, "RUN", w_more), "B": (base, std)},
                  [row("B", "req:count FIO_GPE_CFG_SET")], None, 0))
    # ---- time-driven requests: the multicast poll's bridge-port totals (TIME_DRIVEN) against a request-driven one
    bpt, bpt_n = ids["FIO_GPE_BRIDGE_PORT_TOTAL_COUNTER_GET"], "FIO_GPE_BRIDGE_PORT_TOTAL_COUNTER_GET"

    def w_log(*items):
        return {"reqs": list(items)}
    cases.append(("a TIME-DRIVEN request's count moving BETWEEN OLT frames (2 against 1): counted, not judged, rc 0",
                  {"A": (A, std, "RUN", w_log("wait", "pop", cfgset, "empty", bpt, bpt)),
                   "B": (base, std, "RUN", w_log("wait", "pop", cfgset, "empty", bpt))}, [], None, 0,
                  lambda ls: has("time-driven: counted, not judged — %s: A 2, B 1" % bpt_n)(ls) and lacks("req:count %s" % bpt_n)(ls)))
    cases.append(("the same request moving INSIDE an OLT frame's handling: NOT DECLARED req:count (the frame's)",
                  {"A": (A, std, "RUN", w_log("wait", "pop", bpt, bpt, "empty")),
                   "B": (base, std, "RUN", w_log("wait", "pop", bpt, "empty"))}, [], None, 1,
                  has("NOT DECLARED req:count %s" % bpt_n)))
    sfd = ids["FIO_GPE_SHORT_FWD_DELETE"]   # (a request no periodic loop call reaches: the table clause below holds it out)
    cases.append(("a REQUEST-DRIVEN request (not in the table) moving between frames: NOT DECLARED req:count",
                  {"A": (A, std, "RUN", w_log("wait", "pop", "empty", sfd, sfd)),
                   "B": (base, std, "RUN", w_log("wait", "pop", "empty", sfd))}, [], None, 1,
                  has("NOT DECLARED req:count FIO_GPE_SHORT_FWD_DELETE")))
    cases.append(("a time-driven request moving at START-UP (before the loop's first wait): NOT DECLARED req:count",
                  {"A": (A, std, "RUN", w_log(bpt, bpt, "wait")), "B": (base, std, "RUN", w_log(bpt, "wait"))}, [], None, 1,
                  has("NOT DECLARED req:count %s" % bpt_n)))
    cases.append(("a time-driven request moving inside a `cli` request: NOT DECLARED req:count",
                  {"A": (A, std, "RUN", w_log("wait", "cli", bpt, bpt, "clirep")),
                   "B": (base, std, "RUN", w_log("wait", "cli", bpt, "clirep"))}, [], None, 1,
                  has("NOT DECLARED req:count %s" % bpt_n)))
    w_byte = {"replies": _upload_replies(vendor=b"ABCE")}
    cases.append(("a moved upload byte (ONU-G attribute 1): NOT DECLARED upload:moved 256.1",
                  {"A": (A, std, "RUN", w_byte), "B": (base, std)}, [], None, 1, has("NOT DECLARED upload:moved 256.1")))
    w_up = {"replies": _upload_replies(uptime=b"\0\0\x09\x09")}
    ver = b"V1".ljust(14, b"\0")   # (ONU-G attribute 2, 14 bytes; not LIVE)
    w_two = {"replies": _upload_replies(onug=(0xe000, b"ABCD" + ver + b"\0" * 8))}
    w_one = {"replies": _upload_replies(onug=(0xc000, b"ABCD" + ver))}
    cases.append(("an upload record ONE ATTRIBUTE SHORTER on one side (ONU-G attribute 3 absent): ONE move, no .rest",
                  {"A": (A, std, "RUN", w_one), "B": (base, std, "RUN", w_two)}, [row("B", "upload:moved 256.3")], None, 0,
                  lacks("256.rest")))
    w_tail = {"replies": _upload_replies(onug=(0xa000, b"ABCD" + b"\0" * 8 + b"\x01"))}
    cases.append(("NON-ZERO trailing bytes after the last attribute on one side: upload:moved 256.rest",
                  {"A": (A, std, "RUN", w_tail), "B": (base, std)}, [], None, 1, has("NOT DECLARED upload:moved 256.rest")))
    cases.append(("SysUpTime moving in the upload: no difference (volatile)", {"A": (A, std, "RUN", w_up), "B": (base, std)},
                  [], None, 0, lacks("upload:moved")))
    cases.append(("a live-read attribute (277.2 / .3, 256.3) equal on both sides: NOT MEASURED, never equal; rc 0",
                  {"A": (A, std), "B": (base, std)}, [], None, 0,
                  has("NOT MEASURED 277.2", "NOT MEASURED 277.3", "NOT MEASURED 256.3", "FIO_GPE_EGRESS_QUEUE_CFG_GET")))
    fx = ["%x.bin" % ids["FIO_GPE_EGRESS_QUEUE_CFG_GET"]]
    cases.append(("control: the same with a whole-request fixture on both sides: 277 measured (no NOT MEASURED 277 line)",
                  {"A": (A, std, "RUN", {"ior": fx}), "B": (base, std, "RUN", {"ior": fx})}, [], None, 0,
                  lambda ls: has("NOT MEASURED 256.3")(ls) and lacks("NOT MEASURED 277")(ls)))
    w_live = {"replies": _upload_replies(pq=b"\0\0\0\1")}
    cases.append(("a live-read attribute that MOVES: still a difference (upload:moved 277.3)",
                  {"A": (A, std, "RUN", w_live), "B": (base, std)}, [], None, 1, has("NOT DECLARED upload:moved 277.3")))
    rep_a = _upload_replies() + [{"k": 4, "seq": 4, "req": "440a01100fff", "result": "", "reply": ""}]
    rep_b = _upload_replies() + [{"k": 4, "seq": 4, "req": "440a01100fff", "result": "00", "reply": "240a01100fff" + "00" * 32}]
    a_dr = dict(A, run={"frames": 10, "popped": 10, "answered": 9})
    asked_b = _asked((2, "mib_upload_next", "carried_out", 0, 200), (171, "set", "carried_out", 0, 6),
                     (272, "create", "carried_out", 0, 1, 0xfff))
    drained_line = "[omcid] re-registration: 1 OMCI message(s) of the ended session dropped"
    cases.append(("a DRAINED frame (A's re-registration dropped the Create of 272, B answered it): set aside on B, PASS",
                  {"A": (a_dr, std, "RUN", {"replies": rep_a, "syslog": [drained_line]}),
                   "B": (base, asked_b, "RUN", {"replies": rep_b})}, [], None, 0,
                  has("drained: frame 4 (class 272, message type 4)", "B's answer set aside")))
    cases.append(("control: the same unanswered frame with no drop line in A's syslog: NOT DECLARED (nothing set aside)",
                  {"A": (a_dr, std, "RUN", {"replies": rep_a}), "B": (base, asked_b, "RUN", {"replies": rep_b})}, [], None, 1,
                  has("NOT DECLARED asked:moved 272 create")))
    cases.append(("no driver request log on A: BROKEN PROBE", {"A": (A, std, "RUN", {"reqs": None}), "B": (base, std)}, [],
                  None, 2))
    cases.append(("side C (the unit's own settings) judged as B: the runs' own members, its persona not checked",
                  {"A": (A, std), "C": (dict(base, persona={"name": "its_own", "model_key": "k9"}), std)}, [], None, 0))
    # ---- T34 (W1430 §1.2, §7): the OLT as the engine learned it — omcid.json's `olt`, the OLT type, the kept OLT
    blank = dict(OLT_ID, vendor_id="20202020")      # (the household's shape before part M23: the model's row, four spaces)
    w_hh = {"olt": blank, "olt_type": None}
    cases.append(("an OLT learned on ONE SIDE ALONE (A: the vendor blank, no OLT type written; B: named, written): NOT DECLARED "
                  "end:olt.vendor_id and end:olt_type", {"A": (A, std, "RUN", w_hh), "B": (base, std)}, [], None, 1,
                  has("NOT DECLARED end:olt.vendor_id — A blank, B named", "NOT DECLARED end:olt_type — A not written, B written")))
    cases.append(("the same declared (end:olt.vendor_id, end:olt_type): pass", {"A": (A, std, "RUN", w_hh), "B": (base, std)},
                  [row("B", "end:olt.vendor_id"), row("B", "end:olt_type")], None, 0))
    w_none = {"olt": {"known": False, "vendor_id": None, "equipment_id": None, "version": None, "set_mono_ms": None},
              "olt_type": None}
    cases.append(("no OLT known on A at all: NOT DECLARED end:olt.known (and its vendor); declared by end:olt.* + end:olt_type: "
                  "pass", {"A": (A, std, "RUN", w_none), "B": (base, std)}, [row("B", "end:olt.*"), row("B", "end:olt_type")],
                  None, 0, has("DECLARED (row 1) end:olt.known — A not known, B known",
                               "end:olt.vendor_id — A not known, B named")))
    w_other = {"olt": dict(OLT_ID, vendor_id="5a5a5a5a"), "olt_type": "1"}
    cases.append(("ANOTHER named OLT and another OLT type: NOT DECLARED, said without either value",
                  {"A": (A, std, "RUN", w_other), "B": (base, std)}, [], None, 1,
                  has("end:olt.vendor_id — named on both sides, other values",
                      "end:olt_type — written on both sides, other values")))
    cases.append(("the time of the OLT's Set (set_mono_ms) moving: no difference (the run's own)",
                  {"A": (A, std, "RUN", {"olt": dict(OLT_ID, set_mono_ms=99)}), "B": (base, std)}, [], None, 0, lacks("end:olt")))
    kept = "41424344" + "20" * 14 + " olt_g"
    cases.append(("a kept OLT held on A alone: NOT DECLARED end:kept_olt", {"A": (A, std, "RUN", {"kept": kept}),
                  "B": (base, std)}, [], None, 1, has("NOT DECLARED end:kept_olt — A held, B none")))
    cases.append(("kept on both, another vendor and another event: end:kept_olt.vendor and .by (declared by end:kept_olt.*)",
                  {"A": (A, std, "RUN", {"kept": kept}), "B": (base, std, "RUN", {"kept": "5a5a5a5a" + kept[8:-5] + "set 65422"})},
                  [row("B", "end:kept_olt.*")], None, 0,
                  has("end:kept_olt.vendor — named on both sides, other values",
                      "end:kept_olt.by — the event that made it: A olt_g, B set 65422")))
    cases.append(("a kept line of another form (omcid reads no record) against none: NOT DECLARED end:kept_olt",
                  {"A": (A, std, "RUN", {"kept": kept[:-6]}), "B": (base, std)}, [], None, 1,
                  has("NOT DECLARED end:kept_olt — A a line of another form")))
    cases.append(("no omcid.json on A: BROKEN PROBE (never a verdict)", {"A": (A, std, "RUN", {"olt": None}), "B": (base, std)},
                  [], None, 2))
    cases.append(("an omcid.json without its `olt` member on A: BROKEN PROBE",
                  {"A": (A, std, "RUN", {"olt": "no member"}), "B": (base, std)}, [], None, 2))
    vals |= {"41424344", "20202020", "5a5a5a5a", "ABCD", "ZZZZ"}
    # ---- W1334 part T43 (W1434 §7): the session the OLT would run after the OLT's change restarted the registration. A's run
    # file holds BOTH passes (corpus_run --replay): its first pass (two more FIO_GPE_CFG_SET, an answer of 247 B never gives, a
    # frame drained) and the restart's teardown (a FIO_GPE_SHORT_FWD_DELETE) — then the build and the second pass, equal to B's
    rereg = "omcid[1]: [omcid] the OLT changed; the module restarts its registration as the stock ONT would"
    done = "omcid[1]: [omcid] MIB rebuilt in-process (by olt-change: -) in 30 ms, but the ONU does not re-register: (planted)"
    b_reqs = [0x80200401, "wait", "pop", 0x40200402, 0x40200402, "empty"]
    a_reqs = [0x80200401, "wait", "pop", cfgset, cfgset, 0x40200402, "empty", sfd, "empty", 0x80200401,
              "pop", 0x40200402, 0x40200402, "empty"]   # (lines 2-8 the first pass, 9-10 the teardown + rr_drain, 11 the build)
    bounds = {"teardown_from": 9, "build_from": 11, "pass2_from": 12, "syslog_pass2": 3, "ledger_pass1": "olt_asked.pass1.json"}
    rp_once = dict(bounds, restarts=1, second=False, after_k=2, at=3, other_causes=[], error=None,
                   ended={"frames": 3, "popped": 3, "answered": 3, "cli": 0})
    p1 = ((2, "mib_upload_next", "carried_out", 0, 200), (247, "get", "refused", 5, 1))
    a_end = _asked((2, "mib_upload_next", "carried_out", 0, 400), (171, "set", "carried_out", 0, 6),
                   (247, "get", "refused", 5, 1))
    w_once = {"reqs": a_reqs, "syslog": [rereg, drained_line, done], "replay": rp_once, "ledger1": _asked(*p1),
              "mode": "third_party"}
    w_b = {"reqs": b_reqs, "mode": ""}
    cases.append(("a side whose registration restarted ONCE at the OLT's change: the second pass judged (equal to B: PASS), the "
                  "first counted and said, each side's mode at its end printed",
                  {"A": (A, a_end, "RUN", w_once), "B": (base, std, "RUN", w_b)}, [], None, 0,
                  lambda ls: has("side A: the OLT's change restarted its registration after frame 2",
                                 "(the first pass: 3 frame(s) fed, 3 answered, 4 driver request(s), 1 in the restart's teardown)",
                                 "side A: the mode in force at its end: third_party",
                                 "side B: the mode in force at its end: none (its persona states no modes)")(ls) and
                  lacks("req:count", "asked:moved", "drained:", "re-registration dropped")(ls)))
    # ---- W1334 part T46 (2) (W1435 §3.1): the port type in force on each side and whose word it is; a session whose every
    # side runs the session's own port type confirms no service point, and a walk whose every session does says so in its
    # verdict line
    cases.append(("the port type in force is the session's own setting on every side: each side's line, the session's and the "
                  "verdict line say it confirms NO service point (rc 0: no verdict moves)",
                  {"A": (A, std, "RUN", {"reqs": b_reqs, "port": ("veip", "unit", "pptp", "model")}),
                   "B": (base, std, "RUN", {"reqs": b_reqs, "port": ("veip", "unit", "pptp", "module")})}, [], None, 0,
                  has("side A: the port type in force: veip — the session's own setting (under it: pptp, the model's service "
                      "point)", "side B: the port type in force: veip — the session's own setting (under it: pptp, the "
                      "module's default)", "this session confirms NO service point",
                      "every side of every session: the walk confirms NO service point — PASS")))
    cases.append(("the port type in force is the model's on A and the module's default on B: said per side, no 'confirms no "
                  "service point' (rc 0)",
                  {"A": (A, std, "RUN", {"reqs": b_reqs, "port": ("pptp", "model", "pptp", "model")}),
                   "B": (base, std, "RUN", {"reqs": b_reqs, "port": ("pptp", "module", "pptp", "module")})}, [], None, 0,
                  lambda ls: has("side A: the port type in force: pptp — the model's service point",
                                 "side B: the port type in force: pptp — the module's default")(ls) and
                  lacks("confirms NO service point")(ls)))
    cases.append(("a side with no persona document: its port type 'not read', nothing confirmed or refused (rc 0)",
                  {"A": (A, std, "RUN", {"reqs": b_reqs, "port": ("veip", "unit", "pptp", "model")}),
                   "B": (base, std, "RUN", {"reqs": b_reqs})}, [], None, 0,
                  lambda ls: has("side B: the port type in force: not read")(ls) and lacks("confirms NO service point")(ls)))
    w_twice = dict(w_once, replay=dict(rp_once, restarts=2, second=True), syslog=[rereg, done, rereg])
    cases.append(("a side whose registration restarted AGAIN at the OLT's change in the second pass: STOP (the mode does not "
                  "settle)", {"A": (A, a_end, "RUN", w_twice), "B": (base, std, "RUN", w_b)}, [], None, 1,
                  has("STOP replay:unsettled side A", "the mode does not settle")))
    cases.append(("no restart on any side: nothing said of one (the readings as before)",
                  {"A": (A, std, "RUN", {"reqs": b_reqs, "mode": "huawei"}), "B": (base, std, "RUN", w_b)}, [], None, 0,
                  lacks("restarted", "the mode in force")))
    w_other = {"reqs": b_reqs, "mode": "", "replay": {"restarts": 0, "second": False, "after_k": None, "at": None,
                                                      "other_causes": ["olt-fw-activate"], "error": None}}
    cases.append(("a re-registration for ANOTHER cause than the OLT's change: said, not replayed (rc 0)",
                  {"A": (A, std, "RUN", w_other), "B": (base, std, "RUN", w_b)}, [], None, 0,
                  has("side A: a re-registration by olt-fw-activate — not replayed")))
    cases.append(("the first pass's ledger missing beside a second pass: BROKEN PROBE",
                  {"A": (A, a_end, "RUN", dict(w_once, ledger1=None)), "B": (base, std, "RUN", w_b)}, [], None, 2))
    usage = [("a row naming walk:lost is refused", [row("B", "walk:lost UC down")]),
             ("a row naming a mode that does not settle (replay:) is refused", [row("B", "replay:unsettled")]),
             ("an asked:stop row without stock is refused", [row("B", "asked:stop 171 set")]),
             ("a row without why is refused", [{"against": "B", "diff": "end:run.*"}]),
             ("an unknown against is refused", [row("Z", "end:run.*")])]

    def run_case(c, tmp, out_lines):
        name, sd, rows, hook, want = c[:5]
        dirs = {}
        for side, v in sd.items():
            wk = v[3] if len(v) > 3 else None
            dirs[side] = _fixture(tmp, side, v[0], v[1], v[2] if len(v) > 2 else "RUN", wk)
        dp = os.path.join(tmp, "decl.json")
        with open(dp, "w") as f:
            json.dump({"format": FORMAT, "landing": "selftest", "rows": rows}, f)
        try:
            decl = load_decl(dp)
        except Usage as e:   # (a case may want the declaration refused: rc 3, as main answers it)
            out_lines.append("landing_walk: usage: %s" % e)
            return 3
        rc, _ = judge(dirs, [SESSION], decl, dev, None, None, None, hook, say=out_lines.append)
        return rc

    def case_ok(c, rc, lines):
        return rc == c[4] and (len(c) < 6 or c[5](lines))
    results, printed = [], []
    with tempfile.TemporaryDirectory(prefix="landing_walk_st.") as tmp:
        for i, c in enumerate(cases):
            lines = []
            rc = run_case(c, os.path.join(tmp, "c%d" % i), lines)
            printed += lines
            results.append((c[0], case_ok(c, rc, lines), "rc %d, want %d%s" % (rc, c[4], "" if rc != c[4] else
                                                                              "; its printed lines lack what it names")))
        for i, (name, rows) in enumerate(usage):
            dp = os.path.join(tmp, "u%d.json" % i)
            with open(dp, "w") as f:
                json.dump({"format": FORMAT, "rows": rows}, f)
            try:
                load_decl(dp)
                results.append((name, False, "accepted"))
            except Usage:
                results.append((name, True, ""))
        leak = sorted(v for v in vals if any(re.search(r"(?<![\w.])%s(?![\w.])" % re.escape(v), ln) for ln in printed))
        results.append(("no value of the fixture's line (its VIDs, GEM ids) in anything printed (%d values checked)" % len(vals),
                        bool(vals) and not leak, "leaked %s" % leak[:3] if leak else ""))
        results.append(("the fixture's frame walk is not empty (the instrument ran)", bool(walk[0].get("services")), ""))
        cw, rw = walk_of(A_perm), walk_of(base)
        results.append(("the walk over the canonical sets is the walk over the tables' own (classes, findings) on the golden",
                        classes_of(walk_of(base, canonical=False)[0]) == classes_of(rw[0]) and
                        len(walk_of(base, canonical=False)[0].get("findings") or []) == len(rw[0].get("findings") or []), ""))
        results.append(("the permuted state's canonical walk text equals the golden's (indices and row order free)",
                        cw[1] == rw[1], ""))
        sites, texts = getter_sites()
        known = {c for c, _a, _r, _g in LIVE} | set(NOT_LIVE)
        results.append(("every getter site of src/omcid is in LIVE or NOT_LIVE (%d sites: %s)" % (
            len(sites), ", ".join(str(k) for k in sorted(sites, key=str))), bool(sites) and set(sites) <= known,
            "not named: %s" % sorted(set(sites) - known, key=str)))
        results.append(("every LIVE request is an ABI request and every LIVE getter function is in src/omcid",
                        all(r in ids for _c, _a, r, _g in LIVE) and all(
                            any(fn in t for t in texts.values()) for _c, _a, _r, gt in LIVE
                            for fn in re.findall(r"\b(omci_api_\w+|pq_\w+|omcid_\w+|pptp_\w+)\b", gt)), ""))
        # ---- the time-driven table against src/omcid (the static method; time_sites)
        src = omcid_sources()
        given = time_rows(src)
        got = time_check(TIME_DRIVEN, src, given=given)
        nper = sum(1 for k, _w in LOOP_CALLS.values() if k == "periodic")
        results.append(("the time-driven table equals what src/omcid gives (%d rows, %d periodic loop calls, %d loop calls "
                        "classified)" % (len(TIME_DRIVEN), nper, len(loop_calls(src) or ())),
                        not got and bpt_n in {r[0] for r in TIME_DRIVEN} and
                        "FIO_GPE_SHORT_FWD_DELETE" not in {r[0] for r in TIME_DRIVEN}, "; ".join(got[:4])))
        MUT.add("pointer_off")
        try:
            got = time_check(TIME_DRIVEN, src)
        finally:
            MUT.discard("pointer_off")
        results.append(("calls through function pointers not followed: the check names the rows only they reach (the OMCI "
                        "send of the alarm / PM notifications)", any(p.startswith("stale row FIO_GPE_OMCI_SEND") for p in got),
                        "; ".join(got[:3])))
        miss = [r[0] for r in TIME_DRIVEN
                if not any(p.startswith("missing row %s — issued by %s" % (r[0], ", ".join(r[1]))) for p in time_check(
                    tuple(x for x in TIME_DRIVEN if x != r), src, given=given))]
        results.append(("each table row removed in turn: the check fails naming that request and its issuing site (%d rows)" %
                        len(TIME_DRIVEN), bool(TIME_DRIVEN) and not miss, "not named: %s" % miss[:3]))
        planted = dict(src)
        hd = re.search(r"void omcid_svc_tick\(struct omci_ctx \*ctx, u32 now_ms\)\n\{", planted.get("omcid_svc.c", ""))
        if hd:
            t = planted["omcid_svc.c"]
            planted["omcid_svc.c"] = (t[:hd.start()] + "static void lw_planted(struct omci_ctx *ctx)\n{\n\t(void)omci_api_issue("
                                      "ctx, 0xc0fe0001u, 0, 0);\n}\n" + t[hd.start():hd.end()] + "\n\tlw_planted(ctx);" +
                                      t[hd.end():])
        got = time_check(TIME_DRIVEN, planted)
        results.append(("a periodic site planted in omcid_svc_tick issuing a request the table lacks: the check names it",
                        bool(hd) and any(p.startswith("missing row 0xc0fe0001 — issued by omcid_svc.c lw_planted, reached from "
                                                      "omcid_svc_tick") for p in got), "; ".join(got[:3])))
        planted = dict(src)
        planted["omcid_main.c"] = src["omcid_main.c"].replace("omcid_svc_tick(&g_ctx,", "lw_planted_tick(); omcid_svc_tick(&g_ctx,",
                                                              1)
        got = time_check(TIME_DRIVEN, planted, given=given)
        results.append(("a loop call planted in the daemon loop and not classified: the check names it",
                        "loop call lw_planted_tick: not classified in LOOP_CALLS" in got, "; ".join(got[:3])))
        loop2 = dict(LOOP_CALLS, omcid_tv_tick=("event", "planted"))
        got = time_check(TIME_DRIVEN, src, loop2)
        results.append(("the tv tick reclassified as not periodic: its rows read stale or re-cited",
                        any("FIO_LAN_TOTAL_COUNTER_GET" in p for p in got), "; ".join(got[:3])))
        results.append(("the drain message the tool reads is omcid's own", any(
            "of the ended session dropped" in t and "re-registration: %u OMCI message(s)" in t for t in texts.values()), ""))
        # W1440 TD item 2: a run whose feed numbering differs from the recorded one — the runner fed an upload-next after the
        # last recorded one (k 3, `synthetic`, carrying k 3 too) and it went unanswered; frame 3 drained on the other side:
        # the recorded frame 3's answer is set aside, never read through the fed frame's empty reply
        rep_syn = _upload_replies() + [{"k": 3, "seq": None, "req": "4e0a00020000", "result": "", "reply": "",
                                        "synthetic": True}]
        r_sa, a_sa = set_aside("B", {"run": {"answered": 4}}, _asked((2, "mib_upload_next", "carried_out", 0, 3)),
                               {"replies": rep_syn}, {3: (2, 14, 0)}, lambda _s: None)
        results.append(("drain: a fed (synthetic) frame sharing the drained frame's k does not hide the recorded answer",
                        r_sa["run"]["answered"] == 3 and a_sa["asked"][0]["n"] == 2,
                        "answered %s, row n %s" % (r_sa["run"]["answered"], a_sa["asked"][0]["n"])))
        results += landed_checks(os.path.join(tmp, "landed"), A, base, BASE, std, dev)
        cr = mod("corpus_run")   # (the runner's half of the second pass, on a simulated harness and daemon: no qemu)
        results += [("runner: " + n, ok, "") for n, ok in cr.replay_cases()]
        results += [("runner mutant %s (%s): caught by its cases" % (m, why), caught, "NOT CAUGHT")
                    for m, why, caught in cr.replay_mutants()]
        bad = sum(1 for _, ok, _ in results if not ok)
        for name, ok, why in results:
            print("  %-4s %s%s" % ("PASS" if ok else "FAIL", name, " — " + why if why and not ok else ""))
        caught = 0
        for m, why in MUTANTS.items():
            MUT.clear()
            MUT.add(m)
            fails = []
            for i, c in enumerate(cases):
                lines = []
                try:
                    rc = run_case(c, os.path.join(tmp, "m_%s_%d" % (m, i)), lines)
                except Exception:   # noqa: BLE001 — a mutant may break the tool outright: caught as well
                    rc = -1
                if not case_ok(c, rc, lines):
                    fails.append(c[0])
            try:   # (the landed mode's own mutants; the judge's are caught by the judge's cases)
                if m.startswith(LANDED_MUTANTS) and not all(
                        ok for _n, ok, _w in landed_checks(os.path.join(tmp, "lm_" + m), A, base, BASE, std, dev)):
                    fails.append("landed")
            except Exception:   # noqa: BLE001 — as above
                fails.append("landed")
            MUT.clear()
            caught += bool(fails)
            print("  %-4s mutant %s (%s): %s" % ("PASS" if fails else "FAIL", m, why,
                                                "caught by %d case(s)" % len(fails) if fails else "NOT CAUGHT"))
        bad += len(MUTANTS) - caught
    print("landing_walk selftest: %s (%d cases, %d mutants caught of %d, %d fail)" % (
        "PASSED" if not bad else "FAILED", len(results), caught, len(MUTANTS), bad))
    return 1 if bad else 0


# ------------------------------------------------------------------------------------------------------------ main
def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if argv[:1] in (["-h"], ["--help"]):
        print(__doc__.strip())
        return 0
    if argv[:1] == ["--selftest"]:
        return selftest()
    if argv[:1] == ["--time-sites"]:
        texts = omcid_sources()
        rows, problems = time_rows(texts)
        for r in rows:
            print("    %r," % (r,))
        _f, ind, _p = time_sites(texts)
        print("# %d request(s); %d function(s) on a periodic path make an indirect call the method does not follow: %s" % (
            len(rows), len(ind), ", ".join(ind)))
        for p in problems:
            print("# PROBLEM " + p)
        return 1 if problems or not rows else 0
    ap = argparse.ArgumentParser(prog="landing_walk.py", add_help=False)
    ap.add_argument("cmd", choices=("prepare", "run", "judge", "landed"))
    ap.add_argument("sessions", nargs="*")
    ap.add_argument("--repo", default=REPO_DEFAULT)
    ap.add_argument("--trees")
    ap.add_argument("--commit")
    ap.add_argument("--out")
    ap.add_argument("--device")
    ap.add_argument("--base-trees")
    ap.add_argument("--base-device")
    ap.add_argument("--control")
    ap.add_argument("--own", action="store_true")
    ap.add_argument("--decl")
    ap.add_argument("--unset", action="append", default=[])
    ap.add_argument("--no-trim", action="store_true")
    ap.add_argument("--frame-quiet", type=float)
    ap.add_argument("--config", choices=("unit", "recorded", "identity"), default="unit")
    ap.add_argument("--corpus")
    ap.add_argument("--household", action="append", default=[])
    ap.add_argument("--side", action="append", default=[])
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--only", action="append", default=[])

    def usage_error(msg):
        print("landing_walk: usage: %s (--help)" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    bad = [x for x in argv if x.startswith("-") and not re.fullmatch(r"-[0-9.]+", x)
           and x.split("=", 1)[0] not in ap._option_string_actions]
    if bad:   # (named before argparse, whose "cmd is required" would hide it)
        usage_error("unknown option %s" % ", ".join(bad))
    a = ap.parse_intermixed_args(argv)
    a.repo = os.path.abspath(a.repo)
    try:
        if a.cmd == "prepare":
            if not a.trees:
                raise Usage("prepare needs --trees")
            return cmd_prepare(a)
        if a.cmd == "landed":
            if a.sessions or a.trees or a.side or a.decl or a.device or a.unset or a.own or a.no_trim or a.base_trees:
                raise Usage("landed takes --out [--household DIR]... [--jobs N] [--only FILE]...: every run's shape is its "
                            "declaration's `walk`")
            if not a.out:
                raise Usage("landed needs --out (an empty directory: the trees, the runs and one judge log a declaration)")
            return cmd_landed(a)
        if a.only:
            raise Usage("--only belongs to landed")
        if not a.sessions:
            raise Usage("name the sessions (the two standing ones: 2026-10-23_r660_wacke_pptp 2026-10-23_r660_wacke_veip)")
        if a.cmd == "run":
            if not (a.trees and a.out):
                raise Usage("run needs --trees and --out")
            a.out = os.path.abspath(a.out)
            return cmd_run(a)
        if a.unset or a.no_trim or a.frame_quiet is not None or a.own:
            raise Usage("--unset / --no-trim / --frame-quiet / --own shape the runs: `judge` reads runs already made")
        if not (a.out or a.side):
            raise Usage("judge needs --out or --side")
        if a.out:
            a.out = os.path.abspath(a.out)
        return cmd_judge(a)
    except Usage as e:
        print("landing_walk: usage: %s" % e, file=sys.stderr)
        return 3
    except Broken as e:
        print("landing_walk: BROKEN PROBE: %s" % e, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
