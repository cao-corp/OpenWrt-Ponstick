#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_roundtrip.py - W1203 (W1189 §5 T1, TASKS #734): THE ROUND TRIP IS A FIXPOINT. Whatever the engine resolves for a
configuration must survive being exported from one module and imported into another: anything the engine uses that the export
cannot carry fails here, mechanically.

For every CASE (below): root A = the shipped library + the case's configuration -> resolve (omcid's own loader and resolver) ->
omcid's profile_export answer -> the applet's export writer (the allow-list) -> the applet's installer (the local profile, ONE
file x_<name>.json: its template inline) -> root B = the shipped library WITH THE DEVICE IN FORCE REMOVED, the file installed
under /etc/omci-ng/models, THE LOADER checking it, UCI = A's minus every option of what the OLT sees (gpon_keys.h GK_OLT) +
the trial's one write (`omng profile import`: persona = x_<name>, no owner option typed) ->
resolve. MUST HOLD, A against B: the profile key and model key (the key hashes the model's label padding, `ident_pad`, which no
cells[] row carries); `cells[]` row for row by id — every attribute and policy row's value in force (its bytes where the row has
them, else its text) and its `runs`, the answer rule (`unsupported`) and Dying Gasp among them (cells_view; the shape rows are
the view's `shape`); `shape` — the five shape rows' values in force (shape_view), the template
compared by CONTENT: the installed file's model.mib_text against the device's own file); the family; the policy in
force as the resolver laid it (profile_rt's `policy_in_force`, never rebuilt here); every fact IN FORCE (scope, kind, items); the
router advice; and (W1334 part M31 (2)) THE CLASS FACTS IN FORCE (profile_rt facts, class by class: an attribute HELD — the
entry's `unsupported`: the record holds it, the OLT's Get / Set / upload do not reach it — told from one the record lacks and
from one not read, the defaults' bytes, THE CREATE'S LAYOUT and a Create parsed by the product's own dp_sbc_layout /
dp_sbc_parse, the one accessor's defined / readable / writable / uploaded). B's base must be the installed local profile.
UNDER ONE RUN (W1432 §3, part O6e (2)): the OMCC version the OLT reads is the model's cell 257.2 and the module runs its own
(160) — only the owner's option `gpon.onu.omcc_version` presents AND runs. So where A's row `omcc` is in force FROM THE UNIT
(cells[omcc].in_force.from = unit), B — the import, which types no option — presents A's version and runs the module's own:
the case's documents must read that PROPERTY (one_run_property: the same value and hex on both roots, A's `runs` null, B's the
module's own run, `profile_rt grammar` omcc_runs — null where that is the version presented), never a case's name; and B's
MIB is dumped UNDER A'S RUN — the version A's own dump runs, handed to omcid_mibdump on ITS command line (`-- -o N`, the
daemon's own parse), never as an option of B's configuration — then every line compares strictly, with no kind for the run.
WHAT THE OTHER RUN COSTS IS PRINTED, never judged: B dumped AS IMPORTED (its own run) against A, by kind — upload records by
class, programming lines by kind, stored MEs by class — one COST line per such case, counted on the last line.
AND THE MIB BY NAME (W1334 part O6b): the daemon's MIB built
on each root by omcid_mibdump (this tree's: the daemon's start — the library, the resolve, the running profile, the template,
the rows in force — on a fake device). THE FIXPOINT IS WHAT THE OLT READS AND WHAT THE MODULE PROGRAMS (the coordinator's
ruling, 2026-11-21): the dump's `upload` lines (the MIB upload, message for message) and every other line but the stored image
(the driver requests, the creations, the template path — a base's own text named by its role, not its name — the options) are
EQUAL; the library line's counts are not compared (B holds the installed copy, A the shipped device). A difference in the
STORED image alone (its `me` lines) is reported under its own heading and passes only as a KIND declared here with its reason
(STORED_KINDS), never a case's allowance; a stored-only difference of any other kind fails the case. A dump whose library did
not load or whose model in force is not the root's base (A: the resolve's; B: the installed profile) is a BROKEN PROBE, never
an equal MIB. A difference is named by class, instance and byte offset — never a value.
AND THE CELLS' STATEMENTS (W1334 part O6b (9)): every cell row's
MODEL half on B — its state, its words (per_unit / not_known), its `inferred` — is A's wherever A holds no owner's value for
the row and no applied switch names it (there the export folds by design); and an owner's value the export folds over the
model's carries no `inferred`.

THE CASES (each named in the report; `--list` prints them):
  device:<d>:name / :identity / :rows / :template     every shipped device of evidence model | maker — chosen by name, by its
                                                     identity (a device with a `match`), with one row of each kind and a typed
                                                     scalar and label (a policy slot, answer, attr, class, a family switch, the
                                                     answer rule, Dying Gasp — the custom profile's lists, W1334 §5.6 —, OMCC,
                                                     ONT version), and under a named module template
  device:<d>:scalars                                 the owner's other scalars: the IOP mask and the card identity (policy
                                                     items), the TM option (a CELL of the custom profile, 256.4), the shape's
                                                     options, both software versions
  device:<d>:padded                                  the first such device by name, its MODEL stating the label padding
                                                     (`ident_pad: space`, under the key "@model": the case's library copy) —
                                                     no shipped model states one and the owner's option left with part O2,
                                                     so without it no case carries a padding through the export
  stack:<s>                                          every family a serial's maker code names, by that code; nothing else typed
  family:<s>@<d>                                     every other family under its first shipped device, by name (W1334 §5.5:
                                                     a family is never the owner's choice: its model names it)
  device:<d>:not_read                                every shipped device whose table document is not whole (a restated class
                                                     carries `not_read`): one owner's attribute row over each such class
                                                     (not_read_rows) — the class then travels inline in the export, and its
                                                     not-read attributes must arrive as not read, never absent (W1334 part O6c)
  grammar:<kind>:<form>:<state>:<word>@<document>    W1334 part O6d (W1431 §2.7): THE CASES BY THE GRAMMAR — every row kind of the
                                                     owner's grammar × each of its words × every STATE of its target, the words
                                                     and the states read from the product's tables (profile_rt grammar: the row
                                                     grammar's formatter, the class parser's ACCESS table and member names,
                                                     omcid's model): attr — the entry's form (restated · bare · none · per OLT ·
                                                     itself) × the attribute's state; class — in / out of the class set × the
                                                     module keeps it or not, or no class set read; answer — class-wide · an
                                                     instance · a mask × the layers' rows of that class and action (none ·
                                                     class-wide · naming an instance · naming a mask). ONE case a cell, on the
                                                     first shipped document that holds the state (profile_rt states), else on
                                                     the round trip's own synthetic library (synthetic_library: rt_atab — every
                                                     attribute state, ME 336 restated on its SECOND layout, fixed answers of the
                                                     three forms —, rt_aset — a class set —, rt_aown — an own rule that reads
                                                     none). A ROW NOT JUDGED APPLIED IS NO CASE: counted apart with its state and
                                                     reason, never a fixpoint; an answer row the export refuses by the fold's own
                                                     words (the design, W1431 §3) is counted apart too, named. THE PRODUCT IS
                                                     PRINTED: every cell reached (where), every cell no document holds (named,
                                                     and a BROKEN case: the synthetic library plants every cell, so one not
                                                     held is this tool's reading blind). Part M31 (2): the attribute state
                                                     `unsupported` (restated, bare) on rt_ahld
  synthetic:<d>                                      each synthetic device by name (its whole planted model: 336 on layout 2)
  default:<form>:<value>:<instance>@<document>       W1334 part O6h: THE DEFAULT DIMENSION — on every document with a class default
                                                     (profile_rt defaults: the form, the default's value none / zero / nonzero by
                                                     its bytes, whether a row instance of the model's starts from it), the first
                                                     attribute of each cell, one `=absent` row — applied (part O6i: the row HIDES
                                                     the attribute and keeps it, whatever its default's value), a fixpoint, and A's
                                                     programming and stored images the model's by name (the run is the model's).
                                                     Then rt_atab and dimension_library's rt_adef (a restated and a bare entry, each
                                                     a non-zero and a zero default)
  layout:336.<n>=absent:164@rt_adef                  W1334 part O6i: THE LAYOUT SEAM — ME 336 (the one class with a second layout)
                                                     under the owner's omcc_version 164, a row over attribute 10 (the second
                                                     layout's alone) and over 2 (both layouts'): applied, A's export names
                                                     layout 2, a fixpoint under one run (B registers what A registers)
  every case whose rows are `=absent` attribute rows, all applied (the grammar's, default:*, form:*, layout:*): W1334 part
                                                     O6i: THE ROW HIDES, IT NEVER UNMAKES — per class a row names, A's class fact
                                                     against the model's BY NAME (profile_rt facts --class for a class no layer
                                                     states) on what the module runs on: the Create's layout, a Create parsed, the
                                                     defaults (`hidden:` lines)
  form:<plain|template_device>:<class>@<document>    W1334 part O6h: THE FORM DIMENSION — a restatement NO WORD SHOWS (part O6i: two
                                                     items, neither worded; an owner's =absent keeps a word it hides, so this is a
                                                     model's statement) on the first plain document and the first template device
                                                     holding one, else dimension_library's own rt_afrm / rt_aftp (a shipped text
                                                     model's copy): a row hides its first item; both exports a restatement, the
                                                     copy's own export loads, and a LATER ROW over the copy (`=r` over its second
                                                     item) is the profile of the original with every row (key, facts, MIB)
  held:<library|local>:<form>:<value>:<create>@<doc>  W1334 part M31 (2) (W1434 §1.3): THE HELD DIMENSION — an attribute the stock ONT's
                                                     record HOLDS unsupported (absent for the OLT, held for the module), in every
                                                     entry FORM (restated · own: a class of the model's own · bare) × its default
                                                     (none · zero · nonzero) × its word says set by create or not, each cell on a
                                                     document of its own of each PLANT: a synthetic library device rt_h_<cell>
                                                     and a local profile x_rt_l_<cell> (the installer's one file, planted in A's
                                                     root). Each is first READ by this tool (profile_rt facts: held, never absent
                                                     or not read — else the case is BROKEN), then by name: a fixpoint, AND A's
                                                     export writes `unsupported` in its form (a restatement's item with its word, a
                                                     class of its own's attribute, a bare entry's list beside an `absent` without
                                                     it), the installed copy's fact holds it held, its default as planted, out of
                                                     the upload and the defined set, in the Create's layout iff its word says S, on
                                                     A and B; the KEY tells it from its TWIN (the same entry with the record lacking
                                                     it: no item, `absent`, no default)
  shown:<base>[:no_class_rows]@<doc>                AN ENTITY THE ORIGINAL DOES NOT HAVE, SHOWN BY THE OWNER'S PROFILE: the custom
                                                     profile u_rt on the G-010G-R (its class rows 297=present, 336=present; or none:
                                                     the table's class set, which lacks both) as the editor reads it (A's export
                                                     through the applet's writer), its rows document given a list row of 297 #0 and
                                                     of 336 #0 (336's attribute 1 = 00) with both classes in ids_alone, installed by
                                                     the applet's installer and planted in A's root, by name: a fixpoint, AND THE
                                                     DOCUMENT IS ONE — the edited document, A's document and B's (each written by the
                                                     applet's writer) hold one model, member for member; A's upload holds 297 #0 and
                                                     336 #0 (`shown:` lines)
  held:row:<form>:<value>:<create>:<word>@<doc>      × an owner's row (r · rw · present · absent) over each library cell: applied
                                                     -> a fixpoint, what the row made of the attribute SAID (`HELD` line: held /
                                                     present, in a Create's content or out); a row not applied counted apart, its
                                                     verdict named — `=absent` over the held attribute (part O6i: it is so already,
                                                     every value of its default) and every row over a class of its own's
  provisional:<d>:template / :uni / :profile         W1334 part O6f, for O6d: a PROVISIONAL text model off its own shape — the
                                                     owner's module template, the other port type (VEIP with the prx126 layout),
                                                     a custom profile naming the template
  reshape:<d>:template / :uni                        a COPY RE-SHAPED BY ITS IMPORTER: every text device with a sink or a
                                                     router point, exported on its own shape, imported under the owner's module
                                                     template / the other port type — B against A' (the original under the same
                                                     setting), never against A
  device:<d>:router_aside                            the first shipped model with its own text and router point, the router
                                                     point set aside (-model.router_point) and the owner's port type equal to
                                                     it (W1334 W1419 S3 (b): declared a fixpoint before its first run)
  …:+family.<kind> / …:-family.<kind>                each fact of each family switched: a provisional one on, a maker / model
                                                     one aside (the custom profile's `list fact`: folded by the export into the
                                                     model — its own statement, its `leaves`, its own cell — W1334 part O6b)
THE OWNER'S SIDE (W1334 §5.6, step 6, part O3): the owner's rows and switches are a CUSTOM PROFILE — a case's configuration
names it under the key "@profile" ({list: [items]}, the section `config profile 'u_rt'`, gpon.onu.persona naming it, its base
the case's persona); B never carries it (the import is a model document). A CASE'S CUSTOM PROFILE IS READ, OR THE CASE FAILS
(profile_read): A's document names it in force (base.option not rejected, its base the model in force) and holds a row of
the owner's settings (owner.json's, at the item's place: W1419 P1) for every item of every list it states (applied, same, unused or refused: judged) — a profile nobody read makes A and B the same
model and a fixpoint that measured nothing (part O3: profile_rt's UCI reader refused the section until then, and every such
case passed so); profile_rt itself exits 2 when the configuration HAS the section and its resolver did not find it. AND EVERY
POLICY ITEM JUDGED APPLIED IS LAID (items_in_force: in the resolver's own policy in force) — B imports what A laid, so an item
judged and never laid is a fixpoint too. A ROWS MODEL's export carries its compiled rows document whole and the evidence
classes whose rows are in force (model.mib_rows_text, model.rows_in_force: W1334 part O6b, the coordinator's ruling), so its
case is a fixpoint like any other. THE EXPORT'S DEBTS LEFT WITH PART O6B: the family's switches are folded into the exported
model (its own statement, its `leaves`, its own cell with the value in force), the rows travel inline — every case is a
fixpoint, none registered.
THE REGISTRATION AXIS (W1334 part O6d): beside the MIB, every class the MIB REGISTERED on each root (omcid_mibdump --classes:
the class, whose layout — the model's own class or omcid's layout N — and the layout's attributes), A against B, per class id.
ORDER IS NOT COMPARED, by the code: the MIB's class table is sorted by class id and a duplicate keeps its FIRST registration
(omcid_mib.c mib_register_class), every lookup is by id — the order of the registration list is observable only through which
entry wins an id, which the axis compares (DATA: gr141dg's copy registers class 332 at another position of the same set; both
sides' class tables are equal). A sink is a registration fact (its store-only stand-in is registered in the group's place), so
a sink one side has and the other not is seen here; what an OLT request then PROGRAMS (a sink's ext-VLAN never laid) is not —
the request harness's and the corpus walk's.
  label:<d>                                          one LABEL DEVICE by name — an entry of labels.json (label_names: the
                                                     compiler's own reading; never a device's shape: a provisional rows model
                                                     without a match is no label device) — the first of the library: its provisional
                                                     facts apply because it was chosen by name)
  corpus:<session>                                   every corpus session's configuration as the corpus gate replays it
                                                     (corpus_run.py: stock2's onu section + the report's options, recorded
                                                     mode, the migration, the synthetic serial) — a list option the report's
                                                     `uci show` printed ('a' 'b' …) written as the unit holds it, one `list`
                                                     line an item (W1334 RT2: written as ONE option, libuci refuses the whole
                                                     file and both roots read no option); a value this tool cannot write as
                                                     one UCI value is BROKEN, never a configuration no unit holds

    profile_roundtrip.py [--work DIR] [--bin PROFILE_RT] [--only SUBSTR] [--list] [-v]        the gate (host only, no qemu)
    profile_roundtrip.py --declare CASE --task N --why TEXT | --retire CASE    THE LEDGER (below): CASE run alone, its row written /
                                                       removed (profile_roundtrip_ledger.json beside this tool; never by hand)
    profile_roundtrip.py --ledger-selftest             the ledger's judge and kind reader on known answers (also run first on every gate)
    profile_roundtrip.py --selftest [--work DIR]       the mutants below must each make at least one case fail, the clean run
                                                       none (suite luci-mutants: a stamped row, run when its inputs changed)
    profile_roundtrip.py corpus --trees T --out DIR [SESSION…] [--jobs N]
                                                       T1's corpus half (qemu; run inside port_scoping/scripts/host_guard.sh):
                                                       each session (default: one per device the corpus runs in force + one per
                                                       stack) replayed by corpus_run.py on root A and on root B (--library
                                                       without the device, --local-profile the pair, --unset / --set the
                                                       plan; UNDER ONE RUN where A's row omcc is in force from the unit:
                                                       --omcc-run A's version, omcid's command line): every corpus-gate axis
                                                       and every answer must be the SAME

THE MUTANTS (--selftest; each at one stage of the chain, the stage named):
  writer-drops-omcc / writer-drops-template / writer-drops-classes / writer-drops-label   the export document loses one folded
                                                       device member (what an exporter that forgets a field writes)
  importer-ignores-fixed_answers / importer-ignores-policy / importer-ignores-known_classes   the installed device file
                                                       loses one fact kind (an importer that ignores it)
  writer-drops-cell-words                              the export document loses every cell's words (a per_unit / not_known
                                                       cell, a value's `inferred`)
  writer-words-on-owner                                an owner's value folded into the export gains the model's `inferred`
  plan-no-base                                         the plan does not name the installed profile (B resolves without it)
  sibling-kept (twin_check)                            TWO MODELS ON ONE TABLE DOCUMENT: a library copy with a twin model of a
                                                       shipped table device; its table edits (lacks / other-binary /
                                                       no-document) keep the twin — the loader then refuses the whole library
                                                       and the case must fail or be BROKEN; without the mutant, a fixpoint
  dump-differs-one-attribute                           one byte of one ME of B's stored MIB changed, outside every declared
                                                       kind (a stored-only difference of no kind must fail the case)
  dump-read-differs                                    one byte of one line of B's MIB upload changed (what the OLT reads
                                                       must be equal)
  src-export-no-ident-pad / src-export-no-omcc         omcid_profile_export compiled without one folded scalar (SOURCE
                                                       mutants: profile_rt rebuilt from a mutated copy of omcid_profile.c)
  src-export-no-not-read                               an inline restatement written without its `not_read` (x_class): B
                                                       states the not-read attributes absent — device:<d>:not_read must fail
  src-loader-ignores-fixed_answers                     THE LOADER compiled to ignore a device's fixed_answers (omcid_library.c)
  profile-not-a-section                                A's custom profile written as a section of another type: the
                                                       resolver refuses it, and profile_read must fail the case
  src-reader-refuses-section                           profile_rt.c's UCI reader refusing a path without an option (as it
                                                       did until part O3): every case with a custom profile must be BROKEN
                                                       with profile_rt's own words (SRC_MUTANT_BROKEN), never a fixpoint
  src-slot-item-not-laid                               the resolver judging the custom profile's slot item and never laying it
                                                       (omcid_profile.c policy_lay): the profile is read and A against B is
                                                       a fixpoint — items_in_force must fail the case
  dump-registration-differs                            one class line of B's registration changed (the registration axis must
                                                       fail the case)
  src-export-class-resolve                             W1334 part O6d: the export writing a restatement on the layout registered
                                                       NOW — the grammar's cases must fail
  default-run-differs                                  W1334 part O6h: the model's by-name run changed — the default dimension
                                                       must fail
  form-export-bare / form-later-differs                the copy's own export bare / the later row's profile another — the form
                                                       dimension must fail
  src-export-form-derived                              the export's form derived from the masks again (omcid_profile.c)
  hidden-run-differs                                   W1334 part O6i: the model's by-name Create layout changed — the hidden
                                                       check must fail
  src-absent-laid-absent / src-absent-default-out / src-absent-refused-back   an owner's =absent laid as the record's lack / with
                                                       its default taken out / refused over a default (omcid_persona.c)
  src-row-layout-in-force / src-export-layout-unnamed  THE LAYOUT SEAM: the row judged on the version in force at the resolve,
                                                       not the run / the export not naming the layout — the layout:* cases
  onerun-b-runs-null                                   W1334 part O6e (2): B's row omcc `runs` null on a one-run case (the
                                                       importer said to run what it presents)
  onerun-b-own-run                                     B's dump NOT given A's run (the case must differ: what the module programs)
  onerun-run-as-option                                 A's run given to B as an option of its configuration (gpon.onu.omcc_version)
                                                       — B then presents and runs it and its documents say so
  onerun-not-from-unit                                 a row NOT from the unit let through: on every case whose A row omcc is
                                                       in force from another layer, B's `runs` set to the other answer
  W1334 part M31 (2), over the held dimension's cases alone (every earlier mutant runs without them):
  src-rt-held-as-absent                                profile_rt.c reads a held attribute as absent (the walk before the part):
                                                       every held cell BROKEN with the tool's own words (SRC_MUTANT_BROKEN)
  src-export-no-unsupported                            x_class does not write `unsupported`: the copy states it present / not held
  importer-drops-held-default                          the installed copy loses a held attribute's default (the zero / nonzero cells)
  src-key-blind-unsupported                            k_class does not hash the list: the twin check fails (a bare cell with no
                                                       default: nothing else tells the two apart)
  THE COUNTING (selftest, no mutant needed): a planted case whose row is not applied (an attribute already in the set made
  present) is counted apart, never a fixpoint; the synthetic library holds every cell of the product
  THE HELD DIMENSION READ (selftest): every planted cell read held on the clean run (36)
  THE HIDDEN CHECK RAN (selftest, W1334 part O6i): the clean run compared at least one case with the model by name (the count is
  the `profile_roundtrip hidden:` line of every run)
  THE TWO RUNS PINNED (selftest): on the first shipped model with no table document and no ONU-G entry of its own, the owner's
  OMCC version 130 (G.984.4) and 162 (0xA2) — each a fixpoint under one run; as imported, the first costs no upload record and
  the second upload records of class 256 (ONU-G) alone
  A mutant is CAUGHT when it adds a difference to the clean run's (a case that fails, or fails otherwise): a defect the clean
  run already shows does not hide one.
  THE EARLY STOP (W1334 RT2): each mutant's run ENDS at the case that decides its line (Stop) — the first that adds a difference
  (a data mutant's: or the first BROKEN case, which fails its line), a BROKEN-words mutant's first such case, count-not-applied's
  first case no longer apart — and a mutant built for a dimension or a document runs ITS cases first (FIRST_CASES: the order
  alone). A mutant NOT caught runs every case of its set, so caught / NOT CAUGHT is a whole run's; the example named is the first
  catching case of the order run (a whole run's own unless a case outside FIRST_CASES's catches earlier in the gate's order).
  What a stop does not see: a BROKEN case AFTER a data mutant's catch (its line says none before it). THE CORPUS'S LIST VALUES
  (selftest, no run): a `uci show` list is its items, the printed line written as one value is BROKEN. THE EARLY STOP'S
  CONTROLS: each stop with the inert mutant over a set holding its subject (in a first-ordered order) — NOT CAUGHT, every case run.

THE LEDGER (profile_roundtrip_ledger.json): declared differences, each a case, the KIND it may show (its MIB signature as this
tool reads it: upload:C.N, upload-record:C, upload-count, create:C.N, prog:WORD, stored:C.N, stored-other:C, registration:C), the task
that will fix it and why — written by --declare (the case must differ in its MIB alone; its signature is the row) and --retire
(the case must be a fixpoint or no longer made). A declared case differing in EXACTLY its kind is DECLARED (printed with its task,
counted in the last line as debt); any other difference of it FAILS; a declared case that is a fixpoint FAILS (retire the row), as
does a row naming a case the gate no longer makes (a whole run's check).

Exit: 0 every case a fixpoint or declared in exactly its kind (selftest: every mutant caught, the clean run passing) · 1 a case
differs (a mutant survived) ·
2 BROKEN PROBE (the build failed, the library is not built — `make -C omci-utils-ng library` —, stock2's templates are absent, a
step that cannot run, a case whose A-side cannot be exported, or — W1334 §5.1 C7 — no corpus session ran: port_scoping/tester_logs
absent or holding none, unless --no-corpus) · 3 usage. The last line names both groups: N library case(s), M corpus session(s),
and counts the cases made under one run with what B as imported costs, by kind and class (the COST lines summed).
WHERE IT RUNS: the gate is host-only (two host builds + every case's short runs): build_verify gate 2ky. The --selftest (a whole
run, then one run a mutant to its deciding case, 23 of them over a profile_rt rebuilt from a mutated source) is the stamped
luci-mutants suite's row profile_roundtrip.selftest (W1334 RT2: it left the per-bless selftests list, gate 2ja, when it alone
grew past that list's 30-minute job). The corpus half is a corpus run (qemu, minutes per session): beside corpus_gate.py, not gated.
LIMITS: it proves the round trip ON THE RESOLVE (what the module would present and answer by); the corpus half proves it on the
replayed answers of the sessions it runs. Nothing here replays an OLT request: what a request PROGRAMS (an ext-VLAN row on a
sink) is outside every axis but the registration of the class (W1334 part O6f's service face). The grammar's states are the
first in class order of the first document holding them: one attribute a cell, never every attribute of a state; the two
dimensions likewise take a cell's first attribute per document, and a default an OLT's Create takes is judged on the verdict and
the fact alone (no Create is replayed). UNDER ONE RUN B's dump runs A's version, not the importing unit's own: what the other
run costs is printed, never judged, and what an OLT would ask AFTER reading another version is no axis (a replay feeds the
requests an OLT made after reading the unit's); the cost's stored MEs count ONU2-G attribute 2's byte, which the daemon lays into
the stored image only where the version presented is not the one run (omcid_onu2_g_init; the OLT reads the presented value
either way). UCI is read with ucf (the libuci model), so a libuci-only quirk is not seen. THE CLASS FACTS (part M31 (2)) are read through the
product's own Create layout, Create parse and accessor — no Create, Get or Set is replayed: a held attribute's Get answer bytes
(the value past the attribute mask), a Set's result 9 and an instance created by an OLT are not seen; the accessor's Get / upload
predicates are read at the baseline OMCC version on both roots (the run is the MIB dump's axis); the held dimension's owner's rows
run on the library plant only (a row over a local profile's held attribute: the same judge, INFERENCE); a held attribute in a
SHIPPED model is read where one exists (none in a restatement or a bare entry today: the two G-010G-R models hold theirs in
classes of their own, which the dimension's planted `own` cells stand for). A field
NO case sets is not looked for (the cases set one row of each kind, not every value of each). Credentials never reach a profile:
both roots carry the same synthetic serial, so a fold that leaks one is invisible here (profile_fields_check.py clause E and the
applet's privacy tests catch that)."""
import argparse, copy, glob, hashlib, json, os, re, shlex, shutil, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "src", "presets"))
import lib_dist  # noqa: E402  (library format 4: a device = its entry + its model — lib_dist.views)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import profile_fields_src  # noqa: E402  (THE host reader of src/common/profile_fields.h: the fact kinds, the policy vocabulary)

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, "..", ".."))          # omci-utils-ng
REPO = os.path.dirname(TOP)
TESTER_LOGS = os.path.join(REPO, "port_scoping", "tester_logs")   # the corpus cases' sessions (W1334 §5.1 C7: named in the result)
sys.dont_write_bytecode = True
PIN = ["taskset", "-c", "0,4-7,12-15"] if shutil.which("taskset") else []
MODULE_TEMPLATE = "data_1g_8q_us1280_ds512.ini"      # a module template every unit ships (stock2's etc/mibs; the image's)


class Broken(Exception):
    pass


def _load(name, path):
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# ------------------------------------------------------------------------------------------------------------ the build
def make_var(name, top=TOP):
    r = subprocess.run(["make", "-s", "--no-print-directory", "-C", top, "--eval", "print-%: ; @echo $($*)", "print-" + name],
                       capture_output=True, text=True)
    if r.returncode:
        raise Broken("make cannot print %s: %s" % (name, r.stderr.strip()[-200:]))
    return r.stdout.split()


def build(out, top=TOP, src_override=None):
    """profile_rt from THIS tree's sources (the omcid pure tier + the applet's pure part + lib/), with the flags of the host unit
    tests (ASan / UBSan). src_override {repo-relative path: replacement file}: a source mutant. -> the binary"""
    fl = make_var("HOST_TEST_FL", top)
    inc = make_var("OMCID_INC", top) + make_var("PF_INC", top)
    src, seen = [], set()
    for v in ("OMCID_PURE_SRC", "OMCID_DET_SRC", "PF_PURE", "PURE_SRC"):
        for s in make_var(v, top):
            if s not in seen:
                seen.add(s)
                src.append((src_override or {}).get(s, s))
    cc = make_var("HOSTCC", top) or ["gcc"]
    main = os.path.join(HERE, "profile_rt.c")
    if (src_override or {}).get("tools/corpus/profile_rt.c"):   # (a mutated copy: its "../../src/…" includes through HERE)
        main = src_override["tools/corpus/profile_rt.c"]
        inc = inc + ["-I", HERE]
    cmd = PIN + cc + fl + inc + ["-o", out, main] + src
    r = subprocess.run(cmd, cwd=top, capture_output=True, text=True)
    if r.returncode:
        raise Broken("profile_rt did not build: %s" % (r.stderr.strip()[-1200:]))
    return out


# ------------------------------------------------------------------------------------------------------------ the roots
def stock2_dir():
    cr = _load("corpus_run_rt", os.path.join(HERE, "corpus_run.py"))
    s2 = os.path.join(cr.big_of(REPO), "unpacked", "stock2", "rootfs")
    if not os.path.isfile(os.path.join(s2, "etc", "config", "gpon")):
        raise Broken("stock2's rootfs is absent (%s): its templates and its gpon configuration are the corpus's base" % s2)
    return cr, s2


def uci_one(k, v):
    """`v` single-quoted as ONE UCI value, or Broken: libuci (and ucf, its model here: STRICT, "too many arguments") refuses the
    whole file over one option line holding two values, and the resolve then reads NO option of the case — silently, a
    configuration no unit holds (W1334 RT2: the corpus's one `uci show` list written as one option made both roots resolve the
    module's own model and the case differ on B's base)"""
    q = "'%s'" % v
    try:
        one = len(shlex.split(q)) == 1
    except ValueError:
        one = False
    if not one:
        raise Broken("the option %s holds a value this tool cannot write as one UCI value (%d byte(s))" % (k, len(str(v))))
    return q



def uci_text(sections):
    """{section: (type, {option: value})} -> a UCI file (a list option's items joined by one blank -> `list` lines); a value
    that is not ONE UCI value is Broken (uci_one)"""
    out = []
    for sec, (typ, opts) in sections.items():
        out.append("config %s '%s'" % (typ, sec))
        for k, v in opts.items():
            if isinstance(v, list):
                for it in v:
                    out.append("\tlist %s %s" % (k, uci_one(k, it)))
            else:
                out.append("\toption %s %s" % (k, uci_one(k, v)))
        out.append("")
    return "\n".join(out) + "\n"


# W1334 §5.6 (step 6, part O3): the owner's rows and switches are a CUSTOM PROFILE — a case states it under PROFILE_KEY
# ({list: [items]}, plus `base`), written as the section `config profile 'PROFILE'` with gpon.onu.persona naming it
PROFILE_KEY, PROFILE = "@profile", "u_rt"
# a case's edit of its device's MODEL ({member: value} laid over the model in a copy of the library: A's root and B's library)
MODEL_KEY = "@model"


KEPT_OLT = os.path.join("etc", "omci-ng", "olt_kept")   # the OLT the module KEPT (the daemon's omcid_olt.h OMCID_OLT_KEPT_PATH)


def olt_for(modes, k):
    """the OLT a module could KEEP that puts mode k of `modes` (a model's or a table document's list, [{name, when}...]) in force
    -> (vendor: 4 characters | None = no record, version: 14 bytes), or None when no candidate does. The candidates, in order: no
    record; each vendor the atoms name, then one they do not; a blank version, then each olt_version bound at its offset. The
    first whose first holding mode (omcid_olt.c omcid_mode_for: the first whose `when` holds, the last unconditional) is k, by
    the compiler's own reading of the atoms (gen_oem_classes.holds). A build reads the mode back from its persona document
    (persona.mode.name): the daemon's choice is never assumed. (W1334 part M12: ONE home — decode_compile_check.py and
    mibdump_persona.py lay a mode's OLT through it; T16 wrote it in the gate)"""
    import gen_oem_classes as gen   # (src/presets, on the path above)
    named = sorted({w[a] for m in modes for w in [m.get("when") or {}] for a in ("olt_vendor", "olt_vendor_not") if a in w})
    other = next(x for x in ("ZZZZ", "ZZZY", "ZZZX", "ZZZW") if x not in named)
    blank = b" " * 14
    vers = [blank]
    for m in modes:
        w = m.get("when") or {}
        if "olt_version" in w:
            off = int(w.get("olt_version_at", 0))
            for hx in w["olt_version"]:
                b = bytearray(blank)
                b[off:off + len(bytes.fromhex(hx))] = bytes.fromhex(hx)
                if bytes(b[:14]) not in vers:
                    vers.append(bytes(b[:14]))
    for vendor, ver in [(None, blank)] + [(x, y) for x in named + [other] for y in vers]:
        first = next((i for i, m in enumerate(modes[:-1]) if gen.holds(m["when"], gen.NONE if vendor is None else vendor, ver)),
                     len(modes) - 1)
        if first == k:
            return vendor, ver
    return None


def make_root(d, library, onu, env, s2, extra_sections=None, tables=None, olt=None):
    """a unit root: the library (a dict, written as JSON) + every document the compiler installs beside it (lib_dist.DOC_DIRS,
    the directories of installed_files(): the OEM table documents, W1303, and a model's compiled rows, mib_rows/ — W1334 §5.8
    part M1c: without them a model with rows loses its persona) from the library's directory — this tree's build/, or the one
    holding `tables` (another library's oem_tables/); a `tables` directory named otherwise is an edited copy of this tree's
    oem_tables/, laid in its place — + the shipped templates, stock2's module templates, etc/config/gpon with the onu section
    `onu` ({option: value}; PROFILE_KEY: the custom profile's section, gpon.onu.persona then naming it), w532/env, and — `olt`
    (olt_for's (vendor, version); a vendor None = none) — the OLT the module KEPT, etc/omci-ng/olt_kept, as the daemon writes it"""
    if os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(os.path.join(d, "usr/share/omci-ng/persona"))
    os.makedirs(os.path.join(d, "etc/config"))
    os.makedirs(os.path.join(d, "etc/mibs"))
    os.makedirs(os.path.join(d, "etc/omci-ng/models"))
    os.makedirs(os.path.join(d, "w532"))
    with open(os.path.join(d, "usr/share/omci-ng/personas.json"), "w") as f:
        json.dump(library, f)
    lib_dir = os.path.dirname(os.path.abspath(tables)) if tables and os.path.basename(os.path.normpath(tables)) == \
        lib_dist.TABLE_DIR else os.path.join(TOP, "build")
    for sub in lib_dist.DOC_DIRS:
        src = tables if sub == lib_dist.TABLE_DIR and tables else os.path.join(lib_dir, sub)
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(d, "usr/share/omci-ng", sub))
    for t in glob.glob(os.path.join(TOP, "src", "presets", "persona", "*.ini")):
        shutil.copyfile(t, os.path.join(d, "usr/share/omci-ng/persona", os.path.basename(t)))
    for t in glob.glob(os.path.join(s2, "etc", "mibs", "*.ini")):
        shutil.copyfile(t, os.path.join(d, "etc/mibs", os.path.basename(t)))
    o = {k: v for k, v in onu.items() if k != PROFILE_KEY}
    secs = dict(extra_sections or {})
    if onu.get(PROFILE_KEY) is not None:
        o["persona"] = PROFILE
        secs[PROFILE] = ("profile", dict(onu[PROFILE_KEY]))
    secs["onu"] = ("gpon", o)
    with open(os.path.join(d, "etc/config/gpon"), "w") as f:
        f.write(uci_text(secs))
    with open(os.path.join(d, "w532/env"), "w") as f:
        f.write("".join("%s=%s\n" % kv for kv in sorted(env.items())))
    if olt is not None and olt[0] is not None:
        with open(os.path.join(d, KEPT_OLT), "w") as f:
            f.write((olt[0].encode("ascii") + olt[1]).hex() + " olt_g\n")
    return d


# ------------------------------------------------------------------------------------------------------------ one case
def run(binary, args, what):
    r = subprocess.run(PIN + [binary] + args, capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr.strip()


def resolve(binary, root):
    rc, out, err = run(binary, ["resolve", "--root", root], "resolve")
    if rc:
        raise Broken("resolve of %s: rc %d %s" % (root, rc, err[-400:]))
    try:
        return json.loads(out)
    except ValueError as e:
        raise Broken("resolve of %s printed no JSON (%s): %s" % (root, e, out[:300]))


def template_lines(text):
    """a template's lines as the loader reads them: comment and blank lines dropped (the export carries the loaded text: DATA,
    fgw6.ini's 18 header lines are absent from its mib_text, every other line equal)"""
    return [l.rstrip() for l in text.splitlines() if l.strip() and not l.lstrip().startswith("#")]


def shape_view(persona):
    """the shape in force: {template, uni_type, veip_layout, pon_slot, ip_hosts} — each its cells[] row `shape.<member>`'s
    in_force.value (W1334 part O9: the rows are the shape's one carrier; the member `shape` beside them is gone)"""
    return {k: ((cell_row(persona, "shape." + k) or {}).get("in_force") or {}).get("value")
            for k in ("template", "uni_type", "veip_layout", "pon_slot", "ip_hosts")}


def template_digest(root, persona):
    """the template in force by CONTENT: the device's own (usr/share/omci-ng/persona/<t>, or a local profile's inline — its
    file's model.mib_text, the template named <name>.ini), else the module's file of etc/mibs; None when none can be read"""
    t = shape_view(persona)["template"]
    if not t:
        return None
    text = None
    local = "etc/omci-ng/models/" + t[:-4] + ".json" if t.endswith(".ini") else None
    for p in ("usr/share/omci-ng/persona/" + t, local, "etc/mibs/" + t):
        f = p and os.path.join(root, p)
        if not f or not os.path.isfile(f):
            continue
        if p is local:
            try:
                text = (json.load(open(f)).get("model") or {}).get("mib_text")
            except ValueError:
                text = None
        else:
            text = open(f, errors="replace").read()
            # (W1462 FV3: a build variant's text in force is its base's file with its mib_values laid — the loader's laying,
            #  lib_dist.lay_values; the export carries it laid)
            try:
                lib = json.load(open(os.path.join(root, "usr/share/omci-ng/personas.json"), encoding="utf-8"))
                dev = next((d for d in lib.get("devices") or [] if d.get("name") == persona.get("name")), None)
                mod = next((m for m in lib.get("models") or [] if dev and m.get("id") == dev.get("model")), None)
                text = lib_dist.lay_values(text, (mod or {}).get("mib_values"))
            except (OSError, ValueError):
                pass
        if text is not None:
            break
    return hashlib.sha256("\n".join(template_lines(text)).encode()).hexdigest()[:16] if text is not None else None


# ------------------------------------------------------------------------------------------------------------ the MIB by name
# ------------------------------------------------------------------------------------------------------------ THE LEDGER
# Declared differences: a case known to differ, for a reason named by its task, whose fix is scheduled — a row = the case's
# name, the KIND of difference it may show (its MIB signature, below: which records and attributes differ, read by this tool,
# never typed), the task, one line of why. Written only by this tool (--declare CASE --task N --why TEXT: the case is run alone,
# it must differ in its MIB alone, and the kind it shows is written; --retire CASE: run alone, removed once a fixpoint or no
# longer made). Judged on every run (ledger_judge): a declared case that differs in EXACTLY its kind is "declared" — printed
# with its task, counted in the summary line as debt; any other difference of it FAILS; a declared case that is a fixpoint now
# FAILS ("retire the row"), and so does a row naming a case the gate no longer makes — the debt cannot rot.
LEDGER = os.path.join(HERE, "profile_roundtrip_ledger.json")
LAST_SIG = [None]   # the last one_case's MIB signature ([]: no MIB difference; None: the MIB was not compared)
DECLARED = []       # (case, row): the cases the last gate() counted as declared


def ledger_rows(path=None):
    """{case: {case, kind: [token…], task, why}} — the ledger file (absent = no row); a malformed one is Broken"""
    path = path or LEDGER
    if not os.path.isfile(path):
        return {}
    try:
        d = json.load(open(path, encoding="utf-8"))
        rows = {r["case"]: r for r in d["rows"]}
        for r in rows.values():
            if not (isinstance(r.get("kind"), list) and r["kind"] and isinstance(r.get("task"), int) and r.get("why")):
                raise ValueError("row %s: kind (a list), task (a number) and why are required" % r.get("case"))
        return rows
    except (OSError, ValueError, KeyError, TypeError) as e:
        raise Broken("the ledger %s cannot be read: %s" % (os.path.relpath(path, TOP), e))


def declared_debt():
    """the summary line's debt: ' (debt: #N ×k, …)' or ''"""
    by = {}
    for _n, r in DECLARED:
        by[r["task"]] = by.get(r["task"], 0) + 1
    return (" (debt: %s)" % ", ".join("#%d ×%d" % (t, k) for t, k in sorted(by.items()))) if by else ""


def _reg_attrs(reg_line):
    """a registration line's attributes ("omcid:1 9 1:1:1:0 2:16:1:0 …") -> [(n, size)] in the layout's order"""
    out = []
    for t in (reg_line or "").split(" ")[2:]:
        f = t.split(":")
        if len(f) >= 2 and f[0].isdigit() and f[1].isdigit():
            out.append((int(f[0]), int(f[1])))
    return out


def _attrs_of_bytes(attrs, first, last, mask=None):
    """the attributes whose bytes lie in [first, last] of an image laid as attrs (mask: only those, in number order — an upload
    record's values); [] when the layout is not known there"""
    lay = sorted(attrs) if mask is not None else list(attrs)
    o, hit = 0, []
    for n, size in lay:
        if mask is not None and not mask & (0x8000 >> (n - 1)):
            continue
        if o <= last and first < o + size:
            hit.append(n)
        o += size
    return hit


def _hex_diff(x, y):
    """the byte offsets where two hex strings differ (a length difference: the bytes past the shorter)"""
    return [i // 2 for i in range(0, max(len(x), len(y)), 2) if x[i:i + 2] != y[i:i + 2]]


def mib_signature(ma, mb):
    """THE KIND of a MIB difference, A against B: sorted tokens — upload:C.N (an upload record of class C differs at attribute
    N), upload-record:C (its class, instance or mask differ), upload-count; create:C.N / prog:WORD (what the module programs);
    stored:C.N / stored-other:C (the stored image); registration:C. Read from the dumps alone (the registration lines give each
    class's attribute sizes), never a value"""
    sig = set()
    for c in set(ma["reg"]) | set(mb["reg"]):
        if ma["reg"].get(c) != mb["reg"].get(c):
            sig.add("registration:%d" % c)
    ra, rb = ma["read"], mb["read"]
    if len(ra) != len(rb):
        sig.add("upload-count")
    for x, y in zip(ra, rb):
        if x == y:
            continue
        hx, hy = x.split(" ")[-1], y.split(" ")[-1]
        if len(hx) < 12 or len(hy) < 12 or hx[:12] != hy[:12]:
            sig.add("upload-record:%d" % int((hx or "0000")[:4], 16))
            continue
        cls, mask = int(hx[:4], 16), int(hx[8:12], 16)
        d = _hex_diff(hx[12:], hy[12:])
        ns = _attrs_of_bytes(_reg_attrs(ma["reg"].get(cls)), d[0], d[-1], mask) if d else []
        sig.update("upload:%d.%d" % (cls, n) for n in ns) if ns else sig.add("upload-record:%d" % cls)
    pa_, pb_ = ma["prog"], mb["prog"]
    if len(pa_) != len(pb_):
        sig.add("prog:count")
    for x, y in zip(pa_, pb_):
        if x == y:
            continue
        fx, fy = x.split(" "), y.split(" ")
        if fx[0] == "create" and fy[0] == "create" and len(fx) >= 5 and len(fy) >= 5 and fx[1:4] == fy[1:4]:
            cls, d = int(fx[1]), _hex_diff(fx[4], fy[4])
            ns = _attrs_of_bytes(_reg_attrs(ma["reg"].get(cls)), d[0], d[-1]) if d else []
            sig.update("create:%d.%d" % (cls, n) for n in ns) if ns else sig.add("prog:create")
        else:
            sig.add("prog:%s" % fx[0])
    for k in set(ma["me"]) | set(mb["me"]):
        x, y = ma["me"].get(k), mb["me"].get(k)
        if x == y:
            continue
        if x is None or y is None or x.partition(" ")[0] != y.partition(" ")[0]:
            sig.add("stored-other:%d" % k[0])
            continue
        d = _hex_diff(x.partition(" ")[2], y.partition(" ")[2])
        ns = _attrs_of_bytes(_reg_attrs(ma["reg"].get(k[0])), d[0], d[-1]) if d else []
        sig.update("stored:%d.%d" % (k[0], n) for n in ns) if ns else sig.add("stored-other:%d" % k[0])
    return sorted(sig)


def ledger_judge(row, good, lines, sig):
    """one declared case's verdict -> ("declared", None) | ("fail", why): declared only while it differs in its MIB alone and in
    exactly the kind its row states; a fixpoint FAILS (retire the row), any other difference FAILS"""
    if good:
        return "fail", "the ledger declares this case (TASKS #%s) and it is a fixpoint now: retire the row (--retire)" % row["task"]
    other = [l for l in lines if not l.startswith(("MIB:", "registration:", "fixpoint:", "stored-only:", "cost:"))]
    if other or sig is None:
        return "fail", "the ledger declares this case (TASKS #%s) for its MIB alone, and it differs elsewhere too" % row["task"]
    if list(sig) != list(row["kind"]):
        return "fail", "the ledger declares this case (TASKS #%s) as %s, and it shows %s" % (
            row["task"], " ".join(row["kind"]), " ".join(sig) or "no MIB difference")
    return "declared", None


def ledger_selftest():
    """the three outcomes and the kind reader on known answers — Broken when one does not hold"""
    row = {"case": "c", "kind": ["create:6.4", "stored:6.4", "upload:6.4"], "task": 1, "why": "w"}
    mib = ["MIB: the upload the OLT reads differs from line 16 (2 / 2 lines)"]
    checks = [
        (ledger_judge(row, False, mib, row["kind"])[0] == "declared", "a case differing in exactly its declared kind is declared"),
        (ledger_judge(row, False, mib, ["upload:6.4"])[0] == "fail", "a case differing in another kind fails"),
        (ledger_judge(row, False, mib + ["key: A 1, B 2"], row["kind"])[0] == "fail", "a case differing outside its MIB fails"),
        (ledger_judge(row, True, [], [])[0] == "fail", "a declared case that is a fixpoint fails (retire the row)"),
    ]
    reg = {6: "omcid:1 4 1:1:1:0 2:1:1:0 3:8:1:0 4:14:1:0"}
    ver_a, ver_b = "2f01" + "20" * 8 + "4343342e41" + "00" * 9, "2f01" + "20" * 8 + "00" * 14
    ma = {"reg": reg, "read": ["upload 1 00060101f000" + ver_a], "prog": ["create 6 257 0x4000 " + ver_a], "me": {(6, 257): "0x1 " + ver_a}}
    mb = {"reg": reg, "read": ["upload 1 00060101f000" + ver_b], "prog": ["create 6 257 0x4000 " + ver_b], "me": {(6, 257): "0x1 " + ver_b}}
    checks.append((mib_signature(ma, mb) == ["create:6.4", "stored:6.4", "upload:6.4"],
                   "the kind reader names the circuit pack's version attribute on all three axes"))
    checks.append((mib_signature(ma, ma) == [], "the kind reader finds no difference between equal dumps"))
    bad = [w for ok_, w in checks if not ok_]
    if bad:
        raise Broken("the ledger's selftest: %s" % "; ".join(bad))


def ledger_write(a):
    """--declare CASE --task N --why TEXT / --retire CASE: the case run alone (its exact name), the row written or removed"""
    case = a.declare or a.retire
    if a.declare and (a.task is None or not a.why):
        print("profile_roundtrip: --declare needs --task N and --why TEXT", file=sys.stderr)
        return 3
    rows = ledger_rows()
    lib_path = os.path.join(TOP, "build", "personas.json")
    library = json.load(open(lib_path))
    cr, s2 = stock2_dir()
    binary = a.bin or build(os.path.join(a.work, "profile_rt"))
    MIBDUMP[0] = MIBDUMP[0] or build_mibdump()
    rk, out, _e = run(binary, ["olt-keys"], "olt-keys")
    olt = set(out.split())
    cs = [c for c in cases(library, s2, cr, case, set(profile_fields_src.switch_kinds()), binary, os.path.join(a.work, "grammar"))
          if c[0] == case]
    if a.retire:
        if case not in rows:
            print("profile_roundtrip: the ledger holds no row %s" % case, file=sys.stderr)
            return 3
        if cs:
            good, lines = one_case(binary, os.path.join(a.work, "cases"), case, cs[0][3] if len(cs[0]) > 3 else library,
                                   cs[0][1], cs[0][2], s2, olt)
            if not good:
                print("profile_roundtrip: %s still differs: the row stays (%s)" % (case, "; ".join(lines[:3])), file=sys.stderr)
                return 1
        del rows[case]
    else:
        if not cs:
            print("profile_roundtrip: the gate makes no case %s" % case, file=sys.stderr)
            return 3
        good, lines = one_case(binary, os.path.join(a.work, "cases"), case, cs[0][3] if len(cs[0]) > 3 else library,
                               cs[0][1], cs[0][2], s2, olt)
        if good or not LAST_SIG[0]:
            print("profile_roundtrip: %s %s: nothing to declare" % (case, "is a fixpoint" if good else "differs outside its MIB"),
                  file=sys.stderr)
            return 1
        other = [l for l in lines if not l.startswith(("MIB:", "registration:", "fixpoint:", "stored-only:", "cost:"))]
        if other:
            print("profile_roundtrip: %s differs outside its MIB (%s): not declarable" % (case, other[0]), file=sys.stderr)
            return 1
        rows[case] = {"case": case, "kind": LAST_SIG[0], "task": a.task, "why": a.why}
    with open(LEDGER, "w", encoding="utf-8") as f:
        json.dump({"about": "profile_roundtrip.py's ledger of declared differences: written by --declare / --retire, never by "
                            "hand; each row's case may differ in exactly its kind until its task fixes it",
                   "rows": [rows[k] for k in sorted(rows)]}, f, indent=1)
        f.write("\n")
    print("profile_roundtrip: the ledger %s %s%s" % ("now declares" if a.declare else "no longer declares", case,
                                                    (" as " + " ".join(rows[case]["kind"])) if a.declare else ""))
    return 0


MIBDUMP = [None]   # omcid_mibdump of this tree (build_mibdump)
STORED_SEEN = [0]   # the gate's fixpoints that hold a stored-only difference of a declared kind (STORED_KINDS)


def build_mibdump():
    """omcid_mibdump from THIS tree (its make rule: the daemon's start, the host unit tests' flags) -> the binary"""
    r = subprocess.run(["make", "-s", "--no-print-directory", "-C", TOP, "build/host/omcid_mibdump"], capture_output=True,
                       text=True)
    p = os.path.join(TOP, "build", "host", "omcid_mibdump")
    if r.returncode or not os.path.isfile(p):
        raise Broken("omcid_mibdump did not build: %s" % (r.stdout + r.stderr).strip()[-600:])
    return p


def mib_dump(root, want, who, omcc_run=None):
    """the MIB the daemon builds on root (omcid_mibdump --root): {"me": {(class, instance): "flags data-hex"} (the STORED image),
    "read": [the upload lines, in order] (what the OLT reads), "prog": [every other line, in order] (what the module programs:
    driver requests, creations, the template path, the options; `log` lines, the library line's counts and the model's name are
    not compared), "runs": the OMCC version the dump's daemon runs (its `opts` line's omcc word)}; omcc_run (W1334 part O6e (2)):
    a version handed to the daemon on ITS command line (`-- -o N`: omcid's own option parse, which the configuration's option
    never overrides), never written into the root. BROKEN when its library did not load or its model in force is not `want`
    (the root's base: "-" for none)"""
    rc, out, err = run(MIBDUMP[0], ["--root", root, "--classes"] + (["--", "-o", str(omcc_run)] if omcc_run else []),
                       "mibdump")
    if rc:
        raise Broken("omcid_mibdump of %s's root: rc %d %s" % (who, rc, (err or out.strip())[-300:]))
    lib, per, me, read, prog, reg, runs = None, None, {}, [], [], {}, None
    for l in out.splitlines():
        f = l.split(" ")
        if f[0] == "library" and len(f) > 1:
            lib = f[1] == "1"
        elif f[0] == "persona" and len(f) > 1:
            per = f[1]
        elif f[0] == "opts":   # (what the daemon runs: the options' omcc word — and the line stays one of what it programs)
            runs = next((w[len("omcc="):] for w in f[1:] if w.startswith("omcc=")), None)
            prog.append(l)
        elif f[0] == "me" and len(f) >= 4:
            me[(int(f[1]), int(f[2]))] = " ".join(f[3:])
        elif f[0] == "upload":
            read.append(l)
        elif f[0] == "class" and len(f) > 2:   # (W1334 part O6d: the registration, by class id — order is not observable)
            reg[int(f[1])] = " ".join(f[2:])
        elif f[0] == "path" and len(f) > 1 and f[1].startswith("persona:"):
            prog.append("path persona:<the base's own text>")   # (its text is compared by content: shape.template)
        elif f[0] != "log":
            prog.append(l)
    if not lib or per != want or not me:
        raise Broken("omcid_mibdump of %s's root built no MIB of its base %s (library %s, model in force %s, %d MEs)" % (
            who, want, lib, per, len(me)))
    if not reg:
        raise Broken("omcid_mibdump of %s's root printed no registration (--classes): the registration axis would measure "
                     "nothing" % who)
    if runs is None:
        raise Broken("omcid_mibdump of %s's root printed no options line with the OMCC version it runs" % who)
    return {"me": me, "read": read, "prog": prog, "reg": reg, "runs": runs}


# THE STORED-ONLY KINDS (the coordinator's ruling): a difference in the stored image alone — the upload and the programming
# equal — that passes, each a property checked on the case, never a case's name. (name, why)
ME7_VERSION_LEN = 14   # ME 7 attribute 1, the version: bytes 0-13 of the instance's data (omcid_me_swimage.c OMCID_SWIMAGE_OFF_VERSION)
STORED_KINDS = (
    ("owner's version folded into the model's own cell",
     "an owner's presented software version: A stores the model's own picture and presents the owner's version over a copy "
     "(omcid_me_swimage.c swimage_present); the export folds the owner's value into the model's own cell 7.I.1, so B stores "
     "it — what the OLT reads is equal on both"),
)


def stored_kind(k, first, last, pa, pb, mb):
    """the declared kind a stored-only difference of ME (class, instance) k over bytes first..last is, or None: ME 7's
    attribute 1 alone; the cells[] row sw_version_<I> in force from the OWNER (the unit or the custom profile), the same bytes on
    A and B; and B STORES exactly those bytes (the owner's value folded into the model's own cell) — A stores the model's own
    picture"""
    if k[0] != 7 or k[1] > 1 or last >= ME7_VERSION_LEN:
        return None
    rid = "sw_version_%d" % k[1]
    ra = (cell_row(pa, rid) or {}).get("in_force") or {}
    rb = (cell_row(pb, rid) or {}).get("in_force") or {}
    want = (ra.get("hex") or "")[:2 * ME7_VERSION_LEN].ljust(2 * ME7_VERSION_LEN, "0")
    stored = mb.get(k, "").partition(" ")[2][:2 * ME7_VERSION_LEN]
    if ra and rb and ra.get("from") in OWNER_LAYERS and ra.get("hex") == rb.get("hex") and stored == want:
        return STORED_KINDS[0][0]
    return None


def mib_diff(a, b):
    """A's stored MIB against B's, by class and instance: [(text, (class, instance) | None, first byte, last byte)] — the
    differences named (class, instance, the bytes that differ) — no value"""
    out = []
    for k in sorted(set(a) | set(b)):
        x, y = a.get(k), b.get(k)
        if x == y:
            continue
        if x is None or y is None:
            out.append(("MIB: class %d instance %d only on %s" % (k[0], k[1], "B" if x is None else "A"), None, 0, 0))
            continue
        fx, _, dx = x.partition(" ")
        fy, _, dy = y.partition(" ")
        if fx != fy:
            out.append(("MIB: class %d instance %d: its flags differ" % k, None, 0, 0))
        if dx != dy:
            diffs = [i // 2 for i in range(0, max(len(dx), len(dy)), 2) if dx[i:i + 2] != dy[i:i + 2]]
            out.append(("MIB: class %d instance %d differs in bytes %d-%d (of %d / %d)" % (
                k[0], k[1], diffs[0], diffs[-1], len(dx) // 2, len(dy) // 2), k, diffs[0], diffs[-1]))
    return out


def mib_compared(ma, mb, pa, pb):
    """-> (failures, stored-only lines that are a declared kind): the upload and the programming must be equal; a stored
    difference alone passes only as a STORED_KINDS kind"""
    bad, kinds = [], []
    for c in sorted(set(ma["reg"]) | set(mb["reg"])):   # THE REGISTRATION AXIS (W1334 part O6d)
        x, y = ma["reg"].get(c), mb["reg"].get(c)
        if x != y:
            bad.append("registration: class %d %s on A, %s on B" % (
                c, ("registered (%s)" % x.split(" ")[0]) if x else "not registered",
                ("registered (%s%s)" % (y.split(" ")[0], ", another layout" if x and x.split(" ")[0] == y.split(" ")[0] else ""))
                if y else "not registered"))
    if ma["read"] != mb["read"]:
        at = next((i for i, (x, y) in enumerate(zip(ma["read"], mb["read"])) if x != y), min(len(ma["read"]), len(mb["read"])))
        bad.append("MIB: the upload the OLT reads differs from line %d (%d / %d lines)" % (at, len(ma["read"]), len(mb["read"])))
    if ma["prog"] != mb["prog"]:
        at = next((i for i, (x, y) in enumerate(zip(ma["prog"], mb["prog"])) if x != y), min(len(ma["prog"]), len(mb["prog"])))
        bad.append("MIB: what the module programs differs from line %d (%s)" % (
            at, (ma["prog"] + mb["prog"] + ["?"])[min(at, len(ma["prog"]) - 1) if ma["prog"] else 0].split(" ")[0]))
    for text, k, first, last in mib_diff(ma["me"], mb["me"]):
        kind = None if bad or k is None else stored_kind(k, first, last, pa, pb, mb["me"])
        if kind:
            kinds.append("stored-only: %s — %s" % (text, kind))
        else:
            bad.append(text + (" (stored only, of no declared kind)" if not bad else ""))
    return bad, kinds


def mutate_read(read):
    """the selftest's dump-read-differs: one byte of the first upload line holding data, changed (what the OLT reads)"""
    for i, l in enumerate(read):
        f = l.split(" ")
        if len(f) == 3 and len(f[2]) >= 4 and f[2] != "none":
            read[i] = "%s %s %s%02x" % (f[0], f[1], f[2][:-2], int(f[2][-2:], 16) ^ 0x01)
            return


def mutate_reg(reg):
    """the selftest's dump-registration-differs: B's first registered class laid on another layout name"""
    for c in sorted(reg):
        reg[c] = "mutant " + reg[c]
        return


def mutate_dump(me):
    """the selftest's dump-differs-one-attribute: the first data byte (its first attribute's) of the first ME holding data,
    changed"""
    for k in sorted(me):
        fl, _, d = me[k].partition(" ")
        if len(d) >= 2:
            me[k] = "%s %02x%s" % (fl, int(d[:2], 16) ^ 0x01, d[2:])
            return


# the change rows a document lists in changes[] beside facts[] (A: the owner's rows; B folds them into its device's facts)
ROW_FIELDS = ("policy", "class_set", "class_facts", "fixed_answers", "fact_switches")

_SC = []


def owner_of(line):
    """THE OWNER'S SETTINGS AS READ of a resolved line (W1334 §5.6 THE STATUS DOCUMENTS (2), W1419 P1: profile_rt resolve's
    member `owner`, owner.json's) — through THIS tree's src/common/status_check.py, the ONE host reader (owner_of_doc: a line of
    a tree from before owner.json holds them inside its `persona`) -> {changes, changes_n}; {} when the line holds none"""
    if not _SC:
        _SC.append(_load("status_check_rt", os.path.join(HERE, "..", "..", "src", "common", "status_check.py")))
    o = _SC[0].owner_of_doc(line)
    return o if isinstance(o, dict) else {}


def policy_in_force(line):
    """the policy items in force AS THE RESOLVER LAID THEM: profile_rt resolve's `policy_in_force` (the slots and behaviours
    after every layer, the custom profile's items included — struct omcid_profile.policy by its items), sorted. Never rebuilt
    here from the facts and the change rows: a rebuild adds an applied row's item itself, so a resolver that JUDGES an owner's
    item and never LAYS it passed it (part O3's control, the sweep's and this tool's). The sweep reads the new side through
    this function too: one reader. BROKEN when the line has no such member (a profile_rt that does not print it)"""
    v = line.get("policy_in_force")
    if not isinstance(v, list) or not all(isinstance(i, str) for i in v):
        raise Broken("profile_rt resolve printed no policy_in_force list (got %s)" % json.dumps(v)[:80])
    return sorted(v)


def items_in_force(line, sec):
    """[] when every slot / behaviour item of the custom profile `sec`'s `list policy` that the resolver judged APPLIED is in its
    policy in force (policy_in_force) — a slot NAME=WORD at that word (no item when WORD is the slot's first, the module's own),
    a behaviour on or off — else one line per item judged applied and not laid. The answer rule, Dying Gasp, the card identity
    and the IOP mask are members and cells of their own (compared there)"""
    try:
        v = profile_fields_src.vocabulary()
    except profile_fields_src.Broken as e:
        raise Broken("profile_fields_src: %s" % e)
    slots, now, out = dict(v["slots"]), set(policy_in_force(line)), []
    for c in owner_of(line).get("changes") or []:
        it = c.get("value")
        if c.get("field") != "policy" or c.get("uci") != "gpon.%s.policy" % sec or c.get("state") != "applied" or \
                not isinstance(it, str):
            continue
        name, _, word = it.partition("=")
        if name in slots:
            got = next((i for i in sorted(now) if i.startswith(name + "=")), None)
            ok = got == (None if word == slots[name][0] else it)
        elif name in v["behaviours"]:
            ok = (name in now) == (word == "on")
        else:
            ok = False
        if not ok:
            out.append("the custom profile %s: its policy item %s is judged applied and is not in force (the resolver's "
                       "policy: %s)" % (sec, it, " ".join(sorted(now)) or "-"))
    return out


def compared(persona, root, line):
    """the view of a resolved `persona` member the fixpoint compares (see the docstring). The answer facts are the KEY's: it
    hashes every EFFECTIVE fact through the accessors the dispatcher answers by (omcid_profile.c keys_build: quirks, the class
    set, every class fact, the fixed answers in order, refusals, extended lengths, the shape facts) and never who states one —
    so A's owner rows and B's folded device facts compare there. The readable view adds the quirks in force, and the facts list
    item by item where A holds no applied row (then both lists are the library's own and must agree as sets)"""
    sh = shape_view(persona)           # (who states it — the row's in_force.from — is never compared: owner's mib_file -> the
    sh["template"] = template_digest(root, persona)   # device's module_mib)
    rows = [c for c in owner_of(line).get("changes") or [] if c.get("field") in ROW_FIELDS and c.get("state") == "applied"]
    facts = None if rows else sorted(json.dumps({"kind": f.get("kind"), "n": f.get("n"),
                                                 "items": sorted((json.dumps(x, sort_keys=True) for x in f.get("items")))
                                                 if isinstance(f.get("items"), list) else f.get("items")}, sort_keys=True)
                                     for f in persona.get("facts") or [] if f.get("applied"))
    return {"key": persona.get("key"), "model_key": persona.get("model_key"), "cells": cells_view(persona),
            "shape": sh, "stack": (persona.get("family") or {}).get("name"), "policy": policy_in_force(line),
            "router_advice": persona.get("router_advice"), "facts_in_force": facts}


# THE RESOLVED ROWS (W1334 §5.6 THE STATUS DOCUMENTS, part O6e (2)): a resolve line's `persona` is the renderer's own member
# (omcid_profile_render_ex: persona.json's, with no envelope — status_check.persona_of_doc reads omcid's documents, an envelope
# with `tool`, and returns none for a host tool's line; the owner's settings go through owner_of_doc, which reads lines too);
# its rows are read in cells[] by id — the document's one carrier of what is in force (cells_render)
OWNER_LAYERS = ("unit", "profile")   # the owner's two layers in cells[].in_force.from (omcid_profile.c CELL_FROM)
SHAPE_ROW = "shape."                 # the shape rows' id prefix: compared by the view's `shape` (shape_view; the template by content)


def cell_row(persona, rid):
    """the cells[] row `rid` of a resolved persona, or None; BROKEN when the persona holds no cells[] (a profile_rt that does not
    render them: every comparison of the rows would read nothing)"""
    cells = persona.get("cells") if isinstance(persona, dict) else None
    if not isinstance(cells, list) or not cells:
        raise Broken("the resolved persona holds no cells[]: the rows in force would be compared with nothing")
    return next((r for r in cells if isinstance(r, dict) and r.get("id") == rid), None)


def cells_view(persona):
    """{row id: {value, hex, runs}} of every cells[] row but the shape rows — what is in force and what the module runs where that
    differs (`runs`). What is in force is its BYTES where the row has them (in_force.hex), else its value: an owner's text in force
    is rendered as he wrote it (its padding shown), the same bytes folded into the model's cell in the cell's form — one value, two
    spellings (DATA: the first whole run, 26 corpus sessions' equipment_id / ont_version). Who states a value (in_force.from) is
    not compared: an owner's value on A is the model's own on B by design"""
    cell_row(persona, None)   # (BROKEN without cells[])
    out = {}
    for r in persona["cells"]:
        if isinstance(r, dict) and r.get("id") and not str(r["id"]).startswith(SHAPE_ROW):
            f = r.get("in_force") or {}
            out[r["id"]] = {"value": f.get("value") if f.get("hex") is None else None, "hex": f.get("hex"),
                            "runs": r.get("runs")}
    return out


def one_run(pa):
    """A's OMCC version where A's row `omcc` is in force FROM THE UNIT — the owner's option, which presents the version AND runs
    it (W1432 §1.4) — else None (a model's, a family's or the module's version: presented only, the module running its own)"""
    f = (cell_row(pa, "omcc") or {}).get("in_force") or {}
    return f.get("value") if f.get("from") == "unit" and f.get("value") else None


def one_run_property(pa, pb, ca, cb, module_runs):
    """W1432 §3.2 — the documents of a one-run case -> [failures]: the row `omcc` reads the same value and hex on both roots (the
    import presents A's version), A's `runs` null (it runs what its owner set), B's `runs` the module's own run (null where that
    is the very version presented: the renderer states `runs` only where it differs). The row's `runs` then leaves both views
    (ca, cb: compared()'s): the property judged it"""
    fa = (cell_row(pa, "omcc") or {}).get("in_force") or {}
    fb = (cell_row(pb, "omcc") or {}).get("in_force") or {}
    ra, rb = ca["cells"].get("omcc") or {}, cb["cells"].get("omcc") or {}
    want_b = None if fa.get("value") == module_runs else module_runs
    out = []
    if (fa.get("value"), fa.get("hex")) != (fb.get("value"), fb.get("hex")):
        out.append("one run: the row omcc presents %s on A, %s on B" % (fa.get("value"), fb.get("value")))
    if ra.get("runs") is not None:
        out.append("one run: A's row omcc runs %s, not what its owner set" % json.dumps(ra.get("runs")))
    if rb.get("runs") != want_b:
        out.append("one run: B's row omcc runs %s, not the module's own (%s)" % (json.dumps(rb.get("runs")),
                                                                                 json.dumps(want_b)))
    ra.pop("runs", None)
    rb.pop("runs", None)
    return out


def run_cost(ma, mi):
    """W1432 §3.3 — what the OTHER run costs: A's dump against B's dumped as imported (its own run), by kind -> {"upload":
    {class: records}, "prog": {first word: lines}, "stored": {class: MEs}} (record counts as multisets: an upload record is
    its data, its index aside)"""
    from collections import Counter
    def recs(m):
        return Counter(l.split(" ")[2] for l in m["read"] if len(l.split(" ")) == 3 and l.split(" ")[1] != "-1")
    ra, ri = recs(ma), recs(mi)
    up = Counter()
    for r in list((ra - ri).elements()) + list((ri - ra).elements()):
        up[int(r[:4], 16) if len(r) >= 4 and r != "none" else -1] += 1
    pa, pi = Counter(ma["prog"]), Counter(mi["prog"])
    pr = Counter(l.split(" ")[0] for l in list((pa - pi).elements()) + list((pi - pa).elements()))
    st = Counter(k[0] for k in set(ma["me"]) | set(mi["me"]) if ma["me"].get(k) != mi["me"].get(k))
    return {"upload": dict(up), "prog": dict(pr), "stored": dict(st)}


def cost_text(c):
    def part(d, what):
        return "%d %s%s" % (sum(d.values()), what, (" (%s)" % ", ".join("%s %d" % (k, v) for k, v in sorted(d.items())))
                            if d else "")
    return "%s, %s, %s" % (part(c["upload"], "upload record(s) differ, by class"),
                           part(c["prog"], "programming line(s), by kind"), part(c["stored"], "stored ME(s), by class"))


_CELL_OF = {}


def cell_of():
    """{row id: its coordinate} of PROFILE_FIELDS' cell rows (profile_fields_src: the header's one host reader)"""
    if not _CELL_OF:
        try:
            _CELL_OF.update({f["id"]: f["cell"] for f in profile_fields_src.fields() if f["cell"]})
        except profile_fields_src.Broken as e:
            raise Broken("profile_fields_src: %s" % e)
    return _CELL_OF


def cell_statements(persona):
    """{row id: (state, words, inferred)} of every CELL row's MODEL half (persona.cells[].model) — the rows with a coordinate
    (the shape and policy rows are no cell: the export states them by members of their own)"""
    out = {}
    for r in persona.get("cells") or []:
        m = r.get("model")
        if isinstance(m, dict) and r.get("id") in cell_of():
            out[r["id"]] = (m.get("state"), m.get("words"), m.get("inferred"))
    return out


def cells_compared(pa, da, pb, exp):
    """W1334 part O6b (9): B's cell statements against A's where A holds no owner's value for the row and no applied switch
    names it; an owner's value folded into the export carries no `inferred` -> [differences] (states and member names only,
    never a value or a word)"""
    sw = {str(c.get("row") or c.get("value") or "").rsplit(".", 1)[-1] for c in owner_of(da).get("changes") or []
          if c.get("field") == "fact_switches" and c.get("state") == "applied"}
    ka, kb = cell_statements(pa), cell_statements(pb)
    owner = {r.get("id"): cell_of().get(r.get("id")) for r in pa.get("cells") or [] if r.get("owner") is not None}
    out = []
    for rid in sorted(ka):
        if rid in owner or rid in sw:
            continue
        a, b = ka[rid], kb.get(rid)
        if b is None:
            out.append("cells: %s has no row on B" % rid)
        elif a != b:
            out.append("cells: %s: the model states %s%s%s on A, %s%s%s on B" % (
                rid, a[0], " with words" if a[1] else "", " inferred" if a[2] else "", b[0], " with words" if b[1] else "",
                " inferred" if b[2] else "") + ("" if a[0] != b[0] or bool(a[1]) != bool(b[1]) or bool(a[2]) != bool(b[2])
                                                 else " (other words)"))
    cells = (exp.get("model") or {}).get("cells") or {}
    for rid, coord in sorted((k, v) for k, v in owner.items() if v):
        if isinstance(cells.get(coord), dict) and "inferred" in cells[coord]:
            out.append("cells: %s: the owner's value folded into the export carries the model's inferred" % rid)
    return out


def class_facts(binary, root, also=()):
    """W1334 part M31 (2): THE CLASS FACTS IN FORCE on root (profile_rt facts: the running profile's, owner's rows laid) ->
    {class: its view} — a held attribute told from one the record lacks and from one not read, its default's bytes, the Create's
    layout and parse, the accessor's Get / upload predicates (read by the product's functions, never rebuilt here). Never through
    resolve(): no document of the case's root (the document dump keeps every resolve())"""
    rc, out, err = run(binary, ["facts", "--root", root] + sum((["--class", str(c)] for c in sorted(also)), []), "facts")
    if rc:
        raise Broken("profile_rt facts of %s: rc %d %s" % (root, rc, err[-300:]))
    try:
        return {c["class"]: {k: v for k, v in c.items() if k != "class"} for c in json.loads(out)["classes"]}
    except (ValueError, KeyError, TypeError) as e:
        raise Broken("profile_rt facts of %s printed no class facts (%s): %s" % (root, e, out[:200]))


def diff(a, b, path=""):
    if isinstance(a, dict) and isinstance(b, dict):
        out = []
        for k in sorted(set(a) | set(b)):
            out += diff(a.get(k), b.get(k), "%s.%s" % (path, k) if path else k)
        return out
    if isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
        out = []
        for i, (x, y) in enumerate(zip(a, b)):
            out += diff(x, y, "%s[%d]" % (path, i))
        return out
    return [] if a == b else ["%s: A %s / B %s" % (path or ".", json.dumps(a)[:140], json.dumps(b)[:140])]


def apply_changes(onu, changes):
    """the plan's lines (uci:KEY=VALUE, uci:KEY= unset, uci:KEY+=ITEM) over an onu option dict -> a new dict"""
    o = dict(onu)
    for c in changes:
        m = re.match(r"^uci:gpon\.onu\.([A-Za-z0-9_]+)(\+?=)(.*)$", c)
        if not m:
            raise Broken("a plan line the replay does not know: %r" % c)
        k, op, v = m.groups()
        if op == "+=":
            o[k] = (o.get(k) + " " + v).strip() if o.get(k) else v
        elif v == "":
            o.pop(k, None)
        else:
            o[k] = v
    return o


PROFILES_READ = [0]   # the cases whose custom profile A's document showed read (profile_read) in the last gate()
GRAMMAR_KEY = "@grammar"   # a grammar case's cell: {"cell": (kind, form, state, word), "list": LIST, "item": ITEM, "doc": DOCUMENT}
RESHAPE_KEY = "@reshape"   # a reshape case's options: B imports under them, and is compared with A' (the original under them)
DEFAULT_KEY = "@default"   # W1334 part O6h: a default case's cell: {"value": none | zero | nonzero, "doc": DOCUMENT}
FORM_KEY = "@form"         # W1334 part O6h: a form case's class and its LATER row: {"class": C, "later": ITEM, "doc": DOCUMENT}
HELD_KEY = "@held"         # W1334 part M31 (2): a held case's cell: {"cell": (plant, form, value, create), "class": C, "n": N,
                           #  "default": HEX | None, "doc": DOCUMENT, "row": WORD | None, "twin": (library, local file | None)}
UNREAD_KEY = "@unread"     # W1334 part M31 (2): WHY — a planted cell this tool does not read (a grammar cell no document holds
                           #  though the synthetic library plants every one, a held cell not read held): the case is BROKEN
LOCAL_KEY = "@local"       # W1334 part M31 (2): a local profile planted in A's root: {"name": x_<name>, "doc": {the file}}
SEAM_KEY = "@seam"         # W1334 part O6i: a layout-seam case's class and the layout its run registers: {"class": C, "layout": N}
SHOWN_KEY = "@shown"       # a shown case's edited document (the applet's writer's form): {"doc": {the document}}
NOT_APPLIED = []           # (case, list, item, state, why): a row of a case that is not judged applied (the last gate())
FOLD_WORDS = "would lose their place in the copy"   # the export's fold refusal of the owner's answer rows (omcid_profile.c)


class Apart(Exception):
    """a grammar case that is no case: its row is not judged applied, or the export refuses it by the fold's own words"""


def profile_read(line, sec, prof):
    """a case's custom profile `sec` ({LIST: [items]}, `base`) as a resolved line shows it -> [] when it was READ, else what is
    missing: the option names it and it is not rejected, its base (when it names a model) is the model in force, and every
    item of every list is a row of the owner's settings (owner_of) of that list at its place (uci gpon.SEC.LIST, n the item's
    index; its value the item, or null where the validator refuses it — any state: judged). Without this a profile nobody
    read resolves the model alone and every comparison of it passes (W1334 part O3: the host reader refused the section until
    then)"""
    persona = line.get("persona") or {}
    out = []
    opt = (persona.get("base") or {}).get("option") or {}
    if opt.get("value") != sec or opt.get("rejected") is not False:
        out.append("the custom profile %s was not read: persona.base.option %s" % (sec, json.dumps(opt)))
    b = prof.get("base")
    if b and b not in ("auto", "generic") and persona.get("name") != b:
        out.append("the custom profile %s names the model %s, the model in force is %s" % (sec, b, persona.get("name")))
    rows = {(c.get("uci"), c.get("n")): c.get("value") for c in owner_of(line).get("changes") or []}
    for lst in sorted(k for k in prof if k != "base"):
        items = prof[lst] if isinstance(prof[lst], list) else str(prof[lst]).split()
        for i, it in enumerate(items):
            k = ("gpon.%s.%s" % (sec, lst), i)
            if k not in rows or rows[k] not in (it, None):
                out.append("the custom profile %s: no change row for its %s item %d %s (the resolver did not read it)" % (
                    sec, lst, i, it))
    return out


def rows_judged(line, sec, prof):
    """[(list, item, state, why)] of every item of the custom profile `sec` that is NOT judged applied (owner.json's rows)"""
    rows = {(c.get("uci"), c.get("n")): c for c in owner_of(line).get("changes") or []}
    out = []
    for lst in sorted(k for k in prof if k != "base"):
        items = prof[lst] if isinstance(prof[lst], list) else str(prof[lst]).split()
        for i, it in enumerate(items):
            c = rows.get(("gpon.%s.%s" % (sec, lst), i)) or {}
            if c.get("state") != "applied":
                out.append((lst, it, c.get("state"), c.get("why")))
    return out


def one_case(binary, work, name, library, onu, env, s2, olt_keys, mutant=None, verbose=False):
    """-> (ok, [lines]); raises Broken when the A side cannot be exported, Apart when a grammar case is no case (W1334 part O6d)"""
    wd = os.path.join(work, re.sub(r"[^A-Za-z0-9_.-]", "_", name))
    LAST_SIG[0] = None
    gram, reshape = onu.get(GRAMMAR_KEY), onu.get(RESHAPE_KEY)
    dflt, form = onu.get(DEFAULT_KEY), onu.get(FORM_KEY)
    held, local, shown = onu.get(HELD_KEY), onu.get(LOCAL_KEY), onu.get(SHOWN_KEY)
    if onu.get(UNREAD_KEY):   # W1334 part M31 (2): a planted cell this tool's reading does not hold
        raise Broken(onu[UNREAD_KEY])
    seam = onu.get(SEAM_KEY)
    onu = {k: v for k, v in onu.items() if k not in (GRAMMAR_KEY, RESHAPE_KEY, DEFAULT_KEY, FORM_KEY, HELD_KEY, LOCAL_KEY,
                                                     SEAM_KEY, SHOWN_KEY)}
    if onu.get(MODEL_KEY) is not None:   # (the case's own model edit, over a copy of the library)
        edit, onu = onu[MODEL_KEY], {k: v for k, v in onu.items() if k != MODEL_KEY}
        library = copy.deepcopy(library)
        dev = next(d for d in library["devices"] if d["name"] == onu["persona"])
        next(m for m in library["models"] if m["id"] == dev["model"]).update(edit)
    ra = make_root(os.path.join(wd, "A"), library, onu, env, s2)
    if local:   # (W1334 part M31 (2): A's model a LOCAL profile, planted as the installer writes one)
        plant_local(ra, local)
    if mutant == "profile-not-a-section" and onu.get(PROFILE_KEY) is not None:
        g = os.path.join(ra, "etc/config/gpon")
        txt = open(g).read()
        open(g, "w").write(txt.replace("config profile '%s'" % PROFILE, "config profil '%s'" % PROFILE))
    da = resolve(binary, ra)
    pa = da.get("persona") or {}
    na = None
    if onu.get(PROFILE_KEY) is not None:
        miss = profile_read(da, PROFILE, onu[PROFILE_KEY])
        if miss:
            return False, miss
        PROFILES_READ[0] += 1
        miss = items_in_force(da, PROFILE)   # (an item judged applied is LAID: B imports what A laid, so the fixpoint alone
        if miss:                             #  cannot see an item never laid)
            return False, miss
        # W1334 part O6d (W1431 §2.7 (ii)): A ROW NOT JUDGED APPLIED IS NO CASE — a grammar case whose one row is not applied is
        # counted apart; a hand case's rows that are not applied are listed apart (the case still measures its applied rows)
        na = rows_judged(da, PROFILE, onu[PROFILE_KEY])
        if gram and (na or mutant == "count-not-applied"):
            if mutant != "count-not-applied":
                raise Apart("not applied: %s (%s)" % (na[0][2], na[0][3] or "-"))
        if held and held.get("row") and na:   # (W1334 part M31 (2): a row over a held attribute not applied is
            raise Apart("not applied: %s (%s)" % (na[0][2], na[0][3] or "-"))   #  no case either: its verdict named)
        if dflt and na:
            return False, ["the =absent row over %s is not applied: %s (%s)" % (
                {"zero": "a zero default", "nonzero": "a non-zero default"}.get(dflt["value"], "an attribute with no default"),
                na[0][2], na[0][3] or "-")]
        if form and na:
            return False, ["a form case's row is not applied: %s %s (%s)" % (na[0][1], na[0][2], na[0][3] or "-")]
        if seam and na:   # (W1334 part O6i: a seam case's row is judged on the run's layout — refused there is the defect)
            return False, ["the layout seam: the row is not applied: %s %s (%s)" % (na[0][1], na[0][2], na[0][3] or "-")]
        NOT_APPLIED.extend((name,) + x for x in na)
    if da.get("export") is None:
        if gram and FOLD_WORDS in str(da.get("export_why")):
            raise Apart("the export refuses by the fold: %s" % da.get("export_why"))
        raise Broken("%s: A's profile cannot be exported: %s" % (name, da.get("export_why")))
    ans = os.path.join(wd, "answer.json")
    with open(ans, "w") as f:
        json.dump(da["export"], f)
    rc, text, err = run(binary, ["write", "--answer", ans], "write")
    if rc:
        return False, ["the applet's writer refuses A's export: %s" % err]
    exp = json.loads(text)
    if mutant == "writer-drops-cell-words":
        cells = exp["model"].get("cells") or {}
        for k in list(cells):
            if "per_unit" in cells[k] or "not_known" in cells[k]:
                cells.pop(k)
            else:
                cells[k].pop("inferred", None)
    elif mutant == "writer-words-on-owner":
        cells = exp["model"].get("cells") or {}
        for r in pa.get("cells") or []:
            c = cell_of().get(r.get("id"))
            if r.get("owner") is not None and isinstance(cells.get(c), dict):
                cells[c]["inferred"] = "a mutant's words"
    elif mutant and mutant.startswith("writer-drops-"):
        key = {"writer-drops-omcc": "257.2", "writer-drops-template": "mib_text", "writer-drops-classes": "classes",
               "writer-drops-label": "cells"}[mutant]
        ((exp["model"].get("cells") or {}) if key[0].isdigit() else exp["model"]).pop(key, None)
    ef = os.path.join(wd, "export.ontprofile.json")
    with open(ef, "w") as f:
        json.dump(exp, f)
    inst = os.path.join(wd, "inst")
    os.makedirs(inst, exist_ok=True)
    rc, out, err = run(binary, ["install", "--file", ef, "--dir", inst], "install")
    if rc:
        return False, ["the applet's installer refuses the export: %s" % err]
    xi = json.loads(out)
    xname = xi["name"]
    if mutant and mutant.startswith("importer-ignores-"):
        kind = mutant[len("importer-ignores-"):]
        p = os.path.join(inst, xname + ".json")
        dj = json.load(open(p))
        dj["model"].pop(kind, None)
        json.dump(dj, open(p, "w"))
    elif mutant == "importer-drops-held-default":   # (W1334 part M31 (2): the copy loses a held attribute's default)
        p = os.path.join(inst, xname + ".json")
        dj = json.load(open(p))
        for e in dj["model"].get("classes") or []:
            if e.get("unsupported") and e.get("defaults"):
                e["defaults"] = [d for d in e["defaults"] if d.get("n") not in e["unsupported"]]
                if not e["defaults"]:
                    e.pop("defaults")
        json.dump(dj, open(p, "w"))
    # root B: the device in force removed from the library, the pair installed, UCI reduced
    lib_b = copy.deepcopy(library)
    base = pa.get("name")
    if base and not (pa.get("base") or {}).get("local"):
        drop_device(lib_b, base)
    onu_b = {k: v for k, v in onu.items() if "gpon.onu." + k not in olt_keys and k != PROFILE_KEY}
    rb = make_root(os.path.join(wd, "B"), lib_b, onu_b, env, s2)
    for f in glob.glob(os.path.join(inst, xname + ".*")):
        shutil.copyfile(f, os.path.join(rb, "etc/omci-ng/models", os.path.basename(f)))
    rc, out, err = run(binary, ["check", "--root", rb, "--file", os.path.join(rb, "etc/omci-ng/models", xname + ".json")],
                       "check")
    if rc:
        return False, ["THE LOADER refuses the installed pair in B: %s %s" % (out.strip(), err)]
    # W1299 / W1306 M1: the OEM table a profile builds on is LIBRARY data, named by the OEM BINARY's sha256 — a library whose
    # transcription of that binary was CORRECTED (another file name, a class entry changed) keeps loading the pair; a library
    # without that binary's tables (removed, or another binary only) REFUSES it with its one plain message (never a fallback)
    ref = exp["model"].get("oem_tables")
    if ref:
        def corrected(L, tdir):
            # (W1303: the index entry and its document — oem_tables/<sha256>.json — both name the corrected transcription)
            for t in L.get("oem_tables", []):
                if t["sha256"] == ref["sha256"]:
                    t["id"] = t["id"] + "_r2"
            dp = os.path.join(tdir, ref["sha256"] + ".json")
            d = json.load(open(dp))
            d["id"] = d["id"] + "_r2"
            d["classes"] = [c for c in d["classes"] if c["class"] != d["classes"][-1]["class"]]
            json.dump(d, open(dp, "w"))
        for why, edit, want in (("corrected", corrected, None),
                                ("lacks", lambda L, _t: L.__setitem__("oem_tables", [t for t in L.get("oem_tables", [])
                                                                                    if t["sha256"] != ref["sha256"]]),
                                 "of a newer firmware"),
                                ("other-binary", lambda L, _t: [t.__setitem__("sha256", "0" * 64) for t in L.get("oem_tables", [])
                                                                if t["sha256"] == ref["sha256"]],
                                 "of a newer firmware"),
                                # W1303: the index names the binary, its document is not shipped -> refused, the reason named
                                ("no-document", lambda _L, t: os.unlink(os.path.join(t, ref["sha256"] + ".json")),
                                 "are absent")):
            lib_r = copy.deepcopy(lib_b)
            if want is not None and mutant != "sibling-kept":
                # (a library WITHOUT that binary's tables holds no model naming them: every other device whose model names the
                # same table document leaves with it, or the loader refuses the WHOLE library for the sibling and the pair's
                # own refusal is never read — two models on one table document, the ONT7-SFU pair's landing)
                drop_table_siblings(lib_r, ref["sha256"])
            tdir = os.path.join(wd, "T_" + why)
            if os.path.isdir(tdir):
                shutil.rmtree(tdir)
            shutil.copytree(os.path.join(TOP, "build", "oem_tables"), tdir)
            edit(lib_r, tdir)
            rr = make_root(os.path.join(wd, "R_" + why), lib_r, onu_b, env, s2, tables=tdir)
            for f in glob.glob(os.path.join(inst, xname + ".*")):
                shutil.copyfile(f, os.path.join(rr, "etc/omci-ng/models", os.path.basename(f)))
            rc, out, err = run(binary, ["check", "--root", rr, "--file",
                                        os.path.join(rr, "etc/omci-ng/models", xname + ".json")], "check")
            if want is None and rc != 0:
                return False, ["a library with a corrected transcription of the OEM binary %s must load the pair: rc %d, %s %s" % (
                    ref["sha256"][:12], rc, out.strip()[:200], err[:200])]
            if want is not None and (rc == 0 or want not in out + err):
                return False, ["a library that %s the OEM binary %s must refuse the pair (%r): rc %d, %s %s" % (
                    why, ref["sha256"][:12], want, rc, out.strip()[:200], err[:200])]
    rc, out, err = run(binary, ["plan", "--root", rb, "--file", ef], "plan")
    if rc:
        return False, [PLAN_REFUSES + err]
    changes = [l for l in out.splitlines() if l.strip()]
    if mutant == "plan-no-base":
        changes = [c for c in changes if not c.startswith("uci:gpon.onu.persona=")]
    onu_b = apply_changes(onu_b, changes)
    if reshape:   # (B imports under other settings: compared with the original under the same, A')
        onu_b.update(reshape)
        ra = make_root(os.path.join(wd, "A2"), library, dict(onu, **reshape), env, s2)
        da = resolve(binary, ra)
        pa = da.get("persona") or {}
    one = one_run(pa)   # W1334 part O6e (2): A's version where A's owner's option is in force — the case is made under it
    if one and mutant == "onerun-run-as-option":
        onu_b["omcc_version"] = one   # (the mutant: the run as an option of B's configuration)
    make_root(rb, lib_b, onu_b, env, s2)
    for f in glob.glob(os.path.join(inst, xname + ".*")):
        shutil.copyfile(f, os.path.join(rb, "etc/omci-ng/models", os.path.basename(f)))
    db = resolve(binary, rb)
    pb = db.get("persona") or {}
    lines = []
    if pb.get("name") != xname or not (pb.get("base") or {}).get("local"):
        lines.append("B's base is %s (by %s), not the installed profile %s" % (
            pb.get("name"), (pb.get("base") or {}).get("by"), xname))
    ca, cb = compared(pa, ra, da), compared(pb, rb, db)
    if ca["facts_in_force"] is None:
        cb["facts_in_force"] = None    # (A holds owner rows: the key compares the effective facts, see compared())
    module_runs = grammar_of(binary).get("omcc_runs")
    if not module_runs:
        raise Broken("profile_rt grammar names no omcc_runs: the one-run property would measure nothing")
    rb_omcc = cb["cells"].get("omcc")
    if rb_omcc is not None and mutant == "onerun-b-runs-null" and one:
        rb_omcc["runs"] = None
    elif rb_omcc is not None and mutant == "onerun-not-from-unit" and not one:
        rb_omcc["runs"] = None if rb_omcc.get("runs") else module_runs
    if one:   # (the property of the case's documents: W1432 §3.2 — the rows' `runs` leave the strict comparison)
        lines += one_run_property(pa, pb, ca, cb, module_runs)
    lines += diff(ca, cb)
    lines += cells_compared(pa, da, pb, exp)
    # W1334 part M31 (2): THE CLASS FACTS IN FORCE, A against B, on every case — a held attribute's place in a Create, its
    # default, the upload and Get predicates (beside the key, which hashes the facts: this names what moved)
    fa, fb = class_facts(binary, ra), class_facts(binary, rb)
    lines += ["class facts: " + x for x in diff(fa, fb)][:16]
    # THE MIB BY NAME (W1334 part O6b): the daemon's MIB on each root — read only where every check above holds (a case that
    # differs already, B's base another than the installed copy among them, gains nothing from its MIB: its dump would be BROKEN)
    if [l for l in lines if not l.startswith("fixpoint:")]:
        return False, lines
    ma = mib_dump(ra, base or "-", "A")
    if one and ma["runs"] != one:
        return False, lines + ["one run: A's owner set %s and A's dump runs %s" % (one, ma["runs"])]
    # UNDER ONE RUN: B's dump given A's run on the dump's command line (never B's configuration); what the other run costs is
    # B dumped as imported, printed by kind
    mb = mib_dump(rb, xname, "B", omcc_run=ma["runs"] if one and mutant != "onerun-b-own-run" else None)
    cost = run_cost(ma, mib_dump(rb, xname, "B as imported")) if one else None
    if mutant == "dump-differs-one-attribute":
        mutate_dump(mb["me"])
    elif mutant == "dump-read-differs":
        mutate_read(mb["read"])
    elif mutant == "dump-registration-differs":
        mutate_reg(mb["reg"])
    md, kinds = mib_compared(ma, mb, pa, pb)
    LAST_SIG[0] = mib_signature(ma, mb) if md else []   # (THE LEDGER: what kind of difference this case shows)
    lines += md[:16] + (["MIB: %d more difference(s)" % (len(md) - 16)] if len(md) > 16 else [])
    if dflt and not md:   # W1334 part O6h: THE DEFAULT DIMENSION — applied, a fixpoint, and the run is the model's
        lines += default_run(wd, library, onu, env, s2, ma, dflt, mutant)
    if form and not md:   # W1334 part O6h: THE FORM DIMENSION — the copy's own export, and a later row over the copy
        lines += form_checks(binary, wd, library, lib_b, onu, onu_b, env, s2, inst, xname, da, db, form, mutant)
    if hiding(onu, na) and not md:   # W1334 part O6i: THE ROW HIDES, IT NEVER UNMAKES — what the module runs on, by name
        lines += hidden_checks(binary, wd, library, onu, env, s2, ra, fa, mutant)
    if seam and not md:   # W1334 part O6i: THE LAYOUT SEAM — A's export names the layout its run registers
        lines += seam_checks(da, seam)
    if shown and not md:   # THE SHOWN ENTITY: the document is one, and the upload holds the shown instances
        lines += shown_checks(binary, wd, shown, exp, db, ma)
    said = []
    if held and not md:   # W1334 part M31 (2): THE HELD DIMENSION — written, read back, the same fact; a row's verdict said
        bad_h, said = held_checks(binary, wd, library, onu, env, s2, da, pa, exp, fa, fb, held)
        lines += bad_h
    if verbose and not lines:
        lines.append("fixpoint: key %s, base %s -> %s, %d cells, plan %d line(s), %d MEs, %d upload lines equal%s" % (
            pa.get("key"), base or "-", xname, len(ca["cells"]), len(changes), len(ma["me"]), len(ma["read"]),
            (", under one run (OMCC %s)" % one) if one else ""))
    lines += said
    if not [l for l in lines if not l.startswith("fixpoint:")]:
        lines += kinds
    if cost is not None:   # (always said, under its own heading: a number the gate prints, never a verdict)
        COSTS.append((name, one, cost))
        lines.append("cost: B as imported (the module's own run) against A (OMCC %s): %s" % (one, cost_text(cost)))
    return not [l for l in lines if not l.startswith(("fixpoint:", "stored-only:", "cost:", "held:"))], lines


SHOWN_ROWS = [{"class": 297, "evidence": "provisional", "ids": [0]},
              {"class": 336, "evidence": "provisional", "ids": [0], "id_common": {"1": "00"}}]
SHOWN_RECS = ("01290000", "01500000")   # (an upload record's class and instance: 297 #0, 336 #0)


def shown_checks(binary, wd, shown, exp, db, ma):
    """THE SHOWN ENTITY's own checks: the edited document, A's document (exp: A's export through the applet's writer) and B's
    (db's export, written the same way) hold one model, member for member; A's upload (the dump's read lines) holds 297 #0 and
    336 #0 -> [failure lines]"""
    out = []
    ans = os.path.join(wd, "answer_b.json")
    with open(ans, "w") as f:
        json.dump(db["export"], f)
    rc, text, err = run(binary, ["write", "--answer", ans], "write")
    if rc:
        return ["the applet's writer refuses B's export: %s" % err]
    expb = json.loads(text)
    for who, m in (("A's", exp["model"]), ("B's", expb["model"])):
        for k in sorted(set(m) | set(shown["doc"]["model"])):
            if m.get(k) != shown["doc"]["model"].get(k):
                out.append("shown: %s document differs from the edited one at model.%s" % (who, k))
    heads = [l.split(" ")[2][:8] for l in ma["read"] if len(l.split(" ")) > 2]
    for h in SHOWN_RECS:
        if h not in heads:
            out.append("shown: A's upload holds no record of %d #%d" % (int(h[:4], 16), int(h[4:], 16)))
    return out


def shown_cases(binary, work, library, s2):
    """-> [(name, onu, env)] — THE SHOWN ENTITY: the custom profile u_rt on the G-010G-R with its class rows (and without), its
    document (A's export through the applet's writer) edited as the editor adds an entity the original does not have, installed
    by the applet's installer: the case's local profile, planted in A's root and chosen by name. BROKEN when a step cannot run"""
    out = []
    for tag, rows in (("", ["297=present", "336=present"]), (":no_class_rows", None)):
        wd = os.path.join(work, "shown" + tag.replace(":", "_"))
        prof = {"base": "g010g_r"}
        if rows:
            prof["class"] = rows
        r = make_root(os.path.join(wd, "doc"), library, {PROFILE_KEY: prof}, {}, s2)
        d = resolve(binary, r)
        if d.get("export") is None:
            raise Broken("shown%s: u_rt on the G-010G-R cannot be exported: %s" % (tag, d.get("export_why")))
        ans = os.path.join(wd, "answer.json")
        with open(ans, "w") as f:
            json.dump(d["export"], f)
        rc, text, err = run(binary, ["write", "--answer", ans], "write")
        if rc:
            raise Broken("shown%s: the applet's writer refuses the export: %s" % (tag, err))
        doc = json.loads(text)
        m = doc["model"]
        rd = json.loads(m["mib_rows_text"])
        ins = rd["instances"]
        ins["rows"] = SHOWN_ROWS + ins["rows"]
        ins["ids_alone"] = sorted(set(ins.get("ids_alone") or []) | {297, 336})
        m["mib_rows_text"] = json.dumps(rd, separators=(",", ":"))
        m["rows_in_force"] = sorted(set(m.get("rows_in_force") or []) | {"provisional"}, key=["model", "provisional"].index)
        ef = os.path.join(wd, "edited.json")
        with open(ef, "w") as f:
            json.dump(doc, f)
        inst = os.path.join(wd, "inst")
        os.makedirs(inst, exist_ok=True)
        rc, o, err = run(binary, ["install", "--file", ef, "--dir", inst], "install")
        if rc:
            raise Broken("shown%s: the applet's installer refuses the edited document: %s" % (tag, err))
        xname = json.loads(o)["name"]
        loc = {"name": xname, "doc": json.load(open(os.path.join(inst, xname + ".json")))}
        out.append(("shown:g010g_r%s@%s" % (tag, xname), {"persona": xname, LOCAL_KEY: loc, SHOWN_KEY: {"doc": doc}}, {}))
    return out


def by_name_root(wd, library, onu, env, s2, doc):
    """the document by name (the case's serial and options, no custom profile): the model's own run"""
    o = {k: v for k, v in onu.items() if k != PROFILE_KEY}
    o["persona"] = doc
    return make_root(os.path.join(wd, "N"), library, o, env, s2)


HIDDEN_RUN = ("create", "parsed", "defaults")   # W1334 part O6i: a class fact's members the module RUNS on (profile_rt facts)
HIDDEN_RAN = [0]   # the cases the last gate() compared with the model by name (hidden_checks): 0 = the check measured nothing


def hiding(onu, na):
    """W1334 part O6i: the case's custom profile states `=absent` attribute rows alone, every one judged applied (na: the rows not
    applied) — the cases whose A must run as the model by name"""
    prof = onu.get(PROFILE_KEY) or {}
    rows = prof.get("attr") or []
    return bool(rows) and na is not None and not na and all(str(r).endswith("=absent") for r in rows) and \
        not any(prof.get(k) for k in ("class", "answer", "policy", "fact", "cell"))


def hidden_checks(binary, wd, library, onu, env, s2, ra, fa, mutant):
    """W1334 part O6i (W1434 §5.2) -> [failures]: AN OWNER'S `=absent` ROW HIDES AN ATTRIBUTE, IT NEVER UNMAKES IT — per class the
    case's rows name, A's class fact against the model's BY NAME (no row; a class no layer states read as omcid's own class on
    the layout the configuration's run registers: profile_rt facts --class) on what the module RUNS on: the Create's layout, a
    Create parsed, the defaults (HIDDEN_RUN). What the OLT is shown (held, present, defined, uploaded) is the row's effect and
    not compared; the stored images and the programming at start-up are default_run's (the default dimension)"""
    prof = onu[PROFILE_KEY]
    classes = {int(str(r).split(".")[0]) for r in prof.get("attr") or []}
    fn = class_facts(binary, by_name_root(wd, library, onu, env, s2, prof["base"]), classes)
    HIDDEN_RAN[0] += 1
    if mutant == "hidden-run-differs":   # (the selftest: the model's by-name Create layout changed)
        for c in sorted(classes):
            if c in fn:
                fn[c]["create"] = (fn[c].get("create") or []) + [17]
                break
    out = []
    for c in sorted(classes):
        a, n = fa.get(c), fn.get(c)
        if a is None or n is None:
            out.append("hidden: class %d has no class fact %s" % (c, "on A" if a is None else "by name"))
            continue
        for k in HIDDEN_RUN:
            if a.get(k) != n.get(k):
                out.append("hidden: class %d %s: A %s / the model by name %s — the row changed what the module runs" % (
                    c, k, json.dumps(a.get(k))[:120], json.dumps(n.get(k))[:120]))
    return out[:16]


def seam_checks(da, seam):
    """W1334 part O6i (THE LAYOUT SEAM) -> [failures]: A's export states the class on the layout the configuration's run
    registers (`layout` past the first), so the copy registers it too"""
    ent = [x for x in ((da.get("export") or {}).get("model") or {}).get("classes") or [] if x.get("class") == seam["class"]]
    got = ent[0].get("layout", 1) if ent else None
    return [] if got == seam["layout"] else ["the layout seam: A's export states class %d on layout %s, its run registers %d" % (
        seam["class"], got, seam["layout"])]


def seam_cases(lib):
    """W1334 part O6i -> [(name, onu, env, library)]: THE LAYOUT SEAM — ME 336 (the one class with a second layout: OMCC
    0xA4 / 0xB4) under the owner's omcc_version 164, a row over it on rt_adef (no layer states 336, no behaviour moves it): over
    attribute 10 (the second layout's alone) and over attribute 2 (both layouts'). One-run cases by their owner's version"""
    out = []
    for n in (10, 2):
        out.append(("layout:336.%d=absent:164@rt_adef" % n,
                    {PROFILE_KEY: {"base": "rt_adef", "attr": ["336.%d=absent" % n]}, "omcc_version": "164",
                     SEAM_KEY: {"class": 336, "layout": 2}}, {}, lib))
    return out


def default_run(wd, library, onu, env, s2, ma, dflt, mutant):
    """W1334 part O6h -> [failures]: an applied `=absent` row over a default of any value (part O6i: a non-zero one among them)
    or none — THE RUN IS THE MODEL'S: A's programming and stored images equal to the model's by name (a row hides an attribute
    from the OLT; it never changes what the module runs on). The upload is not compared: the attribute's leaving it is the row's
    effect"""
    doc = dflt["doc"]
    mn = mib_dump(by_name_root(wd, library, onu, env, s2, doc), doc, "the model by name")
    if mutant == "default-run-differs":
        mutate_dump(mn["me"])
    out = []
    if ma["prog"] != mn["prog"]:
        out.append("the run: what the module programs differs from the model's by name (%d / %d lines)" % (
            len(ma["prog"]), len(mn["prog"])))
    out += ["the run: the model by name / A: " + text[len("MIB: "):] for text, _k, _f, _l in mib_diff(mn["me"], ma["me"])]
    return out[:16]


def form_checks(binary, wd, library, lib_b, onu, onu_b, env, s2, inst, xname, da, db, form, mutant):
    """W1334 part O6h (the ruling on the second reader's DEFECT 1: THE ENTRY'S FORM IS A MEMBER OF THE FACT) -> [failures]: a
    restatement whose worded attributes the case's rows all make absent — A's export and B's (the copy's own) write the class as
    a restatement (`attrs`), the copy's export loads again (a template device's class needs its attrs); and THE LATER ROW: the
    copy as a custom profile's base with one more row laid on it is the same profile (the key, the facts) as the original with
    every row"""
    out = []
    cls = form["class"]
    for who, d in (("A", da), ("B", db)):
        ent = next((c for c in ((d.get("export") or {}).get("model") or {}).get("classes") or [] if c.get("class") == cls), None)
        if mutant == "form-export-bare" and who == "B" and ent is not None:
            ent = {k: v for k, v in ent.items() if k != "attrs"}
        if ent is None or "attrs" not in ent:
            out.append("form: %s's export writes class %d %s" % (who, cls, "not at all" if ent is None else
                                                                   "as a bare entry (no attrs)"))
    if out:
        return out
    ans = os.path.join(wd, "answer_b.json")
    with open(ans, "w") as f:
        json.dump(db["export"], f)
    rc, text, err = run(binary, ["write", "--answer", ans], "write")
    if rc:
        return ["form: the writer refuses the copy's own export: %s" % err]
    ef = os.path.join(wd, "export_b.ontprofile.json")
    with open(ef, "w") as f:
        f.write(text)
    inst2 = os.path.join(wd, "inst_b")
    os.makedirs(inst2, exist_ok=True)
    rc, out_, err = run(binary, ["install", "--file", ef, "--dir", inst2], "install")
    if rc:
        return ["form: the installer refuses the copy's own export: %s" % err]
    x2 = json.loads(out_)["name"]
    rr = make_root(os.path.join(wd, "B2"), lib_b, onu_b, env, s2)
    for f in glob.glob(os.path.join(inst2, x2 + ".*")):
        shutil.copyfile(f, os.path.join(rr, "etc/omci-ng/models", os.path.basename(f)))
    rc, out_, err = run(binary, ["check", "--root", rr, "--file", os.path.join(rr, "etc/omci-ng/models", x2 + ".json")], "check")
    if rc:
        return ["form: THE LOADER refuses the copy's own export: %s %s" % (out_.strip(), err)]
    # THE LATER ROW: over the copy (C) and over the original with every row (D)
    onu_c = {k: v for k, v in onu_b.items() if k != "persona"}
    onu_c[PROFILE_KEY] = {"base": xname, "attr": [form["later"]]}
    rc_ = make_root(os.path.join(wd, "C"), lib_b, onu_c, env, s2)
    for f in glob.glob(os.path.join(inst, xname + ".*")):
        shutil.copyfile(f, os.path.join(rc_, "etc/omci-ng/models", os.path.basename(f)))
    onu_d = dict(onu)
    onu_d[PROFILE_KEY] = dict(onu[PROFILE_KEY], attr=list(onu[PROFILE_KEY]["attr"]) + [form["later"]])
    rd_ = make_root(os.path.join(wd, "D"), library, onu_d, env, s2)
    dc, dd = resolve(binary, rc_), resolve(binary, rd_)
    for who, d, root, prof in (("C", dc, rc_, onu_c[PROFILE_KEY]), ("D", dd, rd_, onu_d[PROFILE_KEY])):
        miss = profile_read(d, PROFILE, prof) + ["%s %s (%s)" % (x[1], x[2], x[3] or "-") for x in rows_judged(d, PROFILE, prof)]
        if miss:
            return ["form: the later row over %s: %s" % ("the copy" if who == "C" else "the original", "; ".join(miss[:2]))]
    pc, pd = dc.get("persona") or {}, dd.get("persona") or {}
    cc, cd = compared(pc, rc_, dc), compared(pd, rd_, dd)
    cc["facts_in_force"] = cd["facts_in_force"] = None   # (both hold owner rows: the key compares the effective facts)
    if mutant == "form-later-differs":
        cc["key"] = "mutant"
    out += ["form: the later row over the copy / over the original: " + x for x in diff(cd, cc)]
    if not out:
        md, _k = mib_compared(mib_dump(rd_, pd.get("name"), "D"), mib_dump(rc_, pc.get("name"), "C"), pd, pc)
        out += ["form: the later row over the copy / over the original: " + x for x in md[:8]]
    return out


def plant_local(root, local):
    """W1334 part M31 (2): a local profile planted in root's etc/omci-ng/models — the ONE file the installer writes (x_<name>.json:
    {format, device, model}), the loader reading it as it reads an imported one"""
    with open(os.path.join(root, "etc/omci-ng/models", local["name"] + ".json"), "w") as f:
        json.dump(local["doc"], f)


def held_checks(binary, wd, library, onu, env, s2, da, pa, exp, fa, fb, held):
    """W1334 part M31 (2, W1434 §1.3) -> ([failures], [said]): THE HELD DIMENSION on a case that is a fixpoint already (the key,
    the cells, the class facts A = B, the MIB). By name (no row): A's EXPORT writes the planted attribute in `unsupported`, in its
    form (a restatement's attrs item with its word, a class of its own's attribute, a bare entry's list with `absent` leaving it
    out); the INSTALLED COPY's fact (B's class facts) holds it held — not absent, not present —, its default as planted (none: none),
    out of the upload and of the defined set, in THE CREATE'S LAYOUT iff its word says set by create, on A and B; and THE KEY tells
    it from its TWIN (the same entry stating the record LACKS it: `absent` / not an item, no default there). With an owner's row
    (applied: a fixpoint): what the row made of the attribute is SAID — held / absent / present, in a Create or not — never judged
    (part O6i changes what `=absent` lays)"""
    cls, n, plant, form, value, create = held["class"], held["n"], *held["cell"]
    bad, said = [], []
    xa, xb = fa.get(cls), fb.get(cls)
    if xa is None or xb is None:
        return ["held check: class %d has no fact in force on %s" % (cls, "A" if xa is None else "B")], said
    if held.get("row"):
        where = "held" if n in xa["held"] else "absent" if n in xa["absent"] else "present" if n in xa["present"] else "not read"
        said.append("held: the row %d.%d=%s is applied: the attribute is %s, %s a Create's content" % (
            cls, n, held["row"], where, "in" if n in xa["create"] else "out of"))
        return bad, said
    ent = next((c for c in ((exp.get("model") or {}).get("classes") or []) if c.get("class") == cls), None)
    if ent is None:
        bad.append("held check: A's export writes no entry of class %d" % cls)
    else:
        if n not in (ent.get("unsupported") or []):
            bad.append("held check: A's export of class %d does not list %d in unsupported" % (cls, n))
        item = next((a for a in ent.get("attrs") or [] if a.get("n") == n), None)
        if form in ("restated", "own") and (item is None or (form == "restated" and not item.get("access"))):
            bad.append("held check: A's export of class %d writes attribute %d %s" % (
                cls, n, "as no item of its attrs" if item is None else "without its word"))
        if form == "bare" and ("attrs" in ent or n in (ent.get("absent") or [])):
            bad.append("held check: A's export of bare class %d writes %s" % (cls, "attrs" if "attrs" in ent else
                                                                             "attribute %d absent" % n))
    for who, x in (("A", xa), ("B", xb)):
        if x["form"] != form:
            bad.append("held check: %s's fact of class %d is %s, planted %s" % (who, cls, x["form"], form))
        if n not in x["held"] or n in x["absent"] or n in x["present"]:
            bad.append("held check: %s's fact of class %d states attribute %d %s" % (
                who, cls, n, "absent" if n in x["absent"] else "present" if n in x["present"] else "not held"))
        got = next((d["hex"] for d in x["defaults"] if d["n"] == n), None)
        if got != held["default"]:
            bad.append("held check: %s's fact of class %d: attribute %d's default %s, planted %s" % (
                who, cls, n, "none" if got is None else "other bytes", "none" if held["default"] is None else "a default"))
        if n in x["uploaded"] or n in x["defined"]:
            bad.append("held check: %s shows attribute %d of class %d to the OLT (%s)" % (
                who, n, cls, "uploaded" if n in x["uploaded"] else "defined"))
        if (n in x["create"]) != (create == "create"):
            bad.append("held check: %s's Create of class %d %s attribute %d (its word %s)" % (
                who, cls, "carries" if n in x["create"] else "leaves out", n, "says set by create" if create == "create"
                else "does not say set by create"))
    tlib, tloc = held["twin"]
    tr = make_root(os.path.join(wd, "TWIN"), tlib, dict(onu, persona=tloc["name"] if tloc else held["doc"]), env, s2)
    if tloc:
        plant_local(tr, tloc)
    rc, out, err = run(binary, ["resolve", "--root", tr], "resolve")   # (not resolve(): no document of the case's root)
    tkey = ((json.loads(out).get("persona") or {}).get("key")) if rc == 0 else None
    if tkey is None:
        bad.append("held check: the twin (attribute %d absent) does not resolve: rc %d %s" % (n, rc, err[-200:]))
    elif tkey == pa.get("key"):
        bad.append("held check: the key of class %d holding attribute %d unsupported is its twin's, which lacks it" % (cls, n))
    return bad, said


PLAN_REFUSES = "the applet's plan refuses the import: "


# ------------------------------------------------------------------------------------------------------------ the cases
SN = "C0DE0001"


def stack_fact_kinds(stack, kinds):
    """{KIND: its evidence} of a family entry (a fact {v, evidence}, or rows each with an evidence: the weakest row's) — KIND a
    switch may name (profile_fields_src.switch_kinds(): PROFILE_FACTS' switch rows, then the cell rows — the family's OMCC
    version is its cell 257.2, the row omcc)"""
    out = {}
    items = list(stack.items())
    if "257.2" in (stack.get("cells") or {}):
        items.append(("omcc", stack["cells"]["257.2"]))
    for k, v in items:
        if k not in kinds:
            continue
        if isinstance(v, dict) and "evidence" in v:
            out[k] = v["evidence"]
        elif isinstance(v, list) and v and all(isinstance(x, dict) for x in v):
            ev = [x.get("evidence") or "maker" for x in v]
            out[k] = "provisional" if "provisional" in ev else ev[0]
    return out


def drop_device(lib, name):
    """lib without the device `name`: its entry and the model it names (library format 4)"""
    mid = next((e.get("model") for e in lib["devices"] if e.get("name") == name), None)
    lib["devices"] = [d for d in lib["devices"] if d.get("name") != name]
    lib["models"] = [m for m in lib.get("models", []) if m.get("id") != mid]


def drop_table_siblings(lib, sha):
    """lib without every device whose model names the OEM table document of binary `sha` (and those models): what a library
    lacking that binary's tables holds (library format 4)"""
    mids = {m.get("id") for m in lib.get("models", []) if (m.get("oem_tables") or {}).get("sha256") == sha}
    lib["devices"] = [d for d in lib["devices"] if d.get("model") not in mids]
    lib["models"] = [m for m in lib.get("models", []) if m.get("id") not in mids]


def label_names():
    """THE LABEL DEVICES (W1334 part T29): the names of labels.json's entries as the library compiler reads them (lib_dist.source:
    gen_labels.py writes the file, lower_label compiles each entry into a model of its identity cells alone) — the product's
    definition; never a device's shape (a provisional ROWS model without a match, the Skyworth SK-G7220, is no label device)"""
    return {d["name"] for d in lib_dist.source()[2]}


def not_read_rows(dev):
    """W1334 part O6c: the owner's rows of a `device:<d>:not_read` case — ONE attribute row over each class the device's table
    document restates with `not_read` (a list that is not whole: attributes of omcid's class its front end did not read, neither
    present nor absent), on its first listed attribute: made read-only where its word lets the OLT write it, else writable (W1334
    part O6d: every word a row lays is a state of the grammar, so no attribute is avoided). An owner's row sends the class's
    entry inline in the export (an OEM table's own entry is resolved by the import), so its not-read attributes must travel as
    its `not_read`. From the COMPILED table document (this tree's build/oem_tables/<sha256>.json: what the loader reads). []
    when no class qualifies"""
    sha = (dev.get("oem_tables") or {}).get("sha256")
    p = sha and os.path.join(TOP, "build", lib_dist.TABLE_DIR, sha + ".json")
    if not p or not os.path.isfile(p):
        return []
    rows, seen = [], set()
    for e in json.load(open(p)).get("classes") or []:
        attrs = e.get("attrs") or []
        if not e.get("not_read") or not attrs or e["class"] in seen:
            continue
        seen.add(e["class"])
        a = attrs[0]
        rows.append("%d.%d=%s" % (e["class"], a["n"], "r" if "W" in (a.get("access") or "") else "rw"))
    return rows


# ------------------------------------------------------------------------- W1334 part O6d: THE CASES BY THE GRAMMAR (W1431 §2.7)
_GRAM = {}


def grammar_of(binary):
    """the product's tables (profile_rt grammar): the row grammar's words, the class parser's ACCESS table, the states"""
    if binary not in _GRAM:
        rc, out, err = run(binary, ["grammar"], "grammar")
        if rc:
            raise Broken("profile_rt grammar: rc %d %s" % (rc, err))
        _GRAM[binary] = json.loads(out)
    return _GRAM[binary]


def product(g):
    """THE PRODUCT: every cell (kind, form, state, word) of the owner's grammar — read from g, never listed here"""
    out = []
    for form in g["forms"]:
        for st in g["attr_states"].get(form) or []:
            for w in g["attr_words"]:
                out.append(("attr", form, st, w))
    for st in g["class_states"]:
        for w in g["class_words"]:
            out.append(("class", "-", st, w))
    for f in g["answer_forms"]:
        for ly in g["answer_layers"]:
            out.append(("answer", f, ly, "-"))
    return out


def cell_name(c):
    return "grammar:%s:%s:%s:%s" % (c[0], c[1].replace(" ", "_"), c[2].replace(" ", "_").replace(",", ""), c[3])


SYNTH = ("rt_atab", "rt_aset", "rt_aown", "rt_ahld")   # (rt_ahld: W1334 part M31 (2), the state `unsupported`)


def synthetic_library(binary, library):
    """THE ROUND TRIP'S OWN SYNTHETIC LIBRARY: a copy of `library` + four devices of evidence model whose models hold every
    state of the product (W1431 §2.7 (iii)) — rt_atab: one class entry per restated / bare attribute state (omcid's own classes,
    picked from omcid's model as profile_rt model gives it: one layout, no capability, no PM, two attributes or more, not an
    identity class), a class it states per OLT (a `when`), one it states known false, ME 336 restated on its SECOND layout, and
    fixed answers of the three forms (class-wide, an instance, a mask) on three classes; rt_aset: a class set (in / out, kept and
    not); rt_aown: an own rule that reads no class set; rt_ahld (W1334 part M31 (2)): the state `unsupported`, a restatement's
    item with its word and a bare entry's attribute, picked after every other entry. -> the copy"""
    rc, out, err = run(binary, ["model"], "model")
    if rc:
        raise Broken("profile_rt model: rc %d %s" % (rc, err))
    model = [json.loads(l) for l in out.splitlines() if l.strip()]
    by = {m["class"]: m for m in model}
    g = grammar_of(binary)
    taken = {7, 131, 256, 257, 278, 336}
    entries = []

    def usable(m):
        lay = m["layouts"][0] if m["layouts"] else []
        return (m["fallback"] and m["nlayouts"] == 1 and not m["capability"] and not m["pm"] and m["class"] not in taken
                and len(lay) >= 2 and all(a["word"] for a in lay))

    def pick(word, table):
        for m in model:
            if not usable(m):
                continue
            lay = m["layouts"][0]
            for a in lay:
                other = [b for b in lay if b is not a and "R" in b["word"] and not b["table"]]
                if other and a["table"] == table and (not word or a["word"] == word):
                    taken.add(m["class"])
                    return m, a, other[0]
        raise Broken("the synthetic library: omcid's model has no class for a state (%s%s)" % (word, " table" if table else ""))

    def restated(m, a, st, o=None):
        attrs = []
        for b in m["layouts"][0]:
            if b is a and st in ("absent", "not_read"):
                continue
            it = {"n": b["n"], "size": b["size"]}
            w = b["word"]
            if b is a and st != "no access":
                w = "RW" if st in ("not_uploaded", "table", "defaults") else st
            if not (b is a and st == "no access"):
                it["access"] = w
            if b["table"]:
                it["table"] = True
            attrs.append(it)
        e = {"class": m["class"], "attrs": attrs}
        if st == "not_read":
            e["not_read"] = [a["n"]]
        if st == "not_uploaded":
            e["not_uploaded"] = [a["n"]]
        if st == "defaults":   # (and another attribute's: the entry keeps an image when a row takes one away)
            e["defaults"] = sorted([default_of(a), default_of(o)], key=lambda x: x["n"])
        return e

    def default_of(a):   # (a non-zero default of the attribute's size)
        return {"n": a["n"], "hex": "01" + "00" * (a["size"] - 1)}

    for st in [x for x in g["attr_states"]["restated"] if x != "unsupported"]:
        m, a, o = pick("RWS" if st in ("no access", "absent", "not_read") else "RW" if st in ("not_uploaded", "table", "defaults")
                       else "", st == "table")
        entries.append(restated(m, a, st, o))
    for st in [x for x in g["attr_states"]["bare"] if x != "unsupported"]:
        m, a, o = pick("W" if st == "not readable" else "RW", st == "table")
        e = {"class": m["class"]}
        if st in ("access RW", "access R"):
            e["access"] = [{"n": a["n"], "access": st.split(" ")[1]}]
        elif st in ("absent", "present", "not_uploaded"):
            e[st] = [a["n"]]
        elif st == "defaults":
            e["present"] = [o["n"]]
            e["defaults"] = sorted([default_of(a), default_of(o)], key=lambda x: x["n"])
        else:
            e["access"] = [{"n": o["n"], "access": "R"}]
        entries.append(e)
    m, a, _o = pick("", False)
    entries.append({"class": m["class"], "when": {"olt_version": ["00", "7f"]}, "absent": [a["n"]]})   # per OLT
    m, a, _o = pick("", False)
    entries.append({"class": m["class"], "known": False})                                            # itself
    l2 = by[336]["layouts"][1]
    entries.append({"class": 336, "layout": 2, "attrs": [dict({"n": b["n"], "size": b["size"]},
                                                              **({"access": b["word"]} if b["word"] else {}),
                                                              **({"table": True} if b["table"] else {})) for b in l2]})
    fa = []
    for kind in ("class-wide", "an instance", "a mask"):
        m, a, _o = pick("", False)
        r = {"class": m["class"], "action": "get", "result": 6}
        if kind == "an instance":
            r["instance"] = 1
        if kind == "a mask":
            r["mask"] = 0x8000
        fa.append(r)
    # W1334 part M31 (2): the state `unsupported` (the record HOLDS it, the OLT's Get / Set / upload do not reach it) — a
    # restatement's item with its word and a bare entry's attribute, on rt_ahld (its own device: rt_atab's entries, keys and
    # cases stay as they were), picked after every other entry
    held_e = []
    if "unsupported" in g["attr_states"]["restated"]:
        m, a, _o = pick("RWS", False)
        e = restated(m, a, "RWS")
        e["unsupported"] = [a["n"]]
        held_e.append(e)
    if "unsupported" in g["attr_states"]["bare"]:
        m, a, _o = pick("RW", False)
        held_e.append({"class": m["class"], "unsupported": [a["n"]]})
    kept = [m["class"] for m in model if m["kept"] and m["fallback"] and not m["capability"]][:1]
    free = [m["class"] for m in model if not m["kept"] and m["fallback"] and not m["capability"]][:1]
    lib = copy.deepcopy(library)
    for name, extra in (("rt_atab", {"classes": entries, "fixed_answers": fa}),
                        ("rt_aset", {"known_classes": {"v": kept + free}}),
                        ("rt_aown", {"unsupported": "success"}), ("rt_ahld", {"classes": held_e})):
        lib["devices"].append({"name": name, "label": "Round trip " + name[3:], "evidence": "model",
                               "evidence_from": ["firmware"], "model": name, "lines": []})
        lib["models"].append(dict({"id": name, "cells": {"256.1": {"text": "RTAT"}, "257.1": {"text": "RT-" + name[3:].upper()}}},
                                  **extra))
    return lib


def doc_states(binary, work, library, s2, dev, sn):
    """the states device `dev`'s profile in force holds (profile_rt states over a root naming it by name)"""
    r = make_root(os.path.join(work, "states"), library, dict(sn, persona=dev), {}, s2)
    rc, out, err = run(binary, ["states", "--root", r], "states")
    if rc:
        raise Broken("profile_rt states (%s): rc %d %s" % (dev, rc, err[-300:]))
    st = json.loads(out)
    if st.get("base") != dev:
        raise Broken("profile_rt states: the root naming %s resolved %s — the library: %s" % (dev, st.get("base"),
                                                                                           st.get("why") or "no reason given"))
    return st


def answer_states(binary, work, library, s2, dev, sn):
    """{layers state: (class, action, instance, mask)} of the layers' fixed answers in force under `dev` (its resolve's facts)"""
    r = make_root(os.path.join(work, "states"), library, dict(sn, persona=dev), {}, s2)
    rc, out_, err = run(binary, ["resolve", "--root", r], "resolve")   # (not resolve(): no document of a case's root)
    if rc:
        raise Broken("resolve of %s (its answers' states): rc %d %s" % (dev, rc, err[-300:]))
    per = json.loads(out_).get("persona") or {}
    out = {}
    seen = set()
    for f in per.get("facts") or []:
        if f.get("kind") != "fixed_answers" or not f.get("applied"):
            continue
        for row in f.get("rows") or []:
            k = (row.get("class"), row.get("action"))
            seen.add(k)
            st = "naming a mask" if row.get("mask") is not None else "naming an instance" if row.get("instance") is not None \
                else "class-wide"
            out.setdefault(st, (row.get("class"), row.get("action"), row.get("instance"), row.get("mask")))
    if (2, "get") not in seen:
        out["none"] = (2, "get", None, None)   # (ME 2's Get: no layer answers it — the first class omcid models)
    return out


GRAMMAR_REACHED = []   # (cell, document) the last cases() reached
_GCASES = {}           # binary -> (the grammar cases, reached, not held)
GRAMMAR_NOT_HELD = []  # the cells no document holds, shipped or synthetic


def grammar_cases(binary, work, library, s2, shipped, serial_for, only_synthetic=False):
    """-> [(name, onu, env, library)] — ONE case a cell of the product, on the first shipped document that holds its state, else
    on the synthetic library; GRAMMAR_REACHED / GRAMMAR_NOT_HELD filled"""
    g = grammar_of(binary)
    cells = product(g)
    synth = synthetic_library(binary, library)
    docs = [] if only_synthetic else [(d["name"], serial_for(d), library) for d in shipped]
    docs += [(n, {}, synth) for n in SYNTH]
    found = {}
    for name, sn, lib in docs:
        if len(found) == len(cells):
            break
        st = doc_states(binary, work, lib, s2, name, sn)
        ans = answer_states(binary, work, lib, s2, name, sn)
        for c in cells:
            if c in found:
                continue
            kind, form, state, word = c
            if kind == "attr":
                h = next((x for x in st["attr"] if x["form"] == form and x["state"] == state), None)
                item = h and "%d.%d=%s" % (h["class"], h["n"], word)
                lst = "attr"
            elif kind == "class":
                h = next((x for x in st["class"] if x["state"] == state), None)
                item = h and "%d=%s" % (h["class"], word)
                lst = "class"
            else:
                h = ans.get(state)
                item = None
                if h:
                    cls, act, inst, mask = h
                    if form == "class-wide":
                        item = "%d.%s=6" % (cls, act)
                    elif form == "an instance":
                        item = "%d.%s.%d=6" % (cls, act, inst if inst is not None else 0)
                    elif act in g["masked"]:
                        item = "%d.%s/0x%04x=6" % (cls, act, mask if mask is not None else 0x8000)
                lst = "answer"
            if item:
                found[c] = (name, sn, lib, lst, item)
    del GRAMMAR_REACHED[:], GRAMMAR_NOT_HELD[:]
    out = []
    for c in cells:
        if c not in found:
            GRAMMAR_NOT_HELD.append(c)
            # (W1334 part M31 (2): the synthetic library plants every cell — one no document holds is this tool's reading
            # blind, a BROKEN case; the selftest's check "the synthetic library holds every cell" says which)
            out.append(("%s@-" % cell_name(c), {UNREAD_KEY: "%s: no document holds the cell (the synthetic library plants "
                                                             "every one): this tool's reading of the state is blind" % (
                                                                 cell_name(c))}, {}, library))
            continue
        name, sn, lib, lst, item = found[c]
        GRAMMAR_REACHED.append((c, name))
        out.append(("%s@%s" % (cell_name(c), name),
                    dict(sn, **{PROFILE_KEY: {"base": name, lst: [item]}, GRAMMAR_KEY: {"cell": c, "item": item}}), {}, lib))
    for n in SYNTH[:1]:   # (each synthetic model by name: its whole planted statement, 336 on its second layout among it)
        out.append(("synthetic:%s" % n, {"persona": n}, {}, synth))
    return out


DIM_SYNTH = ("rt_atab", "rt_adef", "rt_atpl", "rt_afrm", "rt_aftp")   # W1334 part O6h: the synthetic documents the dimensions read (rt_atab's, and
                                                #  their own two: dimension_library)
DIM_REACHED = []   # (dimension, cell, document) the last cases() reached (W1334 part O6h)
_DEFS = {}         # (binary, library id, document) -> profile_rt defaults' attributes
_DCASES = {}       # binary -> (the dimensions' cases, reached)


def dimension_library(binary, synth, shipped):
    """W1334 part O6h: the synthetic library + the two dimensions' own devices, over omcid's classes no other synthetic device
    states (profile_rt model: one layout, no capability, no PM, every attribute worded, two readable non-table attributes) —
    rt_adef: a RESTATEMENT and a BARE entry, each with a NON-ZERO and a ZERO default (the default dimension's forms no shipped
    model holds: every shipped default is restated); rt_atpl: a TEMPLATE device — a copy of the first shipped text model — with
    one more class RESTATED MIXED (one attribute worded RWS, one without a word and with a non-zero default: the second reader's
    a5 shape); and (part O6i) THE FORM DIMENSION's two documents, read by it alone (`form_docs`): rt_afrm (plain) and rt_aftp (a
    TEMPLATE device, the same copy) each with one class RESTATED WITH NO WORD (two items, neither worded — an owner's =absent keeps
    a word it hides, so a restatement no word shows is a model's statement, never a row's result) -> (the copy, the form documents)"""
    rc, out, err = run(binary, ["model"], "model")
    if rc:
        raise Broken("profile_rt model: rc %d %s" % (rc, err))
    model = [json.loads(l) for l in out.splitlines() if l.strip()]
    taken = {7, 131, 256, 257, 278, 336}
    for m in synth["models"]:
        if m["id"] != "rt_ahld":   # (W1334 part M31 (2): the grammar's held state, its own device — the dimensions' picks stay)
            taken |= {c["class"] for c in m.get("classes") or []}
    tmpl = next((d for d in shipped if d.get("mib")), None)
    if tmpl is None:
        raise Broken("the form dimension: no shipped text model to copy (a template device)")
    dev = next(d for d in synth["devices"] if d["name"] == tmpl["name"])   # (its entry: a view names no model)
    tm = next(m for m in synth["models"] if m["id"] == dev["model"])
    taken |= {c["class"] for c in tm.get("classes") or []}

    def pick():
        for m in model:
            lay = m["layouts"][0] if m["layouts"] else []
            rd = [a for a in lay if a["word"] and "R" in a["word"] and not a["table"]]
            if (m["fallback"] and m["nlayouts"] == 1 and not m["capability"] and not m["pm"] and m["class"] not in taken
                    and len(rd) >= 2 and all(a["word"] for a in lay)):
                taken.add(m["class"])
                return m, rd[0], rd[1]
        raise Broken("the dimensions' synthetic library: omcid's model has no free class left")

    def hexof(a, v):
        return {"n": a["n"], "hex": ("%02x" % v) + "00" * (a["size"] - 1)}

    m1, a1, o1 = pick()
    m2, a2, o2 = pick()
    m3, a3, o3 = pick()
    m4, a4, o4 = pick()   # (part O6i: the form dimension's two restatements no word shows — picked after the others: theirs stay)
    m5, a5, o5 = pick()
    restated = {"class": m1["class"], "attrs": [dict({"n": b["n"], "size": b["size"], "access": b["word"]},
                                                     **({"table": True} if b["table"] else {})) for b in m1["layouts"][0]],
                "defaults": sorted([hexof(a1, 1), hexof(o1, 0)], key=lambda x: x["n"])}
    bare = {"class": m2["class"], "present": [a2["n"], o2["n"]], "defaults": sorted([hexof(a2, 1), hexof(o2, 0)],
                                                                                    key=lambda x: x["n"])}
    mixed = {"class": m3["class"], "attrs": sorted([{"n": a3["n"], "size": a3["size"], "access": "RWS"},
                                                    {"n": o3["n"], "size": o3["size"]}], key=lambda x: x["n"]),
             "defaults": [hexof(o3, 5)]}
    lib = copy.deepcopy(synth)
    lib["devices"].append({"name": "rt_adef", "label": "Round trip adef", "evidence": "model", "evidence_from": ["firmware"],
                           "model": "rt_adef", "lines": []})
    lib["models"].append({"id": "rt_adef", "cells": {"256.1": {"text": "RTAD"}, "257.1": {"text": "RT-ADEF"}},
                          "classes": [restated, bare]})
    lib["devices"].append(dict(copy.deepcopy(dev), name="rt_atpl", label="Round trip atpl", model="rt_atpl"))
    lib["devices"][-1].pop("match", None)
    m = copy.deepcopy(tm)
    m["id"] = "rt_atpl"
    m["classes"] = (m.get("classes") or []) + [mixed]
    # (the copy is a TEMPLATE device: its text and its classes. Since the text models carry rows beside their text (W1441 TX, W1443
    # FLIP) the shipped model names its rows document by ITS id, which no rt_atpl document follows — the loader refuses a model whose
    # rows are absent (rightly: one the image does not carry). The dimension needs the text and the MIXED class alone)
    m.pop("mib_rows", None)
    lib["models"].append(m)

    def unworded(mx, ax, ox):
        return {"class": mx["class"], "attrs": sorted([{"n": ax["n"], "size": ax["size"]}, {"n": ox["n"], "size": ox["size"]}],
                                                      key=lambda x: x["n"])}
    lib["devices"].append({"name": "rt_afrm", "label": "Round trip afrm", "evidence": "model", "evidence_from": ["firmware"],
                           "model": "rt_afrm", "lines": []})
    lib["models"].append({"id": "rt_afrm", "cells": {"256.1": {"text": "RTAF"}, "257.1": {"text": "RT-AFRM"}},
                          "classes": [unworded(m4, a4, o4)]})
    lib["devices"].append(dict(copy.deepcopy(dev), name="rt_aftp", label="Round trip aftp", model="rt_aftp"))
    lib["devices"][-1].pop("match", None)
    m = copy.deepcopy(tm)
    m["id"] = "rt_aftp"
    m["classes"] = (m.get("classes") or []) + [unworded(m5, a5, o5)]
    m.pop("mib_rows", None)   # (as rt_atpl's: a template device, its rows document named by the shipped id)
    lib["models"].append(m)
    return lib


def doc_defaults(binary, work, library, s2, dev, sn):
    """profile_rt defaults over a root naming dev by name -> its attributes (cached per binary, library and document)"""
    k = (binary, id(library), dev)
    if k not in _DEFS:
        r = make_root(os.path.join(work, "states"), library, dict(sn, persona=dev), {}, s2)
        rc, out, err = run(binary, ["defaults", "--root", r], "defaults")
        if rc:
            raise Broken("profile_rt defaults (%s): rc %d %s" % (dev, rc, err[-300:]))
        d = json.loads(out)
        if d.get("base") != dev:
            # (W1443 PF: the loader's own reason said — a probe that hides it hides the cause)
            raise Broken("profile_rt defaults: the root naming %s resolved %s — the library: %s" % (
                dev, d.get("base"), d.get("why") or err.strip()[-300:] or "no reason given"))
        _DEFS[k] = d["attr"]
    return _DEFS[k]


def dimension_cases(binary, work, library, s2, docs, form_docs=()):
    """W1334 part O6h -> [(name, onu, env, library)], DIM_REACHED filled. docs = [(name, serial options, library, template?)] in
    order (the shipped documents, then the dimensions' synthetic ones; form_docs: read by the form dimension alone). THE DEFAULT
    DIMENSION: per document holding a class default, the FIRST attribute of each cell (form × the default's value — none / zero /
    nonzero, by its bytes — × a row instance of the model's starts from it or not) -> one `=absent` row. THE FORM DIMENSION: on
    the first plain document and the first TEMPLATE device holding one, a restatement NO WORD SHOWS (part O6i: two or more items,
    none worded — the form is the fact's member alone) -> a row `=absent` over its first item, the LATER row `=r` over its
    second. (A `none` cell takes
    an attribute in the set: one already absent is no row's to move)"""
    out = []
    del DIM_REACHED[:]
    fdone = set()
    for name, sn, lib, tmpl in list(docs) + list(form_docs):
        attrs = doc_defaults(binary, work, lib, s2, name, sn)
        if any(a["value"] != "none" for a in attrs) and name not in [d[0] for d in form_docs]:
            seen = set()
            for a in attrs:
                if a.get("held"):   # (W1334 part M31 (2): a held attribute is the held dimension's, every row word over it)
                    continue
                cell = (a["form"], a["value"], "start-up" if a["taken"] else "no-start-up")
                if cell in seen or (a["value"] == "none" and not a["present"]):   # (an absent one: no row moves it)
                    continue
                seen.add(cell)
                item = "%d.%d=absent" % (a["class"], a["n"])
                DIM_REACHED.append(("default", cell, name))
                out.append(("default:%s:%s:%s@%s" % (cell + (name,)),
                            dict(sn, **{PROFILE_KEY: {"base": name, "attr": [item]},
                                        DEFAULT_KEY: {"value": a["value"], "doc": name}}), {}, lib))
        fk = "template device" if tmpl else "plain"
        if fk in fdone:
            continue
        by = {}
        for a in attrs:
            if a["form"] == "restated":
                by.setdefault(a["class"], []).append(a)
        for cls, al in by.items():
            shown = [a for a in al if a["present"]]
            if len(shown) >= 2 and not any(a["worded"] for a in al):
                fdone.add(fk)
                DIM_REACHED.append(("form", (fk,), name))
                later = "%d.%d=r" % (cls, shown[1]["n"])
                out.append(("form:%s:%d@%s" % (fk.replace(" ", "_"), cls, name),
                            dict(sn, **{PROFILE_KEY: {"base": name, "attr": ["%d.%d=absent" % (cls, shown[0]["n"])]},
                                        FORM_KEY: {"class": cls, "later": later, "doc": name}}), {}, lib))
                break
    if len(fdone) < 2:
        raise Broken("the form dimension: no document holds a %s restatement no word shows" % (
            " / ".join(sorted({"plain", "template device"} - fdone))))
    return out


# ----------------------------------------------------------------- W1334 part M31 (2): THE HELD DIMENSION (W1434 §1.3, rule 1.3)
HELD_FORMS = ("restated", "own", "bare")             # the entry's form: a restatement · a class of the model's own · a bare entry
HELD_VALUES = ("none", "zero", "nonzero")            # the held attribute's default
HELD_CREATE = ("create", "nocreate")                 # its word says set by create (a Create's content carries it) or not
HELD_ROWS = ("r", "rw", "present", "absent")          # an owner's row over it (part O6h's judge as it is today)
HELD_PLANTS = ("library", "local")                   # a synthetic library entry · a local profile (the installer's one file)
HELD_REACHED = []   # (plant, form, value, create, document) the last cases() read held
HELD_UNREAD = []    # the planted cells this tool did not read held (each a BROKEN case)
_HCASES = {}        # binary -> (the held dimension's cases, reached, unread)


def held_pick(binary):
    """omcid's class every held cell's restatement and bare entry is laid on (profile_rt model: one layout, no capability, no PM,
    every attribute worded) with an attribute whose word says set by create and a readable one whose word does not, neither a
    table -> (model class, the S attribute, the other, every class omcid models)"""
    rc, out, err = run(binary, ["model"], "model")
    if rc:
        raise Broken("profile_rt model: rc %d %s" % (rc, err))
    model = [json.loads(l) for l in out.splitlines() if l.strip()]
    modelled = {x["class"] for x in model}
    for m in model:
        lay = m["layouts"][0] if m["layouts"] else []
        if not (m["fallback"] and m["nlayouts"] == 1 and not m["capability"] and not m["pm"] and len(lay) >= 2
                and all(a["word"] for a in lay)) or m["class"] in (7, 131, 256, 257, 278, 336):
            continue
        s = [a for a in lay if "S" in a["word"] and not a["table"]]
        o = [a for a in lay if "S" not in a["word"] and "R" in a["word"] and not a["table"]]
        if s and o:
            return m, s[0], o[0], modelled
    raise Broken("the held dimension: omcid's model has no class with a set-by-create and a plain readable attribute")


def held_entries(m, a_s, a_o, own_class, form, value, create):
    """-> (the planted class entry, its twin — the same entry with the record LACKING the held attribute —, class, n, default hex
    | None) of one cell: a restatement of omcid's class m (every attribute with omcid's word), a bare entry of m, or a class of
    its own (number own_class: three attributes, the second held)"""
    if form == "own":
        cls, n, size = own_class, 2, 2
        attrs = [{"n": 1, "size": 2, "access": "RWS"}, {"n": 2, "size": 2, "access": "RWS" if create == "create" else "RW"},
                 {"n": 3, "size": 1, "access": "RW"}]
        e = {"class": cls, "creatable": True, "attrs": attrs}
    else:
        a = a_s if create == "create" else a_o
        cls, n, size = m["class"], a["n"], a["size"]
        e = {"class": cls}
        if form == "restated":
            e["attrs"] = [dict({"n": b["n"], "size": b["size"], "access": b["word"]}, **({"table": True} if b["table"] else {}))
                          for b in m["layouts"][0]]
    hexv = None if value == "none" else ("00" * size if value == "zero" else "5a" + "00" * (size - 1))
    twin = copy.deepcopy(e)
    if "attrs" in twin:   # (the record lacks it: no item of a restatement's or of a class of its own's attrs)
        twin["attrs"] = [x for x in twin["attrs"] if x["n"] != n]
    else:
        twin["absent"] = [n]
    e["unsupported"] = [n]
    if hexv is not None:
        e["defaults"] = [{"n": n, "hex": hexv}]
    return e, twin, cls, n, hexv


def held_cases(binary, work, library, s2):
    """-> [(name, onu, env, library)] — THE HELD DIMENSION: every cell (HELD_FORMS × HELD_VALUES × HELD_CREATE) planted on its own
    document of each plant (a synthetic library device rt_h_<cell>; a local profile x_rt_l_<cell>), each read back by this tool
    (profile_rt facts: the planted attribute HELD, never absent or not read — else the case is BROKEN), by name; then every
    owner's row (HELD_ROWS) over each library cell. HELD_REACHED / HELD_UNREAD filled"""
    m, a_s, a_o, modelled = held_pick(binary)
    own_class = next(c for c in range(65100, 65500) if c not in modelled)
    lib = copy.deepcopy(library)
    cells, out_ = [], []
    del HELD_REACHED[:], HELD_UNREAD[:]
    for form in HELD_FORMS:
        for value in HELD_VALUES:
            for create in HELD_CREATE:
                code = form[0] + {"none": "n", "zero": "z", "nonzero": "v"}[value] + ("s" if create == "create" else "x")
                e, twin, cls, n, hexv = held_entries(m, a_s, a_o, own_class, form, value, create)
                cells.append((form, value, create, code, e, twin, cls, n, hexv))
                name = "rt_h_" + code
                lib["devices"].append({"name": name, "label": "Round trip held " + code, "evidence": "model",
                                       "evidence_from": ["firmware"], "model": name, "lines": []})
                lib["models"].append({"id": name, "cells": {"256.1": {"text": "RTHL"}, "257.1": {"text": "RT-H-" + code.upper()}},
                                      "classes": [e]})

    def local_doc(name, entry):
        return {"format": 4, "device": {"name": name, "label": "Round trip local " + name[7:], "model": name,
                                        "evidence": "provisional"},
                "model": {"id": name, "cells": {"256.1": {"text": "RTHL"}, "257.1": {"text": "RT-L-" + name[7:].upper()}},
                          "classes": [entry]}}
    for form, value, create, code, e, twin, cls, n, hexv in cells:
        for plant in HELD_PLANTS:
            if plant == "library":
                doc, loc, base_lib = "rt_h_" + code, None, lib
                tlib = copy.deepcopy(lib)
                next(x for x in tlib["models"] if x["id"] == doc)["classes"] = [twin]
                twin_of = (tlib, None)
            else:
                doc, base_lib = "x_rt_l_" + code, library
                loc = {"name": doc, "doc": local_doc(doc, e)}
                twin_of = (library, {"name": doc, "doc": local_doc(doc, twin)})
            # (this tool's own reading of the planted document: profile_rt facts must hold the attribute held)
            r = make_root(os.path.join(work, "held_read"), base_lib, {"persona": doc}, {}, s2)
            if loc:
                plant_local(r, loc)
            try:
                x = class_facts(binary, r).get(cls)
                why = None if x and n in x["held"] and n not in x["absent"] else (
                    "the planted class is not in force" if not x else "attribute %d is read %s" % (
                        n, "absent" if n in x["absent"] else "present" if n in x["present"] else "not held"))
            except Broken as b:
                why = str(b)
            name = "held:%s:%s:%s:%s@%s" % (plant, form, value, create, doc)
            cell = {"cell": (plant, form, value, create), "class": cls, "n": n, "default": hexv, "doc": doc, "row": None,
                    "twin": twin_of}
            if why:
                HELD_UNREAD.append((name, why))
                out_.append((name, {UNREAD_KEY: "%s: the planted unsupported attribute is not read held by this tool (%s)" % (
                    name, why)}, {}, base_lib))
                continue
            HELD_REACHED.append((plant, form, value, create, doc))
            onu = {"persona": doc, HELD_KEY: cell}
            if loc:
                onu[LOCAL_KEY] = loc
            out_.append((name, onu, {}, base_lib))
            if plant != "library":
                continue
            for w in HELD_ROWS:   # (an owner's row over the held attribute: =absent is `same` — part O6i — and apart)
                rc_ = {PROFILE_KEY: {"base": doc, "attr": ["%d.%d=%s" % (cls, n, w)]}, HELD_KEY: dict(cell, row=w)}
                out_.append(("held:row:%s:%s:%s:%s@%s" % (form, value, create, w, doc), rc_, {}, base_lib))
    return out_


def other_port(d):
    """the owner's options of the port type a text device's own text does not have (its router point: 11 PPTP, 329 VEIP — the
    VEIP with the prx126 layout); a device with no router point: the VEIP"""
    return {"uni_type": "pptp"} if d.get("router_point") == 329 else {"uni_type": "veip", "veip_layout": "prx126"}


def cases(library, s2, cr, only=None, kinds=(), grammar_bin=None, grammar_work=None, skip=None):
    """-> [(name, onu options, env[, library])] — grammar_bin (a built profile_rt) adds THE CASES BY THE GRAMMAR (W1334 part
    O6d), each with its library (the shipped one, or the synthetic copy), the dimensions (part O6h) and the held dimension (part
    M31 (2)); only = the cases whose name holds it, skip = without the cases whose name starts with it (the selftest's earlier
    mutants run without the held dimension's cases: their own mutants run on those)"""
    out = []
    devices = lib_dist.views(library)
    shipped_dev = [d for d in devices if d.get("evidence") in ("model", "maker")]
    labels = label_names()
    label_dev = [d for d in devices if d.get("name") in labels]
    stacks = library.get("families") or []
    stk = {s["name"]: s for s in stacks}

    def serial_for(dev):
        s = stk.get(dev.get("family") or "")
        pre = (s or {}).get("maker_codes") or []
        return ({"nSerial": pre[0] + SN} if pre else {})

    for d in shipped_dev:
        n = d["name"]
        sn = serial_for(d)
        out.append(("device:%s:name" % n, dict(sn, persona=n), {}))
        if d.get("match"):
            m = d["match"][0]
            out.append(("device:%s:identity" % n, dict(sn, vendor_id=m["vendor_id"],
                                                       equipment_id=m["equipment_id_prefix"]), {}))
        # (W1334 part O6d: the class / attr / answer rows are the GRAMMAR's cases now — grammar_cases; the policy items and the
        # family switch stay one of each on every device)
        out.append(("device:%s:rows" % n, dict(sn, ont_version="OWNVER1", omcc_version="162",
                                               **{PROFILE_KEY: {"base": n, "policy": ["unknown_class=4", "unsupported=refuse",
                                                                                      "dying_gasp=off"],
                                                                "fact": ["-family.policy"]}}), {}))
        out.append(("device:%s:template" % n, dict(sn, persona=n, mib_file=MODULE_TEMPLATE, pon_slot="5"), {}))
        nr = not_read_rows(d)
        if nr:   # (W1334 part O6c: an owner's row over each class its table document leaves partly not read)
            out.append(("device:%s:not_read" % n, dict(sn, **{PROFILE_KEY: {"base": n, "attr": nr}}), {}))
        if d.get("mib") and d.get("router_point") in (11, 329) and not any(c[0].endswith(":router_aside") for c in out):
            # W1334 W1419 S3 (b): a text model, its router point set aside, the owner's port type equal to it — declared a
            # fixpoint before its first run (part O6b)
            out.append(("device:%s:router_aside" % n, dict(sn, uni_type={11: "pptp", 329: "veip"}[d["router_point"]],
                                                            **{PROFILE_KEY: {"base": n, "fact": ["-model.router_point"]}}), {}))
        if d is shipped_dev[0]:   # (the label padding: a MODEL statement alone since part O2)
            out.append(("device:%s:padded" % n, dict(sn, persona=n, **{MODEL_KEY: {"ident_pad": "space"}}), {}))
        # every other scalar of the owner's (the IOP mask, the card identity, the TM option — a cell of the custom profile since
        # part O2 —, the shape's options, both software versions) and an answer row naming an instance
        out.append(("device:%s:scalars" % n, dict(sn, uni_type="veip", veip_layout="prx126", ip_hosts="3",
                                                  omcid_version="OWNSW1", omcid_version2="OWNSW2",
                                                  **{PROFILE_KEY: {"base": n, "cell": ["256.4=2"],
                                                                   "policy": ["iop_mask=16", "card_identity=all"],
                                                                   "answer": ["65300.get.3=6"]}}), {}))
    for s in stacks:
        pre = s.get("maker_codes") or []
        # (W1334 §5.5: a family is never the owner's choice — one no serial maker code names reaches a unit only under a
        # model that names it: its first shipped device, by name)
        host = next((d for d in shipped_dev + devices if d.get("family") == s["name"]), None)
        who = {"nSerial": pre[0] + SN} if pre else {"persona": host["name"]} if host else None
        if who is None:
            continue
        cn = "stack:%s" % s["name"] if pre else "family:%s@%s" % (s["name"], host["name"])
        out.append((cn, dict(who), {}))
        # the fact switches of the family (the export folds them into the model: W1334 part O6b) — a provisional fact switched
        # on, a maker / model one set aside
        for k, ev in sorted(stack_fact_kinds(s, kinds).items()):
            row = ("+family." if ev == "provisional" else "-family.") + k
            prof = {"fact": [row]}
            if who.get("persona"):
                prof["base"] = who["persona"]
            out.append(("%s:%s" % (cn, row), dict({k_: v for k_, v in who.items() if k_ != "persona"},
                                                  **{PROFILE_KEY: prof}), {}))
    if label_dev:
        d = label_dev[0]
        out.append(("label:%s" % d["name"], {"persona": d["name"], "nSerial": "HWTC" + SN}, {}))
    # a provisional device that is no label device (its own text, rows or facts: the GR241) — chosen only by its name (R1, R6);
    # W1334 part O6f (for O6d): one with its own text also OFF its shape — the owner's module template, the other port type (the
    # VEIP with the prx126 layout), a custom profile naming the template
    for d in devices:
        if d.get("evidence") == "provisional" and d.get("name") not in labels:
            n, sn = d["name"], serial_for(d)
            out.append(("provisional:%s" % n, dict(sn, persona=n), {}))
            if d.get("mib"):
                out.append(("provisional:%s:template" % n, dict(sn, persona=n, mib_file=MODULE_TEMPLATE, pon_slot="5"), {}))
                out.append(("provisional:%s:uni" % n, dict(sn, persona=n, **other_port(d)), {}))
                out.append(("provisional:%s:profile" % n, dict(sn, mib_file=MODULE_TEMPLATE,
                                                               **{PROFILE_KEY: {"base": n, "fact": ["-family.policy"]}}), {}))
    # A COPY RE-SHAPED BY ITS IMPORTER (W1334 part O6f, for O6d): every text device stating a sink or a router point, exported on
    # its own shape, imported under the owner's module template / the other port type — B against A' (the original so)
    for d in devices:
        if d.get("mib") and (d.get("sink_classes") or d.get("router_point")) and d.get("name") not in labels:
            n, sn = d["name"], serial_for(d)
            out.append(("reshape:%s:template" % n, dict(sn, persona=n, **{RESHAPE_KEY: {"mib_file": MODULE_TEMPLATE}}), {}))
            out.append(("reshape:%s:uni" % n, dict(sn, persona=n, **{RESHAPE_KEY: other_port(d)}), {}))
    # W1334 part O6d: THE CASES BY THE GRAMMAR (on the first shipped document holding each state, else the synthetic library)
    if grammar_bin:   # (computed once a binary: the selftest's data mutants share the clean run's)
        if grammar_bin not in _GCASES:
            prov = [d for d in devices if d.get("evidence") == "provisional" and d.get("name") not in labels]
            _GCASES[grammar_bin] = (grammar_cases(grammar_bin, grammar_work, library, s2, shipped_dev + prov, serial_for),
                                    list(GRAMMAR_REACHED), list(GRAMMAR_NOT_HELD))
        gc, GRAMMAR_REACHED[:], GRAMMAR_NOT_HELD[:] = _GCASES[grammar_bin]
        out += gc
        # W1334 part O6h: THE DEFAULT AND FORM DIMENSIONS (on every shipped document with class defaults / a restatement, then
        # the dimensions' own synthetic devices)
        if grammar_bin not in _DCASES:
            prov = [d for d in devices if d.get("evidence") == "provisional" and d.get("name") not in labels]
            synth = synthetic_library(grammar_bin, library)
            dl = dimension_library(grammar_bin, synth, shipped_dev)
            docs = [(d["name"], serial_for(d), library, bool(d.get("mib"))) for d in shipped_dev + prov]
            docs += [("rt_atab", {}, synth, False), ("rt_adef", {}, dl, False), ("rt_atpl", {}, dl, True)]
            fdocs = [("rt_afrm", {}, dl, False), ("rt_aftp", {}, dl, True)]   # (part O6i: the form dimension's own)
            _DCASES[grammar_bin] = (dimension_cases(grammar_bin, grammar_work, library, s2, docs, fdocs) + seam_cases(dl),
                                    list(DIM_REACHED))
        dc, DIM_REACHED[:] = _DCASES[grammar_bin]
        out += dc
        # W1334 part M31 (2): THE HELD DIMENSION (planted documents of their own: a library device and a local profile a cell)
        if not (skip and "held:".startswith(skip)):   # (made once a binary, like the grammar's)
            if grammar_bin not in _HCASES:
                _HCASES[grammar_bin] = (held_cases(grammar_bin, grammar_work, library, s2), list(HELD_REACHED),
                                        list(HELD_UNREAD))
            hc, HELD_REACHED[:], HELD_UNREAD[:] = _HCASES[grammar_bin]
            out += hc
        # THE SHOWN ENTITY (the owner's document adding an entity the original does not have)
        if not (skip and "shown:".startswith(skip)):
            out += shown_cases(grammar_bin, os.path.join(grammar_work, "shown"), library, s2)
    # the corpus configurations (corpus_gate's recorded mode)
    base_onu = cr.uci_section(open(os.path.join(s2, "etc/config/gpon")).read(), "onu")
    reads = cr.omcid_reads(REPO)
    for info in (cr.inventory(TESTER_LOGS, []) if os.path.isdir(TESTER_LOGS) else []):
        uci, _rules, _rec = cr.config_of(info, "recorded", (), (), None, reads)
        try:
            s_uci, s_env = cr.serial_fixture(info.get("serial"))
        except cr.Broken:
            s_uci, s_env = {}, {}
        if "nSerial" in uci:
            s_uci = {}
        onu = dict(base_onu)
        # (W1334 RT2: a list option as the unit holds it — its items, never `uci show`'s printed line as one value; TASKS #833:
        # corpus_run.uci_of already reads it so, through its uci_show_value, the rule's one home)
        onu.update(uci)
        onu.update(s_uci)
        onu.pop("iopmask", None)
        # a session whose settings name a MIB file that is the OWNER's own (not one the image ships, and no report carries it:
        # 2026-11-30_dev_pavel's) has no root to resolve in — omcid cannot open the file. No case, said where the cases are
        # listed, never a BROKEN PROBE of the engine
        mf = onu.get("mib_file")
        if isinstance(mf, str) and mf and not os.path.isfile(os.path.join(s2, "etc/mibs", mf)):
            print("LEFT OUT corpus:%s: its mib_file is the owner's own, not a template of the image (the report does not hold "
                  "it): no root to resolve in" % info["session"])
            continue
        out.append(("corpus:%s" % info["session"], onu, s_env))
    if only:
        out = [c for c in out if only in c[0]]
    if skip:
        out = [c for c in out if not c[0].startswith(skip)]
    return out


LAST_CORPUS = [0]   # the corpus sessions the last gate() ran (W1334 §5.1 C7)
LAST_LISTS = [0]    # W1334 RT2: of them, the sessions holding a list option (uci_show_value's items)
RAN = [0]           # W1334 RT2: the cases the last gate() RAN (a selftest mutant's run stops at the case that decides it)
APART = []          # (case, why): the grammar cases counted apart in the last gate() (W1334 part O6d)
COSTS = []          # (case, A's run, run_cost): the one-run cases of the last gate() that reached the MIB (W1334 part O6e (2))


def costs_summary():
    """the last line's count of the one-run cases: how many, and what B as imported costs, summed by kind and class"""
    from collections import Counter
    up, pr, st = Counter(), Counter(), Counter()
    for _n, _r, c in COSTS:
        up.update({k: 1 for k in c["upload"]})
        pr.update({k: 1 for k in c["prog"]})
        st.update({k: 1 for k in c["stored"]})

    def per(d):
        return ", ".join("%s in %d" % (k, v) for k, v in sorted(d.items())) or "none"
    return ("%d case(s) under one run; as imported, case(s) with upload records differing by class: %s; programming lines by "
            "kind: %s; stored MEs by class: %s" % (len(COSTS), per(up), per(pr), per(st)))


def print_product(quiet=False):
    """THE PRODUCT, printed (W1431 §2.7 (iii)): the cells reached and where, the cells no document holds (named), the cases
    counted apart (named, with why) and the hand cases' rows not applied"""
    if quiet:
        return
    shipped = sum(1 for _c, d in GRAMMAR_REACHED if d not in SYNTH)
    print("profile_roundtrip product: %d cell(s) — %d reached on a shipped document, %d on the synthetic library, %d not held" % (
        len(GRAMMAR_REACHED) + len(GRAMMAR_NOT_HELD), shipped, len(GRAMMAR_REACHED) - shipped, len(GRAMMAR_NOT_HELD)))
    for c in GRAMMAR_NOT_HELD:
        print("NOT HELD %s" % cell_name(c))
    dims = {}
    for dim, _c, d in DIM_REACHED:
        dims.setdefault(dim, [0, 0])[0 if d not in DIM_SYNTH else 1] += 1
    print("profile_roundtrip dimensions: %s" % (", ".join("%s %d cell(s) — %d on a shipped document, %d synthetic" % (
        k, v[0] + v[1], v[0], v[1]) for k, v in sorted(dims.items())) or "none"))
    print("profile_roundtrip held: %d cell(s) planted, %d read held, %d not read" % (
        len(HELD_REACHED) + len(HELD_UNREAD), len(HELD_REACHED), len(HELD_UNREAD)))
    for n, w in HELD_UNREAD:
        print("NOT READ %s: %s" % (n, w))
    for n, w in APART:
        print("APART   %s: %s" % (n, w))
    for x in NOT_APPLIED:
        print("NOT APPLIED %s: %s %s is %s (%s)" % x)


def gate(a, binary=None, mutant=None, quiet=False, stop=None, first=None):
    """-> (n ok, [(case, lines)] failures, [(case, why)] broken, n cases); stop(name, kind, what) -> True ends the run after that
    case (kind good / bad / broken / apart, what its lines or its words: the selftest's early stop, W1334 RT2); first = run the
    cases whose name holds it before the others, each group in the gate's order (FIRST_CASES); RAN[0] = the cases run"""
    lib_path = os.path.join(TOP, "build", "personas.json")
    if not os.path.isfile(lib_path):
        raise Broken("%s is not built (make -C omci-utils-ng library)" % lib_path)
    library = json.load(open(lib_path))
    cr, s2 = stock2_dir()
    binary = binary or a.bin or build(os.path.join(a.work, "profile_rt"))
    MIBDUMP[0] = MIBDUMP[0] or build_mibdump()
    rk, out, err = run(binary, ["olt-keys"], "olt-keys")
    olt = set(out.split())
    if rk or not olt:
        raise Broken("profile_rt olt-keys: rc %d, %d keys" % (rk, len(olt)))
    ok, bad, broken = 0, [], []
    ledger_selftest()   # (the ledger's judge, its three outcomes and the kind reader: proven before it judges a case)
    led = ledger_rows()
    del DECLARED[:]
    # (W1334 §5.5 "The fact kinds", part O3: the KINDs a switch names are read from THE vocabulary's one home through its one host
    # reader — `profile_rt fact-words` / `qwords` went with r683's word tables)
    try:
        kinds = set(profile_fields_src.switch_kinds())
    except profile_fields_src.Broken as e:
        raise Broken("profile_fields_src: %s" % e)
    cs = cases(library, s2, cr, a.only, kinds, binary, os.path.join(a.work, "grammar"), skip=getattr(a, "skip", None))
    PROFILES_READ[0] = 0
    STORED_SEEN[0] = 0
    del APART[:], NOT_APPLIED[:], COSTS[:]
    HIDDEN_RAN[0] = 0
    LAST_CORPUS[0] = sum(1 for c in cs if c[0].startswith("corpus:"))
    LAST_LISTS[0] = sum(1 for c in cs if c[0].startswith("corpus:") and any(isinstance(v, list) for v in c[1].values()))
    ncs = len(cs)
    if first:   # (the ORDER alone: every case stays, the count is taken before)
        cs = [c for c in cs if first in c[0]] + [c for c in cs if first not in c[0]]
    RAN[0] = 0
    for c in cs:
        RAN[0] += 1
        name, onu, env = c[:3]
        lib = c[3] if len(c) > 3 else library
        try:
            good, lines = one_case(binary, os.path.join(a.work, "cases" if not mutant else "mut_" + mutant), name, lib,
                                   onu, env, s2, olt, mutant, a.verbose)
        except Apart as e:   # (W1334 part O6d: counted apart, never a fixpoint)
            APART.append((name, str(e)))
            if a.verbose and not quiet:
                print("APART   %s: %s" % (name, e))
            if stop and stop(name, "apart", str(e)):
                break
            continue
        except Broken as e:
            broken.append((name, str(e)))
            if not quiet:
                print("BROKEN  %s: %s" % (name, e))
            if stop and stop(name, "broken", str(e)):
                break
            continue
        row = led.get(name)
        if row is not None:   # THE LEDGER: a declared difference counts as debt only while it is exactly what was declared
            verdict, why = ledger_judge(row, good, lines, LAST_SIG[0])
            if verdict == "declared":
                DECLARED.append((name, row))
                if not quiet:
                    print("DECLARED %s (TASKS #%s): %s — %s" % (name, row["task"], " ".join(row["kind"]), row["why"]))
                if stop and stop(name, "good", lines):
                    break
                continue
            good, lines = False, [why] + list(lines)
        if good:
            ok += 1
            kinds = [l for l in lines if l.startswith("stored-only:")]
            STORED_SEEN[0] += bool(kinds)
            if a.verbose and not quiet:
                print("ok      %s%s" % (name, ("  (%s)" % lines[0]) if lines else ""))
            for l in kinds if not quiet else []:   # (always said, under its own heading: the case passes as a declared kind)
                print("STORED  %s: %s" % (name, l[len("stored-only: "):]))
            for l in [x for x in lines if x.startswith("cost:")] if not quiet else []:   # (W1334 part O6e (2): printed)
                print("COST    %s: %s" % (name, l[len("cost: "):]))
            for l in [x for x in lines if x.startswith("held:")] if not quiet else []:   # (part M31 (2): a row's effect, said)
                print("HELD    %s: %s" % (name, l[len("held: "):]))
        else:
            bad.append((name, lines))
            if not quiet:
                print("DIFFERS %s" % name)
                for l in lines[:12]:
                    print("          %s" % l)
        if stop and stop(name, "good" if good else "bad", lines):
            break
    if not a.only and not getattr(a, "skip", None) and not stop and not first:
        made = {c[0] for c in cs}
        for k in sorted(set(led) - made):   # (a row naming a case the gate no longer makes is debt that cannot be checked)
            bad.append((k, ["the ledger declares %s (TASKS #%s), which the gate no longer makes: retire the row (--retire)" % (
                k, led[k]["task"])]))
            if not quiet:
                print("DIFFERS %s\n          %s" % (k, bad[-1][1][0]))
    return ok, bad, broken, ncs


# ------------------------------------------------------------------------------------------------------------ selftest
DATA_MUTANTS = ("writer-drops-omcc", "writer-drops-template", "writer-drops-classes", "writer-drops-label",
                "writer-drops-cell-words", "writer-words-on-owner",
                "importer-ignores-fixed_answers", "importer-ignores-policy", "importer-ignores-known_classes",
                "plan-no-base", "profile-not-a-section", "dump-differs-one-attribute", "dump-read-differs",
                "dump-registration-differs",
                # (W1334 part O6h: the default dimension — an applied row whose run is not the model's; the form dimension — the
                # copy's own export bare, a later row over the copy another profile)
                "default-run-differs", "form-export-bare", "form-later-differs",
                # (W1334 part O6e (2): THE ROUND TRIP UNDER ONE RUN — B's runs null, B's dump not given A's run, the run as an
                # option of B's configuration, a row not from the unit let through; run over the shipped devices' cases)
                "onerun-b-runs-null", "onerun-b-own-run", "onerun-run-as-option", "onerun-not-from-unit",
                # (W1334 part M31 (2): the installed copy loses a held attribute's default)
                "importer-drops-held-default",
                # (W1334 part O6i: the model's by-name Create layout changed — the hidden check must fail its cases)
                "hidden-run-differs")
ONERUN_MUTANT_ONLY = "device:"   # (the four run over the shipped devices' cases: their :rows hold the owner's version, the rest not)
# W1334 part M31 (2): the held dimension's mutants run over its cases alone (HELD_ONLY), every earlier mutant without them (its
# catch is on the cases it was built for; the held cases are this part's)
HELD_ONLY = "held:"
# W1334 RT2: THE CASES A MUTANT'S RUN TAKES FIRST (gate(first=…)) — the cases its stage is built for (a dimension, a document): the
# early stop then decides it in seconds, not after every device's cases. The ORDER alone: every case of its set still runs when
# none catches it, so a wrong or stale entry costs time, never a verdict. The example then named is the first catching case of
# that order: a whole run's own where none outside these cases catches before it (the reference run of 2026-11-26: every one)
FIRST_CASES = {"importer-ignores-known_classes": "stack:", "default-run-differs": "default:", "form-export-bare": "form:",
                "form-later-differs": "form:", "hidden-run-differs": ":absent@", "src-export-no-not-read": ":not_read",
                "src-export-class-resolve": "@rt_atab", "src-export-layout-unnamed": "@rt_atab", "src-export-form-derived": "form:",
                "src-key-blind-unsupported": ":bare:", "src-absent-laid-absent": ":absent@", "src-absent-default-out": ":absent@",
                "src-absent-refused-back": "default:", "src-row-layout-in-force": "layout:"}
HELD_MUTANTS = ("importer-drops-held-default", "src-rt-held-as-absent", "src-export-no-unsupported", "src-key-blind-unsupported")
# the SOURCE mutants: (name, repo-relative file, the exact text (found once, else BROKEN PROBE: the code moved, re-aim it), its
# replacement) — profile_rt rebuilt from the mutated copy of that one file
SRC_MUTANTS = (
    ("src-export-no-ident-pad", "src/omcid/omcid_profile.c",
     '\t\trb->str(rb->u, "ident_pad", c->id.pad_space ? "space" : "nul");\n',
     "\t\t(void)0;   /* MUTANT: the export forgets ident_pad */\n"),
    ("src-export-no-omcc", "src/omcid/omcid_profile.c",
     '\t\t\tx_cell_num(&xc, "257.2", r->val.bytes[0], x_words(&xc, "257.2"));\n',
     '\t\t\t(void)0;   /* MUTANT: the export forgets the OMCC version */\n'),
    # (W1334 part O6c: an inline restatement written without its `not_read` — the importing unit states the not-read attributes
    # absent again; caught by device:<d>:not_read, whose B key then differs)
    ("src-export-no-not-read", "src/omcid/omcid_profile.c",
     '\t\tx_attr_list(rb, "not_read", unread);   /* persona-mutant:export_not_read */\n',
     '\t\t(void)unread;   /* MUTANT: the export forgets not_read */\n'),
    # W1306 M1: the loader finding an OEM table by our file's name instead of the OEM binary's hash (a corrected transcription
    # then refuses every owner's profile)
    ("src-loader-table-by-name", "src/omcid/omcid_library.c",
     "\t\tif (!memcmp(c->tabs[i].sha, want, 32))\n\t\t\tt = &c->tabs[i];\n",
     "\t\tif (str_eq(c->tabs[i].id, id))   /* MUTANT: by our file's name */\n\t\t\tt = &c->tabs[i];\n"),
    ("src-loader-ignores-fixed_answers", "src/omcid/omcid_library.c",
     '\tif (!member(o, "fixed_answers", &v))\n\t\treturn true;\n',
     '\tif (1 || !member(o, "fixed_answers", &v))   /* MUTANT: the loader ignores the kind */\n\t\treturn true;\n'),
    # (W1334 part O3, the third coder: the reader the round trip, the sweep and the document dump stand on — profile_rt.c's
    # UCI reader refusing a path without an option, as it did until part O3; the tool must make that its own error)
    ("src-reader-refuses-section", "tools/corpus/profile_rt.c",
     "\tif (!dot1 || (size_t)(dot1 - path) >= sizeof pk)\n\t\treturn -1;\n",
     "\tif (!dot1 || !*dot2 || (size_t)(dot1 - path) >= sizeof pk)   /* MUTANT: no pkg.sec */\n\t\treturn -1;\n"),
    # (part O3, the fourth coder: the resolver JUDGES the custom profile's slot item and never LAYS it — the profile is read and
    # the fixpoint holds, B importing what A laid; items_in_force must fail the case on the resolver's own policy_in_force)
    ("src-slot-item-not-laid", "src/omcid/omcid_profile.c",
     "\t\t\tp->policy.slot[r] = s->pick[r];",
     "\t\t\t(void)0;   /* MUTANT: the slot item judged, never laid */"),
    # (W1334 part O6d: the export's restatement on the layout registered NOW — 336 on its second layout comes back on the first.
    # Its `src-attr-absent-keeps-masks` LEFT with part O6i: an owner's =absent no longer lays the record's lack — the class
    # parser's setter is the unit test's (cli_mutants.py persona_attr_absent_masks); the row's own laying is src-absent-laid-absent)
    ("src-export-class-resolve", "src/omcid/omcid_profile.c",
     "\tconst struct me_class *rl = lc->added ? k : omcid_class_layout(k->class_id, nl ? nl : 1u);",
     "\tconst struct me_class *rl = lc->added ? k : omcid_class_resolve(k->class_id);   /* MUTANT: the layout now */"),
    # (W1334 part O6h: the export's form derived from the masks again — the form dimension's restatement exported bare)
    ("src-export-form-derived", "src/omcid/omcid_profile.c",
     "\tbool restate = lc->restated;   /* persona-mutant:export_form */",
     "\tbool restate = lc->added || (!k->attrs && (lc->sbc_on | lc->sbc_off));   /* MUTANT: the form from the masks */"),
    # (W1334 part M31 (2): this tool reading a held attribute as absent — the walk before the part; the export not writing
    # `unsupported`; the key blind to it)
    ("src-rt-held-as-absent", "tools/corpus/profile_rt.c",
     "\treturn lc && (lc->unsupported & b) != 0;   /* rt-mutant:held */\n",
     "\treturn false;   /* MUTANT: a held attribute read as absent (the walk before part M31) */\n"),
    ("src-export-no-unsupported", "src/omcid/omcid_profile.c",
     '\tx_attr_list(rb, "unsupported", lc->unsupported);   /* persona-mutant:export_unsupported */\n',
     "\t(void)0;   /* MUTANT: the export forgets unsupported */\n"),
    ("src-key-blind-unsupported", "src/omcid/omcid_profile.c",
     "\t\tk_u32(h, 'H', lc->unsupported);   /* persona-mutant:key_unsupported */\n",
     "\t\t(void)h;   /* MUTANT: the key blind to unsupported */\n"),
    # (W1334 part O6i: an owner's =absent laid as the record's lack — the Create's layout one short; its default taken out; the
    # refusal over a default back; THE LAYOUT SEAM — the row judged on the version in force at the resolve (160) instead of the
    # configuration's run, the export not naming the layout)
    ("src-absent-laid-absent", "src/omcid/omcid_persona.c",
     "\t\t\tomcid_library_attr_unsupported(lc, r->attr);   /* persona-mutant:attr_row_held */",
     "\t\t\tomcid_library_attr_absent(lc, r->attr);   /* MUTANT: the record's lack */"),
    ("src-absent-default-out", "src/omcid/omcid_persona.c",
     "\t\t\tomcid_library_attr_unsupported(lc, r->attr);   /* persona-mutant:attr_row_held */",
     "\t\t\tomcid_library_attr_unsupported(lc, r->attr), lc->def_mask &= (u16)~bit;   /* MUTANT: the default out */"),
    ("src-absent-refused-back", "src/omcid/omcid_persona.c",
     "\t\tif (!(lc->absent & bit))   /* persona-mutant:attr_row_already */",
     "\t\tif (lc->def_mask & bit)   /* MUTANT: the refusal back */\n\t\t\treturn OMCID_RW_UNREADABLE;\n"
     "\t\tif (!(lc->absent & bit))"),
    ("src-row-layout-in-force", "src/omcid/omcid_persona.c",
     "\t\t\t\t       p ? p->omcc_run : omcid_omcc_version());   /* persona-mutant:attr_layout_run */",
     "\t\t\t\t       omcid_omcc_version());   /* MUTANT: the version in force at the resolve */"),
    ("src-export-layout-unnamed", "src/omcid/omcid_profile.c",
     "\tif (nl > 1u)   /* persona-mutant:export_layout_named */",
     "\tif (0)   /* MUTANT: the layout not named */"),
)
# a source mutant whose catch is the TOOL'S OWN ERROR: every case it touches BROKEN with these words (profile_rt.c resolve_seen)
SRC_MUTANT_BROKEN = {"src-reader-refuses-section": "cannot read its section",
                     "src-rt-held-as-absent": "is not read held by this tool"}


def src_mutant_override(work, name, rel, old, new):
    """{repo-relative path: the mutated copy} of one source mutant; Broken when its text is not found exactly once"""
    text = open(os.path.join(TOP, rel)).read()
    if text.count(old) != 1:
        raise Broken("%s: its text is found %d time(s) in %s (re-aim it)" % (name, text.count(old), rel))
    d = os.path.join(work, "src_" + name)
    os.makedirs(d, exist_ok=True)
    out = os.path.join(d, os.path.basename(rel))
    with open(out, "w") as f:
        f.write(text.replace(old, new))
    return {rel: out}


class Stop:
    """W1334 RT2: THE EARLY STOP — a selftest run ends at the first case that DECIDES its line (gate(stop=…)); `hit` names that
    case. The verdict is a whole run's (a catch is a catch wherever it falls; a miss runs every case); the example is the first
    catching case of the order run (the gate's, or FIRST_CASES's cases first) — caught_by walks the failures in that order.
      adds        the first case that adds a difference to the clean run's (caught_by's own test) — and, on_broken, the first
                  BROKEN case (a data mutant's line fails on a BROKEN case: `got and not br` — decided there). A run that stops at a
                  catch does not run the cases after it, so a BROKEN case there is not seen: a data mutant's line says "no BROKEN
                  case before its catch", a whole run said "none at all"
      broken      the first case BROKEN with the given words (SRC_MUTANT_BROKEN: one is the catch)
      unapart     the first case the clean run counted apart that this run did not (count-not-applied)
    A mutant that is NOT caught still runs every case of its set (no case stops it); the selftest's control clause runs each stop
    with the inert mutant over a set holding its subject: NOT CAUGHT, every case run"""
    def __init__(self, kind, clean_bad=(), on_broken=True, words=None, names=()):
        self.kind, self.cb, self.on_broken, self.words, self.names = kind, dict(clean_bad), on_broken, words, set(names)
        self.hit = None

    def __call__(self, name, kind, what):
        if self.kind == "adds":
            got = (kind == "broken" and self.on_broken) or (kind == "bad" and (name not in self.cb or what != self.cb[name]))
        elif self.kind == "broken":
            got = kind == "broken" and self.words in what
        else:
            got = kind != "apart" and name in self.names
        if got:
            self.hit = name
        return got


INERT = "inert"   # W1334 RT2: the early stop's control — a mutant name no stage reacts to (the clean chain under a mutant's run)


def caught_by(clean_bad, mut_bad):
    """a mutant is caught when a case fails that the clean run passes, or a failing case fails otherwise -> (bool, example)"""
    cb = dict(clean_bad)
    for c, lines in mut_bad:
        if c not in cb:
            return True, "%s: %s" % (c, (lines or ["?"])[0][:100])
        if lines != cb[c]:
            new = [l for l in lines if l not in cb[c]]
            return True, "%s: %s" % (c, (new or lines or ["?"])[0][:100])
    return False, None


def twin_check(a, binary):
    """TWO MODELS ON ONE TABLE DOCUMENT (the ONT7-SFU pair's shape; the shipped library may hold none): a library copy with a
    twin of the first shipped table model's device and model, named apart, no match of its own — that device's :name case must
    be a fixpoint (its table edits drop the twin with the binary), and with the twin KEPT (the mutant sibling-kept) the case
    must fail or be BROKEN, never pass -> [(text, good)]"""
    lib = json.load(open(os.path.join(TOP, "build", "personas.json")))
    models = {m["id"]: m for m in lib.get("models", [])}
    dev = next((d for d in lib["devices"] if d.get("evidence") in ("model", "maker") and
                (models.get(d.get("model")) or {}).get("oem_tables")), None)
    if dev is None:
        return [("two models on one table document: BROKEN PROBE (no shipped device names a table document)", False)]
    twin_m = copy.deepcopy(models[dev["model"]])
    twin_m["id"] = ("twin_" + twin_m["id"])[:40]
    twin_d = {k: v for k, v in copy.deepcopy(dev).items() if k != "match"}
    twin_d["name"], twin_d["model"] = ("twin_" + dev["name"])[:24], twin_m["id"]
    lib["devices"].append(twin_d)
    lib["models"].append(twin_m)
    cr, s2 = stock2_dir()
    rk, out, _e = run(binary, ["olt-keys"], "olt-keys")
    olt = set(out.split())
    name = "device:%s:name" % dev["name"]
    cs = [c for c in cases(lib, s2, cr, name, set(profile_fields_src.switch_kinds())) if c[0] == name]
    if rk or not olt or len(cs) != 1:
        return [("two models on one table document: BROKEN PROBE (olt-keys rc %d, %d case(s) named %s)" % (rk, len(cs), name),
                 False)]
    res = []
    for mutant in (None, "sibling-kept"):
        try:
            good, lines = one_case(binary, os.path.join(a.work, "twin_" + (mutant or "clean")), name, lib, cs[0][1], cs[0][2],
                                   s2, olt, mutant)
            why = "fixpoint" if good else (lines or ["?"])[0][:120]
        except Broken as e:
            good, why = False, "BROKEN: %s" % str(e)[:120]
        res.append(("two models on one table document (%s beside %s), %s: %s" % (
            twin_d["name"], dev["name"], "the twin kept (mutant sibling-kept) must fail" if mutant else "a fixpoint", why),
            good if mutant is None else not good))
    return res


def onerun_pins(a, binary):
    """W1432 §3.3 — THE TWO RUNS PINNED: on the first shipped device (by name) whose model brings no table document and states
    no class entry of ONU-G (256), the owner's OMCC version 130 (G.984.4) and 162 (0xA2) by name: each a fixpoint under one run,
    and as imported the first costs no upload record, the second upload records of class 256 alone -> [(text, good)]"""
    lib = json.load(open(os.path.join(TOP, "build", "personas.json")))
    stk = {s["name"]: s for s in lib.get("families") or []}
    dev = next((d for d in sorted(lib_dist.views(lib), key=lambda v: v["name"]) if d.get("evidence") in ("model", "maker")
                and not d.get("oem_tables") and not any(c.get("class") == 256 for c in d.get("classes") or [])), None)
    if dev is None:
        return [("the two runs pinned: BROKEN PROBE (no shipped model without a table document and an ONU-G entry)", False)]
    pre = (stk.get(dev.get("family") or "") or {}).get("maker_codes") or []
    cr, s2 = stock2_dir()
    rk, out, _e = run(binary, ["olt-keys"], "olt-keys")
    olt = set(out.split())
    res = []
    for ver, what, want in (("130", "a G.984.4 run", lambda up: not up), ("162", "a run of 0xA2 on a model with no table",
                                                                        lambda up: set(up) == {256})):
        name = "onerun:%s@%s" % (ver, dev["name"])
        onu = dict({"nSerial": pre[0] + SN} if pre else {}, persona=dev["name"], omcc_version=ver)
        del COSTS[:]
        try:
            good, lines = one_case(binary, os.path.join(a.work, "pins"), name, lib, onu, {}, s2, olt)
            cost = COSTS[0][2] if COSTS else None
            why = ("a fixpoint" if good else "DIFFERS: " + "; ".join(lines[:2])) + (
                "; as imported %s" % cost_text(cost) if cost else "; NO COST LINE (not made under one run)")
        except (Broken, Apart) as e:
            good, cost, why = False, None, "BROKEN: %s" % str(e)[:120]
        res.append(("the two runs pinned, %s (%s, OMCC %s): %s" % (what, dev["name"], ver, why),
                    bool(rk == 0 and good and cost and want(cost["upload"]))))
    del COSTS[:]
    return res


def selftest(a):
    """the clean run, then every mutant: each must be caught (caught_by) — a clean run that already differs (a defect the gate
    found) does not hide a mutant: the mutant must ADD a difference. Each mutant's run stops at the case that decides it (Stop,
    W1334 RT2)"""
    res = []
    ok, bad, broken, n = gate(a, quiet=True)
    nhid = HIDDEN_RAN[0]   # (W1334 part O6i: the clean run's, read before any other gate() resets it)
    nlists = LAST_LISTS[0]
    clean_apart = [c for c, _w in APART]
    res.append(("the clean run: %d case(s), %d fixpoint, %d differ, %d BROKEN" % (n, ok, len(bad), len(broken)), not broken))
    for c, l in bad:
        print("  clean DIFFERS %s: %s" % (c, "; ".join(l[:2])))
    for c, w in broken[:6]:
        print("  clean BROKEN %s: %s" % (c, w))
    binary = os.path.join(a.work, "profile_rt")
    res += twin_check(a, binary)
    # W1334 §5.1 C7: the clean run ran corpus sessions, and with no corpus the cases hold none (the gate then says BROKEN)
    global TESTER_LOGS
    ran = LAST_CORPUS[0]
    keep, TESTER_LOGS = TESTER_LOGS, os.path.join(a.work, "no_tester_logs")
    try:
        cr0, s20 = stock2_dir()
        none = sum(1 for c in cases(json.load(open(os.path.join(TOP, "build", "personas.json"))), s20, cr0)
                   if c[0].startswith("corpus:"))
    finally:
        TESTER_LOGS = keep
    res.append(("the clean run named its corpus sessions (%d) and a tree with no corpus holds none (%d): BROKEN unless "
                "--no-corpus" % (ran, none), ran > 0 and none == 0))
    # W1334 part O6d: THE COUNTING — the synthetic library holds every cell of the product (a cell it does not hold either is
    # this failure), the clean run counted cases apart, and a not-applied row counted as a case is caught
    lib0 = json.load(open(os.path.join(TOP, "build", "personas.json")))
    cr0, s20 = stock2_dir()
    _sc = grammar_cases(binary, os.path.join(a.work, "grammar_synth"), lib0, s20, [], lambda d: {}, only_synthetic=True)
    res.append(("the synthetic library holds every cell of the product (%d not held: %s)" % (
        len(GRAMMAR_NOT_HELD), ", ".join(cell_name(c) for c in GRAMMAR_NOT_HELD[:4]) or "none"), not GRAMMAR_NOT_HELD))
    napart = len(clean_apart)   # (the clean run's, above: twin_check and the corpus check count none)
    res.append(("the clean run counted %d grammar case(s) apart (rows not applied: no case)" % napart, napart > 0))
    # W1334 RT2: THE CORPUS'S LIST VALUES — a `uci show` list is the unit's items; printed as ONE option it is a line libuci
    # refuses whole, and a value this tool cannot write as one UCI value is BROKEN (uci_one), never a configuration no unit holds
    def written(v):
        try:
            return uci_text({"onu": ("gpon", {"k": v})}).count("\tlist k ")
        except Broken:
            return None
    cr0, _s = stock2_dir()
    two, one = cr0.uci_show_value("x' 'y"), cr0.uci_show_value("it'\\''s")
    res.append(("the corpus's list values: a `uci show` list is its items (%s), written as %s list line(s); the printed line as one "
                "value %s; a quote inside one value stays one value (%s) — %d corpus session(s) hold a list option" % (
                    two, written(two), "BROKEN" if written("x' 'y") is None else "WRITTEN", "one" if one == "it'\\''s" else one,
                    nlists), two == ["x", "y"] and written(two) == 2 and written("x' 'y") is None and one == "it'\\''s"))
    stops = []   # (mutant, cases run, cases of its set) — the early stop's count, printed by its control clause
    a_only, a.only = a.only, "grammar:"
    st = Stop("unapart", names=clean_apart)
    _ok, b2, _br, _n = gate(a, binary=binary, mutant="count-not-applied", quiet=True, stop=st)
    stops.append(("count-not-applied", RAN[0], _n))
    a.only = a_only
    res.append(("mutant count-not-applied (a not-applied row counted as a case) caught%s" % (
        (": %s no longer apart" % st.hit) if st.hit else ": NOT CAUGHT"), st.hit is not None))
    res += onerun_pins(a, binary)
    # W1334 part M31 (2): THE HELD DIMENSION reads every cell it plants held (the clean run's cases)
    # W1334 part O6i: THE HIDDEN CHECK measured (the clean run compared some case with the model by name)
    res.append(("the hidden check ran: %d case(s) whose rows are =absent alone compared with the model by name" % nhid, nhid > 0))
    res.append(("the held dimension reads every planted cell held (%d read of %d planted; not read: %s)" % (
        len(HELD_REACHED), len(HELD_FORMS) * len(HELD_VALUES) * len(HELD_CREATE) * len(HELD_PLANTS),
        ", ".join(n for n, _w in HELD_UNREAD[:3]) or "none"),
        not HELD_UNREAD and len(HELD_REACHED) == len(HELD_FORMS) * len(HELD_VALUES) * len(HELD_CREATE) * len(HELD_PLANTS)))
    for mname in DATA_MUTANTS:
        a_only, a_skip = a.only, getattr(a, "skip", None)
        if mname.startswith("onerun-"):
            a.only = ONERUN_MUTANT_ONLY
        if mname in HELD_MUTANTS:
            a.only = HELD_ONLY
        else:
            a.skip = HELD_ONLY
        _ok, b, br, _n = gate(a, binary=binary, mutant=mname, quiet=True, stop=Stop("adds", bad), first=FIRST_CASES.get(mname))
        stops.append((mname, RAN[0], _n))
        a.only, a.skip = a_only, a_skip
        got, ex = caught_by(bad, b)
        res.append(("mutant %s caught%s" % (mname, (" (%s)" % ex) if got else ": NOT CAUGHT"), got and not br))
    for mname, rel, old, new in SRC_MUTANTS:
        try:
            ov = src_mutant_override(a.work, mname, rel, old, new)
            mb = build(os.path.join(a.work, "profile_rt_" + mname), src_override=ov)
        except Broken as e:
            res.append(("mutant %s: BROKEN PROBE %s" % (mname, e), False))
            continue
        a_only, a_skip = a.only, getattr(a, "skip", None)
        if mname in HELD_MUTANTS:
            a.only = HELD_ONLY
        else:
            a.skip = HELD_ONLY
        st = Stop("broken", words=SRC_MUTANT_BROKEN[mname]) if mname in SRC_MUTANT_BROKEN else Stop("adds", bad, on_broken=False)
        _ok, b, br, _n = gate(a, binary=mb, mutant=None, quiet=True, stop=st, first=FIRST_CASES.get(mname))
        stops.append((mname, RAN[0], _n))
        a.only, a.skip = a_only, a_skip
        if mname in SRC_MUTANT_BROKEN:
            res.append(("mutant %s caught%s" % (mname, (": %s BROKEN with the tool's own words" % st.hit) if st.hit else
                                                ": NOT CAUGHT"), st.hit is not None))
            continue
        got, ex = caught_by(bad, b)
        res.append(("mutant %s caught%s" % (mname, (" (%s)" % ex) if got else ": NOT CAUGHT"), got))
    # W1334 RT2: THE EARLY STOP'S CONTROLS — each stop run with the INERT mutant (no stage reacts to it) over a set of cases holding
    # its subject (stack:… — custom profiles, the source mutant's BROKEN subject — taken in a FIRST_CASES-like order; the clean
    # run's first case counted apart): each must read NOT CAUGHT having run EVERY case of its set (an early stop that turned a miss
    # into a catch, or ended a miss's run, or an order that lost a case, fails here)
    ctl, cgood = [], True
    a_only, a_skip = a.only, getattr(a, "skip", None)
    a.skip = HELD_ONLY
    for what, only, st in (("adds", "stack:", Stop("adds", bad)),
                           ("broken", "stack:", Stop("broken", words=SRC_MUTANT_BROKEN["src-reader-refuses-section"])),
                           ("unapart", clean_apart[0] if clean_apart else "grammar:", Stop("unapart", names=clean_apart))):
        a.only = only
        # (the order too: `first` names part of the set — a reorder that lost a case would run fewer than the set holds)
        _ok, b, br, cn = gate(a, binary=binary, mutant=INERT, quiet=True, stop=st, first="+family." if only == "stack:" else None)
        got = caught_by(bad, b)[0] or st.hit is not None
        ctl.append("%s %s %d of %d run" % (what, "CAUGHT" if got else "not caught", RAN[0], cn))
        cgood = cgood and not got and not br and cn > 0 and RAN[0] == cn
    a.only, a.skip = a_only, a_skip
    res.append(("the early stop: %d mutant run(s), %d of %d case(s) run; its controls (the inert mutant through each stop): %s" % (
        len(stops), sum(r for _m, r, _n in stops), sum(x for _m, _r, x in stops), "; ".join(ctl)), cgood))
    for what, good in res:
        print("  %-4s %s" % ("FAIL" if not good else "ok", what))
    nbad = sum(1 for _w, g in res if not g)
    print("profile_roundtrip selftest: %d passed, %d failed" % (len(res) - nbad, nbad))
    return 0 if not nbad else 1


# ------------------------------------------------------------------------------------------------------------ the corpus half
def corpus(a):
    """T1's corpus half: root A = the corpus gate's replay, root B = the same session through the import"""
    cr, s2 = stock2_dir()
    cg = _load("corpus_gate_rt", os.path.join(HERE, "corpus_gate.py"))
    lib_path = os.path.join(TOP, "build", "personas.json")
    if not os.path.isfile(lib_path):
        raise Broken("%s is not built (make -C omci-utils-ng library)" % lib_path)
    library = json.load(open(lib_path))
    os.makedirs(a.out, exist_ok=True)
    binary = a.bin or build(os.path.join(a.out, "profile_rt"))
    _rc, out, _e = run(binary, ["olt-keys"], "olt-keys")
    olt = set(out.split())
    trees = a.trees
    if not os.path.isfile(os.path.join(trees, "head", "vh_host")):
        raise Broken("--trees %s holds no prepared head tree (corpus_run.py prepare --labels head)" % trees)
    # per session: A's resolve at resolve level (the same configuration the runner replays) to learn the device in force
    base_onu = cr.uci_section(open(os.path.join(s2, "etc/config/gpon")).read(), "onu")
    reads = cr.omcid_reads(os.path.join(trees, "head"))
    inv = {i["session"]: i for i in cr.inventory(os.path.join(REPO, "port_scoping", "tester_logs"), [])}
    goldens = {os.path.splitext(os.path.basename(p))[0] for p in glob.glob(os.path.join(HERE, "goldens", "*.json"))}
    plan_rows, chosen = [], {}
    for s in sorted(inv):
        if a.sessions and s not in a.sessions:
            continue
        if not a.sessions and cr.safe(s) not in goldens:
            continue
        info = inv[s]
        uci, _r, _rec = cr.config_of(info, "recorded", (), (), None, reads)
        try:
            s_uci, s_env = cr.serial_fixture(info.get("serial"))
        except cr.Broken:
            continue
        if "nSerial" in uci:
            s_uci = {}
        onu = dict(base_onu)
        onu.update(uci)
        onu.update(s_uci)
        wd = os.path.join(a.out, "resolve", cr.safe(s))
        ra = make_root(os.path.join(wd, "A"), library, onu, s_env, s2)
        pa = resolve(binary, ra).get("persona") or {}
        key = ("device", pa.get("name")) if pa.get("name") else ("stack", (pa.get("family") or {}).get("name"))
        if a.sessions or key not in chosen:
            chosen[key] = s
            plan_rows.append((s, info, uci, onu, s_env, ra, pa))
    results = []
    for s, info, uci, onu, env, ra, pa in plan_rows:
        wd = os.path.join(a.out, "resolve", cr.safe(s))
        da = resolve(binary, ra)
        if da.get("export") is None:
            results.append((s, "BROKEN", ["A's profile cannot be exported: %s" % da.get("export_why")]))
            continue
        ans = os.path.join(wd, "answer.json")
        json.dump(da["export"], open(ans, "w"))
        rc, text, err = run(binary, ["write", "--answer", ans], "write")
        ef = os.path.join(wd, "export.ontprofile.json")
        open(ef, "w").write(text)
        inst = os.path.join(wd, "inst")
        os.makedirs(inst, exist_ok=True)
        rc2, out2, err2 = run(binary, ["install", "--file", ef, "--dir", inst], "install")
        if rc or rc2:
            results.append((s, "BROKEN", ["writer / installer refused: %s %s" % (err, err2)]))
            continue
        xname = json.loads(out2)["name"]
        lib_b = copy.deepcopy(library)
        if pa.get("name"):
            drop_device(lib_b, pa["name"])
        lib_b_path = os.path.join(wd, "personas_b.json")
        json.dump(lib_b, open(lib_b_path, "w"))
        onu_b = {k: v for k, v in onu.items() if "gpon.onu." + k not in olt}
        rb = make_root(os.path.join(wd, "B"), lib_b, onu_b, env, s2)
        for f in glob.glob(os.path.join(inst, xname + ".*")):
            shutil.copyfile(f, os.path.join(rb, "etc/omci-ng/models", os.path.basename(f)))
        rc, out, err = run(binary, ["plan", "--root", rb, "--file", ef], "plan")
        if rc:
            results.append((s, "BROKEN", ["the plan refuses: %s" % err]))
            continue
        changes = [l for l in out.splitlines() if l.strip()]
        onu_b = apply_changes(onu_b, changes)
        unset = sorted(k for k in onu if k not in onu_b)
        sets = ["%s=%s" % (k, v) for k, v in sorted(onu_b.items()) if onu.get(k) != v]
        locs = sorted(glob.glob(os.path.join(inst, xname + ".*")))
        common = [sys.executable, "-I", os.path.join(HERE, "corpus_run.py"), "run", "--trees", trees, "--image", "head",
                  "--repo", REPO, "--jobs", "1", s]
        # UNDER ONE RUN (W1334 part O6e (2)): where A's row omcc is in force from the unit, B's omcid is started with A's version
        # on its command line (corpus_run --omcc-run: `-o N`), never as an option of B's configuration
        one = one_run(da.get("persona") or {})
        for side, extra in (("A", []), ("B", sum((["--unset", k] for k in unset), []) + sum((["--set", x] for x in sets), []) +
                                         ["--library", lib_b_path] + sum((["--local-profile", x] for x in locs), []) +
                                         (["--omcc-run", one] if one else []))):
            od = os.path.join(a.out, "run_" + side)
            lg = os.path.join(a.out, "run_%s_%s.log" % (side, cr.safe(s)))
            with open(lg, "w") as f:
                subprocess.run(common + ["--out", od] + extra, stdout=f, stderr=subprocess.STDOUT)
        try:
            ra_, ax_a, rows_a, up_a = cg.build_view(os.path.join(a.out, "run_A"), s)
            rb_, ax_b, rows_b, up_b = cg.build_view(os.path.join(a.out, "run_B"), s)
        except (OSError, ValueError, KeyError) as e:
            results.append((s, "BROKEN", ["a side did not run: %s" % e]))
            continue
        lines = []
        pb = rb_.get("persona") or {}
        if pb.get("name") != xname:
            lines.append("B's replay ran base %s, not %s" % (pb.get("name"), xname))
        for ax in sorted(ax_a):
            if ax_a[ax] != ax_b[ax]:
                lines += ["%s: %s" % (ax, x) for x in cr.field_diff(ax_a[ax], ax_b[ax])[:4]]
        ra2 = [r[1:] for r in rows_a]
        rb2 = [r[1:] for r in rows_b]
        if ra2 != rb2:
            nd = sum(1 for x, y in zip(ra2, rb2) if x != y) + abs(len(ra2) - len(rb2))
            lines.append("answers: %d frame(s) differ (of %d / %d)" % (nd, len(ra2), len(rb2)))
        if up_a != up_b:
            lines.append("upload: only A %s, only B %s" % (sorted(up_a - up_b)[:6], sorted(up_b - up_a)[:6]))
        results.append((s, "SAME" if not lines else "DIFFERS", ["base %s -> %s, stack %s%s" % (
            pa.get("name") or "-", xname, (pa.get("family") or {}).get("name") or "-",
            (", B under A's run (OMCC %s)" % one) if one else "")] + lines))
    worst = 0
    for s, c, lines in results:
        print("%-46s %s" % (s, c))
        for l in lines[:10]:
            print("      %s" % l)
        worst = max(worst, {"SAME": 0, "DIFFERS": 1, "BROKEN": 2}[c])
    print("profile_roundtrip corpus: %d session(s): %s" % (len(results), ", ".join(
        "%s %d" % (c, sum(1 for r in results if r[1] == c)) for c in ("SAME", "DIFFERS", "BROKEN"))))
    json.dump([{"session": s, "class": c, "lines": l} for s, c, l in results], open(os.path.join(a.out, "corpus.json"), "w"),
              indent=1)
    return worst


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("cmd", nargs="?", choices=("gate", "corpus"), default="gate")
    ap.add_argument("sessions", nargs="*")
    ap.add_argument("--work", default=None)
    ap.add_argument("--bin", default=None, help="a built profile_rt (default: build one from this tree into --work)")
    ap.add_argument("--only", default=None, help="only the cases whose name holds this text")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--no-corpus", action="store_true", help="run the library cases alone (a tree without port_scoping/tester_logs)")
    ap.add_argument("--trees", default=None)
    ap.add_argument("--out", default=None)
    ap.add_argument("-v", "--verbose", action="store_true")
    ap.add_argument("--declare", default=None, metavar="CASE", help="THE LEDGER: run CASE alone and write its difference's kind as "
                    "a row (it must differ in the MIB alone) — with --task N and --why TEXT")
    ap.add_argument("--task", type=int, default=None)
    ap.add_argument("--why", default=None)
    ap.add_argument("--retire", default=None, metavar="CASE", help="THE LEDGER: run CASE alone and remove its row (it must be a "
                    "fixpoint now, or no longer made)")
    ap.add_argument("--ledger-selftest", action="store_true", help="the ledger's judge and kind reader on known answers")

    def usage_error(msg):
        ap.print_usage(sys.stderr)
        print("profile_roundtrip: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    a = ap.parse_intermixed_args(argv)
    tmp = None
    if not a.work:
        tmp = a.work = tempfile.mkdtemp(prefix="profile_rt_")
    a.work = os.path.abspath(a.work)
    os.makedirs(a.work, exist_ok=True)
    try:
        if a.list:
            cr, s2 = stock2_dir()
            binary = a.bin or build(os.path.join(a.work, "profile_rt"))
            for c in cases(json.load(open(os.path.join(TOP, "build", "personas.json"))), s2, cr, a.only,
                           set(profile_fields_src.switch_kinds()), binary, os.path.join(a.work, "grammar")):
                print(c[0])
            print_product()
            return 0
        if a.ledger_selftest:
            ledger_selftest()
            print("profile_roundtrip: the ledger's selftest: PASS (declared / another difference / a fixpoint / the kind reader)")
            return 0
        if a.declare or a.retire:
            return ledger_write(a)
        if a.selftest:
            return selftest(a)
        if a.cmd == "corpus":
            if not a.trees or not a.out:
                usage_error("corpus needs --trees T and --out DIR")
            a.trees, a.out = os.path.abspath(a.trees), os.path.abspath(a.out)
            return corpus(a)
        if a.sessions:
            usage_error("sessions are the corpus half's (profile_roundtrip.py corpus …)")
        ok, bad, broken, n = gate(a)
        nc = LAST_CORPUS[0]
        print_product()
        print("profile_roundtrip hidden: %d case(s) whose rows are =absent alone run as the model by name (W1334 part O6i)" %
              HIDDEN_RAN[0])
        print("profile_roundtrip: %d case(s): %d fixpoint, %d differ, %d declared%s, %d BROKEN, %d counted apart — %d library case(s), "
              "%d corpus session(s); %d custom profile(s) read; %d fixpoint(s) with a stored-only difference of a declared kind; %d "
              "row(s) of hand cases not applied; %s" % (n, ok, len(bad), len(DECLARED), declared_debt(), len(broken), len(APART),
                                                        n - nc, nc, PROFILES_READ[0], STORED_SEEN[0], len(NOT_APPLIED),
                                                        costs_summary()))
        if not nc and not a.no_corpus:
            # W1334 §5.1 C7 (W1343 N6): an instrument that skips silently passes a tree without the corpus
            print("profile_roundtrip: BROKEN PROBE: the corpus cases did not run (%s absent or holding no session; "
                  "--no-corpus runs the library cases alone)" % os.path.relpath(TESTER_LOGS, REPO))
            return 2
        return 2 if broken else 1 if bad else 0
    except Broken as e:
        print("profile_roundtrip: BROKEN PROBE: %s" % e)
        return 2
    finally:
        if tmp and not a.verbose:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
