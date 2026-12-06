#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""suite_stamp.py — has every ROW of a test suite passed for exactly the inputs it reads? (#512, 2026-10-01; per row since W912)

    suite_stamp.py [--suite S] [--stamps DIR] check [--explain]   rc 0 every row has a passing run for its current inputs · 1 a row
                                                 has none (named, with the first input that changed) · 3 DIRTY. --explain on a
                                                 make suite also fingerprints every goal's recipe and names each that cannot be
    suite_stamp.py [--suite S] recipes           a make suite: can every goal's recipe be fingerprinted (`make -j1 -n -B`, in
                                                 parallel)? rc 0 · 1 a goal cannot (named, with why: `run` would refuse) · 2 BROKEN
                                                 PROBE (its rows) — bless_preflight's suite.recipes; a cmds suite: rc 0, nothing to do
    suite_stamp.py [--suite S] [--stamps DIR] run [--all] [--rows NAME[,NAME…]]
                                                 check; run ONLY the rows without a valid stamp (--all: every row; --rows: only
                                                 those named — THE way to run a suite row, at merge time too: it stamps, so the
                                                 bless does not run it again), each under the input recorder (fsrec when healthy,
                                                 else strace); stamp each row that passed · rc 0 every row passed (stamped
                                                 or unchanged) · 5 a row FAILED (its rc) · 3 DIRTY / REFUSED recorder / REFUSED
                                                 recipe (a make goal to run whose recipe cannot be fingerprinted) · 2 a --rows
                                                 name is not a row / BROKEN PROBE (the recorder did not start) · 8 NOT PASSED, NOT
                                                 FAILED: every row that did not pass ended rc 75 (W837: a timing row the host
                                                 starved — tools/host_starve.py), no stamp for them; re-run on a quieter host
    suite_stamp.py [--suite S] [--stamps DIR] cost [--budget]   the suite's cost on record (every row's last stamp): critical
                                                 path, five heaviest rows · rc 0 · 4 (--budget) over BUDGET_S · 2 BROKEN PROBE
    suite_stamp.py [--suite S] [--stamps DIR] forget-since EPOCH   delete the row stamps written at or after EPOCH (rc 0)
    suite_stamp.py [--suite S] rows              the suite's rows, one per line (name<TAB>command or goal)
    suite_stamp.py waived [--manifest FILE]      the waiver in force ($SUITE_WAIVE, below), validated against every suite's rows:
                                                 rc 0 prints `waived=<suite:row,...> why=<text>` (nothing when none; --manifest:
                                                 also replaces FILE's waived= line with it) · 3 REFUSED (FILE untouched)
    suite_stamp.py targets [--explain]           EVERY omci-utils-ng test target runs somewhere: rc 0 · 1 a target is in no suite
                                                 (named) or an exemption is stale · 2 BROKEN PROBE (make's database)
    suite_stamp.py --list                        the suites
    suite_stamp.py --selftest
S = omci-utils-ng (default; the goals of `make test-behaviour`) · omci-utils-ng-mutants (`make test-mutants`'s: the mutation rows
  that gate a release, TASKS #834 BL9) · luci (port_scoping/suites/luci.tsv) · luci-mutants (port_scoping/suites/luci_mutants.tsv:
  the LuCI tools' mutation rows that gate a release) · omci-utils-ng-mutants-on-demand (`make test-mutants-on-demand`'s) and
  luci-mutants-on-demand (port_scoping/suites/luci_mutants_on_demand.tsv): the other mutation rows — run by hand, stamped, asked
  for by nothing.
--stamps DIR  the stamp store (default omci-utils-ng/build/scratch/.suite_pass/; SUITE_STAMP_STORE too). With it, a DIRTY tree may
              be run and stamped — the store is an experiment's, never the bless's.

WHY. The bless built omci-utils-ng (from git HEAD) and luci-app-gpon without their test suites having run, and the suites rotted
(TASKS #512, LESSONS F.60). The stamp makes "it passed for THESE inputs" a fact: bless.sh runs the two behaviour suites when a row
is not stamped (`run`, through suite_run_guarded.sh) and build_verify's gate 2iz refuses an image whose behaviour suites are not
stamped; the two mutation suites run apart (./mutants.sh), and the release record waits for their stamps (release_record.py).
PER ROW, ON THE INPUTS IT READS (W912, F-SUITEKEY, 2026-10-25). Until W912 each suite had ONE key over coarse input groups (the whole
omci-utils-ng tree, the whole rootfs, the whole luci-app-gpon package), so an omcid-only commit re-ran all 32 LuCI rows (~58 CPU-min)
and a LuCI JS edit all 93 omci-utils-ng targets. Now every row runs under an input RECORDER and its stamp holds the fingerprint of
every path its process tree read, stat'ed, listed, looked up or executed: a later check re-fingerprints them, and only a row whose
inputs moved runs again.
THE RECORDER (W1167, the user's decision of 2026-11-08, W1166 §4): fsrec — the eBPF recorder (port_scoping/fsrec/, installed once by
port_scoping/scripts/fsrec_install.sh, driven by port_scoping/scripts/fsrec.py) — whenever it is installed and healthy
(recorder_choice: root-owned, `sudo -n fsrec --check`, a delegated cgroup scope), else strace (file syscalls only, seccomp-bpf — the
recorder of port_scoping/scripts/bvj_cache.py, the gate pool's cache). $SUITE_STAMP_RECORDER=strace forces strace; =fsrec makes an
unusable fsrec a REFUSAL (rc 3), never a silent strace run. The recorder is started by `fsrec.py launch`, outside any sandbox —
suite_run_guarded.sh puts it outside host_guard (whose bwrap maps only the user: sudo cannot gain root inside) and hands its pipe in;
with no launch above, run_rows wraps suite_profile in one itself. Its delegated cgroup scope holds each traced recipe line in its own
cgroup, suite_profile's session adopts the pipe, and the kernel names every path (a dirfd's and the cwd's walk to the
process root); the events go through the SAME bvj_cache.analyse() as strace's, so every rule below holds for both. Nothing is
ptraced, so the run IS the verdict — the untraced re-run, the leak-detection pass and the RAM retry below exist only under strace. A
line whose record is incomplete (a loss, a setuid process, a process that left its cgroup, a path the kernel could not read) or a
recorder session that did not end whole (fsrec.status) stamps nothing. strace and its passes are removed once recorder_equiv.py has
proven fsrec equal on the current suites and the orchestrator says so (one way).
A PATH IS THE KERNEL'S OWN COPY (W1287, TASKS #777 R5 / #773): fsrec records the name the kernel copied (its struct filename), so a
page of the process that was reclaimed no longer matters (W1266's load case — until W1287 a row that hit it ran once more, alone;
that re-run is gone with its cause), and a call whose path the kernel could not copy (EFAULT) is recorded as such and observes no
file. A record still incomplete (a call that succeeded with no kernel name seen: a copy path fsrec's hooks do not cover on this
kernel) is the same on every run: not stamped, and not run again.
COST (W1166 E): a stamp carries its row's wall, CPU, span and critical path ("cp": the longest chain of the targets that ran, through
make's prerequisites) and its recorder; `run` prints the run's span, critical path and five heaviest rows; `cost` the same from the
stamps; `cost --budget` exits 4 over BUDGET_S (bless_preflight's suite_cost WARN) — rows last run under strace carry the traced wall
and are reported apart, never held against the budget.
  · cmds suites (luci, luci-mutants): a row = one list line (name + command); its inputs = its command's process tree.
  · make suites (omci-utils-ng, -mutants): a row = one goal of BEHAVIOUR_TESTS / MUTANT_TESTS (read from make, print-vars); its
    inputs = the traced recipe lines of every target in the goal's make closure that ran, PLUS every FILE in that closure (make's
    own database: sources and build outputs, by content — a source edit is seen even when its build output was up to date and no
    recipe ran), PLUS the goal's expanded recipes (`make -j1 -n -B <goal>`: make itself is not traced, so a recipe's text and the
    variables it uses are an input this way — another tool.mk's edit leaves the goal alone). A goal whose recipe cannot be
    fingerprinted (`make -n` fails, or does not return in RECIPE_TIMEOUT_S: a line in its closure that names $(MAKE) or starts with
    + is RUN under -n, and if it is not a recursive make it runs whole — r684's test-profile-mutants handed $(MAKE) to its Python
    driver, which ran every mutant under the fingerprint) could never be stamped: `run` REFUSES the suite before any row runs (rc 3,
    the goal and why named), `check --explain` says it on the goal's row, and `recipes` asks only that (bless_preflight). The
    fingerprint's `make` runs in its own session, killed whole on the timeout.
  · NOT inputs: /proc /sys /dev /run, /tmp (and a host /etc link into one of them: /etc/resolv.conf), ~/.cache, the browser's profile and the desktop's dconf store (~/.config/dconf), the
    paths host_guard.sh replaces with a stub (reboot / systemctl …), an image's etc/mtab, every work directory under
    omci-utils-ng/build/scratch except the pinned references n2ref / lhref / rtlast (status_json.<pid>, ref_src/<rev>/, each
    sandbox's tree), Python's bytecode cache (a `__pycache__` directory and what is in it — validated against its source, which is
    an input; a sourceless foo.pyc outside one IS a module and an input, W1276), the run's own output dir, the stamp store, and every path the row itself created. A path read
    INSIDE a sandbox is recorded at its in-box name: every absolute path is also taken under each box root (the staging rootfs,
    stock2's) where it exists. An input that changed WHILE the suite ran, written by nothing the suite traced, is not stamped (the
    row ran against bytes it no longer has) — a regular file whose ctime moved but whose mtime did not was linked, not rewritten,
    and counts as unchanged. Times are the mid-run test, with three inputs also read BEFORE the run (the residual, accepted: a
    change undone while the rows ran): the tree's index — moved times AND other entries (a `git status` rewrite is not a change);
    the git CONFIG by its bytes and every RESOLUTION the stamps list by its result, both decided by the snapshot alone — the same
    is unchanged whatever the times say, a difference is a change even with no time moved (a retargeted link component) (W1330:
    git rewrites the common dir's config whole on every branch deletion — an agent worktree's cleanup during r683's bless
    unstamped five rows; a resolve's times include its parent directory's, which move with any entry made in it — the suite's own
    untraced leak-detection pass made a temp file in omci-utils-ng/build and four rows resolving build/oem_tables went unstamped).
  · FINGERPRINTS (r662, W1143 — a key moves only when what the row saw can have moved): an OPENED file is keyed by its sha256
    (bvj_cache); a STAT'ed regular file by "regc:" size + mtime + mode + sha256 — unchanged while size, mode and mtime are (the stat
    is the fast pre-check, the old key's own rule), and when only the mtime moved, unchanged if the bytes are the same (r678: a rootfs
    re-install wrote identical files and rows re-ran on `stat …/root-lantiq/usr/bin/cmp changed`; a branch deletion rewrote an
    unchanged .git/config); never ctime or inode (the image boxes hard-link the staging rootfs, which moves its ctimes). Under the
    system prefixes (/usr /lib /etc /bin /sbin /opt) a file, opened or stat'ed, is keyed by size + mtime + mode (a package upgrade
    moves them; a PATH search stats dozens of binaries per row). A version-control INDEX (…/.git/index, …/.git/worktrees/<w>/index)
    is keyed by its ENTRIES — path, mode, object id, stage, flags — and its non-cache extensions (git_index_fp): every `git status`
    rewrites the index's stat cache, which changes no answer git gives; one it cannot parse (a split index) by its bytes. The only
    reader of an index in the suites is `check` (spdx_check's `git ls-files`, traced); .git/config, HEAD, packed-refs and refs stay
    inputs by content — git's answers depend on them. A stamp written before W1143 keeps its old key form until its row runs again.
    This tool's own `git status` runs with GIT_OPTIONAL_LOCKS=0, so it never rewrites the index it may be judging.
  · THE INPUT MODEL (W1276): an input is keyed by the part of its content that can change the row's verdict — one rule, applied per
    format, never a list of paths. A LOOKUP TABLE (a file whose only use is "name -> where": glibc's ld.so.cache, recognised by its
    magic, not its path) is keyed "ldc1:<sha256 of its entries for the names the row resolved>:<the names>" (kind `table`): the
    names are every input's shared-object basename plus every key whose entry leads to a path the row opened. Sound because what an
    entry leads to is itself opened by path and keyed on its own; a library appearing that the loader would now prefer for a name
    the row resolved adds an entry for THAT name, which moves the key — so the cache is restricted, never dropped (the selftest's
    mutant: dropping it lets that case through). A table rewritten WHILE the suite ran is stamped when the row's restricted key is the
    same in the table read before the run (table_snapshot: the tables the suite's stamps list) and after it — its writer replaces
    it whole (ldconfig renames), so the row read one of the two. r682 (DATA): libalpm runs ldconfig after EVERY pacman transaction;
    three installs (net-tools, clevis + jose, partclone + ntfs-3g + nilfs-utils) re-ran every row of all four suites (one mid-run),
    and the keys those packages added (libjose, libnilfs, libnilfsgc, libntfs-3g) are resolved by 0 of the 242 stored rows. A table
    this tool cannot parse keeps its plain key. A LISTING (kind listdir) is keyed "lsx2:" by the SET of its entries and their types WITHOUT the
    entries the model already says are not inputs (ignored_input — `__pycache__`, a run's scratch, a stub): a listing is an input
    because a new entry can shadow an import or change what a lister finds, and a non-input's presence is neither (r682: a hand-run
    repo-root tool made /repo/__pycache__ and every row listing the repo root re-ran). A stamp written before W1276 keeps its old
    key form until its row runs again (its ld.so.cache by size + mtime, its listings by every name).
  · HOST FILES (W1276): a stale input outside the repository is said in plain words — `a host file changed: <path> (<kind>)` in the
    row's reason (`check --explain`, `NOT STAMPED … a host file changed while the suite ran …`) and at the head of the summary line,
    the one line the bless prints (`… for their current inputs — a host file changed: <path> (N row(s)): …`). A recipe's text
    reads status_json.<pid> as one token; a process inside an image box (pivot_root) reaching a path through a directory fd, an
    fchdir / getdents64 fd or a cwd strace cannot name is skipped and counted (its reads are of the box's copy, which the row's
    traced process made).
  · STRACE ONLY: a row that FAILS under tracing is re-run untraced and that run is the verdict (tracing never manufactures a result). A row that
    passes untraced is traced ONCE MORE with its trace in RAM (TRACE_RETRY_ROOT = /dev/shm, W1143 + W1144: a traced timing row
    stalls when strace blocks on its own writes to a disk trace under fsync load — W1144's lv_latency failed 3/3 on ext4, passed 3/3
    on tmpfs), when twice its first trace fits min(RETRY_MAX_MB, the tmpfs's free space, MemAvailable − PARSE_RESERVE_MB); a pass
    there is stamped from that trace merged with the first (more inputs, never fewer). The rest of a run's traces is written to
    DISK (a mutants run writes 5-35 GB, one row's single line 3.1 GB, on a 22 GB machine with 7-10 GB available) and parsed as each
    line finishes (STREAM PARSE below). A row that passes only untraced
    is reported, not stamped, and its disk-traced run's logs are kept and named. A trace that cannot be parsed is reported and the row is not stamped (it runs
    again next time) — never guessed.
TRACES (W1052, 2026-11-02): a full mutants run writes ~20 GB of strace output. Each target's traces are parsed ONCE, as a stream
(bvj_cache.parse_trace: a time-ordered merge of the per-process files, line by line — the old whole-trace list reached 8.5 GB of RAM
and the low-memory reaper killed the stamping), and deleted as soon as they are read; a `finally` deletes the rest whatever ends the
run (a failing row keeps its logs, never its traces). A run killed outright leaves them: its work dir's `owner` file (pid + start
time) lets the next `run` delete the trace/ of every suite_*.* work dir whose owner is gone.
PARSE POOL (W1143): r678's stamping parsed 5-7 GB of traces on ONE core — 25+ min after the omci-utils-ng rows, over an hour after
the mutants rows, the machine otherwise idle. The rows are over by then, so the traces are parsed by a pool of worker processes, one
recipe line per unit, largest first (parse_traces): min(16, the CPUs this process may run on, (MemAvailable − PARSE_RESERVE_MB) /
PARSE_MB, the number of units) — bv_jobs.sh's rule; SUITE_STAMP_PARSE_JOBS=N overrides it (1 = the serial parse, in this process).
The result is the serial parse's exactly (a target's inputs in line order, the written set the union; selftest). A worker that dies
breaks the pool: the failed units go round again, then each alone, so only a unit that kills its own worker ends BROKEN — its
target's rows are not stamped, a trace is never dropped; the parent deletes each line's trace once it holds the result. Then each
(kind, path) — not an input / changed mid-run / its fingerprint — is decided ONCE for every row that lists it (the mutants goals
share their compile targets' closure), and each target's sanitiser scan runs once. bvj_cache's argument tokenizer takes runs of plain
characters in one step (5.8x on 1.9M real trace lines, the same answers). One line reports the phase: `stamping N s — sanitiser scan,
trace parse (units, GB, workers), inputs judged and fingerprinted; parsed while the rows ran: units, GB, workers, the drain`.
STREAM PARSE (W1161, TASKS #723): until W1161 every trace waited on disk for the end of the run (r678's zip: 35 GB for the mutants
suite) and its parse was the stamping's tail. A traced line's trace is complete when its strace exits; suite_profile's wrap.sh then
writes <line>/done, and StreamParse (a thread of `run`) hands each finished line to STREAM_JOBS (2; SUITE_STAMP_STREAM_JOBS=N, 0 =
off, bounded by MemAvailable like the pool) SCHED_IDLE workers — CPU time the rows do not want, never theirs — which run the same
_parse_unit plus the line's size and its sanitiser grep; the parent keeps the result and deletes the line's trace at once. When the
rows end the stream finishes the lines it holds and parse_traces parses what is left, with the streamed results merged in their line
order (`pre`). The stamp is the post-run parse's exactly (the same function on the same complete files; selftest: streamed + post-run
== serial). A stream worker that fails or dies leaves its line, and every line not yet handed out, to the post-run parse. The disk
holds the lines still running plus the stream's backlog, not the run's whole trace; one long line (a mutants row is ONE line) stays
on disk until it ends.
DIRTY: an uncommitted change in omci-utils-ng (the package builds from `git archive HEAD`) or the two sandboxes stamps nothing in the
real store (rc 3): a passing run would describe bytes the image does not carry.
EVERY TARGET RUNS SOMEWHERE (`targets`, W912 — `make test` showed targets broken for days that no suite ran). From make's own rule
database (`make -qp`, nothing built): every phony target named test* / check* must be reachable from test-behaviour or test-mutants,
or be run by a suite list row (port_scoping/suites/*.tsv: `make … -C omci-utils-ng <target>`), or be an aggregate with no recipe whose
parts all are, or be in TARGET_EXEMPT with its reason (a generator, a measurement, an open-ended run, a selector, a subset re-run). An
exemption for a target that no longer exists or that a suite now runs is STALE (rc 1). `make check` runs it (a new target fails
test-behaviour) and build_verify's gate 2iz runs it at every bless (a suite list edit moves no input of the omci-utils-ng rows).
WAIVER (W1048, 2026-11-01 — on the USER's explicit word only, for a row failing only under host load): SUITE_WAIVE="suite:row[,…]"
plus a required SUITE_WAIVE_WHY="<text>". `check` and `run` (and so bless.sh and gate 2iz) skip exactly those rows — neither required
nor run nor stamped; an existing stamp is left as it is — and print one `WAIVED <suite>:<row> — <why>` line per row; the summary line
names them too. Every other row behaves as without it. REFUSED (rc 3, nothing runs): a waive without a why, an entry that is not
suite:row, an unknown suite, a row that is not a row of that suite. The waiver is not stored by this tool: bless.sh passes it to
build_verify, whose manifest write runs `waived --manifest` (`waived=… why=…` in built_images/CURRENT_IMAGE.manifest and the per-label
copy) — the record of it.
HOST STARVED (W837): a timing row that held only once the host's run-queue wait was taken off exits 75 (tools/host_starve.py
RC_STARVED; $SUITE_STARVED_LOG — set to <out>/starved.log — gets one line per such row). A run whose every failing row ended 75 is
rc 8: no stamp, and not a FAIL.
LIMITATIONS: what the recorder cannot see is not an input. Under strace: a process inside an image box reaching a path through a
directory fd or a cwd strace cannot name is skipped and counted (W932: its reads are of the box's copy, which the row's traced process
made); a box file strace names by its HOST path through -y (unshare + chroot: the image boxes) lands in the run-scoped copy, only its
in-box name's `resolve` is mapped. Under fsrec: every path is named as the process itself names it — in a box its in-box name, mapped
under the box roots (expand_inputs), the file's CONTENT an input there (stronger than strace's resolve: recorder_equiv's SUBSUMED);
not hooked: 32-bit syscalls, io_uring, what strace's model ignores too (xattrs, statfs). Both: a path read inside a chroot is
recorded at its in-box name (the box's sources are recorded where the row copied them from), time and randomness, an environment variable (the row's command text is part of its
identity; its environment is not), a file a make recipe #includes that make's database does not list (stale for make itself too).
Lookup tables (W1276): one format is modelled (ld.so.cache); gconv-modules.cache and giomodule.cache (also name -> module
tables) keep their plain keys — they change only with glibc / a gio module package, which also changes what reads them, and no
re-run is on record; a library a row loads under a name that is neither an input's basename nor a key leading to an input path
(impossible for a cache-resolved load, which opens the entry's value) is outside the restriction. A listing's key leaves out the
non-input entries, so a lister whose verdict depends on the PRESENCE of a `__pycache__` (or a run-scoped scratch dir) is not re-run
when one appears; and a `__pycache__` created by a process the suite did not trace WHILE it ran still unstamps the rows listing that
directory (the mid-run test sees the directory's times, not which entry moved) — once: the next run stamps them.
A stat'ed file whose size, mode and mtime are unchanged is not re-read (as before W1143: an edit that keeps all three is not seen); a
system-prefix file is judged by its metadata. The index key holds every entry of the repository, so `check` (spdx_check's
`git ls-files .` in omci-utils-ng) re-runs on any commit that changes a tracked path or blob anywhere, not only under its pathspec —
a seconds-long row. A row that failed traced and passed untraced, whose RAM retry failed too or did not fit (retry_fits), is not
stamped: no passing run of it recorded inputs.
Stamps: <store>/<suite>/rows/<sha of the row>.json; a `make clean` forgets them. SUITE_STAMP_TOP overrides the repo root (selftest).
RUN LOCK (W1142): `run` on the real store holds the repo's run lock (port_scoping/scripts/run_lock.py) for the run, or runs inside
the bless / zip that holds it (their RUN_LOCK_TOKEN); another holder -> rc 4 REFUSED, nothing runs. --stamps / SUITE_STAMP_TOP / a
TOP other than the repo (the selftest's fixture): no lock.
Exit codes as above; 2 usage; 3 also a REFUSED waiver or recorder; 4 REFUSED (the run lock is held by another run).
"""
import glob, hashlib, json, os, re, shlex, shutil, stat as stat_mod, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))                    # where the tools live (port_scoping/scripts), whatever TOP is
TOP = os.environ.get("SUITE_STAMP_TOP") or REPO
PS = os.path.join(REPO, "port_scoping", "scripts")
sys.path.insert(0, PS)
MEM_BOUND_KB = 32768                 # selftest: the streaming parse's peak-RSS growth on its synthetic trace (W1052)
RC_STARVED = 75                      # tools/host_starve.py's: a row the host starved (BROKEN PROBE), nothing failed in it

SUITES = {
    "omci-utils-ng":         {"kind": "make", "dir": "omci-utils-ng", "goals": "BEHAVIOUR_TESTS",
                              "dirty": ["omci-utils-ng", "port_scoping/omci_utils/sandbox_w467", "port_scoping/omci_utils/sandbox_w472"]},
    "omci-utils-ng-mutants": {"kind": "make", "dir": "omci-utils-ng", "goals": "MUTANT_TESTS",
                              "dirty": ["omci-utils-ng", "port_scoping/omci_utils/sandbox_w467", "port_scoping/omci_utils/sandbox_w472"]},
    "luci":                  {"kind": "cmds", "list": "port_scoping/suites/luci.tsv", "jobs": 6, "dirty": ["omci-utils-ng"]},
    "luci-mutants":          {"kind": "cmds", "list": "port_scoping/suites/luci_mutants.tsv", "jobs": 4, "dirty": ["omci-utils-ng"]},
    # TASKS #834 part BL9 (THE CUT): the mutation rows that no longer gate a release — run by hand, stamped when they pass, asked
    #   for by nothing (./mutants.sh, release_record.py and gate 2iz name only the two suites above)
    "omci-utils-ng-mutants-on-demand": {"kind": "make", "dir": "omci-utils-ng", "goals": "ON_DEMAND_MUTANT_TESTS",
                              "dirty": ["omci-utils-ng", "port_scoping/omci_utils/sandbox_w467", "port_scoping/omci_utils/sandbox_w472"]},
    "luci-mutants-on-demand": {"kind": "cmds", "list": "port_scoping/suites/luci_mutants_on_demand.tsv", "jobs": 4, "dirty": ["omci-utils-ng"]},
}

# ---------------------------------------------------------------------------------------------- every test target runs somewhere
# targets that run in NO suite on purpose — each with its reason; a stale row (no such target, or now covered) fails `targets`
TARGET_EXEMPT = {
    "test-assist-golden": "a generator: rewrites src/assist/test/golden/*.json from the current code (review the diff)",
    "test-mib-update": "a generator: rewrites me751.json and the MIB scenarios from their sources (review the diff)",
    "test-qos_prov-update": "a generator: rewrites qos_prov's goldens from the current qos_prov.uc (review the diff)",
    "test-mib-icount": "a cost measurement (qemu instruction count per scenario, minutes): numbers, no verdict",
    "test-omcid-fuzz-long": "an open-ended fuzz run (OMCID_FUZZ_SECONDS, default 600 s) by hand; test-omcid-fuzz-smoke is the suite's",
    "test-omcid-soak": "a soak (a recorded session N times, RSS / fds per loop) by hand — tools/omcid_fuzz/fuzz.mk: manual",
    "test-omcid-difffuzz": "randomised sequences through stock2's omcid and ours (minutes) by hand — fuzz.mk: manual",
    "test-vexd-only": "a selector: test-vendor-exec-diff for TOOL=<name> only",
    "test-slot_inspect-rpc": "a subset re-run: test-slot_inspect runs the same slot_inspect_rpc.py (its mutants: test-slot_inspect-rpc-mutants)",
    "test-uboot_inspect-rpc": "a subset re-run: test-uboot_inspect-mutants runs the same uboot_inspect_rpc.py --mutants",
    "test-stick_id-pin": "a filer (TASKS #715): tester_report.py --file runs it with SID_PIN=<report> to add that report's pin",
    "test-qos_prov-pin": "a filer (TASKS #715): tester_report.py --file runs it with QOS_PROV_REC=<report> to write its golden",
}


def make_db(ng):
    """make's rule database of a tree, nothing built -> (deps {target: set}, phony set, recipe {target: makefile}, makefiles) | None"""
    try:
        r = subprocess.run(["make", "-C", ng, "-qp", "-f", "Makefile", "__suite_stamp_targets__"], capture_output=True,
                           text=True, timeout=120, env=dict(os.environ, MAKEFLAGS="", MAKELEVEL=""))
    except (OSError, subprocess.TimeoutExpired):
        return None
    deps, phony, recipe, files, cur, mfl = {}, set(), {}, False, None, []
    for l in r.stdout.splitlines():
        if l.startswith("MAKEFILE_LIST :="):
            mfl = l.split(":=", 1)[1].split()
        if l.startswith("# Files"):
            files = True
            continue
        if not files:
            continue
        m = re.match(r"^#  recipe to execute \(from '([^']+)'", l)
        if m and cur:
            for t in cur:
                recipe[t] = m.group(1)
            continue
        if not l or l[0] in "#\t ":
            continue
        m = re.match(r"^([^:=]+?):(?!=)(.*)$", l)
        if not m or re.match(r"^\s*\S+\s*[:+?]?=", m.group(2)):
            cur = None
            continue
        tg, pre = m.group(1).split(), m.group(2).replace("|", " ").split()
        cur = tg
        for t in tg:
            if t == ".PHONY":
                phony.update(pre)
            else:
                deps.setdefault(t, set()).update(pre)
    return deps, phony, recipe, [os.path.join(ng, f) if not f.startswith("/") else f for f in mfl]


def closure(deps, roots):
    seen, st = set(), list(roots)
    while st:
        t = st.pop()
        if t not in seen:
            seen.add(t)
            st += deps.get(t, ())
    return seen


def suite_list_targets(ng_rel="omci-utils-ng"):
    """{target: list file} for every `make … -C omci-utils-ng <target>…` row of port_scoping/suites/*.tsv"""
    out = {}
    for f in sorted(glob.glob(os.path.join(TOP, "port_scoping/suites/*.tsv"))):
        for name, cmd in list_rows(f):
            try:
                argv = shlex.split(cmd)
            except ValueError:
                continue
            if argv[:1] != ["make"] or "-C" not in argv:
                continue
            i = argv.index("-C")
            if i + 1 < len(argv) and argv[i + 1].rstrip("/") == ng_rel:
                for t in argv[i + 2:]:
                    if not t.startswith("-") and "=" not in t:
                        out[t] = os.path.relpath(f, TOP)
    return out


def do_targets(explain=False, ng=None, exempt=None):
    ng = ng or os.path.join(TOP, "omci-utils-ng")
    exempt = TARGET_EXEMPT if exempt is None else exempt
    db = make_db(ng)
    if db is None or "test-behaviour" not in db[0]:
        print("suite_stamp: targets BROKEN PROBE: make's rule database could not be read in %s" % ng)
        return 2
    deps, phony, recipe, _ = db
    beh, mut = closure(deps, ["test-behaviour"]), closure(deps, ["test-mutants"])
    ond = closure(deps, ["test-mutants-on-demand"])         # BL9: the on-demand mutation rows' home
    tests = sorted(t for t in phony if t.startswith(("test", "check")))
    if len(beh & set(tests)) < 10:
        print("suite_stamp: targets BROKEN PROBE: test-behaviour reaches %d test targets (a database this thin is a parse failure)"
              % len(beh & set(tests)))
        return 2
    lists = suite_list_targets()
    top3 = ("test", "test-behaviour", "test-mutants", "test-mutants-on-demand")
    where = {}
    for t in tests:
        if t in top3:
            continue
        if t in beh:
            where[t] = "test-behaviour"
        elif t in mut:
            where[t] = "test-mutants"
        elif t in ond:
            where[t] = "test-mutants-on-demand"
        elif t in lists:
            where[t] = lists[t]
    changed = True                       # an aggregate (no recipe of its own) is covered when every test target it names is
    while changed:
        changed = False
        for t in tests:
            if t in where or t in top3 or t in recipe:
                continue
            parts = [p for p in deps.get(t, ()) if p in phony and p.startswith(("test", "check"))]
            if parts and all(p in where for p in parts):
                where[t] = "aggregate of " + " ".join(sorted(parts))
                changed = True
    orphans = [t for t in tests if t not in where and t not in exempt and t not in top3]
    stale = sorted(e for e in exempt if e not in phony or e in where)
    if explain:
        for t in tests:
            print("  %-40s %s" % (t, where.get(t) or ("EXEMPT: " + exempt[t] if t in exempt else "-")))
    for t in orphans:
        print("ORPHAN %s — in none of test-behaviour, test-mutants, test-mutants-on-demand or a suite list: put it in "
              "BEHAVIOUR_TESTS / MUTANT_TESTS / ON_DEMAND_MUTANT_TESTS (the top Makefile) or, with its reason, in suite_stamp.py "
              "TARGET_EXEMPT" % t)
    for t in stale:
        print("STALE exemption %s — %s: delete its TARGET_EXEMPT row" % (t, "no such target" if t not in phony else "now run by " + where[t]))
    print("suite_stamp: targets %s — %d test targets: %d test-behaviour, %d test-mutants, %d test-mutants-on-demand, %d suite list, "
          "%d aggregate, %d exempt%s"
          % ("FAIL" if orphans or stale else "PASS", len(tests) - len(top3), sum(1 for v in where.values() if v == "test-behaviour"),
             sum(1 for v in where.values() if v == "test-mutants"), sum(1 for v in where.values() if v == "test-mutants-on-demand"),
             sum(1 for v in where.values() if v.endswith(".tsv")),
             sum(1 for v in where.values() if v.startswith("aggregate")), len([e for e in exempt if e in phony and e not in where]),
             "; %d orphan(s), %d stale exemption(s)" % (len(orphans), len(stale)) if orphans or stale else ""))
    return 1 if orphans or stale else 0


# ---------------------------------------------------------------------------------------------- rows and their stamps
def list_rows(path):
    """name<TAB>command lines of a suite list (comments and blank lines skipped)"""
    out = []
    try:
        lines = open(path, encoding="utf-8").read().splitlines()
    except OSError:
        return out
    for l in lines:
        if not l.strip() or l.lstrip().startswith("#") or "\t" not in l:
            continue
        n, c = l.split("\t", 1)
        out.append((n, c))
    return out


def make_var(ng, var):
    r = subprocess.run(["make", "-s", "-C", ng, "print-vars", "VARS=" + var], capture_output=True, text=True, timeout=120,
                       env=dict(os.environ, MAKEFLAGS="", MAKELEVEL=""))
    for l in r.stdout.splitlines():
        if l.startswith(var + "="):
            return l.split("=", 1)[1].split()
    return None


def suite_rows(suite):
    """-> [(name, command-or-goal)] in suite order; None = BROKEN (the list or make's variable cannot be read)"""
    sp = SUITES[suite]
    if sp["kind"] == "cmds":
        rows = list_rows(os.path.join(TOP, sp["list"]))
    else:
        g = sp["goals"] if isinstance(sp["goals"], list) else make_var(os.path.join(TOP, sp["dir"]), sp["goals"])
        rows = [(x, x) for x in g] if g else []
    return rows or None


def store_dir(suite, store=None):
    base = store or os.environ.get("SUITE_STAMP_STORE") or os.path.join(TOP, "omci-utils-ng", "build", "scratch", ".suite_pass")
    return os.path.join(base, suite, "rows")


def row_path(suite, name, cmd, store=None):
    return os.path.join(store_dir(suite, store), hashlib.sha256(("%s\0%s\0%s" % (suite, name, cmd)).encode()).hexdigest()[:32] + ".json")


def _git(*args):
    # GIT_OPTIONAL_LOCKS=0 (W1143): this tool's own `git status` must not rewrite the index it may be judging — a status refreshes
    # the index's stat cache and writes it back, which made a row reading .git/index ("check": spdx_check's `git ls-files`) read
    # "an input changed while the suite ran" (the selftest's content-key clauses caught it)
    r = subprocess.run(["git", "-C", TOP] + list(args), capture_output=True, text=True, env=dict(os.environ, GIT_OPTIONAL_LOCKS="0"))
    return r.returncode, r.stdout.strip()


def index_paths():
    """the version-control index files of TOP: its own git dir's (a worktree's lives under the common dir's worktrees/<name>/) and the
    common dir's — the ones a row reading the tree's index reads"""
    out = []
    for a in ("--absolute-git-dir", "--git-common-dir"):
        rc, o = _git("rev-parse", "--path-format=absolute", a)
        p = os.path.join(o, "index") if rc == 0 and o else None
        if p and p not in out and os.path.isfile(p):
            out.append(p)
    return out


def git_config_paths():
    """the version-control CONFIG files of TOP (W1330): the common dir's `config` (shared by every worktree of the repository) and
    this git dir's `config.worktree` when there is one — the ones a row running git in the tree reads"""
    out = []
    for a, name in (("--git-common-dir", "config"), ("--absolute-git-dir", "config.worktree")):
        rc, o = _git("rev-parse", "--path-format=absolute", a)
        p = os.path.join(o, name) if rc == 0 and o else None
        if p and p not in out and os.path.isfile(p):
            out.append(p)
    return out


def file_sha(p):
    """the sha256 of a regular file's bytes, None when it is not one / vanished / changed while being read"""
    try:
        s0 = os.stat(p)
        if not stat_mod.S_ISREG(s0.st_mode):
            return None
        h = hashlib.sha256()
        with open(p, "rb") as f:
            for b in iter(lambda: f.read(1 << 20), b""):
                h.update(b)
        s1 = os.stat(p)
    except OSError:
        return None
    return h.hexdigest() if (s0.st_size, s0.st_mtime_ns, s0.st_ino) == (s1.st_size, s1.st_mtime_ns, s1.st_ino) else None


def resolve_snapshot(suite, store=None):
    """W1330: every `resolve` input the suite's stamps list, resolved NOW (before the rows run): path -> realpath. A resolve's
    mid-run test is by TIMES — the path's own and its parent directory's (bvj_cache.changed_mid_run) — and a directory's times move
    with every entry made or removed in it: r683's bless, the suite's own untraced leak-detection pass ran `check`, whose check-gen
    makes and removes build/crc_check.h.<pid>, and four omcid rows resolving build/oem_tables read "an input changed while the suite
    ran". A resolution that is the same before and after the run is unchanged (the residual, accepted as for the index and the
    lookup tables: a symlink flipped and flipped back while the rows ran)."""
    import bvj_cache
    cand = set()
    for f in glob.glob(os.path.join(store_dir(suite, store), "*.json")):
        try:
            ins = json.load(open(f)).get("inputs", [])
        except (OSError, ValueError):
            continue
        cand.update(p for k, p, _f in ins if k == "resolve" and isinstance(p, str))
    return {p: bvj_cache.fingerprint("resolve", p) for p in cand}


def dirty_paths(suite):
    out = []
    for rel in SUITES[suite]["dirty"]:
        rc, o = _git("status", "--porcelain", "--", rel)
        if rc != 0:
            out.append("%s (git status rc %d)" % (rel, rc))
        out += [l for l in o.splitlines() if l.strip()]
    return out


class Fp:
    """fingerprints, memoised for one check (a row's inputs overlap heavily with its neighbours'). `fp(kind, path)` is the fingerprint
    a NEW stamp stores; `fp.holds(kind, path, stored)` asks whether a STORED one still holds, in the form it was stored in (a stamp
    written before W1143 keeps its old stat key until its row runs again).
    W1143 — keys that move only when CONTENT moves (r678: rows re-ran for `stat …/root-lantiq/usr/bin/cmp changed` after a rootfs
    re-install wrote identical bytes, and for `stat …/.git/config changed` after a branch deletion rewrote the file unchanged):
      · a regular file a row STAT'ed (or lstat'ed) outside the system prefixes is keyed "regc:size:mtime:mode:sha256" — the stat is
        the fast pre-check (same size, mode and mtime: unchanged, exactly as the old "reg:" key judged it), and a moved mtime is a
        change only if the bytes moved. The system prefixes (/usr /lib /etc /bin /sbin /opt) keep bvj's size + mtime key, as an
        opened system file does (a package upgrade moves them; hashing every binary a PATH search stats would cost seconds per row).
      · a version-control index (…/.git/index, …/.git/worktrees/<w>/index) is keyed by its ENTRIES — path, mode, object id, stage,
        assume-valid / skip-worktree / intent-to-add — and its non-cache extensions (git_index_fp): every `git status` rewrites the
        stat cache, which changes no answer a git command gives. An index this parser does not know (split index, unknown version or
        checksum) is keyed by its bytes, as before."""
    def __init__(self):
        import bvj_cache
        self.fp, self.memo, self.sha, self.bvj, self.tables = bvj_cache.fingerprint, {}, {}, {}, {}
        self.mode, self.sysp = bvj_cache._mode, bvj_cache.SYSTEM_PREFIXES

    def table(self, p):
        """(tag, entries) when p is a lookup table in a modelled format (table_read), memoised for this check / run"""
        if p not in self.tables:
            self.tables[p] = table_read(p)
        return self.tables[p]

    def __call__(self, kind, p):
        k = (kind, p)
        if k not in self.memo:
            self.memo[k] = recipe_fp(p) if kind == "recipe" else self._content_fp(kind, p)
        return self.memo[k]

    def _bvj(self, kind, p):
        k = (kind, p)
        if k not in self.bvj:
            self.bvj[k] = self.fp(kind, p)
        return self.bvj[k]

    def _content_fp(self, kind, p):
        if kind == "listdir":
            return listing_fp(p)
        if kind in ("file", "stat", "lstat") and GIT_INDEX.search(p):
            g = git_index_fp(p)
            if g is not None:
                return g
        f = self._bvj(kind, p)
        if kind in ("stat", "lstat") and isinstance(f, str) and f.startswith("reg:") and not p.startswith(self.sysp):
            h = self._sha(kind, p)
            if h is None:
                return None
            _, size, mt, _ct, mode = f.split(":")
            return "regc:%s:%s:%s:%s" % (size, mt, mode, h)
        return f

    def _sha(self, kind, p):
        """the sha256 of a regular file, None when it changed while being hashed (size or mtime moved) or vanished"""
        if p not in self.sha:
            h, ok = hashlib.sha256(), False
            try:
                s0 = os.lstat(p) if kind == "lstat" else os.stat(p)
                with open(p, "rb") as f:
                    for b in iter(lambda: f.read(1 << 20), b""):
                        h.update(b)
                s1 = os.lstat(p) if kind == "lstat" else os.stat(p)
                ok = (s0.st_size, s0.st_mtime_ns, s0.st_ino) == (s1.st_size, s1.st_mtime_ns, s1.st_ino)
            except OSError:
                pass
            self.sha[p] = h.hexdigest() if ok else None
        return self.sha[p]

    def holds(self, kind, p, stored):
        """does the stored fingerprint of (kind, p) still hold?"""
        if not isinstance(stored, str):
            return False
        if stored.startswith("regc:"):
            _, size, mt, mode, h = stored.split(":", 4)
            try:
                s = os.lstat(p) if kind == "lstat" else os.stat(p)
            except OSError:
                return False
            if not stat_mod.S_ISREG(s.st_mode) or str(s.st_size) != size or self.mode(s) != mode:
                return False
            return str(s.st_mtime_ns) == mt or self._sha(kind, p) == h
        if stored.startswith("gitidx:") or stored.startswith("lsx2:"):
            return self(kind, p) == stored
        tag = stored.split(":", 1)[0]
        if kind == "table" and tag in TABLE_MODELS:
            _, _h, names = stored.split(":", 2)
            t = self.table(p)
            return t is not None and t[0] == tag and table_fp(tag, t[1], names.split(",") if names else []) == stored
        # a stamp's other forms, and every pre-W1143 one: as before
        return same(kind, stored, self(kind, p) if kind == "recipe" else self._bvj(kind, p))


# a version-control index file (the main checkout's or a worktree's); git_index_fp's extensions that are pure caches (W1143)
GIT_INDEX = re.compile(r"/\.git/(?:worktrees/[^/]+/)?index$")
GIT_INDEX_CACHES = (b"TREE", b"UNTR", b"FSMN", b"EOIE", b"IEOT")


def git_index_fp(p, out=None):
    """a git index -> "gitidx:<sha256 over its entries and non-cache extensions>", or None when this parser does not know the file
    (the caller then keys it by its bytes). Read per gitformat-index(5): versions 2, 3, 4 (v4's prefix-compressed names); an entry
    contributes its name, mode, object id, stage and the assume-valid / skip-worktree / intent-to-add bits — NOT its stat cache
    (ctime, mtime, dev, ino, uid, gid, size), which `git status` refreshes without changing any answer; the extensions TREE, UNTR,
    FSMN, EOIE, IEOT are caches of the entries / the work tree and are skipped, every other one (REUC, sdir, an unknown one) is
    keyed by its bytes; a split index ("link": its entries live in another file) or a checksum that is neither SHA-1 nor SHA-256 of
    the file -> None. `out` (a list: the selftest's known-answer check against `git ls-files -s`) receives (name, mode, oid, stage)."""
    import struct
    try:
        data = open(p, "rb").read()
    except OSError:
        return None
    if len(data) < 32 or data[:4] != b"DIRC":
        return None
    hl = 20 if hashlib.sha1(data[:-20]).digest() == data[-20:] else (
        32 if len(data) >= 44 and hashlib.sha256(data[:-32]).digest() == data[-32:] else 0)
    if not hl:
        return None
    ver, n = struct.unpack(">II", data[4:12])
    if ver not in (2, 3, 4):
        return None
    end, off, prev, h = len(data) - hl, 12, b"", hashlib.sha256(b"gitidx1\0")
    try:
        for _ in range(n):
            e0 = off
            mode = data[e0 + 24:e0 + 28]
            oid = data[e0 + 40:e0 + 40 + hl]
            flags = struct.unpack(">H", data[e0 + 40 + hl:e0 + 42 + hl])[0]
            off = e0 + 42 + hl
            xflags = 0
            if flags & 0x4000:
                if ver < 3:
                    return None
                xflags = struct.unpack(">H", data[off:off + 2])[0]
                off += 2
            if ver == 4:
                b = data[off]
                off += 1
                strip = b & 0x7f
                while b & 0x80:
                    b = data[off]
                    off += 1
                    strip = ((strip + 1) << 7) | (b & 0x7f)
                if strip > len(prev):
                    return None
                z = data.index(b"\0", off, end)
                name = prev[:len(prev) - strip] + data[off:z]
                off = z + 1
            else:
                z = data.index(b"\0", off, end)
                name = data[off:z]
                off = e0 + ((off - e0 + len(name) + 8) & ~7)
            prev = name
            if out is not None:
                out.append((name.decode("utf-8", "surrogateescape"), "%o" % struct.unpack(">I", mode)[0], oid.hex(), (flags >> 12) & 3))
            h.update(name + b"\0" + mode + oid + struct.pack(">HH", flags & 0xb000, xflags & 0x6000))
        while off + 8 <= end:
            sig, size = data[off:off + 4], struct.unpack(">I", data[off + 4:off + 8])[0]
            body = data[off + 8:off + 8 + size]
            if len(body) != size:
                return None
            if sig == b"link":
                return None
            if sig not in GIT_INDEX_CACHES:
                h.update(sig + struct.pack(">I", size) + body)
            off += 8 + size
    except (IndexError, ValueError, struct.error):
        return None
    if off != end:
        return None
    return "gitidx:" + h.hexdigest()


# ---------------------------------------------------------------------------------------------- lookup tables (W1276, TASKS #723)
# THE MODEL: an input is keyed by the part of its content that can change the row's verdict. For most files that is all of it; a
# LOOKUP TABLE — a file whose only use is to answer "name -> where" for the program reading it — can change a verdict only through
# the entries for the names the row resolved, because what a resolved entry leads to is itself opened, by path, and keyed on its own.
# Such a file is recognised by its CONTENT (its format's magic), never by its path, and keyed "<tag>:<sha256 of the entries for the
# row's names>:<the names>" — the names are stored, so a later check re-derives the same restriction from the table as it is then.
# One format is modelled: glibc's dynamic-linker cache (ld.so.cache, "glibc-ld.so.cache1.1"; libalpm runs ldconfig after EVERY
# pacman transaction, so before W1276 any package install — r682: net-tools, clevis, partclone — re-ran every row; the libraries a row
# loads were already inputs by path). A table in a format this tool does not parse keeps its plain key. Not modelled (W1276 §3: no
# re-run on record, each changes only with the package that also changes what reads it): gconv-modules.cache, giomodule.cache.
LDC_MAGIC = b"glibc-ld.so.cache1.1"
SO_NAME = re.compile(r"\.so(\.[0-9]+)*$")


def ldcache_parse(data):
    """the bytes of a glibc ld.so.cache -> [(key, value, flags, hwcap)] in the file's order, or None (not that format, or damaged).
    The new format (glibc >= 2.32's default), alone or behind the old "ld.so-1.7.0" table (glibc's compat layout); string offsets are
    relative to the new header, per glibc's elf/dl-cache.h (struct cache_file_new: magic 17 + version 3, nlibs, len_strings, flags
    (2 little / 3 big endian), padding, extension_offset, unused[3] = 48 bytes; struct file_entry_new: flags, key, value,
    osversion, hwcap = 24 bytes). Known answer: the selftest's synthetic table, and this host's cache against `ldconfig -p`."""
    import struct
    try:
        off = 0
        if data.startswith(b"ld.so-1.7.0"):
            off = (16 + struct.unpack_from("<I", data, 12)[0] * 12 + 7) & ~7
        if data[off:off + 20] != LDC_MAGIC:
            return None
        e = {2: "<", 3: ">"}.get(data[off + 28], "=")
        nlibs, _lstr = struct.unpack_from(e + "II", data, off + 20)
        base = off + 48
        if base + 24 * nlibs > len(data):
            return None

        def s(o):
            z = data.index(b"\0", off + o)
            return data[off + o:z].decode("utf-8", "surrogateescape")
        out = []
        for i in range(nlibs):
            fl, k, v, _osv, hw = struct.unpack_from(e + "iIIIQ", data, base + 24 * i)
            out.append((s(k), s(v), fl, hw))
        return out
    except (struct.error, ValueError, IndexError):
        return None


def ldcache_names(paths, entries):
    """the names a row resolved through the cache: every input's basename that is a shared-object name (a DT_NEEDED / dlopen name
    the loader looked up — found through the cache, its entry's value is what was opened; not in it, the default path the loader
    tried next is a lookup input with that basename), plus every key whose entry leads to a path the row opened (a value whose
    basename is not its key)"""
    ps = set(paths)
    names = {os.path.basename(p) for p in ps if SO_NAME.search(os.path.basename(p))}
    names |= {k for k, v, _f, _h in entries if v in ps}
    return sorted(n for n in names if n and "," not in n and ":" not in n)


def ldcache_key(entries, names):
    by = {}
    for k, v, f, h in entries:
        by.setdefault(k, []).append("%s\0%d\0%d" % (v, f, h))
    h = hashlib.sha256(b"ldc1\0")
    for n in names:
        h.update(("%s\1%s\2" % (n, "\1".join(by.get(n, ())))).encode("utf-8", "surrogateescape"))
    return h.hexdigest()


# tag -> (parse(bytes) -> entries | None, names(row's input paths, entries) -> [name], key(entries, names) -> hex)
TABLE_MODELS = {"ldc1": (ldcache_parse, ldcache_names, ldcache_key)}
TABLE_MAX = 16 << 20


def table_read(p):
    """-> (tag, entries) when p is a regular file in a modelled lookup-table format, else None"""
    try:
        s = os.stat(p)
        if not stat_mod.S_ISREG(s.st_mode) or s.st_size < 32 or s.st_size > TABLE_MAX:
            return None
        with open(p, "rb") as f:
            head = f.read(64)
            if LDC_MAGIC not in head:
                return None
            data = head + f.read()
    except OSError:
        return None
    for tag, (parse, _n, _k) in TABLE_MODELS.items():
        ent = parse(data)
        if ent is not None:
            return tag, ent
    return None


def table_fp(tag, entries, names):
    return "%s:%s:%s" % (tag, TABLE_MODELS[tag][2](entries, names), ",".join(names))


def table_snapshot(suite, store=None):
    """the lookup tables the suite's stamps list, read NOW (before the rows run): path -> (tag, entries). A table rewritten while
    the suite ran is still stamped when the row's restricted key is the same before and after (the writer replaces it whole —
    ldconfig renames a new file over it — so the row read one of the two)"""
    cand = set()
    for f in glob.glob(os.path.join(store_dir(suite, store), "*.json")):
        try:
            ins = json.load(open(f)).get("inputs", [])
        except (OSError, ValueError):
            continue
        cand.update(p for k, p, _f in ins if k in ("file", "stat", "lstat", "table") and isinstance(p, str))
    out = {}
    for p in cand:
        t = table_read(p)
        if t is not None:
            out[p] = t
    return out


def listing_fp(p):
    """kind "listdir": bvj_cache.listing_fp — "lsx2:<sha256 of the entry SET: names with their types, sorted bytewise>" — WITHOUT
    the entries the input model already says are not inputs (ignored_input: a Python bytecode cache dir `__pycache__`, a run's
    scratch, a stub, …). W1276: a `__pycache__` that a hand-run repo-root tool created re-ran every row listing the repo root
    (Python's importer lists each sys.path directory); a listing IS an input — a new module can shadow an import — but a cache's
    directory cannot: Python never imports `__pycache__` as a module, and what it caches is keyed by its source, which is an input.
    W1334 LS1: the key is the SET, not the kernel's order — on btrfs a rewritten file moves to the end of its directory's order, so
    the order-keyed "lsx1:" unstamped every row listing a directory in which git had rewritten any file. None: not listable."""
    import bvj_cache
    try:
        return bvj_cache.listing_fp(p, skip=lambda q: ignored_input(q, ()))
    except OSError:
        return None


def is_host(p):
    """a path outside the repository (and so outside the build tree, which lives in it): the host's own files"""
    return p.startswith("/") and not (p == TOP or p.startswith(TOP + "/"))


def change_why(kind, p, mid=False):
    """the one-line reason a row's input no longer holds (or moved while the suite ran) — a HOST path is said in plain words"""
    if is_host(p):
        what = "the entries this row resolved in the lookup table" if kind == "table" else kind
        return "a host file changed%s: %s (%s)" % (" while the suite ran (written by nothing it traced)" if mid else "", p, what)
    rel = os.path.relpath(p, TOP) if p.startswith(TOP + "/") else p
    if mid:
        return "an input changed while the suite ran (written by nothing it traced): %s %s" % (kind, p)
    return "%s %s changed" % (kind, rel)


RECIPE_TIMEOUT_S = 120     # one goal's `make -n`: 0.1-2 s measured (W1334 ST1); a line that RUNS under -n is what reaches this


def recipe_fp(p):
    """kind "recipe", path "<make dir>::<goal>": the sha256 of `make -j1 -n -B <goal>` — every command make would run for the goal's
    whole closure, variables EXPANDED (W912: make itself is not traced, so a recipe's text and the variables it uses are inputs this
    way; until then every makefile was an input of every goal, and any agent's tool.mk edit re-ran all of them)"""
    return recipe_probe(p)[0]


def recipe_probe(p):
    """-> (recipe_fp's fingerprint, None) or (None, why it cannot be taken, in plain words). make is run in its own session and the
    whole session is killed on the timeout: a recipe line make runs for real under -n (it names $(MAKE) or starts with +) may have
    started a long program, and the pipe would otherwise stay open until that program ended"""
    d, _, goal = p.partition("::")
    try:
        pr = subprocess.Popen(["make", "-C", d, "-j1", "-n", "-B", "--no-print-directory", goal], stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, stdin=subprocess.DEVNULL, start_new_session=True,
                              env=dict(os.environ, MAKEFLAGS="", MAKELEVEL=""))
    except OSError as e:
        return None, "make cannot be started (%s)" % e
    try:
        out, err = pr.communicate(timeout=RECIPE_TIMEOUT_S)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(pr.pid, 9)
        except OSError:
            pass
        pr.communicate()
        return None, ("`make -n -B %s` did not return in %d s — a recipe line in its closure RUNS under make -n: one that names "
                      "$(MAKE) (or starts with +) is executed for real, so it must be a recursive make, or the program it runs must "
                      "do nothing under make's -n (MAKEFLAGS); a program handed $(MAKE) as an argument runs whole" % (goal, RECIPE_TIMEOUT_S))
    if pr.returncode != 0:
        tail = err.decode(errors="replace").strip().splitlines()[-1:] or ["(no output)"]
        return None, "`make -n -B %s` failed (rc %d): %s" % (goal, pr.returncode, tail[0][:300])
    # a `make test` run names its status-document directory by its own pid (STATUS_JSON_DIR = build/scratch/status_json.<pid>,
    # top Makefile, #514): each `make -n` has another pid, so the expanded text differed on every call and test-status-json was
    # never stamped ("its recipes changed while the suite ran", r662) — the pid is not part of the recipe
    out = re.sub(rb"(\bstatus_json\.)[0-9]+", rb"\1<pid>", out)
    return "sha256:" + hashlib.sha256(out).hexdigest(), None


def recipe_jobs():
    try:
        n = len(os.sched_getaffinity(0))
    except (AttributeError, OSError):
        n = os.cpu_count() or 1
    return max(1, min(8, n))


def recipe_probes(suite, goals, jobs=None):
    """{goal: (fingerprint, why)} for a make suite's goals, `jobs` make processes at a time (default min(8, CPUs))"""
    import concurrent.futures as cf
    d = os.path.join(TOP, SUITES[suite]["dir"])
    goals = list(dict.fromkeys(goals))
    with cf.ThreadPoolExecutor(max_workers=jobs or recipe_jobs()) as ex:
        return dict(zip(goals, ex.map(lambda g: recipe_probe("%s::%s" % (d, g)), goals)))


def recipe_unfingerprinted(probes):
    """[(goal, why)] of the goals whose recipe cannot be fingerprinted — a pass of theirs could never be stamped (W1334 ST1: r684's
    first bless ran test-profile-mutants, it passed, and only then read `NOT STAMPED … cannot fingerprint recipe`)"""
    return [(g, w) for g, (f, w) in probes.items() if f is None]


def unfingerprinted_text(bad):
    return "; ".join("%s: %s" % (g, w) for g, w in bad)


def do_recipes(suite, jobs=None):
    """`recipes`: can every goal of the suite be fingerprinted? (bless_preflight's suite.recipes, before anything is built)"""
    if SUITES[suite]["kind"] != "make":
        print("suite_stamp: %s is not a make suite: no recipe to fingerprint" % suite)
        return 0
    rows = suite_rows(suite)
    if rows is None:
        print("suite_stamp: %s BROKEN PROBE: its rows cannot be read" % suite)
        return 2
    t0 = time.time()
    probes = recipe_probes(suite, [c for _, c in rows], jobs)
    bad = recipe_unfingerprinted(probes)
    if bad:
        print("suite_stamp: %s — %d goal(s) whose recipe cannot be fingerprinted, so `run` refuses the suite: %s"
              % (suite, len(bad), unfingerprinted_text(bad)))
        return 1
    print("suite_stamp: %s — every goal's recipe fingerprinted (%d goals, %.0f s)" % (suite, len(probes), time.time() - t0))
    return 0


def row_state(suite, name, cmd, fp, store=None):
    """-> (True, stamp) when the row's stamp holds for its current inputs, else (False, why)"""
    p = row_path(suite, name, cmd, store)
    try:
        rec = json.load(open(p))
    except FileNotFoundError:
        return False, "never stamped"
    except (OSError, ValueError) as e:
        return False, "unreadable stamp (%s)" % e.__class__.__name__
    if rec.get("row") != name or rec.get("cmd") != cmd:
        return False, "stamp for another row (hash collision)"
    for kind, path, f in rec.get("inputs", []):
        if ignored_input(path, ()):
            continue      # not an input (any more): a stamp written before the rule still lists it
        if f is None or not fp.holds(kind, path, f):
            return False, change_why(kind, path)
    return True, rec


def box_roots():
    """the image roots the suites' sandboxes chroot into (copied or BIND-mounted: ubus_box rbinds the image's lib, bin, sbin, usr/lib
    into its box) — a path a row read inside a box is recorded at its in-box name, so each recorded absolute path is ALSO taken
    under every box root where it exists (W912)"""
    return [os.path.join(TOP, "openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq"),
            os.path.join(TOP, "unpacked/stock2/rootfs")]


def expand_inputs(ins):
    """[(kind, path)] -> the same plus every in-box name mapped under the box roots; a 'file' / 'stat' path that exists neither
    on the host nor under a box root (an in-box file the row created inside its own copy) is dropped"""
    roots = [r for r in box_roots() if os.path.isdir(r)]
    out = []
    for kind, p in ins:
        if p.startswith("/memfd:") or not p.startswith("/"):
            continue                                         # an anonymous memory file, not a path
        mapped = []
        if not p.startswith(TOP + "/"):
            for r in roots:
                q = r + p
                if os.path.lexists(q):
                    mapped.append((kind, q))
        if os.path.lexists(p) or kind not in ("file", "stat", "lstat", "link", "resolve") or not mapped:
            if not (kind in ("file", "stat", "lstat", "link", "resolve") and not os.path.lexists(p) and not mapped
                    and not p.startswith(TOP + "/")):
                out.append((kind, p))
        out += mapped
    return out


def own_work(kind, p, written, written_dirs):
    """was the input at p changed by the suite itself? `written` holds the REAL paths the traced processes created, wrote, renamed,
    deleted or modified (bvj_cache.analyse). An input read THROUGH a symlink (file / stat / listdir / resolve follow it) changed when
    its target did, and a listing changed when an entry was created or removed in it: r665, 2026-10-27 — the suite relinked
    build/mips/omng.full (libubus.a had changed) and the rows reading an applet's <applet>.full -> omng.full link, and the one listing
    build/mips/vi_host, read "changed while the suite ran (written by nothing it traced)" on two blesses running"""
    if p in written:
        return True
    if kind in ("lstat", "lookupl", "link"):
        return False                     # the link itself, not its target
    real = os.path.realpath(p)
    if real in written:
        return True
    return kind == "listdir" and real in written_dirs


def mid_run(kind, p, t0):
    """did the input at p change while the suite ran? A symlink observed WITHOUT following it (lstat / readlink / a nofollow
    lookup) is judged by its own times only — following it (bvj's _changed_since) reads the target's: the image's etc/mtab ->
    /proc/mounts read as 'changed' on every run"""
    import bvj_cache
    if kind == "recipe":
        return False                     # judged against its value before the run (do_run's recipe_before)
    if kind in ("lookup", "lookupl"):
        # a lookup's fingerprint IS its outcome (errno / type), taken after the run: bvj's mid-run test looks at the nearest existing
        # ancestor's times instead, and a busy directory moves them (git writes .git/index.lock — the stamp tool's own `git status`
        # tripped every git-reading row: ".git/commondir changed")
        return False
    if kind in ("lstat", "lookupl", "link") and os.path.islink(p):
        return bvj_cache._changed_lstat(p, t0 - bvj_cache.MARGIN_S)
    if not bvj_cache.changed_mid_run(kind, p, t0):
        return False
    # (r662) a REGULAR file whose ctime moved but whose mtime did not was linked or re-owned, not rewritten: the image boxes
    # hard-link the staging rootfs into their copies, and every new link moves the source inode's ctime — 13 rows read "an input
    # changed while the suite ran" for a rootfs file nothing wrote. Content and mode are the stamp's own fingerprint (same()).
    try:
        st_ = os.stat(p) if kind not in ("lstat", "lookupl", "link") else os.lstat(p)
    except OSError:
        return True
    import stat as stat_mod
    if stat_mod.S_ISREG(st_.st_mode) and st_.st_mtime < t0 - bvj_cache.MARGIN_S:
        return False
    return True


def same(kind, stored, now):
    """is the stored fingerprint the current one? A regular file's stat fingerprint ("reg:size:mtime:ctime:mode") and a system
    file's ("sys:size:mtime:ctime:ino:mode") are compared WITHOUT ctime / inode (r662: a box's hard link moved the staging rootfs's
    ctimes, so every row reading it went stale right after its stamp); everything else byte for byte"""
    if stored == now:
        return True
    if not (isinstance(stored, str) and isinstance(now, str)):
        return False
    a, b = stored.split(":"), now.split(":")
    if a[0] == b[0] == "reg" and len(a) == len(b) == 5:
        return a[1:3] + a[4:] == b[1:3] + b[4:]
    if a[0] == b[0] == "sys" and len(a) == len(b) == 6:
        return a[1:3] + a[5:] == b[1:3] + b[5:]
    return False


SCRATCH_LISTING = "omci-utils-ng/build/scratch"
# the shared build OUTPUT dirs: rows build into them concurrently through make (2026-10-26, r664's blesses: every full run left
# test-rules-replay-mutants unstamped — "listdir build/mips changed while the suite ran"); every file a row READS there stays an
# input by its content, only the directory's listing is not
SHARED_LISTINGS = (SCRATCH_LISTING, "omci-utils-ng/build/mips", "omci-utils-ng/build/host")


def ignored_listing(kind, p):
    """the LISTING of the shared test work area (every row makes and removes its own dirs there) or of a shared build output dir
    (rows build into it concurrently): no verdict depends on it — the files read there are inputs by their content"""
    return kind == "listdir" and p.rstrip("/") in tuple(os.path.join(TOP, x) for x in SHARED_LISTINGS)


HOST_GUARD_STUBBED = {"/usr/bin/systemctl", "/usr/bin/loginctl", "/usr/bin/busctl", "/usr/bin/dbus-send", "/usr/bin/gdbus",
                      "/run/dbus/system_bus_socket", "/sbin/reboot", "/sbin/poweroff", "/sbin/halt", "/sbin/shutdown",
                      "/usr/sbin/reboot", "/usr/sbin/poweroff", "/usr/sbin/halt", "/usr/sbin/shutdown", "/bin/systemctl"}


# every test's work directory under build/scratch is the run's own (made, filled and read by the row — much of it by processes
# inside an image box, whose writes the tracer cannot see); only the PINNED reference builds there are inputs (a commit's tree,
# built by a recipe whose text is itself an input)
_RUN_SCOPED = {}


def run_scoped(p):
    """under THIS repository's omci-utils-ng/build/scratch (anchored at TOP: the selftest's own tree lives inside scratch)"""
    rx = _RUN_SCOPED.get(TOP)
    if rx is None:
        rx = _RUN_SCOPED[TOP] = re.compile(re.escape(TOP) + r"/omci-utils-ng/build/scratch/(?!(n2ref|lhref|rtlast)(/|$))")
    return rx.match(p) is not None


def ignored_input(p, extra):
    if p.startswith(("/proc/", "/sys/", "/dev/", "/run/", "/tmp/", "/var/tmp/")) or p in ("/proc", "/sys", "/dev", "/run", "/tmp"):
        return True
    if "/__pycache__/" in p or p.endswith("/__pycache__"):
        return True      # Python's bytecode cache: validated against its source, which is an input (a sourceless foo.pyc outside it IS a module)
    if "/.git/objects/" in p or p.endswith("/.git/objects"):
        return True      # content-addressed and append-only: a rev a row names is read through refs / HEAD, which stay inputs
    home = os.path.expanduser("~")
    if p.startswith((home + "/.cache/", home + "/.config/chromium", home + "/.config/dconf/", home + "/.pki/", home + "/snap/")):
        return True
    # port_scoping/scripts/host_guard.sh binds a logging stub over these inside the guard (reboot / poweroff / halt / shutdown are
    # links to systemctl on this host): a row run in the guard saw the stub, the check outside sees the real file (r662: "stat
    # /sbin/reboot changed" on every check). And an unpacked image's etc/mtab is a link into /proc/mounts.
    if p in HOST_GUARD_STUBBED or p.endswith("/etc/mtab"):
        return True
    # a host file that is a link INTO a runtime tree is that tree's (r681: /etc/resolv.conf -> /run/systemd/resolve/stub-resolv.conf,
    # rewritten by every network change — a link drop between a suite and build_verify unstamped ten LuCI rows)
    if p.startswith("/etc/") and os.path.islink(p):
        r = os.path.realpath(p)
        if r.startswith(("/proc/", "/sys/", "/dev/", "/run/", "/tmp/", "/var/tmp/")):
            return True
    # run-scoped scratch, not inputs (r662): every work directory under build/scratch but the pinned references (RUN_SCOPED) —
    # status_json.<pid> (a new pid every run), a pinned commit's ref_src/<rev>/ extraction, each sandbox's own tree
    if run_scoped(p):
        return True
    return any(p == x or p.startswith(x.rstrip("/") + "/") for x in extra)


def trace_inputs(tdir, written, broken):
    """every line trace under tdir (suite_profile's <target>/<line>/tr.<pid>) -> [(kind, path)]; `written` collects every path
    the traced processes created or wrote; a trace that cannot be parsed adds its reason to `broken`"""
    out = []
    for line in sorted(glob.glob(os.path.join(tdir, "*"))):
        ins, msg, _n = line_inputs(tdir, line, written, broken)
        out += ins
        if msg:
            print(msg)
    return out


def line_inputs(tdir, line, written, broken):
    """one recipe line's trace dir (<tdir>/<line>/tr.<pid>…) -> (its inputs [(kind, path)], the box-internal note or None, the number of
    trace files read); `written` and `broken` as trace_inputs'"""
    import bvj_cache
    if os.path.exists(os.path.join(line, "fsrec")):
        return fsrec_line_inputs(tdir, line, written, broken)
    files = glob.glob(os.path.join(line, "tr.*"))
    if not files:
        broken.append("no trace files in %s" % os.path.relpath(line, os.path.dirname(tdir)))
        return [], None, 0
    try:
        cwd = open(os.path.join(line, "cwd")).read().strip()
        boxed = []
        ins, _why = bvj_cache.analyse(bvj_cache.parse_trace(files), cwd, written=written, boxed=boxed)
        if boxed:
            # W932: a process inside tools/image_box.py runs under pivot_root, so strace names neither its directory fds nor its
            # cwd; what such a process reads is the box's copy, made by the row's own (traced) process outside the box from the
            # sources and the rootfs it copied in — those reads ARE recorded. The unresolvable events are skipped and counted.
            return ins, ("suite_stamp: %s: %d box-internal event(s) the tracer could not name, skipped (first: %s)"
                         % (os.path.relpath(line, os.path.dirname(tdir)), len(boxed), boxed[0][:80])), len(files)
        return ins, None, len(files)
    except (bvj_cache.Broken, OSError, IndexError, ValueError, AssertionError) as e:
        broken.append("unparsable trace (%s)" % str(e)[:120])
        return [], None, len(files)


def fsrec_line_inputs(tdir, line, written, broken):
    """W1167: a line recorded by fsrec (wrap.sh's <line>/fsrec marker; the demux wrote <line>/ev and <line>/fsrec.json) -> the same
    (inputs, box note, files read) as a strace line. The events go through the same bvj_cache.analyse(), their paths absolute (the
    kernel resolved them). An incomplete record (a loss, a setuid process, an escape, an unreadable path) is `broken`: no stamp."""
    import bvj_cache
    import fsrec
    why = fsrec.line_verdict(line)
    if why:
        broken.append(why)
        return [], None, 0
    try:
        cwd = open(os.path.join(line, "cwd")).read().strip()
        boxed = []
        ins, _why = bvj_cache.analyse(fsrec.line_events(os.path.join(line, "ev"), boxed), cwd, written=written, boxed=boxed)
    except (bvj_cache.Broken, OSError, ValueError) as e:
        broken.append("unreadable record (%s)" % str(e)[:200])
        return [], None, 1
    note = None
    if boxed:
        note = ("suite_stamp: %s: %d event(s) whose base left the process's root (a detached mount), skipped (first: %s)"
                % (os.path.relpath(line, os.path.dirname(tdir)), len(boxed), boxed[0][:80]))
    return ins, note, 1


# ---------------------------------------------------------------------------------------------- the input recorder (W1167)
RECORDERS = ("fsrec", "strace")


def recorder_choice():
    """-> (recorder, why): "fsrec" (the eBPF recorder, port_scoping/scripts/fsrec.py) when it is installed and healthy, else
    "strace" with the reason. $SUITE_STAMP_RECORDER=strace forces strace; =fsrec makes an unusable fsrec a REFUSAL (Refused), never
    a silent strace run. Until the orchestrator retires strace both stay (W1167: proven equal first, recorder_equiv.py)."""
    want = os.environ.get("SUITE_STAMP_RECORDER", "")
    if want not in ("",) + RECORDERS:
        raise Refused("SUITE_STAMP_RECORDER=%s: want fsrec, strace or unset" % want)
    if want == "strace":
        return "strace", "SUITE_STAMP_RECORDER=strace"
    import fsrec
    ok, why = fsrec.health()
    if ok:
        return "fsrec", why
    if os.environ.get(fsrec.ENV_NONE):
        # W1330: the launch above found it unusable OUTSIDE the sandbox — its reason, not this process's: inside host_guard's bwrap
        # a root-owned recorder reads as uid 65534
        why = "%s (fsrec.py launch, outside the sandbox)" % os.environ[fsrec.ENV_NONE]
    if want == "fsrec":
        raise Refused("SUITE_STAMP_RECORDER=fsrec, but fsrec is not usable: %s" % why)
    return "strace", "fsrec not usable: %s" % why


# ---------------------------------------------------------------------------------------------- the parse pool (W1143)
PARSE_MB = 512          # one parse worker's RAM budget (W1143: a line trace's parse peaked at 17-31 MB on behaviour rows, 165 MB and 310 MB on
                        # the 1.7 GB and 3.1 GB single-line mutants rows;
                        # a worker the low-memory reaper kills anyway is retried alone, parse_traces)
PARSE_RESERVE_MB = 3072  # MemAvailable kept for the desktop and the stamping process itself, as bv_jobs.sh keeps


def parse_jobs(units):
    """how many parse workers: $SUITE_STAMP_PARSE_JOBS when set (1 = the serial parse, in this process), else min(16, the CPUs
    this process may run on, (MemAvailable − PARSE_RESERVE_MB) / PARSE_MB, the number of units) — bv_jobs.sh's CPU and RAM rule"""
    env = os.environ.get("SUITE_STAMP_PARSE_JOBS", "")
    if env.isdigit() and int(env) > 0:
        return max(1, min(int(env), units))
    try:
        cpus = len(os.sched_getaffinity(0))
    except (AttributeError, OSError):
        cpus = os.cpu_count() or 1
    try:
        avail = [int(l.split()[1]) // 1024 for l in open("/proc/meminfo") if l.startswith("MemAvailable:")][0]
    except (OSError, IndexError, ValueError):
        avail = 0
    return max(1, min(16, cpus, (avail - PARSE_RESERVE_MB) // PARSE_MB, units))


TRACE_RETRY_ROOT = "/dev/shm"   # tmpfs: where a row that failed traced and passed untraced is traced once more (W1143 + W1144)
RETRY_MAX_MB = 2048             # never more than this in RAM for the retry, whatever is free


def _tree_size(d):
    n = 0
    for root, _dirs, files in os.walk(d):
        for f in files:
            try:
                n += os.lstat(os.path.join(root, f)).st_size
            except OSError:
                pass
    return n


def retry_fits(need):
    """-> (True, "") when a retry trace of about `need` bytes (its first trace's size) may live in RAM: twice it under RETRY_MAX_MB,
    under the tmpfs's free space and under MemAvailable less PARSE_RESERVE_MB; else (False, why). The bulk of a suite's traces does
    not fit (r678: 5-7 GB per mutants run on a 22 GB machine with 7-10 GB available; W1143's 2-row mutants sample alone wrote 4.8 GB)"""
    if not os.path.isdir(TRACE_RETRY_ROOT):
        return False, "no %s" % TRACE_RETRY_ROOT
    try:
        avail = [int(l.split()[1]) * 1024 for l in open("/proc/meminfo") if l.startswith("MemAvailable:")][0]
        free = shutil.disk_usage(TRACE_RETRY_ROOT).free
    except (OSError, IndexError, ValueError) as e:
        return False, "RAM not measurable (%s)" % e
    want = 2 * max(need, 1 << 20)
    limit = min(RETRY_MAX_MB << 20, free, avail - (PARSE_RESERVE_MB << 20))
    if want > limit:
        return False, "their first trace was %.0f MB; twice that exceeds the RAM bound (%.0f MB: %d MB cap, %s free %.0f MB, " \
                      "MemAvailable − %d MB = %.0f MB)" % (need / 1e6, limit / 1e6, RETRY_MAX_MB, TRACE_RETRY_ROOT, free / 1e6,
                                                         PARSE_RESERVE_MB, (avail - (PARSE_RESERVE_MB << 20)) / 1e6)
    return True, ""


def _unit_size(line):
    try:
        with os.scandir(line) as it:
            return sum(e.stat(follow_symlinks=False).st_size for e in it)
    except OSError:
        return 0


def _parse_unit(tdir, t, line):
    """a pool worker: parse one line trace -> (t, line, inputs, written, broken, note, trace files read). The PARENT deletes the
    trace once it holds the result: a worker killed after its parse (the pool terminates every worker when one dies) loses no trace"""
    written, broken = set(), []
    ins, msg, n = line_inputs(os.path.join(tdir, t), line, written, broken)
    return t, line, ins, written, broken, msg, n


def _pool_unit(tdir, t, line):
    """what a worker runs: _parse_unit looked up in the worker's (forked) module, so a selftest mutant of it reaches the pool"""
    return globals()["_parse_unit"](tdir, t, line)


# ---------------------------------------------------------------------------------------------- the stream parse (W1161)
SAN_RX = r"lib[almt]san\.so"            # a sanitiser runtime in a trace: its row's verdict is an untraced run (do_run)
STREAM_JOBS = 2                         # stream-parse workers during the rows (SCHED_IDLE); SUITE_STAMP_STREAM_JOBS=N, 0 = off


def _sanitised_dir(d):
    """does any trace file under d name a sanitiser runtime (grep -rlqE, the same test do_run applies to a target's dir)"""
    return subprocess.run(["grep", "-rlqE", SAN_RX, d], capture_output=True).returncode == 0


def _stream_unit(tdir, t, line):
    """a stream worker: one finished line trace -> (_parse_unit's result, its trace bytes, sanitised?) — everything the stamping
    later needs from the trace, taken before the parent deletes it"""
    r = globals()["_parse_unit"](tdir, t, line)
    # an fsrec line ran untraced by ptrace, so leak detection was ON: no sanitiser re-run is needed (W1167)
    return r, _unit_size(line), (False if os.path.exists(os.path.join(line, "fsrec")) else _sanitised_dir(line))


def _idle_worker():
    """a stream worker runs only on CPU time nothing else wants (SCHED_IDLE; nice 19 where that is refused): the rows it runs
    beside are the timing rows host_starve.py meters"""
    try:
        os.sched_setscheduler(0, os.SCHED_IDLE, os.sched_param(0))
    except (AttributeError, OSError):
        try:
            os.nice(19)
        except OSError:
            pass


def stream_jobs():
    """$SUITE_STAMP_STREAM_JOBS when set (0 = no stream parse), else min(STREAM_JOBS, (MemAvailable − PARSE_RESERVE_MB) / PARSE_MB)"""
    env = os.environ.get("SUITE_STAMP_STREAM_JOBS", "")
    if env.isdigit():
        return int(env)
    try:
        avail = [int(l.split()[1]) // 1024 for l in open("/proc/meminfo") if l.startswith("MemAvailable:")][0]
    except (OSError, IndexError, ValueError):
        avail = 0
    return max(0, min(STREAM_JOBS, (avail - PARSE_RESERVE_MB) // PARSE_MB))


class StreamParse:
    """W1161 (TASKS #723): the traced rows' line traces parsed WHILE the suite runs. suite_profile's wrap.sh writes <line>/done
    once that line's strace has exited (the trace is whole); every second this thread hands each finished line to a pool of
    `jobs` SCHED_IDLE workers (_stream_unit: the same _parse_unit the stamping runs, plus the line's size and its sanitiser
    answer) and deletes the line's trace as soon as the parent holds the result. r678's zip: the mutants suite's traces reached
    35 GB on disk and their parse was the stamping's tail; now a row's trace lives until the rows after it have run a little, and
    only what is still unparsed when the rows end is parsed then (parse_traces, with these results as `pre`). Exactness: a unit's
    result is _parse_unit on the same complete files, so the stamp is the post-run parse's. A worker that fails or dies leaves its
    line (and every line not yet handed out, once the pool is broken) on disk for the post-run parse — a trace is never dropped."""

    def __init__(self, tdir, jobs):
        import threading
        self.tdir, self.jobs = tdir, jobs
        self.pre, self.sizes, self.san, self.seen, self.errors = {}, {}, {}, set(), []
        self.stop_ev = threading.Event()
        self.th = threading.Thread(target=self._loop, name="suite_stamp-stream", daemon=True)

    def start(self):
        if self.jobs > 0:
            self.th.start()
        return self

    def stop(self):
        """wait for the lines already handed out (the rows are over: their workers now have the CPUs) -> self"""
        self.stop_ev.set()
        if self.th.is_alive():
            self.th.join()
        return self

    def _loop(self):
        import concurrent.futures, multiprocessing
        ex = concurrent.futures.ProcessPoolExecutor(max_workers=self.jobs, mp_context=multiprocessing.get_context("fork"),
                                                    initializer=_idle_worker)
        inflight, broken = {}, False
        try:
            while True:
                for f in [f for f in inflight if f.done()]:
                    u = inflight.pop(f)
                    try:
                        r, size, san = f.result()
                    except Exception as e:      # noqa: BLE001 — a dead worker breaks the pool: the rest waits for the post-run parse
                        self.errors.append("%s: %s" % (os.path.relpath(u[1], self.tdir), e.__class__.__name__))
                        broken = True
                        continue
                    self.pre[u], self.sizes[u], self.san[u] = r, size, san
                    shutil.rmtree(u[1], ignore_errors=True)
                if self.stop_ev.is_set():
                    if not inflight:
                        return
                    time.sleep(0.2)
                    continue
                if not broken and len(inflight) < self.jobs:
                    for done in sorted(glob.glob(os.path.join(self.tdir, "*", "*", "done"))):
                        line = os.path.dirname(done)
                        u = (os.path.basename(os.path.dirname(line)), line)
                        if u in self.seen:
                            continue
                        self.seen.add(u)
                        try:
                            inflight[ex.submit(_stream_unit, self.tdir, u[0], line)] = u
                        except Exception:     # noqa: BLE001 — a broken pool refuses work: the post-run parse takes the line
                            broken = True
                            break
                        if len(inflight) >= self.jobs:
                            break
                self.stop_ev.wait(1.0)
        finally:
            ex.shutdown(wait=True, cancel_futures=True)

    def target_san(self, t):
        return any(v for (tt, _l), v in self.san.items() if tt == t)

    def target_bytes(self, t):
        return sum(v for (tt, _l), v in self.sizes.items() if tt == t)


def parse_traces(tdir, jobs=None, pre=None):
    """every target's traces under tdir, each read ONCE and deleted as soon as it is read -> ({target: (inputs, broken)}, written,
    {target: trace files read}, jobs, trace bytes, units). The units are the recipe lines (<target>/<line>), largest first, over `jobs` worker
    processes (parse_jobs): r678's mutants stamping parsed 5-7 GB of traces on ONE core for over an hour with the machine idle.
    The result is the serial parse's, exactly: a target's inputs are its lines' in sorted line order, `broken` likewise, `written`
    the union, the box notes printed in that order. A unit whose worker died (the low-memory reaper, a crash) is BROKEN for its
    target — a trace is never dropped silently: its row is not stamped and runs again. `pre` (W1161): {(target, line path):
    _parse_unit's result} the stream parse already holds (their traces are gone) — merged in their line order as if parsed here;
    the counts returned are the post-run parse's own (jobs, bytes and units it parsed)."""
    pre = pre or {}
    disk = sorted(os.listdir(tdir)) if os.path.isdir(tdir) else []
    todo_units = [(t, line) for t in disk for line in sorted(glob.glob(os.path.join(tdir, t, "*"))) if (t, line) not in pre]
    targets = sorted(set(disk) | {t for t, _l in pre})
    units = sorted(set(todo_units) | set(pre), key=lambda u: (targets.index(u[0]), u[1]))
    jobs = jobs or parse_jobs(len(todo_units))
    size = {u: _unit_size(u[1]) for u in todo_units}
    got, written = dict(pre), set()
    units, all_units = todo_units, units
    if jobs <= 1:
        for t, line in units:
            got[(t, line)] = _parse_unit(tdir, t, line)
            shutil.rmtree(line, ignore_errors=True)
    else:
        import concurrent.futures, multiprocessing
        ctx = multiprocessing.get_context("fork")
        todo, why = sorted(units, key=lambda u: -size[u]), {}
        # a worker that DIES (the low-memory reaper, a crash) breaks the whole pool: every unit not finished then fails with it. So
        # the failed units go round again — once more in a pool, then each ALONE in its own worker, so only the unit that kills its
        # worker ends BROKEN (its target's rows are not stamped) and the others are parsed
        for attempt in (1, 2, 3):
            if not todo:
                break
            fail = []
            for batch in ([todo] if attempt < 3 else [[u] for u in todo]):
                with concurrent.futures.ProcessPoolExecutor(max_workers=min(jobs, len(batch)), mp_context=ctx) as ex:
                    fut = {ex.submit(_pool_unit, tdir, t, line): (t, line) for t, line in batch}
                    for f in concurrent.futures.as_completed(fut):
                        try:
                            got[fut[f]] = f.result()
                            shutil.rmtree(fut[f][1], ignore_errors=True)      # read: deleted now, by the parent
                        except Exception as e:  # BrokenProcessPool, MemoryError, a pickling failure: the unit was not parsed
                            fail.append(fut[f])
                            why[fut[f]] = "%s: %s" % (e.__class__.__name__, str(e)[:80])
            todo = sorted(fail, key=lambda u: -size[u])
        for t, line in todo:
            got[(t, line)] = (t, line, [], set(), ["trace parse worker failed on %s (%s)" % (os.path.relpath(line, tdir),
                                                                                          why[(t, line)])], None, 0)
    parsed, ntr, of = {}, {}, {}
    for u in all_units:
        of.setdefault(u[0], []).append(u)
    for t in targets:
        ins, broken = [], []
        for u in of.get(t, ()):
            r = got.get(u)
            if r is None:
                broken.append("trace of %s was not parsed" % os.path.relpath(u[1], tdir))
                continue
            ins += r[2]
            written |= r[3]
            broken += r[4]
            if r[5]:
                print(r[5])
            ntr[t] = ntr.get(t, 0) + r[6]
        # first occurrences only, in order: a target's lines read the same files over and over (a compile target's 372 lines), and
        # every row's inputs are deduplicated the same way after the concatenation — the same list, first occurrence first
        parsed[t] = (list(dict.fromkeys(ins)), broken)
        shutil.rmtree(os.path.join(tdir, t), ignore_errors=True)
    return parsed, written, ntr, jobs, sum(size.values()), len(units)


def esc(t):
    return t.replace("/", "__")


def write_stamp(suite, name, cmd, inputs, cost, store, recorder="strace"):
    """cost: run_costs()'s for the row — {"wall", "cpu", "span", "cp"} in seconds (W1166 E: until W1167 every stamp said "wall": 0.0,
    the literal do_run passed)"""
    d = store_dir(suite, store)
    os.makedirs(d, exist_ok=True)
    p = row_path(suite, name, cmd, store)
    cost = cost or {}
    rec = {"suite": suite, "row": name, "cmd": cmd, "stamped": time.strftime("%Y-%m-%dT%H:%M:%S%z"), "t": time.time(),
           "head": _git("rev-parse", "--short=12", "HEAD")[1], "recorder": recorder,
           "wall": round(cost.get("wall", 0.0), 3), "cpu": round(cost.get("cpu", 0.0), 3), "span": round(cost.get("span", 0.0), 3),
           "cp": round(cost.get("cp", 0.0), 3), "swait": round(cost.get("swait", 0.0), 1), "mwait": round(cost.get("mwait", 0.0), 1),
           "inputs": inputs}
    tmp = p + ".tmp.%d" % os.getpid()
    with open(tmp, "w") as f:
        json.dump(rec, f)
    os.replace(tmp, p)


# ---------------------------------------------------------------------------------------------- cost on record (W1166 E, W1167)
# The critical path each suite may take before the pre-flight WARNS (seconds; bless_preflight.py runs `cost --budget`): a creep alarm,
# not a gate. The numbers and their reasons live in BUDGET_FILE (TASKS #834 part BL8: a data file, so a re-set edits no tool every
# stamped row that imports this one read); re-set one from `cost`, its numbers in its "why". A missing or unreadable file = no budget.
BUDGET_FILE = os.path.join(REPO, "port_scoping", "bless_timing", "suite_budgets.json")


def _budgets(path=BUDGET_FILE):
    try:
        j = json.load(open(path))
    except (OSError, ValueError):
        return {}
    return {k: float(v["s"]) for k, v in j.items() if isinstance(v, dict) and "s" in v}


BUDGET_S = _budgets()


def run_costs(sp, todo, out, db):
    """-> ({row: {"wall", "cpu", "span", "cp"}}, run span, (critical path s, [targets])) from suite_profile's <out>/records.tsv.
    A make row's wall / CPU = the sum over every target of its closure that RAN in this run (depth-1 recipe lines); "cp" = the
    longest chain of such targets through make's prerequisites (with -j: the lower bound of the row's span); "span" = its first
    line's start to its last line's end. A cmds row: its own line(s), cp = wall. Wall and CPU are what wrap.sh's /usr/bin/time saw."""
    import suite_profile
    recs = suite_profile.records(out)
    mode = "cmds" if sp["kind"] == "cmds" else "make"
    by = {x["target"]: x for x in suite_profile.summarise(recs, mode)}
    d1 = [r for r in recs if r["depth"] == 1]
    span = (max(r["end"] for r in d1) - min(r["start"] for r in d1)) if d1 else 0.0
    rows = {}
    if mode == "cmds":
        for n, _ in todo:
            x = by.get(n)
            if x:
                rows[n] = {"wall": x["wall"], "cpu": x["cpu"], "span": x["span"], "cp": x["wall"],
                           "swait": x.get("slot_wait", 0.0), "mwait": x.get("mem_wait", 0.0)}
        top = max(((by[n]["wall"], [n]) for n, _ in todo if n in by), default=(0.0, []))
        return rows, span, top
    deps = db[0] if db else {}
    memo = {}

    def cpath(t, stack):
        if t in memo:
            return memo[t]
        best = (0.0, [])
        for d_ in sorted(deps.get(t, ())):
            if d_ not in stack:
                c = cpath(d_, stack | {t})
                if c[0] > best[0]:
                    best = c
        w = by[t]["wall"] if t in by else 0.0
        memo[t] = (w + best[0], ([t] if t in by else []) + best[1])
        return memo[t]
    saved = sys.getrecursionlimit()
    sys.setrecursionlimit(max(saved, 20000))
    try:
        top = (0.0, [])
        for n, g in todo:
            cl = [t for t in closure(deps, [g]) if t in by] if deps else ([g] if g in by else [])
            if not cl:
                continue
            c = cpath(g, frozenset())
            rows[n] = {"wall": sum(by[t]["wall"] for t in cl), "cpu": sum(by[t]["cpu"] for t in cl),
                       "span": max(by[t]["last"] for t in cl) - min(by[t]["first"] for t in cl), "cp": c[0],
                       "swait": sum(by[t].get("slot_wait", 0.0) for t in cl), "mwait": sum(by[t].get("mem_wait", 0.0) for t in cl)}
            if c[0] > top[0]:
                top = c
    finally:
        sys.setrecursionlimit(saved)
    return rows, span, top


def cost_lines(suite, rows, span=None, top=None, budget=None):
    """the cost summary: [span,] critical path (+ its chain), the five heaviest rows; over the budget -> a WARN line last"""
    out = []
    if span is not None:
        out.append("suite_stamp: %s cost — this run's span %.0f s" % (suite, span))
    cp = top[0] if top else max((c.get("cp", 0.0) for c in rows.values()), default=0.0)
    chain = " <- ".join(top[1][:6]) + (" …" if top and len(top[1]) > 6 else "") if top and top[1] else \
        (max(rows, key=lambda n: rows[n].get("cp", 0.0)) if rows else "")
    out.append("suite_stamp: %s critical path %.0f s (%s)" % (suite, cp, chain or "nothing ran"))
    heavy = sorted(rows.items(), key=lambda kv: -kv[1].get("wall", 0.0))[:5]
    if heavy:
        # TASKS #834 part BL3c: "is this row long, or was it waiting?" — its cases' summed wait for a slot of the test pool, and
        # of that the part with a slot free and the memory not (tools/test_slots.py, recorded per line by suite_profile)
        out.append("suite_stamp: %s heaviest rows: %s" % (suite, "; ".join(
            "%s %.0f s wall, %.0f CPU-s%s" % (n, c.get("wall", 0.0), c.get("cpu", 0.0),
                                             ", its cases waited %.0f s for a slot (%.0f s of it for memory)" % (c["swait"], c.get("mwait", 0.0))
                                             if c.get("swait") else "") for n, c in heavy)))
    if budget is not None and cp > budget:
        out.append("suite_stamp: WARN %s's critical path %.0f s is over its budget %d s (port_scoping/bless_timing/suite_budgets.json): a row grew — shard it, or re-set "
                   "the budget from this line with a reason" % (suite, cp, budget))
    return out, cp


def do_cost(suite, store=None, budget=False):
    """`cost`: the suite's cost ON RECORD — every row's last stamp (wall, CPU, cp) -> the critical path (the largest row cp) and the
    five heaviest rows; with --budget rc 4 when over BUDGET_S (bless_preflight prints it as WARN, never a failure). rc 0 · 4 over
    budget · 2 BROKEN PROBE (the rows cannot be read). A row stamped before W1167 has no cost: counted, not guessed."""
    rows = suite_rows(suite)
    if rows is None:
        print("suite_stamp: %s BROKEN PROBE: its rows cannot be read" % suite)
        return 2
    have, none = {}, []
    for n, c in rows:
        try:
            rec = json.load(open(row_path(suite, n, c, store)))
        except (OSError, ValueError):
            none.append(n)
            continue
        if "cp" in rec:                  # a W1167 stamp (one before it said "wall": 0.0, nothing else)
            have[n] = rec
        else:
            none.append(n)
    if not have:
        print("suite_stamp: %s cost — no row has a cost on record yet (%d row(s): stamped before W1167, or never)" % (suite, len(rows)))
        return 0
    # a row stamped from a strace run carries strace's wall (~3x the row's own, W1166 §2): reported, never held against the budget
    fs = {n: r for n, r in have.items() if r.get("recorder") == "fsrec"}
    st = {n: r for n, r in have.items() if r.get("recorder") != "fsrec"}
    cp = 0.0
    if fs:
        lines, cp = cost_lines(suite, fs, budget=BUDGET_S.get(suite) if budget else None)
        print("\n".join(lines))
    if st:
        lines, _ = cost_lines(suite + " (rows last run under strace: their wall is the traced one, not held against the budget)", st)
        print("\n".join(lines))
    if none:
        print("suite_stamp: %s cost — %d of %d row(s) have no cost on record (not in the numbers above)" % (suite, len(none), len(rows)))
    return 4 if budget and fs and cp > BUDGET_S.get(suite, float("inf")) else 0


# ---------------------------------------------------------------------------------------------- the recorded waiver (W1048)
class Refused(Exception):
    pass


def waiver():
    """-> ({suite: [row, ...]}, why) from $SUITE_WAIVE / $SUITE_WAIVE_WHY — ({}, "") when SUITE_WAIVE is unset or empty; raises
    Refused for a waive without a why, an entry that is not suite:row, an unknown suite"""
    raw = os.environ.get("SUITE_WAIVE", "").strip()
    why = " ".join(os.environ.get("SUITE_WAIVE_WHY", "").split())
    if not raw:
        return {}, ""
    if not why:
        raise Refused("SUITE_WAIVE=%s is set but SUITE_WAIVE_WHY is empty: a waiver must say why (the user's word, the host-load "
                      "failure)" % raw)
    out = {}
    for e in raw.split(","):
        e = e.strip()
        if not e:
            continue
        s, sep, r = e.partition(":")
        s, r = s.strip(), r.strip()
        if not sep or not s or not r:
            raise Refused("SUITE_WAIVE entry '%s' is not suite:row" % e)
        if s not in SUITES:
            raise Refused("SUITE_WAIVE entry '%s': there is no suite '%s' (suites: %s)" % (e, s, ", ".join(sorted(SUITES))))
        if r not in out.setdefault(s, []):
            out[s].append(r)
    if not out:
        raise Refused("SUITE_WAIVE=%s names no row" % raw)
    return out, why


def apply_waiver(suite, rows):
    """-> (rows without the waived ones, [waived names], why); raises Refused (waiver()'s, or a waived row that is not a row of
    this suite)"""
    w, why = waiver()
    names = w.get(suite, [])
    have = {n for n, _ in rows}
    unknown = [r for r in names if r not in have]
    if unknown:
        raise Refused("SUITE_WAIVE names %s, not a row of the %s suite (see: suite_stamp.py --suite %s rows)"
                      % (", ".join("%s:%s" % (suite, r) for r in unknown), suite, suite))
    return [x for x in rows if x[0] not in names], names, why


def waived_lines(suite, names, why):
    return ["WAIVED %s:%s — %s" % (suite, n, why) for n in names]


def waived_tail(names, why):
    return ("; %d row(s) WAIVED, not run, not stamped: %s (%s)" % (len(names), ", ".join(names), why)) if names else ""


def do_waived(manifest=None):
    """`waived`: the waiver validated against EVERY suite it names -> `waived=<suite:row,...> why=<text>` (the manifest's line);
    with a manifest path, that file's waived= line is replaced by it (removed when no waiver is in force)"""
    try:
        w, why = waiver()
        for suite in sorted(w):
            rows = suite_rows(suite)
            if rows is None:
                print("suite_stamp: %s BROKEN PROBE: its rows cannot be read" % suite)
                return 2
            apply_waiver(suite, rows)
    except Refused as e:
        print("suite_stamp: WAIVER REFUSED — %s; nothing ran" % e)
        return 3
    line = ("waived=%s why=%s" % (",".join("%s:%s" % (s, r) for s in sorted(w) for r in w[s]), why)) if w else ""
    for suite in sorted(w):
        print("\n".join(waived_lines(suite, w[suite], why)), file=sys.stderr)
    if line:
        print(line)
    if manifest:
        try:
            keep = [l for l in open(manifest).read().splitlines() if not l.startswith("waived=")]
        except OSError as e:
            print("suite_stamp: waived --manifest %s: %s" % (manifest, e), file=sys.stderr)
            return 2
        tmp = manifest + ".tmp.%d" % os.getpid()
        with open(tmp, "w") as f:
            f.write("".join(l + "\n" for l in keep + ([line] if line else [])))
        os.replace(tmp, manifest)
    return 0


def do_check(suite, explain=False, store=None, quiet=False):
    try:
        waiver()
    except Refused as e:
        print("suite_stamp: WAIVER REFUSED — %s; nothing ran" % e)
        return 3, None
    dirty = dirty_paths(suite)
    if dirty and not store and not os.environ.get("SUITE_STAMP_STORE"):
        print("suite_stamp: %s DIRTY — uncommitted change(s) in a keyed tree, so a run here says nothing about the commit: " % suite
              + "; ".join(dirty[:5]) + (" …" if len(dirty) > 5 else ""))
        return 3, None
    rows = suite_rows(suite)
    if rows is None:
        print("suite_stamp: %s BROKEN PROBE: its rows cannot be read" % suite)
        return 2, None
    try:
        rows, waived, why = apply_waiver(suite, rows)
    except Refused as e:
        print("suite_stamp: WAIVER REFUSED — %s; nothing ran" % e)
        return 3, None
    if not quiet:
        for l in waived_lines(suite, waived, why):
            print(l)
    fp = Fp()
    miss, newest = [], ""
    # --explain on a make suite: every goal's recipe is fingerprinted (in parallel) — one that cannot be is said on its row, because
    # `run` refuses the suite for it (W1334 ST1)
    probes = recipe_probes(suite, [c for _, c in rows]) if explain and SUITES[suite]["kind"] == "make" else {}
    for n, c in rows:
        ok, x = row_state(suite, n, c, fp, store)
        if ok:
            newest = max(newest, x.get("stamped", ""))
        else:
            miss.append((n, c, x))
        if explain:
            nofp = probes.get(c, (True, None))[1]
            print("  %-4s %-44s %s%s" % ("ok" if ok else "MISS", n, ("stamped %s" % x.get("stamped")) if ok else x,
                                         ("; ITS RECIPE CANNOT BE FINGERPRINTED (`run` refuses the suite): %s" % nofp) if nofp else ""))
    if explain and probes:
        bad = recipe_unfingerprinted(probes)
        print("suite_stamp: %s — %s" % (suite, ("%d goal(s) whose recipe cannot be fingerprinted, so `run` refuses the suite: %s"
                                               % (len(bad), ", ".join(g for g, _ in bad))) if bad else
                                        "every goal's recipe fingerprinted"))
    if not quiet:
        if miss:
            # W1276: a host file behind the misses is said first, in plain words — the bless shows only this line
            hosts = {}
            for _n, _c, w_ in miss:
                m_ = re.match(r"a host file changed: (\S+)", w_)
                if m_:
                    hosts[m_.group(1)] = hosts.get(m_.group(1), 0) + 1
            head = "".join(" — a host file changed: %s (%d row(s))" % (p_, k_) for p_, k_ in
                           sorted(hosts.items(), key=lambda x: -x[1])[:3])
            print("suite_stamp: %s has %d of %d row(s) without a passing run for their current inputs%s: %s%s" % (
                suite, len(miss), len(rows), head, "; ".join("%s (%s)" % (n, w) for n, _, w in miss[:6]) + (" …" if len(miss) > 6 else ""),
                waived_tail(waived, why)))
        else:
            print("suite_stamp: %s PASSED for these inputs — all %d row(s) stamped (newest %s)%s" % (suite, len(rows), newest,
                                                                                                    waived_tail(waived, why)))
    return (1 if miss else 0), (rows, miss, waived, why)


class RecorderBroken(Exception):
    pass


def recorder_started(out, rec):
    """after suite_profile: under fsrec, a recorder that never started means NOTHING ran (suite_profile refuses to run unrecorded)"""
    if rec != "fsrec":
        return
    try:
        s = open(os.path.join(out, "fsrec.status")).readline().strip()
    except OSError:
        s = "suite_profile wrote no fsrec.status (it did not start: %s)" % (
            open(os.path.join(out, "fsrec.err")).read().strip()[:200] if os.path.exists(os.path.join(out, "fsrec.err")) else "no log")
    if s.startswith("the recorder did not start") or s.startswith("suite_profile wrote no"):
        raise RecorderBroken(s)


def run_rows(suite, todo, out, traced=True, rec="strace"):
    """run `todo` [(name, cmd)] through suite_profile.py (recorded into <out>/trace by `rec`) -> {name: rc}; wall per name in <out>.
    rec "fsrec" (W1167): suite_profile adopts the recorder of the `fsrec.py launch` above (its pipe passed down), or runs under one
    started here; each line in its own cgroup under the recorder; nothing is ptraced, so leak detection stays on and the run is the
    verdict"""
    sp = SUITES[suite]
    import bvj_cache
    env = dict(os.environ, SUITE_STARVED_LOG=os.path.join(out, "starved.log"))
    env.pop("SUITE_RECORDER", None)
    pre, fds = [], ()
    if traced and rec == "fsrec":
        import fsrec
        env.update(SUITE_TRACE_DIR=os.path.join(out, "trace"), SUITE_RECORDER="fsrec")
        a = fsrec.adopted()
        if a:
            fds = (a[0],)       # the recorder `fsrec.py launch` started above (suite_run_guarded.sh: outside host_guard)
        else:
            pre = [sys.executable, os.path.join(PS, "fsrec.py"), "launch", "--"]     # one, here (outside any sandbox)
    elif traced:
        env.update(SUITE_TRACE_DIR=os.path.join(out, "trace"), SUITE_TRACE_SYSCALLS=bvj_cache.MODELLED + "," + bvj_cache.UNMODELLED)
        # LeakSanitizer refuses to run under ptrace ("does not work under ptrace") and aborts the sanitised host helpers: the TRACED
        # run (it records inputs) keeps ASan but not leak detection; a row whose trace loaded libasan gets its verdict from an
        # untraced run with leak detection on (do_run), so no leak can be stamped as a pass
        env["ASAN_OPTIONS"] = (env.get("ASAN_OPTIONS", "") + ":detect_leaks=0").lstrip(":")
    else:
        env.pop("SUITE_TRACE_DIR", None)
    prof = pre + [sys.executable, os.path.join(PS, "suite_profile.py")]
    if sp["kind"] == "cmds":
        lst = os.path.join(out, "list.tsv")
        with open(lst, "w") as f:
            f.write("".join("%s\t%s\n" % r for r in todo))
        argv = prof + ["cmds", "--list", lst, "-j", str(sp["jobs"]), "--out", out]
        subprocess.call(argv, cwd=TOP, env=env, pass_fds=fds)
        recorder_started(out, rec if traced else None)
        rcs = {}
        for l in open(os.path.join(out, "records.tsv"), errors="replace"):
            f = l.rstrip("\n").split("\t")
            if len(f) > 3:
                rcs[f[0]] = int(f[3] or 0)
        return {n: rcs.get(n, 127) for n, _ in todo}
    argv = prof + ["make", "--dir", os.path.join(TOP, sp["dir"]), "--out", out, "-k", "--"] + [g for _, g in todo]
    print("suite_stamp: %s" % " ".join(shlex.quote(x) for x in argv), flush=True)
    subprocess.call(argv, cwd=TOP, env=env, pass_fds=fds)
    recorder_started(out, rec if traced else None)
    txt = open(os.path.join(out, "make.log"), errors="replace").read()
    sys.stdout.write(txt[-20000:] if len(txt) > 20000 else txt)
    failed = {}
    for m in re.finditer(r"^make(?:\[\d+\])?: \*\*\* \[(.+?)\] Error (\d+)\s*$", txt, re.M):
        failed[m.group(1).split(": ")[-1]] = int(m.group(2))
    for m in re.finditer(r"^make(?:\[\d+\])?: Target '?`?([^'`]+)'? not remade because of errors", txt, re.M):
        failed.setdefault(m.group(1), 2)
    db = make_db(os.path.join(TOP, sp["dir"]))
    deps = db[0] if db else {}
    res = {}
    for n, g in todo:
        bad = [failed[t] for t in closure(deps, [g]) if t in failed]
        res[n] = (bad[0] if bad else 0) if deps else (failed.get(g, 0))
    return res


def _proc_start(pid):
    """a process's start time in clock ticks since boot (/proc/<pid>/stat field 22) — with the pid, its identity; None when gone"""
    try:
        with open("/proc/%d/stat" % pid) as f:
            return f.read().rsplit(")", 1)[1].split()[19]
    except (OSError, IndexError, ValueError):
        return None


def own_trace(out):
    """mark a run's work dir with its owner (pid + start time), so a later run can tell a dead run's traces from a live one's"""
    start = _proc_start(os.getpid())
    if start is not None:            # no identity, no owner file: such a dir is never pruned
        with open(os.path.join(out, "owner"), "w") as f:
            f.write("%d %s\n" % (os.getpid(), start))


def prune_stale_traces(tmp=None):
    """delete the trace/ dir of every earlier run whose owner is gone (W1052: a run killed before its stamps — the low-memory
    reaper, a SIGKILL — left 17-22 GB per mutants run in /tmp, four of them at once); its logs stay. A work dir without an owner
    file (written before W1052) is never touched: nothing says its run is over. A dead run's RAM retry dir (TRACE_RETRY_ROOT,
    W1143) goes whole -> [deleted trace dirs]"""
    gone = []
    ram = [] if tmp else glob.glob(os.path.join(TRACE_RETRY_ROOT, "suite_*.retry.*"))
    for d in glob.glob(os.path.join(tmp or tempfile.gettempdir(), "suite_*.*")) + ram:
        tr, own = (d if d in ram else os.path.join(d, "trace")), os.path.join(d, "owner")
        try:
            pid, start = open(own).read().split()
            pid = int(pid)
        except (OSError, ValueError):
            continue
        if os.path.isdir(tr) and _proc_start(pid) != start:
            shutil.rmtree(tr, ignore_errors=True)
            gone.append(tr)
            print("suite_stamp: deleted the traces of a run that ended without its stamps (pid %d): %s" % (pid, tr), flush=True)
    return gone


def do_run(suite, run_all=False, store=None, only=None):
    """`run`: the rows without a valid stamp (run_all: every row; only: just these names — `run --rows`, W1166 D) are run, recorded,
    and each that passed is stamped"""
    rc0, x = do_check(suite, store=store, quiet=True)
    if rc0 in (2, 3):
        do_check(suite, store=store)
        return rc0
    rows, miss, waived, why = x
    if only is not None:
        names = {n for n, _ in rows}
        bad = [n for n in only if n not in names]
        if bad:
            print("suite_stamp: --rows: %s %s not a row of the %s suite (suite_stamp.py --suite %s rows; a waived row is not run)"
                  % (", ".join(bad), "is" if len(bad) == 1 else "are", suite, suite))
            return 2
    for l in waived_lines(suite, waived, why):
        print(l, flush=True)
    todo = [(n, c) for n, c in rows] if run_all else [(n, c) for n, c, _ in miss]
    if only is not None:
        todo = [(n, c) for n, c in todo if n in only]
    scope = "all" if run_all else "inputs changed"
    if only is not None:
        scope = "--rows %s%s" % (",".join(only), ", all of them" if run_all else ", those without a valid stamp")
    if not todo:
        print("suite_stamp: %s PASSED for these inputs — %s, nothing to run%s" % (suite, ("the %d row(s) named are stamped" % len(only))
                                                                                if only is not None else ("all %d row(s) stamped" % len(rows)),
                                                                                waived_tail(waived, why)))
        return 0
    # a make goal's expanded recipes before the run: one that differs after it (a makefile edited meanwhile) is not stamped; one that
    # cannot be fingerprinted could never be stamped, so the suite is REFUSED here, before any row runs (W1334 ST1)
    recipe_before = {}
    if SUITES[suite]["kind"] == "make":
        probes = recipe_probes(suite, [c for _, c in todo])
        bad = recipe_unfingerprinted(probes)
        if bad:
            print("suite_stamp: %s REFUSED — %d goal(s) whose recipe cannot be fingerprinted, so a pass could not be stamped; "
                  "nothing ran: %s" % (suite, len(bad), unfingerprinted_text(bad)))
            return 3
        recipe_before = {c: f for c, (f, _w) in probes.items()}
    try:
        rec, rwhy = recorder_choice()
    except Refused as e:
        print("suite_stamp: REFUSED — %s; nothing ran" % e)
        return 3
    print("suite_stamp: %s — %d of %d row(s) to run (%s); recorder %s (%s)" % (suite, len(todo), len(rows), scope, rec, rwhy),
          flush=True)
    prune_stale_traces()
    out = tempfile.mkdtemp(prefix="suite_%s." % suite)
    own_trace(out)
    retry_dir = None              # the RAM trace of the traced-failed rows' second run (W1143), if any
    # W1161: each finished line's trace is parsed and deleted WHILE the rows run (StreamParse; SUITE_STAMP_STREAM_JOBS=0: off)
    stream = StreamParse(os.path.join(out, "trace"), stream_jobs())
    try:
        t0 = time.time()
        # the tree's version-control index(es) by their entries before the run: a `git status` anyone runs meanwhile rewrites the stat
        # cache and moves the file's times, which alone is not "an input changed while the suite ran" (W1143; judge() below)
        index_before = {p: git_index_fp(p) for p in index_paths()}
        # the git CONFIG by its bytes before the run (W1330): git rewrites it whole through config.lock even when nothing in it
        # changes — a branch deletion (`git branch -D`, every agent worktree's cleanup) rewrites the common dir's config, which every
        # worktree of the repository shares; r683's bless left five luci-mutants rows unstamped on ".git/config" with the same bytes
        config_before = {p: file_sha(p) for p in git_config_paths()}
        # each resolution the stamps list, before the run (W1330): a parent directory's times are not a resolution (resolve_snapshot)
        resolve_before = resolve_snapshot(suite, store)
        # the lookup tables the stamps list, before the run (W1276): one rewritten meanwhile is judged on the row's own entries
        tables_before = table_snapshot(suite, store)
        stream.start()
        try:
            res = run_rows(suite, todo, out, rec=rec)
        except RecorderBroken as e:
            print("suite_stamp: %s BROKEN PROBE — the recorder did not start, nothing ran: %s" % (suite, e))
            return 2
        finally:
            t_drain = time.time()
            stream.stop()                 # the lines already handed out finish; the rest is parse_traces' below
            t_drain = time.time() - t_drain
        t_rows = time.time() - t0
        # STRACE ONLY — the three passes that exist because ptrace interferes (W1166 §2): a row that fails UNDER TRACING is re-run
        # untraced (that run is its verdict: tracing never manufactures a result), a sanitised row's verdict is an untraced run with
        # leak detection on, a timing row that failed traced is traced once more in RAM. Under fsrec nothing is ptraced: the run
        # is the verdict, leak detection was on, the timing was the rows' own — none of them runs.
        failed = [(n, c) for n, c in todo if res[n] != 0] if rec == "strace" else []
        only_traced = set()
        if failed:
            out2 = tempfile.mkdtemp(prefix="suite_%s.untraced." % suite)
            res2 = run_rows(suite, failed, out2, traced=False)
            for n, _ in failed:
                if res2[n] == 0:
                    only_traced.add(n)
                res[n] = res2[n]
            if all(res2[n] == 0 for n, _ in failed):
                shutil.rmtree(out2, ignore_errors=True)     # kept (its logs) only when a row also fails untraced
        sp = SUITES[suite]
        db = make_db(os.path.join(TOP, sp["dir"])) if sp["kind"] == "make" else None
        tdir = os.path.join(out, "trace")
        # rows whose traced run loaded a sanitiser runtime ran with leak detection OFF: their verdict is an untraced run with it on
        t_san = time.time()
        asan, san_of = [], {}

        def sanitised(t):
            # one scan per target (W1143: a target in many goals' closures — the 372-line compile targets of the mutants suite — was
            # grepped again for every goal that did not short-circuit on an earlier one)
            if t not in san_of:
                san_of[t] = stream.target_san(esc(t)) or _sanitised_dir(os.path.join(tdir, esc(t)))
            return san_of[t]
        for n, c in (todo if rec == "strace" else ()):
            if res[n] != 0 or n in only_traced:
                continue
            names = [n] if sp["kind"] == "cmds" else [t for t in closure(db[0], [c]) if os.path.isdir(os.path.join(tdir, esc(t)))]
            if any(sanitised(t) for t in names):
                asan.append((n, c))
        t_san = time.time() - t_san
        if asan:
            print("suite_stamp: %d row(s) ran a sanitised program (leak detection is off under strace): their verdict is an untraced run"
                  % len(asan), flush=True)
            out3 = tempfile.mkdtemp(prefix="suite_%s.lsan." % suite)
            res3 = run_rows(suite, asan, out3, traced=False)
            for n, _ in asan:
                res[n] = res3[n]
            if all(res3[n] == 0 for n, _ in asan):
                shutil.rmtree(out3, ignore_errors=True)
        # W1143 + W1144: a row that failed TRACED and passed untraced is, for the timing rows, strace blocking on its own writes to a
        # disk trace under fsync load (W1144: lv_latency failed 3/3 with the trace on ext4, passed 3/3 on tmpfs). Such rows get ONE
        # more traced run with the trace in RAM (TRACE_RETRY_ROOT), when their first trace's size fits the RAM bound; a pass there
        # is stamped from THAT trace (merged with the first one's — more inputs, never fewer). The bulk of a run's traces stays on
        # disk: a mutants run writes 5-20 GB, more than this machine's RAM (retry_fits). Their verdict is already the untraced run
        # (leak detection on), so they skip the sanitiser re-run above.
        retried = set()
        if only_traced:
            rows_ = [(n, c) for n, c in todo if n in only_traced]
            need = sum(_tree_size(os.path.join(tdir, esc(t))) + stream.target_bytes(esc(t)) for t in sorted({t for n, c in rows_ for t in (
                [n] if sp["kind"] == "cmds" else closure(db[0], [c]))}))
            ok, why_not = retry_fits(need)
            if ok:
                print("suite_stamp: %d row(s) failed traced and passed untraced: one more traced run with the trace in RAM (%s, %.0f MB "
                      "expected): %s" % (len(rows_), TRACE_RETRY_ROOT, need / 1e6, ", ".join(n for n, _ in rows_)), flush=True)
                retry_dir = tempfile.mkdtemp(prefix="suite_%s.retry." % suite, dir=TRACE_RETRY_ROOT)
                own_trace(retry_dir)
                res4 = run_rows(suite, rows_, retry_dir)
                for n, _ in rows_:
                    if res4[n] == 0:
                        retried.add(n)
                only_traced -= retried
            else:
                print("suite_stamp: %d row(s) failed traced and passed untraced, not re-run in RAM: %s" % (len(rows_), why_not),
                      flush=True)
        # every path ANY traced process of this run created or wrote (failed rows included) — the suite's own work, never an
        # input that "changed while the suite ran"; analysed once, before any row's inputs are judged. Each target's traces are read
        # ONCE (W1052: a target in many goals' closures was re-parsed per goal) and deleted as soon as they are read — tens of GB on a
        # mutants run; what a row's stamp needs (its inputs, the parse failures) is kept per target. W1143: in a pool of workers,
        # one recipe line per unit (parse_traces) — the run's rows are over, the machine is otherwise idle
        t_parse = time.time()
        parsed, written, _ntr, pjobs, pbytes, punits = parse_traces(tdir, pre=stream.pre)
        sbytes, sunits = sum(stream.sizes.values()), len(stream.pre)
        if retry_dir:
            rp, rw, _n, _j, rb, ru = parse_traces(os.path.join(retry_dir, "trace"))
            for t, (ins_, br_) in rp.items():
                a_ins, a_br = parsed.get(t, ([], []))
                parsed[t] = (list(dict.fromkeys(a_ins + ins_)), a_br + br_)
            written |= rw
            pbytes, punits = pbytes + rb, punits + ru
            shutil.rmtree(retry_dir, ignore_errors=True)
        t_parse = time.time() - t_parse
        t_judge = time.time()

        def row_inputs(n, c):
            """-> (the row's observed inputs, its parse failures) — built when the row is judged, never all rows at once (a mutants
            goal's list held every compile line's inputs: W1143)"""
            broken = []
            if sp["kind"] == "cmds":
                got, b = parsed.get(esc(n), ([], []))
                ins = list(got)
                broken += b
            else:
                deps, phony, recipe, mfl = db
                cl = closure(deps, [c])
                ins = []
                for t in sorted(cl):
                    if esc(t) in parsed:
                        got, b = parsed[esc(t)]
                        ins += got
                        broken += b
                    if t not in phony:
                        p = t if t.startswith("/") else os.path.join(TOP, sp["dir"], t)
                        if os.path.isfile(p):
                            ins.append(("file", os.path.normpath(p)))
                ins.append(("recipe", "%s::%s" % (os.path.join(TOP, sp["dir"]), c)))
            return ins, broken
        extra = [out, os.path.dirname(store_dir(suite, store))]
        written_dirs = {os.path.dirname(w) for w in written}
        fp = Fp()
        stamped, unstamped = [], []
        dirty = dirty_paths(suite)
        # W1166 E: each row's wall / CPU / critical path from this run's records (the RAM retry's rows: the first, traced run's)
        costs, run_span, run_top = run_costs(sp, todo, out, db)
        # W1167: a recorder session that did not end whole (it died, a loss no line could be charged with, an unregistered cgroup)
        # stamps NOTHING of this run
        run_bad = None
        if rec == "fsrec":
            import fsrec
            run_bad = fsrec.run_status(out)
        # W1143: what is decided about one (kind, path) — not an input / changed mid-run / its fingerprint — and its in-box names do
        # not depend on the row, and the goals of a make suite share most of their closure (every mutants goal holds the same
        # compile targets' inputs): each is decided once, for every row that lists it
        expanded, judged = {}, {}

        def expand(ins):
            out_ = []
            for x in ins:
                r = expanded.get(x)
                if r is None:
                    r = expanded[x] = expand_inputs([x])
                out_ += r
            return out_

        def changed_across_run(kind, p):
            """did an input the run's snapshots hold change between the run's start and now? None: no snapshot holds it (the times
            decide). The git config by its bytes and a resolution by its result are decided by the snapshot ALONE — the same is
            unchanged whatever the times say (rewritten whole, a parent's temp file), a difference is a change whatever they say
            (a link retargeted moves no time this test reads: the link is a path component, not the path). The index stays
            times-first (index_before: the same entries after a rewrite are unchanged)."""
            if kind in ("file", "stat", "lstat") and config_before.get(p) is not None:
                return file_sha(p) != config_before[p]
            if kind == "resolve" and resolve_before.get(p) is not None:
                return fp(kind, p) != resolve_before[p]
            return None

        def judge(kind, p):
            r = judged.get((kind, p))
            if r is None:
                if ignored_input(p, extra) or own_work(kind, p, written, written_dirs) or ignored_listing(kind, p):
                    r = ("skip",)
                else:
                    moved = changed_across_run(kind, p)
                    if moved is None:
                        moved = mid_run(kind, p, t0) and not (index_before.get(p) is not None and fp(kind, p) == index_before[p])
                    r = ("mid",) if moved else ("fp", fp(kind, p))
                judged[(kind, p)] = r
            return r
        for n, c in todo:
            if res[n] != 0:
                continue
            if n in only_traced:
                unstamped.append((n, "the traced run failed and the untraced re-run passed (an input changed in between, or tracing "
                                     "interfered — the row runs again next time)%s" % (
                                         "; the traced run with the trace in RAM failed too" if retry_dir else "")))
                continue
            if run_bad:
                unstamped.append((n, "the recorder's session was incomplete: %s" % run_bad))
                continue
            ins_n, broken_n = row_inputs(n, c)
            if broken_n:
                unstamped.append((n, broken_n[0]))
                continue
            if dirty and not store and not os.environ.get("SUITE_STAMP_STORE"):
                unstamped.append((n, "the tree became DIRTY during the run"))
                continue
            inputs, nwhy = [], None  # not `why`: that is the waiver's reason, printed below (W1052)
            ins_x = list(dict.fromkeys(expand(ins_n)))
            tables = {}              # a lookup table the row read -> was it rewritten while the suite ran (W1276)
            for kind, p in ins_x:
                j = judge(kind, p)
                if j[0] == "skip":
                    continue
                if kind in ("file", "stat", "lstat") and fp.table(p) is not None:
                    tables[p] = tables.get(p, False) or j[0] == "mid"
                    continue
                if j[0] == "mid":
                    nwhy = change_why(kind, p, mid=True)
                    break
                f = j[1]
                if kind == "recipe" and f != recipe_before.get(c):
                    nwhy = "its recipes changed while the suite ran (a makefile was edited)"
                    break
                if f is None and (not p.startswith(TOP + "/") or any(p.startswith(r + "/") for r in box_roots())):
                    continue      # an in-box name with no host meaning (readlink of a path that is a link only inside the box)
                if f is None:
                    nwhy = "cannot fingerprint %s %s" % (kind, p)
                    break
                inputs.append([kind, p, f])
            if not nwhy and tables:
                paths = [p for _k, p in ins_x]
                for p, moved in tables.items():
                    tag, ent = fp.table(p)
                    names = set(TABLE_MODELS[tag][1](paths, ent))
                    old_t = tables_before.get(p) if moved else None
                    if old_t is not None and old_t[0] == tag:
                        names |= set(TABLE_MODELS[tag][1](paths, old_t[1]))
                    names = sorted(names)
                    f = table_fp(tag, ent, names)
                    if moved and (old_t is None or old_t[0] != tag or table_fp(tag, old_t[1], names) != f):
                        nwhy = change_why("table", p, mid=True)
                        break
                    inputs.append(["table", p, f])
            if nwhy:
                unstamped.append((n, nwhy))
                continue
            write_stamp(suite, n, c, inputs, costs.get(n), store, recorder=rec)
            stamped.append((n, len(inputs)))
        t_judge = time.time() - t_judge
        shutil.rmtree(tdir, ignore_errors=True)      # the traces (GBs on a full suite) are read; a failure keeps only the row logs
        print("suite_stamp: stamping %.0f s — sanitiser scan %.0f s, trace parse %.0f s (%d line trace(s), %.1f GB, %d worker(s)), "
              "inputs judged and fingerprinted %.0f s (%d distinct); parsed while the rows ran: %d line trace(s), %.1f GB (%d "
              "SCHED_IDLE worker(s), %.0f s to finish after them%s)" % (
                  t_san + t_parse + t_judge, t_san, t_parse, punits, pbytes / 1e9, pjobs, t_judge, len(judged), sunits,
                  sbytes / 1e9, stream.jobs, t_drain, "; %d left to the stamping: %s" % (len(stream.errors), stream.errors[0])
                  if stream.errors else ""), flush=True)
        bad = [(n, res[n]) for n, _ in todo if res[n] != 0]
        for n, w in unstamped:
            print("suite_stamp: NOT STAMPED %s — %s" % (n, w))
        print("suite_stamp: %s — the rows ran %.0f s, recorded by %s%s" % (suite, t_rows, rec, "" if rec == "fsrec" else (
            "; strace's re-runs (untraced, leak detection, RAM retry) are not in that number")))
        for l in cost_lines(suite, costs, run_span, run_top, BUDGET_S.get(suite) if rec == "fsrec" else None)[0]:
            print(l)
        print("suite_stamp: %s — %d row(s) unchanged (not run), %d run: %d passed and stamped (%s inputs), %d passed not stamped, %d failed%s%s"
              % (suite, len(rows) - len(todo), len(todo), len(stamped), sum(k for _, k in stamped), len(unstamped), len(bad),
                 (": " + ", ".join("%s rc %d" % x for x in bad)) if bad else "", waived_tail(waived, why)))
        if bad:
            if all(r == RC_STARVED for _, r in bad):
                print("suite_stamp: the %s suite did NOT PASS and did NOT FAIL (rc 8): %d row(s) BROKEN PROBE, host starved (rc %d) — "
                      "no FAIL; those rows are not stamped — re-run on a quieter host (per-row lines: %s)" % (
                          suite, len(bad), RC_STARVED, os.path.join(out, "starved.log")))
                return 8
            print("suite_stamp: the %s suite FAILED (per-row logs: %s/logs)" % (suite, out))
            return 5
        if only_traced:
            # a row that failed under tracing and passed untraced is not stamped and runs again next time; its traced logs are the only
            # record of WHY it failed (the r666 bless: a test-status-json failure nobody could read afterwards) — kept, traces already gone
            print("suite_stamp: the traced run's logs of %s kept: %s/logs" % (", ".join(sorted(only_traced)), out))
            return 0
        shutil.rmtree(out, ignore_errors=True)
        return 0
    finally:
        # the traces (GBs on a full suite) never outlive the run, whatever ended it — a failing row keeps its logs, not its
        # traces; a run that was KILLED cannot get here, and the next run deletes its traces (prune_stale_traces)
        stream.stop()
        shutil.rmtree(os.path.join(out, "trace"), ignore_errors=True)
        if retry_dir:
            shutil.rmtree(retry_dir, ignore_errors=True)     # in RAM: never left behind

def do_forget(suite, since, store=None):
    n = 0
    for p in glob.glob(os.path.join(store_dir(suite, store), "*.json")):
        try:
            if json.load(open(p)).get("t", 0) >= since:
                os.remove(p)
                n += 1
        except (OSError, ValueError):
            pass
    print("suite_stamp: %s — %d row stamp(s) written since %d deleted" % (suite, n, since))
    return 0


def run_lock_take(what, store):
    """W1142: a run of the REAL store holds the repo's run lock (port_scoping/scripts/run_lock.py) — the tree must not move while
    the rows read it. Inside a bless / zip (their token in the environment) nothing is taken; another run holding it -> False
    (refused, said). An experiment's own --stamps store and the selftest's SUITE_STAMP_TOP take no lock. -> fd, None or False"""
    if store or os.environ.get("SUITE_STAMP_TOP") or TOP != REPO:
        return None      # (W1167) TOP != REPO: the selftest's fixture tree, set in-process — it took the REAL lock (rc 4 under a bless)
    try:
        import run_lock
    except ImportError:
        return None
    try:
        fd, _tok = run_lock.acquire(what, REPO)
    except run_lock.Held as e:
        print("suite_stamp: REFUSED — %s holds the run lock; %s not started (port_scoping/scripts/run_lock.py status)" % (
            run_lock.describe(e.args[0]), what), file=sys.stderr)
        return False
    except OSError as e:
        print("suite_stamp: WARNING — the run lock cannot be taken (%s); running without it" % e, file=sys.stderr)
        return None
    return fd


def run_lock_drop(fd):
    if fd:
        import run_lock
        run_lock.release(fd, REPO)


def main(argv):
    if argv in (["-h"], ["--help"]):
        print(__doc__)
        return 0
    if argv == ["--selftest"]:
        return selftest()
    if argv == ["--list"]:
        print("\n".join(sorted(SUITES)))
        return 0
    if argv[:1] == ["targets"] and argv[1:] in ([], ["--explain"]):
        return do_targets(explain=bool(argv[1:]))
    if argv == ["waived"] or (len(argv) == 3 and argv[:2] == ["waived", "--manifest"]):
        return do_waived(argv[2] if len(argv) == 3 else None)
    suite, store = "omci-utils-ng", None
    while argv[:1] in (["--suite"], ["--stamps"]) and len(argv) >= 2:
        if argv[0] == "--suite":
            suite = argv[1]
        else:
            store = os.path.abspath(argv[1])
        argv = argv[2:]
    if suite not in SUITES or not argv:
        print(__doc__.split("\n\n")[0], file=sys.stderr)
        return 2
    if argv == ["check"] or argv == ["check", "--explain"]:
        return do_check(suite, explain=len(argv) == 2, store=store)[0]
    if argv == ["recipes"]:
        return do_recipes(suite)
    if argv[:1] == ["run"]:
        rest, run_all, only = argv[1:], False, None
        while rest:
            if rest[0] == "--all":
                run_all, rest = True, rest[1:]
            elif rest[0] == "--rows" and len(rest) >= 2 and only is None:
                only = [x for x in rest[1].split(",") if x]
                if not only:
                    print("suite_stamp: --rows names no row", file=sys.stderr)
                    return 2
                rest = rest[2:]
            else:
                print("suite_stamp: run: unknown argument %r (run [--all] [--rows NAME[,NAME...]])" % rest[0], file=sys.stderr)
                return 2
        lk = run_lock_take("suite_stamp.py --suite %s run%s" % (suite, (" --rows " + ",".join(only)) if only else ""), store)
        if lk is False:
            return 4
        try:
            return do_run(suite, run_all=run_all, store=store, only=only)
        finally:
            run_lock_drop(lk)
    if argv in (["cost"], ["cost", "--budget"]):
        return do_cost(suite, store, budget=len(argv) == 2)
    if argv == ["rows"]:
        rows = suite_rows(suite)
        if rows is None:
            print("suite_stamp: %s BROKEN PROBE: its rows cannot be read" % suite)
            return 2
        print("\n".join("%s\t%s" % r for r in rows))
        return 0
    if len(argv) == 2 and argv[0] == "forget-since" and argv[1].isdigit():
        return do_forget(suite, int(argv[1]), store)
    print(__doc__.split("\n\n")[0], file=sys.stderr)
    return 2


# ---------------------------------------------------------------------------------------------- selftest
def selftest():
    import io, contextlib
    global TOP
    ok = True
    saved_top, saved, saved_budget = TOP, {k: dict(v) for k, v in SUITES.items()}, dict(BUDGET_S)
    # not under /tmp: /tmp is not an input (ignored_input), so a fixture there would record nothing
    sd = os.path.join(REPO, "omci-utils-ng", "build", "scratch")
    os.makedirs(sd, exist_ok=True)
    d = tempfile.mkdtemp(prefix="suite_stamp_selftest.", dir=sd)
    checks = []
    saved_tmp = tempfile.tempdir
    # an ambient waiver (or a launch's no-recorder reason, W1330) biases nothing here
    saved_env = {k: os.environ.pop(k, None) for k in ("SUITE_WAIVE", "SUITE_WAIVE_WHY", "SUITE_FSREC_NONE")}
    # the clauses up to "recorder:" are strace's (a row failing only when ptraced, the RAM retry, a stamp's recorder "strace"): pinned
    # to strace, or a host where fsrec is installed and healthy runs them under fsrec and five fail (W1185, measured 2026-11-09);
    # the recorder clauses below set / clear it themselves, and the fsrec path patches recorder_choice
    saved_env["SUITE_STAMP_RECORDER"] = os.environ.get("SUITE_STAMP_RECORDER")
    os.environ["SUITE_STAMP_RECORDER"] = "strace"
    G = globals()
    try:
        TOP = d
        tempfile.tempdir = d             # the runs' output dirs (kept on a FAIL) go with the fixture
        env = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@t")

        def w(rel, txt):
            p = os.path.join(d, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "w").write(txt)
            time.sleep(0.3)              # a fixture written just now would read as "changed while the suite ran"
        log = os.path.join(d, "ran.log")                 # NOT under /tmp-ignored paths for the fixtures; the log is a write only
        w("omci-utils-ng/src/a.c", "v1\n")
        w("inputs/a.txt", "A1\n")
        w("inputs/b.txt", "B1\n")
        w("inputs/c.txt", "C1\n")
        w("port_scoping/suites/s.tsv", "ra\tcat inputs/a.txt >/dev/null && echo ra >> %s\n"
                                       "rb\tcat inputs/b.txt >/dev/null && echo rb >> %s\n"
                                       "rc\tcat inputs/c.txt >/dev/null && test \"$(cat inputs/c.txt)\" = C1 && echo rc >> %s\n"
          % (log, log, log))
        mk = ("XMSG := ok\nBEHAVIOUR_TESTS := test-x test-y\n.PHONY: test-x test-y print-vars test-behaviour test-mutants\n"
              "test-behaviour: $(BEHAVIOUR_TESTS)\ntest-mutants:\n"
              "build/x: src/x.c\n\tmkdir -p build && cp src/x.c build/x\n"
              "test-x: build/x\n\tgrep -q $(XMSG) build/x && echo test-x >> %s\n"
              "test-y:\n\tcat src/y.txt >/dev/null && echo test-y >> %s\n"
              "print-vars:\n\t@$(foreach v,$(VARS),printf '%%s=%%s\\n' '$(v)' '$(strip $($(v)))';)\n" % (log, log))
        w("ng/Makefile", mk)
        w("ng/src/x.c", "ok 1\n")
        w("ng/src/y.txt", "y1\n")
        with open(os.path.join(d, ".gitignore"), "w") as f:
            f.write("omci-utils-ng/build/\nng/build/\nran.log\nstore/\n")
        for c in (["init", "-q"], ["add", "-A"], ["commit", "-qm", "x"]):
            subprocess.run(["git", "-C", d] + c, check=True, capture_output=True, env=env)
        store = os.path.join(d, "store")
        SUITES["fc"] = {"kind": "cmds", "list": "port_scoping/suites/s.tsv", "jobs": 2, "dirty": ["omci-utils-ng"]}
        SUITES["fm"] = {"kind": "make", "dir": "ng", "goals": "BEHAVIOUR_TESTS", "dirty": ["omci-utils-ng"]}

        def run(*a):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(io.StringIO()):
                rc = main(list(a))
            return rc, buf.getvalue()

        def ran():
            got = open(log).read().split() if os.path.exists(log) else []
            if os.path.exists(log):
                os.remove(log)
            return sorted(got)
        checks.append(("check before any stamp → 1", run("--suite", "fc", "--stamps", store, "check")[0] == 1))
        # the shared listings: build/scratch, build/mips, build/host are not inputs as LISTINGS; a file read there, another dir's
        # listing and a non-listdir access stay inputs
        checks.append(("listings: the shared build dirs' listings are ignored, nothing else",
                       all(ignored_listing("listdir", os.path.join(d, x)) for x in SHARED_LISTINGS) and
                       not ignored_listing("listdir", os.path.join(d, "omci-utils-ng/build/mips/sub")) and
                       not ignored_listing("listdir", os.path.join(d, "omci-utils-ng/src")) and
                       not ignored_listing("file", os.path.join(d, "omci-utils-ng/build/mips"))))
        seen_tr, _pt = [], G["parse_traces"]

        def spy(td, jobs=None, pre=None):
            r = _pt(td, jobs, pre)
            seen_tr.append((td, dict(r[2])))
            return r
        G["parse_traces"] = spy
        try:
            rc, o = run("--suite", "fc", "--stamps", store, "run")
        finally:
            G["parse_traces"] = _pt
        checks.append(("cmds: a cold run runs every row and stamps them (rc 0)", rc == 0 and ran() == ["ra", "rb", "rc"]
                       and run("--suite", "fc", "--stamps", store, "check")[0] == 0))
        checks.append(("traces (W1052): each row's traces are read ONCE (they existed, with strace files) and are gone after the "
                       "stamping, the run's work dir too", len(seen_tr) == 1 and sorted(seen_tr[0][1]) == ["ra", "rb", "rc"]
                       and all(k > 0 for k in seen_tr[0][1].values()) and not glob.glob(os.path.join(seen_tr[0][0], "*"))
                       and not glob.glob(os.path.join(d, "suite_fc.*"))))
        rc, o = run("--suite", "fc", "--stamps", store, "run")
        checks.append(("cmds: a second run runs NOTHING (every input unchanged)", rc == 0 and ran() == []))
        w("inputs/b.txt", "B2\n")
        rc, o = run("--suite", "fc", "--stamps", store, "check")
        checks.append(("cmds: one input changed → check 1 naming only that row", rc == 1 and "rb (" in o and "ra (" not in o))
        rc, o = run("--suite", "fc", "--stamps", store, "run")
        checks.append(("cmds: ... and run re-runs only that row", rc == 0 and ran() == ["rb"]))
        w("inputs/c.txt", "C2\n")
        rc, o = run("--suite", "fc", "--stamps", store, "run")
        checks.append(("cmds: a row that FAILS → rc 5, no stamp (it runs again)", rc == 5 and
                       run("--suite", "fc", "--stamps", store, "check")[0] == 1))
        kept = [x for x in glob.glob(os.path.join(d, "suite_fc.*")) if ".untraced." not in x and ".lsan." not in x]
        checks.append(("traces (W1052): a FAILING run keeps its row logs, not its traces", len(kept) == 1
                       and os.path.isdir(os.path.join(kept[0], "logs")) and not os.path.exists(os.path.join(kept[0], "trace"))))
        # a KILLED run (no `finally`) leaves its traces: the next run deletes them when the owner is gone — never a live run's, never
        # a dir without an owner file
        pr = os.path.join(d, "prune")
        dead = subprocess.Popen(["true"])
        dead.wait()
        for nm, own in (("suite_x.dead", "%d %s\n" % (dead.pid, _proc_start(os.getpid()))),
                        ("suite_x.reused", "%d 0\n" % os.getpid()),
                        ("suite_x.live", "%d %s\n" % (os.getpid(), _proc_start(os.getpid()))), ("suite_x.noowner", None)):
            os.makedirs(os.path.join(pr, nm, "trace", "t"))
            os.makedirs(os.path.join(pr, nm, "logs"))
            if own:
                open(os.path.join(pr, nm, "owner"), "w").write(own)
        with contextlib.redirect_stdout(io.StringIO()):
            gone = prune_stale_traces(pr)
        checks.append(("traces (W1052): a dead or pid-reused owner's traces are pruned, its logs kept; a live owner's and an "
                       "ownerless dir's are not", sorted(os.path.basename(os.path.dirname(x)) for x in gone)
                       == ["suite_x.dead", "suite_x.reused"]
                       and all(os.path.isdir(os.path.join(pr, nm, "logs")) for nm in ("suite_x.dead", "suite_x.reused"))
                       and all(os.path.isdir(os.path.join(pr, nm, "trace")) for nm in ("suite_x.live", "suite_x.noowner"))))
        # bounded memory: a ~13 MB synthetic trace (150 overlapping processes) is parsed and analysed in a child; its peak RSS may
        # not grow past MEM_BOUND_KB — the mutant (the whole trace held as one list, the pre-W1052 parse) must exceed it
        mt = os.path.join(d, "memtrace")
        os.makedirs(mt)
        for k in range(150):
            with open(os.path.join(mt, "tr.%d" % (100 + k)), "w") as fh:
                fh.write("".join('%.6f openat(AT_FDCWD</x>, "/x/in/f%d", O_RDONLY|O_CLOEXEC) = 3</x/in/f%d>\n'
                                 % (1000 + k * 1e-4 + j * 1e-5, j % 50, j % 50) for j in range(1000)))
        code = ("import sys, os, glob, resource; sys.path.insert(0, sys.argv[1]); import bvj_cache\n"
                "fs = glob.glob(os.path.join(sys.argv[2], 'tr.*')); r0 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss\n"
                "ev = bvj_cache.parse_trace(fs)\nev = list(ev) if sys.argv[3] == 'list' else ev\n"
                "ins, _ = bvj_cache.analyse(ev, '/x', written=set(), boxed=[])\n"
                "print(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss - r0, len(ins))")
        grow = {}
        for how in ("stream", "list"):
            r = subprocess.run([sys.executable, "-c", code, PS, mt, how], capture_output=True, text=True)
            f = r.stdout.split()
            grow[how] = (int(f[0]), int(f[1])) if r.returncode == 0 and len(f) == 2 else (None, None)
        checks.append(("bounded memory (W1052): a 13 MB trace grows the parse's peak RSS by %s KB (bound %d KB), every input seen; "
                       "the mutant holding the whole trace grows it by %s KB" % (grow["stream"][0], MEM_BOUND_KB, grow["list"][0]),
                       grow["stream"][1] == 50 and grow["list"][1] == 50 and grow["stream"][0] is not None
                       and grow["stream"][0] < MEM_BOUND_KB < grow["list"][0]))
        # W1048: the recorded waiver — ra, rb stamped, rc FAILING (inputs/c.txt = C2) and its stamp stale
        def waive(rows, why):
            for k, v in (("SUITE_WAIVE", rows), ("SUITE_WAIVE_WHY", why)):
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v
        ran()
        WHY = "host load, the user's word (selftest)"
        waive("fc:rc", WHY)
        rc1, o1 = run("--suite", "fc", "--stamps", store, "check")
        rc2, o2 = run("--suite", "fc", "--stamps", store, "run")
        r2 = ran()
        waive(None, None)
        rc3, o3 = run("--suite", "fc", "--stamps", store, "check")
        checks.append(("waiver: a waived (failing) row is not required — check 0, run 0 runs nothing, one loud WAIVED line, the "
                       "summary names it", rc1 == 0 and rc2 == 0 and r2 == [] and o1.count("WAIVED fc:rc — " + WHY) == 1
                       and "WAIVED, not run, not stamped: rc" in o1.strip().splitlines()[-1]
                       and o2.count("WAIVED fc:rc — " + WHY) == 1))
        checks.append(("waiver: ... and is not stamped (without the waiver the row still misses)", rc3 == 1 and "rc (" in o3
                       and "WAIVED" not in o3))
        # mutant: a waiver that does not take the row out of the set → the waived failing row runs and fails the run
        _aw = G["apply_waiver"]
        G["apply_waiver"] = lambda suite, rows: (rows,) + _aw(suite, rows)[1:]
        waive("fc:rc", WHY)
        mrc = run("--suite", "fc", "--stamps", store, "run")[0]
        G["apply_waiver"] = _aw
        ran()
        checks.append(("waiver mutant: the row not taken out → run fails (rc 5): the clause above bites", mrc == 5))
        waive("fc:ra", WHY)
        rc, o = run("--suite", "fc", "--stamps", store, "run")
        checks.append(("waiver: a NON-waived failing row still fails (rc 5) beside a waived one", rc == 5 and ran() == []
                       and "WAIVED fc:ra — " in o and "rc rc 1" in o))
        refused = []
        for rows_, why_ in (("fc:rc", ""), ("fc:rc", "   "), ("fc:rc", None)):
            waive(rows_, why_)
            refused.append(run("--suite", "fc", "--stamps", store, "check") + run("--suite", "fc", "--stamps", store, "run")
                           + run("waived"))
        checks.append(("waiver: a waive without a why → REFUSED rc 3 (check, run, waived), nothing ran",
                       all(x[0] == 3 and x[2] == 3 and x[4] == 3 and "WAIVER REFUSED" in x[1] for x in refused) and ran() == []))
        _wv = G["waiver"]
        G["waiver"] = lambda: ({"fc": ["rc"]}, "")
        waive("fc:rc", "")
        mrc = run("--suite", "fc", "--stamps", store, "check")[0]
        G["waiver"] = _wv
        checks.append(("waiver mutant: a why-less waiver accepted → check is not 3: the clause above bites", mrc != 3))
        refused = []
        for rows_ in ("fc:nope", "fc:rc,fc:nope", "zz:ra", "fc", ":ra", "fc:", ","):
            waive(rows_, WHY)
            refused.append((rows_,) + run("--suite", "fc", "--stamps", store, "check") + run("--suite", "fc", "--stamps", store, "run"))
        waive("fc:nope", WHY)
        rw = run("waived")
        checks.append(("waiver: a row that is not a row of that suite, an unknown suite, a malformed entry → REFUSED rc 3, nothing ran",
                       all(x[1] == 3 and x[3] == 3 and "WAIVER REFUSED" in x[2] for x in refused) and rw[0] == 3 and ran() == []))
        _aw = G["apply_waiver"]
        G["apply_waiver"] = lambda suite, rows: (rows, [], "")
        waive("fc:nope", WHY)
        mrc = run("--suite", "fc", "--stamps", store, "check")[0]
        G["apply_waiver"] = _aw
        checks.append(("waiver mutant: no row-membership check → an unknown row is not refused: the clause above bites", mrc != 3))
        # the record: `waived --manifest` replaces the manifest's waived= line (build_verify's manifest write runs it)
        man = os.path.join(d, "manifest")
        open(man, "w").write("md5=x\nlabel=r0\nwaived=old why=old\n")
        waive("fc:rc,fc:rc", WHY)
        rc, o = run("waived", "--manifest", man)
        m1 = open(man).read()
        waive("fc:rc", "")
        rcr = run("waived", "--manifest", man)[0]
        m2 = open(man).read()
        waive(None, None)
        rcn, on = run("waived", "--manifest", man)
        m3 = open(man).read()
        checks.append(("waiver: the manifest line `waived=<suite:row> why=<text>` is written (once, the old one replaced); a refused "
                       "waiver leaves the file alone (rc 3); no waiver removes the line",
                       rc == 0 and o.strip() == "waived=fc:rc why=" + WHY and m1 == "md5=x\nlabel=r0\nwaived=fc:rc why=%s\n" % WHY
                       and rcr == 3 and m2 == m1 and rcn == 0 and on == "" and m3 == "md5=x\nlabel=r0\n"))
        bv, bl = (open(os.path.join(REPO, f)).read() for f in ("build_verify.sh", "bless.sh"))
        checks.append(("waiver: wired — build_verify's manifest write runs `waived --manifest`, gate 2iz and bless.sh read the waiver",
                       "suite_stamp.py waived --manifest" in bv and "SUITE_WAIVE" in bv and "suite_stamp.py\" waived" in bl
                       and "SUITE_WAIVE_WHY" in bl))
        waive(None, None)
        w("inputs/c.txt", "C1\n")
        ran()
        checks.append(("cmds: back to the stamped bytes → check 0 (content, not time)", run("--suite", "fc", "--stamps", store, "check")[0] == 0))
        w("port_scoping/suites/s.tsv", open(os.path.join(d, "port_scoping/suites/s.tsv")).read().replace("echo ra", "echo  ra"))
        rc, o = run("--suite", "fc", "--stamps", store, "check")
        checks.append(("cmds: a row's command text changed → that row only", rc == 1 and "ra (never stamped)" in o and "rb (" not in o))
        # a row that fails ONLY under tracing (it asks /proc whether it is traced): passes untraced, is not stamped, and the traced
        # run's logs are kept and named (the r666 bless lost them)
        w("port_scoping/suites/t.tsv", "rt\ttest \"$(awk '/^TracerPid/{print $2}' /proc/self/status)\" = 0 && echo rt >> %s\n" % log)
        SUITES["ft"] = {"kind": "cmds", "list": "port_scoping/suites/t.tsv", "jobs": 1, "dirty": ["omci-utils-ng"]}
        rc, o = run("--suite", "ft", "--stamps", store, "run")
        kept = re.search(r"traced run's logs of rt kept: (\S+)", o)
        checks.append(("cmds: a row failing only under tracing → rc 0, not stamped, its traced logs kept and named",
                       rc == 0 and ran() == ["rt"] and kept is not None and os.path.isdir(kept.group(1))
                       and run("--suite", "ft", "--stamps", store, "check")[0] == 1))
        # W1143 + W1144: a row that fails only while its trace goes to DISK (a timing row strace stalls on its own writes): it fails
        # traced, passes untraced, passes again traced with the trace in RAM — and is stamped from that trace. Mutant: no RAM
        # retry (retry_fits refusing) → not stamped. retry_fits refuses a trace larger than the RAM bound, naming it
        w("port_scoping/suites/r.tsv", "rr\tcat inputs/a.txt >/dev/null && case \"${SUITE_TRACE_DIR:-}\" in \"\"|%s/*) echo rr >> %s ;; "
          "*) exit 1 ;; esac\n" % (TRACE_RETRY_ROOT, log))
        SUITES["fr"] = {"kind": "cmds", "list": "port_scoping/suites/r.tsv", "jobs": 1, "dirty": ["omci-utils-ng"]}
        rc, o = run("--suite", "fr", "--stamps", store, "run")
        rec = json.load(open(row_path("fr", "rr", list_rows(os.path.join(d, "port_scoping/suites/r.tsv"))[0][1], store))) \
            if rc == 0 and "NOT STAMPED" not in o else {}
        ram_left = glob.glob(os.path.join(TRACE_RETRY_ROOT, "suite_fr.retry.*"))
        checks.append(("RAM retry: a row failing only with its trace on disk → re-run traced in %s, stamped from that trace (inputs/a.txt "
                       "among its inputs), nothing left in RAM" % TRACE_RETRY_ROOT,
                       rc == 0 and ran() == ["rr", "rr"] and "trace in RAM" in o and any(p_.endswith("/inputs/a.txt") for _, p_, _f in
                                                                                     rec.get("inputs", [])) and not ram_left))
        _rf = G["retry_fits"]
        G["retry_fits"] = lambda need: (False, "mutant")
        run("--suite", "fr", "--stamps", store, "forget-since", "0")
        rc, o = run("--suite", "fr", "--stamps", store, "run")
        G["retry_fits"] = _rf
        ran()
        checks.append(("RAM retry mutant: no retry → the row is not stamped (the clause above bites)", rc == 0 and "NOT STAMPED rr" in o))
        big = retry_fits(1 << 40)
        checks.append(("RAM retry: a 1 TB first trace does not fit, and the reason names the bound (%s)" % big[1][:60],
                       not big[0] and "RAM bound" in big[1]))
        # W1143 — content keys. ru STATS a file (never opens it); rg lists the index (git ls-files reads .git/index)
        def stored(suite, row, kind, rel):
            try:
                rec = json.load(open(row_path(suite, row, dict(list_rows(os.path.join(d, "port_scoping/suites/u.tsv")))[row], store)))
            except OSError:
                return []
            return [f for k, p, f in rec["inputs"] if k == kind and p == os.path.join(d, rel)]

        def gitc(*a):
            r = subprocess.run(["git", "-C", d] + list(a), capture_output=True, env=env)
            time.sleep(0.3)              # as w(): an index written just now would read as "changed while the suite ran"
            return r
        w("inputs/s.txt", "S1\n")
        gitc("add", "inputs/s.txt")
        gitc("commit", "-qm", "s")
        w("port_scoping/suites/u.tsv", "ru\ttest -s inputs/s.txt && echo ru >> %s\nrg\tgit ls-files inputs >/dev/null && echo rg >> %s\n"
          % (log, log))
        SUITES["fu"] = {"kind": "cmds", "list": "port_scoping/suites/u.tsv", "jobs": 2, "dirty": ["omci-utils-ng"]}
        rc, o = run("--suite", "fu", "--stamps", store, "run")
        st0, ix0 = stored("fu", "ru", "stat", "inputs/s.txt"), stored("fu", "rg", "file", ".git/index")
        checks.append(("content keys: a stat'ed regular file is stored as regc (stat + sha256), the index by its entries (gitidx)",
                       rc == 0 and ran() == ["rg", "ru"] and len(st0) == 1 and st0[0].startswith("regc:")
                       and len(ix0) == 1 and ix0[0].startswith("gitidx:")))
        mt0 = os.stat(os.path.join(d, "inputs/s.txt")).st_mtime_ns
        w("inputs/s.txt", "S1\n")                                   # the same bytes, written again (a rootfs re-install)
        moved = os.stat(os.path.join(d, "inputs/s.txt")).st_mtime_ns != mt0
        rc, o = run("--suite", "fu", "--stamps", store, "check")
        checks.append(("content keys: a stat'ed file rewritten with the SAME bytes (its mtime moved: %s) → no row misses" % moved,
                       moved and rc == 0))
        _holds = Fp.holds
        Fp.holds = lambda self, kind, p, s_: (str(os.stat(p).st_mtime_ns) == s_.split(":")[2]) if s_.startswith("regc:") \
            else _holds(self, kind, p, s_)
        mrc = run("--suite", "fu", "--stamps", store, "check")[0]
        Fp.holds = _holds
        checks.append(("content keys mutant: the old mtime key → the identical rewrite misses (rc 1): the clause above bites", mrc == 1))
        w("inputs/s.txt", "S2\n")                                   # one byte changed, same size
        rc, o = run("--suite", "fu", "--stamps", store, "check")
        Fp.holds = lambda self, kind, p, s_: (str(os.stat(p).st_size) == s_.split(":")[1]) if s_.startswith("regc:") \
            else _holds(self, kind, p, s_)
        mrc = run("--suite", "fu", "--stamps", store, "check")[0]
        Fp.holds = _holds
        checks.append(("content keys: a stat'ed file whose CONTENT changed (same size) → that row misses; mutant (size + mode only, "
                       "no hash) → it does not", rc == 1 and "ru (stat inputs/s.txt changed)" in o and "rg (" not in o and mrc == 0))
        w("inputs/s.txt", "S1\n")
        ran()
        _gi = G["git_index_fp"]

        def refresh():
            """a tracked file's stat moves and `git status` refreshes the index's stat cache: did the index's BYTES move?"""
            ib = open(os.path.join(d, ".git/index"), "rb").read()
            os.utime(os.path.join(d, "inputs/a.txt"))
            time.sleep(1.1)
            gitc("status", "--porcelain")
            return open(os.path.join(d, ".git/index"), "rb").read() != ib
        # each mutant STAMPS under its own key first (a key compared only at check time would miss by its form alone)
        G["git_index_fp"] = lambda p, out=None: None                # mutant: the index keyed by its bytes, as before W1143
        run("--suite", "fu", "--stamps", store, "run")
        m_moved = refresh()
        mrc = run("--suite", "fu", "--stamps", store, "check")[0]
        G["git_index_fp"] = _gi
        run("--suite", "fu", "--stamps", store, "run")
        rc0 = run("--suite", "fu", "--stamps", store, "check")[0]
        raw_moved = refresh()
        rc1 = run("--suite", "fu", "--stamps", store, "check")[0]
        checks.append(("content keys: `git status` rewrote the index's stat cache (bytes moved: %s) → no row misses; mutant (the "
                       "index by its bytes) → rg misses [rc %s %s, mutant moved %s rc %s]" % (raw_moved, rc0, rc1, m_moved, mrc),
                       rc0 == 0 and raw_moved and rc1 == 0 and m_moved and mrc == 1))
        # this tool's own `git status` (dirty_paths, run after the rows and before their inputs are judged) leaves the index alone;
        # the control — git's default status, refresh() — rewrites it in the same state
        ib = open(os.path.join(d, ".git/index"), "rb").read()
        os.utime(os.path.join(d, "inputs/a.txt"))
        time.sleep(1.1)
        dirty_paths("fu")
        own_kept = open(os.path.join(d, ".git/index"), "rb").read() == ib
        ctl = refresh()
        checks.append(("content keys: this tool's own `git status` (GIT_OPTIONAL_LOCKS=0) does not rewrite the index (kept: %s); git's "
                       "default status does (control: %s)" % (own_kept, ctl), own_kept and ctl))
        G["git_index_fp"] = lambda p, out=None: "gitidx:constant"   # mutant: a key blind to the entries
        run("--suite", "fu", "--stamps", store, "run")
        w("inputs/n.txt", "N\n")
        gitc("add", "inputs/n.txt")                                 # a new entry: `git ls-files inputs` answers differently
        mrc = run("--suite", "fu", "--stamps", store, "check")[0]
        G["git_index_fp"] = _gi
        run("--suite", "fu", "--stamps", store, "run")
        w("inputs/n2.txt", "N2\n")
        gitc("add", "inputs/n2.txt")
        rc, o = run("--suite", "fu", "--stamps", store, "check")
        ran()
        checks.append(("content keys: a new index ENTRY → rg misses, ru does not; mutant (a constant key) → it does not [rc %s %r, "
                       "mutant rc %s]" % (rc, o.strip()[-90:], mrc),
                       rc == 1 and "rg (file .git/index changed)" in o and "ru (" not in o and mrc == 0))
        # someone else's `git status` DURING the run (the orchestrator's, another session's) rewrites the index's stat cache: not "an
        # input changed while the suite ran"; a new ENTRY during the run still is. Mutant: no snapshot before the run → it is
        _rr = G["run_rows"]

        def rr_then(act):
            def rr(suite, todo, out, traced=True, rec="strace"):
                r = _rr(suite, todo, out, traced, rec)
                if traced:
                    act()
                return r
            return rr
        G["run_rows"] = rr_then(refresh)
        rc, o = run("--suite", "fu", "--stamps", store, "run", "--all")
        _ip = G["index_paths"]
        G["index_paths"] = lambda: []
        mo = run("--suite", "fu", "--stamps", store, "run", "--all")[1]
        G["index_paths"] = _ip
        k = [0]

        def add_entry():
            k[0] += 1
            w("inputs/m%d.txt" % k[0], "M\n")
            gitc("add", "inputs/m%d.txt" % k[0])
        G["run_rows"] = rr_then(add_entry)
        eo = run("--suite", "fu", "--stamps", store, "run", "--all")[1]
        G["run_rows"] = _rr
        ran()
        checks.append(("content keys: a `git status` by someone else DURING the run → rg stamped; a new index entry during the run → "
                       "not stamped; mutant (no index snapshot before the run) → the refresh alone unstamps it",
                       rc == 0 and "NOT STAMPED" not in o and "NOT STAMPED rg — an input changed while the suite ran" in eo
                       and "NOT STAMPED rg — an input changed while the suite ran" in mo))
        run("--suite", "fu", "--stamps", store, "run")
        ran()
        # W1330 — the git CONFIG rewritten whole DURING the run with the same bytes (what `git branch -D` does to the common dir's
        # config, r683's bless): rg stamped; a config whose bytes changed during the run → not stamped; mutant (no config snapshot
        # before the run) → the identical rewrite alone unstamps it
        cfgp = os.path.join(d, ".git", "config")
        rg_reads_cfg = any(k == "file" and p.endswith("/.git/config") for k, p, _f in json.load(open(row_path(
            "fu", "rg", "git ls-files inputs >/dev/null && echo rg >> %s" % log, store))).get("inputs", []))

        def cfg_rewrite(extra=b""):
            def act():
                b = open(cfgp, "rb").read()
                time.sleep(0.05)
                open(cfgp + ".lock", "wb").write(b + extra)
                os.replace(cfgp + ".lock", cfgp)             # git's own way: config.lock renamed over config
            return act
        G["run_rows"] = rr_then(cfg_rewrite())
        rc, o = run("--suite", "fu", "--stamps", store, "run", "--all")
        _gc = G["git_config_paths"]
        G["git_config_paths"] = lambda: []
        mo = run("--suite", "fu", "--stamps", store, "run", "--all")[1]
        G["git_config_paths"] = _gc
        cfg0 = open(cfgp, "rb").read()
        G["run_rows"] = rr_then(cfg_rewrite(b'[branch "w1330"]\n\tmerge = refs/heads/w1330\n'))
        eo = run("--suite", "fu", "--stamps", store, "run", "--all")[1]
        G["run_rows"] = _rr
        open(cfgp, "wb").write(cfg0)
        time.sleep(0.3)
        ran()
        checks.append(("git config: rewritten whole with the same bytes DURING the run → rg stamped; with other bytes → not stamped; "
                       "mutant (no config snapshot) → the identical rewrite unstamps it [rg reads .git/config: %s]" % rg_reads_cfg,
                       rg_reads_cfg and rc == 0 and "NOT STAMPED" not in o
                       and "NOT STAMPED rg — an input changed while the suite ran (written by nothing it traced): file " in eo
                       and ".git/config" in eo and "NOT STAMPED rg — an input changed while the suite ran" in mo))
        run("--suite", "fu", "--stamps", store, "run")
        ran()
        # W1330 — a RESOLUTION whose parent directory gained and lost an entry DURING the run (the suite's own untraced pass's temp
        # file in omci-utils-ng/build, r683): the row that resolved a DIRECTORY there (build/oem_tables's shape: a regular file's
        # resolve is already judged by its own mtime, mid_run) stamped; a resolution that CHANGED during the run → not stamped;
        # mutant (no resolution snapshot) → the parent's temp file alone unstamps it
        w("rs1/sub/x.txt", "X\n")
        w("rs2/sub/x.txt", "X\n")
        os.symlink("rs1", os.path.join(d, "rsl"))
        w("port_scoping/suites/r.tsv", "rr\tls rsl/sub >/dev/null && cat rsl/sub/x.txt >/dev/null && echo rr >> %s\n" % log)
        SUITES["fr"] = {"kind": "cmds", "list": "port_scoping/suites/r.tsv", "jobs": 1, "dirty": ["omci-utils-ng"]}
        gitc("add", "-A")
        gitc("commit", "-qm", "r")
        rc0, o0 = run("--suite", "fr", "--stamps", store, "run")
        has_res = any(k == "resolve" and p.endswith("/rsl/sub") for k, p, _f in json.load(open(row_path(
            "fr", "rr", "ls rsl/sub >/dev/null && cat rsl/sub/x.txt >/dev/null && echo rr >> %s" % log, store))).get("inputs", []))

        def tmp_in_parent():
            t_ = os.path.join(d, "rs1", "tmp.%d" % os.getpid())
            open(t_, "w").close()
            os.remove(t_)                                   # rs1's mtime moved; rsl/sub resolves as before

        def retarget():
            os.symlink("rs2", os.path.join(d, "rsl.new"))
            os.replace(os.path.join(d, "rsl.new"), os.path.join(d, "rsl"))   # rsl/sub now resolves into rs2
        G["run_rows"] = rr_then(tmp_in_parent)
        rc, o = run("--suite", "fr", "--stamps", store, "run", "--all")
        _rs = G["resolve_snapshot"]
        G["resolve_snapshot"] = lambda suite, store=None: {}
        mo = run("--suite", "fr", "--stamps", store, "run", "--all")[1]
        G["resolve_snapshot"] = _rs
        run("--suite", "fr", "--stamps", store, "run", "--all")
        G["run_rows"] = rr_then(retarget)
        eo = run("--suite", "fr", "--stamps", store, "run", "--all")[1]
        G["run_rows"] = _rr
        os.remove(os.path.join(d, "rsl"))
        os.symlink("rs1", os.path.join(d, "rsl"))
        time.sleep(0.3)
        ran()
        checks.append(("resolutions: the parent gained and lost a temp file DURING the run → rr stamped; the link retargeted during "
                       "the run → not stamped (resolve); mutant (no resolution snapshot) → the temp file alone unstamps it [first run "
                       "rc %s, a resolve input stored: %s]" % (rc0, has_res),
                       rc0 == 0 and has_res and rc == 0 and "NOT STAMPED" not in o
                       and "NOT STAMPED rr — an input changed while the suite ran (written by nothing it traced): resolve " in eo
                       and "NOT STAMPED rr — an input changed while the suite ran" in mo))
        # the index parser against git's own answer, in v2 and in v4 (prefix-compressed names): the entries git lists, one key for both
        lsf = []
        for l in gitc("ls-files", "-s", "-z").stdout.split(b"\0"):
            if l:
                meta, path_ = l.split(b"\t", 1)
                m_, oid_, st_ = meta.split()
                lsf.append((path_.decode("utf-8", "surrogateescape"), m_.decode(), oid_.decode(), int(st_)))
        e2 = []
        k2 = git_index_fp(os.path.join(d, ".git/index"), e2)
        gitc("update-index", "--index-version", "4")
        e4 = []
        k4 = git_index_fp(os.path.join(d, ".git/index"), e4)
        v4 = open(os.path.join(d, ".git/index"), "rb").read()[4:8] == b"\0\0\0\4"
        gitc("update-index", "--index-version", "2")
        checks.append(("index parser: v2 and v4 (v4 written: %s) list exactly `git ls-files -s`'s %d entries, and give one key"
                       % (v4, len(lsf)), v4 and len(lsf) >= 8 and e2 == lsf and e4 == lsf and k2 == k4 and k2 is not None))
        gitc("commit", "-qm", "n")
        # W1143 — the parse pool: the same traces parsed serially and by a pool of 3 workers give the same inputs, written set and
        # trace counts; a worker that fails marks its target BROKEN; mutant — a unit dropped silently → the pool differs
        ptr = os.path.join(d, "pooltrace")

        def mk_traces():
            shutil.rmtree(ptr, ignore_errors=True)
            for t in range(4):
                for ln in range(3):
                    ld = os.path.join(ptr, "t%d" % t, "%d.%d" % (100 + ln, ln))
                    os.makedirs(ld)
                    open(os.path.join(ld, "cwd"), "w").write(d + "\n")
                    if (t, ln) == (3, 2):
                        continue                                    # a line with no trace files: BROKEN for t3, in both
                    for k in range(2 + ln):
                        open(os.path.join(ld, "tr.%d" % (1000 + k)), "w").write("".join(
                            '%.6f openat(AT_FDCWD<%s>, "inputs/f%d_%d_%d", O_RDONLY) = 3<%s/inputs/f%d_%d_%d>\n'
                            % (10 + t + ln * 0.01 + k * 1e-4 + j * 1e-6, d, t, ln, j, d, t, ln, j) for j in range(5))
                           + '%.6f openat(AT_FDCWD<%s>, "out/w%d_%d", O_WRONLY|O_CREAT|O_EXCL, 0644) = 4<%s/out/w%d_%d>\n'
                           % (10.5 + t + ln * 0.01 + k * 1e-4, d, t, ln, d, t, ln))
        with contextlib.redirect_stdout(io.StringIO()):
            mk_traces()
            ser = parse_traces(ptr, jobs=1)
            mk_traces()
            pool = parse_traces(ptr, jobs=3)
            gone = not glob.glob(os.path.join(ptr, "*"))
            _pu = G["_parse_unit"]

            def drop(tdir, t, line):
                r = _pu(tdir, t, line)
                return r[:2] + ([] if (t, os.path.basename(line)) == ("t1", "101.1") else r[2],) + r[3:]
            G["_parse_unit"] = drop
            mk_traces()
            mut = parse_traces(ptr, jobs=3)

            def dies(tdir, t, line):
                if (t, os.path.basename(line)) == ("t2", "100.0"):
                    os._exit(9)                                      # a worker killed mid-unit (the low-memory reaper)
                return _pu(tdir, t, line)
            G["_parse_unit"] = dies
            mk_traces()
            died = parse_traces(ptr, jobs=3)
            G["_parse_unit"] = _pu
        checks.append(("parse pool: 3 workers == the serial parse (inputs per target in line order, written set, trace counts, the "
                       "empty line BROKEN), every line trace deleted", ser[:3] == pool[:3] and pool[3] == 3 and ser[3] == 1 and gone
                       and len(ser[0]["t0"][0]) == 15 and bool(ser[0]["t3"][1]) and not ser[0]["t0"][1] and len(ser[1]) == 11))
        checks.append(("parse pool mutant: a unit dropped silently → the result differs from the serial one: the clause above bites",
                       mut[0] != ser[0]))
        checks.append(("parse pool: a worker that dies → its target BROKEN (the row is not stamped), the other targets complete",
                       bool(died[0]["t2"][1]) and all(died[0]["t%d" % i] == ser[0]["t%d" % i] for i in (0, 1, 3))))

        # W1161 — the stream parse: lines marked done are parsed (and their traces deleted) while "the rows run"; one line still
        # running (no done) is left to the stamping; the merged result == the serial parse's. Mutants: a streamed unit dropped
        # (its trace already gone) → differs; a stream worker that dies → its line stays on disk and the result is still the serial one
        def streamed(mutate=None, drop=None):
            mk_traces()
            for ld in sorted(glob.glob(os.path.join(ptr, "*", "*"))):
                if not ld.endswith("/t0/101.1"):
                    open(os.path.join(ld, "done"), "w").close()
            if mutate:
                G["_parse_unit"] = mutate
            try:
                sp_ = StreamParse(ptr, 2).start()
                for _ in range(200):
                    if len(sp_.pre) + len(sp_.errors) >= 11:
                        break
                    time.sleep(0.05)
                sp_.stop()
            finally:
                G["_parse_unit"] = _pu
            left = sorted(os.path.relpath(x, ptr) for x in glob.glob(os.path.join(ptr, "*", "*")))
            pre = {u: v for u, v in sp_.pre.items() if not (drop and u[0] == drop and u == min(k for k in sp_.pre if k[0] == drop))}
            return sp_, left, parse_traces(ptr, jobs=2, pre=pre)
        with contextlib.redirect_stdout(io.StringIO()):
            s_ok, left_ok, r_ok = streamed()
            s_dead, left_dead, r_dead = streamed(dies)
            _s, _l, r_drop = streamed(drop="t1")
        checks.append(("stream parse: 11 finished lines parsed while running and their traces deleted, the running one left to the "
                       "stamping; merged == the serial parse", len(s_ok.pre) == 11 and left_ok == ["t0/101.1"] and r_ok[:3] == ser[:3]
                       and r_ok[5] == 1))
        checks.append(("stream parse: a worker that dies → its line (and every one not handed out) stays for the stamping, the "
                       "result is the serial parse's", bool(s_dead.errors) and r_dead[:3] == ser[:3]))
        checks.append(("stream parse mutant: a streamed unit dropped → the merged result differs: the clause above bites",
                       r_drop[0] != ser[0]))
        # make suites: the goal's closure FILES are inputs even when nothing rebuilt them
        rc, o = run("--suite", "fm", "--stamps", store, "run")
        checks.append(("make: a cold run runs both goals and stamps them", rc == 0 and ran() == ["test-x", "test-y"]))
        checks.append(("make: a second run runs nothing", run("--suite", "fm", "--stamps", store, "run")[0] == 0 and ran() == []))
        w("ng/src/x.c", "ok 2\n")
        rc, o = run("--suite", "fm", "--stamps", store, "check")
        checks.append(("make: a SOURCE behind a build output changed → only that goal (make's database)", rc == 1
                       and "test-x (" in o and "test-y (" not in o))
        rc, o = run("--suite", "fm", "--stamps", store, "run")
        checks.append(("make: ... and run re-runs only it", rc == 0 and ran() == ["test-x"]))
        w("ng/Makefile", mk + "# a comment\n")
        checks.append(("make: a makefile COMMENT changes no recipe → no goal misses", run("--suite", "fm", "--stamps", store, "check")[0] == 0))
        w("ng/Makefile", mk.replace("XMSG := ok", "XMSG := o"))
        rc, o = run("--suite", "fm", "--stamps", store, "check")
        checks.append(("make: a VARIABLE one goal's recipe uses changed → only that goal (its expanded recipes)", rc == 1
                       and "test-x (recipe" in o and "test-y (" not in o))
        # W1166 E: a stamp carries the row's real cost (until W1167 every stamp said "wall": 0.0)
        sy = json.load(open(row_path("fm", "test-y", "test-y", store)))
        checks.append(("cost: a stamp carries its row's wall, CPU, span, critical path and recorder (strace here)",
                       sy.get("wall", 0) > 0 and "cpu" in sy and "span" in sy and sy.get("cp", 0) > 0 and sy.get("recorder") == "strace"))
        # W1166 D: run --rows — only the named rows; a stamped one runs only with --all; an unknown name is refused
        rc, o = run("--suite", "fm", "--stamps", store, "run", "--rows", "test-y")
        checks.append(("--rows: a named row that holds its stamp → nothing runs (rc 0), the other row's miss is left alone",
                       rc == 0 and ran() == [] and run("--suite", "fm", "--stamps", store, "check")[0] == 1))
        rc, o = run("--suite", "fm", "--stamps", store, "run", "--all", "--rows", "test-y")
        checks.append(("--rows --all: only the named row runs", rc == 0 and ran() == ["test-y"]))
        checks.append(("--rows: a name that is not a row → 2, nothing runs", run("--suite", "fm", "--stamps", store, "run", "--rows",
                                                                                 "test-nope")[0] == 2 and ran() == []))
        rc, o = run("--suite", "fm", "--stamps", store, "run", "--rows", "test-x")
        checks.append(("--rows: the missed row named → it runs and is stamped", rc == 0 and ran() == ["test-x"]
                       and run("--suite", "fm", "--stamps", store, "check")[0] == 0))
        BUDGET_S["fm"] = 0.0
        rc, o = run("--suite", "fm", "--stamps", store, "cost", "--budget")
        checks.append(("cost: from the stamps, strace rows reported apart and never held against the budget (rc 0)",
                       rc == 0 and "critical path" in o and "under strace" in o and "WARN" not in o))
        # W1167: the recorder choice — an unusable fsrec forced by SUITE_STAMP_RECORDER=fsrec is a REFUSAL, never a silent strace run
        import fsrec as fsrec_mod
        saved_h = fsrec_mod._HEALTH.get("r")
        fsrec_mod._HEALTH["r"] = (False, "selftest: not usable")
        os.environ["SUITE_STAMP_RECORDER"] = "fsrec"
        try:
            rc, o = run("--suite", "fm", "--stamps", store, "run", "--all")
            checks.append(("recorder: SUITE_STAMP_RECORDER=fsrec with fsrec unusable → REFUSED (3), nothing ran",
                           rc == 3 and "REFUSED" in o and ran() == []))
            os.environ["SUITE_STAMP_RECORDER"] = "bogus"
            checks.append(("recorder: an unknown SUITE_STAMP_RECORDER → REFUSED (3)",
                           run("--suite", "fm", "--stamps", store, "run", "--all")[0] == 3))
            os.environ.pop("SUITE_STAMP_RECORDER")
            checks.append(("recorder: fsrec unusable and nothing forced → strace", recorder_choice()[0] == "strace"))
            # W1330: inside host_guard a root-owned fsrec reads as uid 65534 — the reason said is the launch's (outside), when given
            r_own = recorder_choice()[1]
            os.environ[fsrec_mod.ENV_NONE] = "selftest: the launch's own reason"
            r_launch = recorder_choice()[1]
            os.environ.pop(fsrec_mod.ENV_NONE)
            checks.append(("recorder: the reason said is fsrec.py launch's when it ran the suite without a recorder, else its own",
                           "the launch's own reason" in r_launch and "selftest: not usable" not in r_launch
                           and "selftest: not usable" in r_own))
        finally:
            os.environ.pop(getattr(fsrec_mod, "ENV_NONE", "SUITE_FSREC_NONE"), None)
            os.environ.pop("SUITE_STAMP_RECORDER", None)
            if saved_h is None:
                fsrec_mod._HEALTH.pop("r", None)
            else:
                fsrec_mod._HEALTH["r"] = saved_h
        # W1334 ST1: a goal whose recipe cannot be fingerprinted — a line naming $(MAKE) that is no make RUNS under -n (r684:
        # test-profile-mutants' driver) — is REFUSED before any row runs; check --explain and `recipes` name it
        os.environ["SUITE_STAMP_RECORDER"] = "strace"
        saved_rt, _ru = G["RECIPE_TIMEOUT_S"], G["recipe_unfingerprinted"]
        G["RECIPE_TIMEOUT_S"] = 1
        w("ng/Makefile", mk.replace("XMSG := ok", "XMSG := o").replace("test-y:\n\tcat src/y.txt",
                                                                       "test-y:\n\tsleep 4; : $(MAKE); cat src/y.txt"))
        try:
            rc, o = run("--suite", "fm", "--stamps", store, "run")
            checks.append(("recipe: a goal whose recipe cannot be fingerprinted (a line naming $(MAKE) runs under -n and outlives "
                           "the timeout) → run REFUSED (3) before any row ran, the goal and the cause named",
                           rc == 3 and "REFUSED" in o and "test-y: `make -n -B test-y` did not return" in o and "$(MAKE)" in o
                           and "test-x:" not in o and ran() == []))
            rc, o = run("--suite", "fm", "--stamps", store, "check", "--explain")
            lx = [l for l in o.splitlines() if l.strip().split()[1:2] == ["test-x"]]
            ly = [l for l in o.splitlines() if l.strip().split()[1:2] == ["test-y"]]
            checks.append(("recipe: check --explain says it on that goal's row only, and in its summary line",
                           len(lx) == 1 and len(ly) == 1 and "ITS RECIPE CANNOT BE FINGERPRINTED" in ly[0]
                           and "FINGERPRINTED" not in lx[0] and "1 goal(s) whose recipe cannot be fingerprinted" in o))
            rr, orr = run("--suite", "fm", "recipes")
            rc_c, o_c = run("--suite", "fc", "recipes")
            checks.append(("recipe: `recipes` → 1 naming that goal alone; a cmds suite → 0, nothing to fingerprint",
                           rr == 1 and "test-y:" in orr and "test-x:" not in orr and rc_c == 0 and "not a make suite" in o_c))
            # the mutant: the refusal dropped — the row runs, passes, and is NOT stamped (r684's first bless, after 4.7 hours of mutants)
            G["recipe_unfingerprinted"] = lambda probes: []
            try:
                rc, o = run("--suite", "fm", "--stamps", store, "run")
            finally:
                G["recipe_unfingerprinted"] = _ru
            checks.append(("recipe mutant: the refusal dropped → the row runs and ends NOT STAMPED (cannot fingerprint): the "
                           "clauses above bite", ran() == ["test-y"] and "cannot fingerprint recipe" in o
                           and run("--suite", "fm", "--stamps", store, "check")[0] == 1))
        finally:
            G["RECIPE_TIMEOUT_S"], G["recipe_unfingerprinted"] = saved_rt, _ru
            os.environ.pop("SUITE_STAMP_RECORDER", None)
            w("ng/Makefile", mk.replace("XMSG := ok", "XMSG := o"))     # the makefile the stamps above were taken on
        # W1167: the fsrec path end to end with the unprivileged stand-in recorder (port_scoping/fsrec/fake_recorder.py: it sees no
        # syscall; each line "reads" inputs/<row>.txt) — the delegated scope, a cgroup per line, the registry, the demux, the stream
        # parse, the stamps (recorder fsrec), --rows, the budget, and NO strace re-run pass for a failing row
        scope_ok = subprocess.run(fsrec_mod.SCOPE_ARGV + ["true"], capture_output=True).returncode == 0
        if not scope_ok:
            print("  SKIP  fsrec path: no delegated cgroup scope here (systemd-run --user --scope)")
        else:
            fake = os.path.join(REPO, "port_scoping", "fsrec", "fake_recorder.py")
            w("inputs/fa.txt", "1\n")
            w("inputs/fb.txt", "1\n")
            w("port_scoping/suites/fx.tsv", "fa\tcat inputs/fa.txt >/dev/null && echo fa >> %s\n"
                                            "fb\tcat inputs/fb.txt >/dev/null && echo fb >> %s\n" % (log, log))
            SUITES["fx"] = {"kind": "cmds", "list": "port_scoping/suites/fx.tsv", "jobs": 2, "dirty": ["omci-utils-ng"]}
            saved_rc = G["recorder_choice"]
            G["recorder_choice"] = lambda: ("fsrec", "selftest: the stand-in recorder")
            os.environ["SUITE_FSREC_FAKE_RECORDER"] = fake
            try:
                rc, o = run("--suite", "fx", "--stamps", store, "run")
                try:
                    sa = json.load(open(row_path("fx", "fa", "cat inputs/fa.txt >/dev/null && echo fa >> %s" % log, store)))
                except OSError:
                    sa = {"inputs": []}
                checks.append(("fsrec path: a cold run runs both rows and stamps them from the recorder's events (recorder fsrec, "
                               "the row's file an input)", rc == 0 and ran() == ["fa", "fb"] and sa.get("recorder") == "fsrec"
                               and [["file", os.path.join(d, "inputs/fa.txt")]] == [x[:2] for x in sa["inputs"]
                                                                                  if x[1].endswith("inputs/fa.txt")][:1]))
                w("inputs/fb.txt", "2\n")
                rc, o = run("--suite", "fx", "--stamps", store, "run")
                checks.append(("fsrec path: one row's input changed → only that row runs", rc == 0 and ran() == ["fb"]))
                BUDGET_S["fx"] = 0.0
                rc, o = run("--suite", "fx", "--stamps", store, "cost", "--budget")
                checks.append(("cost: fsrec rows over the budget → rc 4 with a WARN line", rc == 4 and "WARN fx" in o))
                w("port_scoping/suites/fx.tsv", "fa\tcat inputs/fa.txt >/dev/null && echo fa >> %s\nff\tcat inputs/ff.txt; exit 3\n" % log)
                before = set(glob.glob(os.path.join(d, "suite_fx.*")))
                rc, o = run("--suite", "fx", "--stamps", store, "run")
                after = set(glob.glob(os.path.join(d, "suite_fx.*"))) - before
                checks.append(("fsrec path: a failing row → rc 5, and no untraced / leak-detection re-run pass (strace's)",
                               rc == 5 and not any(".untraced." in x or ".lsan." in x or ".retry." in x for x in after)))
                # W1181: the kernel skips a recorder run while row fs runs (the stand-in answers ctl.*.skip with an L; the row waits
                # until the session has published the count), then row fn runs: wrap.sh's fsrec.base is read before fn's cgroup
                # exists, so only fs loses its stamp — not the whole run
                w("inputs/fs.txt", "1\n")
                w("inputs/fn.txt", "1\n")
                fs_cmd = ('cat inputs/fs.txt >/dev/null && : > "$SUITE_FSREC_REG/ctl.0001.skip" && '
                          'until [ "$(cat "$SUITE_FSREC_MISS")" = 1 ]; do sleep 0.02; done')
                w("port_scoping/suites/fx.tsv", "fs\t%s\nfn\tcat inputs/fn.txt >/dev/null\n" % fs_cmd)
                SUITES["fx"]["jobs"] = 1
                rc, o = run("--suite", "fx", "--stamps", store, "run")
                SUITES["fx"]["jobs"] = 2
                checks.append(("fsrec path: a kernel skip while row fs ran costs fs its stamp (the skip named), row fn after it is "
                               "stamped — not the whole run (W1181)",
                               not os.path.exists(row_path("fx", "fs", fs_cmd, store))
                               and os.path.exists(row_path("fx", "fn", "cat inputs/fn.txt >/dev/null", store))
                               and re.search(r"NOT STAMPED fs\b.*skipped 1 run", o) is not None))
            finally:
                G["recorder_choice"] = saved_rc
                os.environ.pop("SUITE_FSREC_FAKE_RECORDER", None)
            # the BLESS's path, nothing patched: `fsrec.py launch` OUTSIDE host_guard.sh (bwrap maps only the user: sudo cannot gain
            # root inside), this tool INSIDE it adopting the launch's pipe (health() sees it), on this fixture (SUITE_STAMP_TOP)
            hg = os.path.join(PS, "host_guard.sh")
            if shutil.which("bwrap"):
                w("inputs/ga.txt", "1\n")
                w("port_scoping/suites/luci.tsv", "ga\tcat inputs/ga.txt >/dev/null\n")
                sg = os.path.join(d, "store_g")
                r = subprocess.run([sys.executable, os.path.join(PS, "fsrec.py"), "launch", "--", hg, "--log", os.path.join(d, "hg.log"),
                                    "--", sys.executable, os.path.abspath(__file__), "--suite", "luci", "--stamps", sg, "run"],
                                   env=dict(os.environ, SUITE_STAMP_TOP=d, SUITE_FSREC_FAKE_RECORDER=fake), capture_output=True,
                                   text=True, cwd=d)
                try:
                    st_g = json.load(open(row_path("luci", "ga", "cat inputs/ga.txt >/dev/null", sg)))
                except (OSError, ValueError):
                    st_g = {}
                checks.append(("fsrec path, as the bless runs it: launch outside host_guard, suite_stamp inside adopts the pipe → "
                               "recorder fsrec, the row stamped from its events", r.returncode == 0 and "recorder fsrec (the recorder "
                               "`fsrec.py launch` started" in r.stdout and st_g.get("recorder") == "fsrec"
                               and any(x[1] == os.path.join(d, "inputs/ga.txt") for x in st_g.get("inputs", []))))
                if r.returncode != 0 or st_g.get("recorder") != "fsrec":
                    print("    guarded run rc %d:\n%s" % (r.returncode, (r.stdout + r.stderr)[-1500:]))
            else:
                print("  SKIP  fsrec path inside host_guard: no bwrap here")
        # ---- W1276: the input model — a lookup table keyed by the row's own entries, a listing without non-input entries, the
        # bytecode cache rule, a host file said in plain words. Each clause FAILS on the pre-W1276 code (noted per clause).
        import struct as _st

        def ldc(entries):
            """a glibc ld.so.cache (new format, little endian) holding [(key, value)]"""
            strs, offs = b"", []
            base = 48 + 24 * len(entries)
            for k_, v_ in entries:
                ko = base + len(strs)
                strs += k_.encode() + b"\0"
                vo = base + len(strs)
                strs += v_.encode() + b"\0"
                offs.append((ko, vo))
            hdr = LDC_MAGIC + _st.pack("<II", len(entries), len(strs)) + bytes([2, 0, 0, 0]) + _st.pack("<IIII", 0, 0, 0, 0)
            return hdr + b"".join(_st.pack("<iIIIQ", 0x303, ko, vo, 0, 0) for ko, vo in offs) + strs
        ent0 = [("libfoo.so.1", "/usr/lib/libfoo.so.1"), ("libc.so.6", "/usr/lib/libc.so.6")]
        got = ldcache_parse(ldc(ent0))
        host_ok, host_n = None, 0
        if os.path.isfile("/etc/ld.so.cache") and shutil.which("ldconfig"):
            he = ldcache_parse(open("/etc/ld.so.cache", "rb").read())
            lp = subprocess.run(["ldconfig", "-p"], capture_output=True, text=True).stdout.splitlines()
            ref = {(m_.group(1), m_.group(2)) for m_ in (re.match(r"\s+(\S+) \(.*\) => (\S+)$", l_) for l_ in lp[1:]) if m_}
            host_ok, host_n = he is not None and {(k_, v_) for k_, v_, _f, _h in he} == ref and len(ref) > 0, len(ref)
        checks.append(("lookup tables (W1276): ld.so.cache parser — a synthetic table read back exactly, garbage and a truncated table "
                       "-> None; this host's cache == `ldconfig -p` (%s)" % ("%d entries" % host_n if host_ok is not None
                                                                         else "no cache / ldconfig on this host"),
                       got is not None and [(k_, v_) for k_, v_, _f, _h in got] == ent0 and ldcache_parse(b"junk" * 20) is None
                       and ldcache_parse(ldc(ent0)[:60]) is None and host_ok is not False))
        os.makedirs(os.path.join(d, "tbl", "libs"), exist_ok=True)
        tblp = os.path.join(d, "tbl", "ld.so.cache")

        def wt(entries):
            open(tblp, "wb").write(ldc(entries))
            time.sleep(0.3)
        wt(ent0)
        w("tbl/libs/libfoo.so.1", "lib\n")
        w("port_scoping/suites/t.tsv", "rt\tcat tbl/ld.so.cache tbl/libs/libfoo.so.1 >/dev/null && echo rt >> %s\n"
                                       "rn\tcat inputs/a.txt >/dev/null && echo rn >> %s\n" % (log, log))
        SUITES["ft"] = {"kind": "cmds", "list": "port_scoping/suites/t.tsv", "jobs": 2, "dirty": ["omci-utils-ng"]}

        def tstored():
            rec = json.load(open(row_path("ft", "rt", dict(list_rows(os.path.join(d, "port_scoping/suites/t.tsv")))["rt"], store)))
            return [(k_, f_) for k_, p_, f_ in rec["inputs"] if p_ == tblp]
        rc, o = run("--suite", "ft", "--stamps", store, "run")
        ts = tstored()
        checks.append(("lookup tables: a row that read the table is stamped with ONE `table` key naming the libraries it resolved "
                       "(libfoo.so.1), not the file's bytes [%s]" % (ts[:1],),
                       rc == 0 and ran() == ["rn", "rt"] and len(ts) == 1 and ts[0][0] == "table"
                       and ts[0][1].startswith("ldc1:") and "libfoo.so.1" in ts[0][1].split(":", 2)[2].split(",")))
        wt(ent0 + [("libbar.so.2", "/usr/lib/libbar.so.2")])
        rc, o = run("--suite", "ft", "--stamps", store, "check")
        checks.append(("lookup tables: the table rewritten with an entry for a library no row loads → no row misses (pre-W1276: rt "
                       "missed on `file … ld.so.cache changed`)", rc == 0))
        wt(ent0 + [("libbar.so.2", "/usr/lib/libbar.so.2"), ("libfoo.so.1", "/opt/other/libfoo.so.1")])
        rc, o = run("--suite", "ft", "--stamps", store, "check")
        checks.append(("lookup tables: a new entry for a library the row loads (the loader may now pick another file) → that row "
                       "misses, the other does not [%r]" % o.strip()[-120:],
                       rc == 1 and "rt (table tbl/ld.so.cache changed)" in o and "rn (" not in o))
        _ln = TABLE_MODELS["ldc1"]
        TABLE_MODELS["ldc1"] = (_ln[0], lambda paths, ent: [], _ln[2])   # mutant: the cache dropped (no names restrict it)
        run("--suite", "ft", "--stamps", store, "run", "--all")
        wt(ent0)
        wt(ent0 + [("libfoo.so.1", "/opt/other2/libfoo.so.1")])
        mrc = run("--suite", "ft", "--stamps", store, "check")[0]
        TABLE_MODELS["ldc1"] = _ln
        wt(ent0)
        checks.append(("lookup tables mutant: the table not keyed at all (the cache simply dropped) → the entry above does not "
                       "miss (rc %s): the soundness clause bites" % mrc, mrc == 0))
        run("--suite", "ft", "--stamps", store, "run", "--all")
        ran()
        G["run_rows"] = rr_then(lambda: wt(ent0 + [("libbaz.so.3", "/usr/lib/libbaz.so.3")]))
        rc, o = run("--suite", "ft", "--stamps", store, "run", "--all")
        _ts = G["table_snapshot"]
        G["table_snapshot"] = lambda suite, store=None: {}                 # mutant: no snapshot before the run
        G["run_rows"] = rr_then(lambda: wt(ent0 + [("libqux.so.4", "/usr/lib/libqux.so.4")]))
        mo = run("--suite", "ft", "--stamps", store, "run", "--all")[1]
        G["table_snapshot"] = _ts
        G["run_rows"] = rr_then(lambda: wt(ent0 + [("libfoo.so.1", "/opt/mid/libfoo.so.1")]))
        eo = run("--suite", "ft", "--stamps", store, "run", "--all")[1]
        G["run_rows"] = _rr
        ran()
        checks.append(("lookup tables: rewritten DURING the run with an unrelated entry → rt stamped (pre-W1276: NOT STAMPED, r682e's "
                       "pacman); with an entry for its library → NOT STAMPED; mutant (no snapshot before the run) → the unrelated "
                       "rewrite unstamps it", rc == 0 and "NOT STAMPED" not in o and "NOT STAMPED rt — an input changed while the "
                       "suite ran (written by nothing it traced): table" in eo and "NOT STAMPED rt" in mo))
        # listings: a `__pycache__` (a non-input) entry is not part of a listing's key; a new module, a sourceless .pyc are
        os.makedirs(os.path.join(d, "lst"), exist_ok=True)
        w("lst/mod.py", "x = 1\n")
        w("port_scoping/suites/l.tsv", "rl\tls lst >/dev/null && echo rl >> %s\n" % log)
        SUITES["fl"] = {"kind": "cmds", "list": "port_scoping/suites/l.tsv", "jobs": 1, "dirty": ["omci-utils-ng"]}
        rc0 = run("--suite", "fl", "--stamps", store, "run")[0]
        os.makedirs(os.path.join(d, "lst", "__pycache__"))
        time.sleep(0.3)
        rc1, o1 = run("--suite", "fl", "--stamps", store, "check")
        w("lst/new.py", "y = 2\n")
        rc2, o2 = run("--suite", "fl", "--stamps", store, "check")
        os.remove(os.path.join(d, "lst", "new.py"))
        time.sleep(0.3)                  # as w(): a listing changed just now would read as "changed while the suite ran"
        run("--suite", "fl", "--stamps", store, "run")
        w("lst/old.pyc", "pyc\n")
        rc3 = run("--suite", "fl", "--stamps", store, "check")[0]
        os.remove(os.path.join(d, "lst", "old.pyc"))
        time.sleep(0.3)                  # as w(): a listing changed just now would read as "changed while the suite ran"
        _lf = G["listing_fp"]
        G["listing_fp"] = lambda p: "lsx2:constant"                         # mutant: a listing key blind to its entries
        run("--suite", "fl", "--stamps", store, "run", "--all")
        w("lst/new2.py", "z = 3\n")
        mrc, mo_ = run("--suite", "fl", "--stamps", store, "check")
        G["listing_fp"] = _lf
        os.remove(os.path.join(d, "lst", "new2.py"))
        time.sleep(0.3)                  # as w(): a listing changed just now would read as "changed while the suite ran"
        run("--suite", "fl", "--stamps", store, "run")
        ran()
        checks.append(("listings: a new `__pycache__` dir in a listed directory → no miss (pre-W1276: `listdir … changed`, r682's repo "
                       "root); a new module → miss; a sourceless .pyc → miss; mutant (a constant listing key) → the new module does "
                       "not miss [rc %s %s %s %s, mutant %s %r]" % (rc0, rc1, rc2, rc3, mrc, mo_.strip()[-200:]),
                       rc0 == 0 and rc1 == 0 and rc2 == 1 and "rl (listdir lst changed)" in o2 and rc3 == 1 and mrc == 0))
        # W1334 LS1: a listing's key is its entry SET (names with their types, sorted bytewise), never the kernel's ORDER. On btrfs
        # (/home) a file rewritten by tmp + rename — git's way — or by rm + create moves to the END of its directory's order with the
        # set unchanged; the order-keyed "lsx1:" unstamped every row listing a directory in which any tracked file was rewritten
        # (r684's first bless: 105 of 123, 35 of 35, 60 of 61, 20 of 20 rows, `listdir … changed`, no name added or removed)
        lso = os.path.join(d, "lso")

        def lso_fp_kernel(p):            # mutant (1): the pre-LS1 key — entries in the order getdents64 returns them
            h = hashlib.sha256(b"lsx2\0")
            try:
                with os.scandir(p) as it:
                    for e in it:
                        if ignored_input(os.path.join(p, e.name), ()):
                            continue
                        t = "l" if e.is_symlink() else ("d" if e.is_dir(follow_symlinks=False) else "f")
                        h.update(e.name.encode("utf-8", "surrogateescape") + b"\0" + t.encode() + b"\0")
            except OSError:
                return None
            return "lsx2:" + h.hexdigest()

        def lso_fp_names(p):             # mutant (4): the set's NAMES without their types
            try:
                return "lsx2:" + hashlib.sha256("\0".join(sorted(os.listdir(p))).encode("utf-8", "surrogateescape")).hexdigest()
            except OSError:
                return None

        def lso_rewrite():
            """the FIRST entry in the current order by tmp + rename, the second by rm + create (on btrfs both move to the end, so
            the order moves whatever it was): the set unchanged -> (kernel order before, after)"""
            o0 = os.listdir(lso)
            x, y = o0[0], o0[1]
            open(os.path.join(lso, x + ".tmp"), "w").write("%s%s\n" % (x, time.time()))
            os.rename(os.path.join(lso, x + ".tmp"), os.path.join(lso, x))
            os.remove(os.path.join(lso, y))
            open(os.path.join(lso, y), "w").write("%s%s\n" % (y, time.time()))
            time.sleep(0.3)              # as w(): a listing changed just now would read as "changed while the suite ran"
            return o0, os.listdir(lso)

        def lso_mutant(fn, change):
            """stamp under the mutant key `fn`, make `change`, check under it -> (rc, output); the real key restored"""
            _lf = G["listing_fp"]
            G["listing_fp"] = fn
            try:
                run("--suite", "fo", "--stamps", store, "run", "--all")
                r = change()
                return run("--suite", "fo", "--stamps", store, "check") + (r,)
            finally:
                G["listing_fp"] = _lf

        def lso_restamp():
            time.sleep(0.3)
            return run("--suite", "fo", "--stamps", store, "run")[0]
        for n in "abcde":
            w("lso/" + n, n + "\n")
        w("port_scoping/suites/lo.tsv", "ro\tls lso >/dev/null && echo ro >> %s\n" % log)
        SUITES["fo"] = {"kind": "cmds", "list": "port_scoping/suites/lo.tsv", "jobs": 1, "dirty": ["omci-utils-ng"]}
        why_lso = "ro (listdir lso changed)"
        # (1) rewritten: holds; mutant (kernel order) -> unstamped. Non-vacuous only if the kernel order MOVED (it does on btrfs,
        # where the fixture lives: omci-utils-ng/build/scratch); a filesystem that keeps the order (ext4's hashed directories,
        # tmpfs) cannot tell the two keys apart, so the clause is SKIPPED there, named BROKEN PROBE, never passed
        a0 = lso_restamp()
        o0, o1 = lso_rewrite()
        rc1, out1 = run("--suite", "fo", "--stamps", store, "check")
        mrc1, mo1, (m0, m1) = lso_mutant(lso_fp_kernel, lso_rewrite)
        r1 = lso_restamp()
        if o0 == o1 or m0 == m1:
            checks.append(("listings (W1334): a listed file rewritten (tmp + rename, rm + create) — BROKEN PROBE, SKIPPED: the "
                           "kernel order did not move on this filesystem (%s -> %s; mutant run %s -> %s), so the set key and the "
                           "order key cannot be told apart here" % (o0, o1, m0, m1), None))
        else:
            checks.append(("listings (W1334): a listed file rewritten (tmp + rename, rm + create; kernel order %s -> %s) → the row "
                           "still holds; mutant (the kernel-order key, lsx1's) → unstamped [rc %s %s, mutant %s %r]"
                           % ("".join(o0), "".join(o1), a0, rc1, mrc1, mo1.strip()[-160:]),
                           a0 == 0 and rc1 == 0 and r1 == 0 and mrc1 == 1 and why_lso in mo1))
        # (2) a NEW entry; (3) a REMOVED entry -> unstamped, the reason naming the listing; mutant (a constant key) -> neither does
        w("lso/f", "f\n")
        rc2, out2 = run("--suite", "fo", "--stamps", store, "check")
        os.remove(os.path.join(lso, "f"))
        lso_restamp()
        os.remove(os.path.join(lso, "e"))
        time.sleep(0.3)
        rc3, out3 = run("--suite", "fo", "--stamps", store, "check")
        lso_restamp()
        mrc2, mo2, _ = lso_mutant(lambda p: "lsx2:constant", lambda: w("lso/g", "g\n"))
        lso_restamp()
        mrc3, mo3, _ = lso_mutant(lambda p: "lsx2:constant", lambda: (os.remove(os.path.join(lso, "g")), time.sleep(0.3)))
        lso_restamp()
        checks.append(("listings (W1334): a NEW entry in a listed directory → unstamped, `listdir lso changed`; mutant (a constant "
                       "key) → it holds [rc %s, mutant %s]" % (rc2, mrc2),
                       rc2 == 1 and why_lso in out2 and mrc2 == 0))
        checks.append(("listings (W1334): a REMOVED entry → unstamped, `listdir lso changed`; mutant (a constant key) → it holds "
                       "[rc %s, mutant %s]" % (rc3, mrc3), rc3 == 1 and why_lso in out3 and mrc3 == 0))
        # (4) an entry whose TYPE changes (file -> directory) -> unstamped; mutant (names without types) -> it holds
        os.remove(os.path.join(lso, "a"))
        os.mkdir(os.path.join(lso, "a"))
        time.sleep(0.3)
        rc4, out4 = run("--suite", "fo", "--stamps", store, "check")
        lso_restamp()

        def dir_to_file():
            os.rmdir(os.path.join(lso, "a"))
            open(os.path.join(lso, "a"), "w").write("a\n")
            time.sleep(0.3)
        mrc4, mo4, _ = lso_mutant(lso_fp_names, dir_to_file)
        lso_restamp()
        ran()
        checks.append(("listings (W1334): an entry whose TYPE changes (file → directory) → unstamped, `listdir lso changed`; "
                       "mutant (names without types) → the reverse change holds [rc %s, mutant %s]" % (rc4, mrc4),
                       rc4 == 1 and why_lso in out4 and mrc4 == 0))
        checks.append(("bytecode cache rule: a path inside `__pycache__` (or the dir) is not an input; a sourceless foo.pyc outside "
                       "it, and a `__pycache__x` name, are (pre-W1276: every .pyc was ignored)",
                       ignored_input("/x/__pycache__/m.cpython-314.pyc", ()) and ignored_input("/x/__pycache__", ())
                       and not ignored_input(os.path.join(d, "lst", "old.pyc"), ()) and not ignored_input("/x/__pycache__x/y", ())))
        # a HOST file (outside the repository) that moved is said in plain words, in the row's reason and in the summary line
        hostf = tempfile.mktemp(prefix="w1276_host_", suffix=".txt", dir=sd)
        try:
            open(hostf, "w").write("h1\n")
            time.sleep(0.3)
            w("port_scoping/suites/h.tsv", "rh\tcat %s >/dev/null && echo rh >> %s\n" % (hostf, log))
            SUITES["fh"] = {"kind": "cmds", "list": "port_scoping/suites/h.tsv", "jobs": 1, "dirty": ["omci-utils-ng"]}
            rc0 = run("--suite", "fh", "--stamps", store, "run")[0]
            open(hostf, "w").write("h2\n")
            rc, o = run("--suite", "fh", "--stamps", store, "check")
            ran()
        finally:
            os.path.exists(hostf) and os.remove(hostf)
        checks.append(("host files: a changed host file → `a host file changed: <path>` in the row's reason AND at the head of the "
                       "summary line (the one line the bless prints); a repo path keeps `<kind> <rel> changed` [%r]" % o.strip()[-160:],
                       rc0 == 0 and rc == 1 and "rh (a host file changed: %s (file))" % hostf in o
                       and "without a passing run for their current inputs — a host file changed: %s (1 row(s))" % hostf in o
                       and change_why("stat", "/etc/x", mid=True).startswith("a host file changed while the suite ran")
                       and change_why("file", os.path.join(d, "a/b")) == "file a/b changed"))
        # DIRTY: the real store refuses; an experiment's store does not
        w("omci-utils-ng/src/a.c", "v2\n")
        checks.append(("an uncommitted omci-utils-ng change → DIRTY (3) for check and run in the real store",
                       run("--suite", "fc", "check")[0] == 3 and run("--suite", "fc", "run")[0] == 3))
        checks.append(("... and an experiment store (--stamps) is allowed", run("--suite", "fc", "--stamps", store, "check")[0] in (0, 1)))
        subprocess.run(["git", "-C", d, "commit", "-qam", "y"], check=True, capture_output=True, env=env)
        t = int(time.time())
        rc, o = run("--suite", "fc", "--stamps", store, "forget-since", str(t - 3600))
        checks.append(("forget-since deletes the stamps written since", rc == 0 and run("--suite", "fc", "--stamps", store, "check")[1].count("never stamped") == 3))
        # W837: starved rows only → 8
        w("port_scoping/suites/s.tsv", "rs\texit 75\n")
        checks.append(("a run whose only failing row ended 75 (host starved) → 8", run("--suite", "fc", "--stamps", store, "run")[0] == 8))
        w("port_scoping/suites/s.tsv", "rs\texit 75\nrf\texit 1\n")
        checks.append(("a starved row beside a FAIL → 5", run("--suite", "fc", "--stamps", store, "run")[0] == 5))
        checks.append(("usage error → 2", run("bogus")[0] == 2 and run("--suite", "nope", "check")[0] == 2))
        # own_work (r665): a change the suite made through a symlink's TARGET, or an entry it created in a listed directory, is its
        # own work; the link itself (lstat) and an unrelated path are not — the old `p in written` test failed the first two
        ow = os.path.join(d, "own_work")
        os.makedirs(os.path.join(ow, "lst"))
        os.makedirs(os.path.join(ow, "quiet"))
        open(os.path.join(ow, "omng.full"), "w").write("x")
        os.symlink("omng.full", os.path.join(ow, "monitor.full"))
        wr = {os.path.realpath(os.path.join(ow, "omng.full")), os.path.realpath(os.path.join(ow, "lst")) + "/new"}
        wd = {os.path.dirname(x) for x in wr}
        lk, ls_ = os.path.join(ow, "monitor.full"), os.path.join(ow, "lst")
        checks.append(("own_work: a file read through a link whose target the suite wrote → own work",
                       own_work("file", lk, wr, wd) and own_work("stat", lk, wr, wd)))
        checks.append(("own_work: a listing the suite added an entry to → own work", own_work("listdir", ls_, wr, wd)))
        checks.append(("own_work: the link itself (lstat / readlink), an unrelated file, a listing nothing touched → NOT own work",
                       not own_work("lstat", lk, wr, wd) and not own_work("link", lk, wr, wd)
                       and not own_work("file", os.path.join(ow, "other"), wr, wd) and not own_work("listdir", os.path.join(ow, "quiet"), wr, wd)))
        checks.append(("own_work: mutant — the exact-path test alone misses the link and the listing",
                       not (lk in wr) and not (ls_ in wr)))
        # `targets`: every test target runs somewhere — on a synthetic tree, from make's own database
        ngd = os.path.join(d, "ng_targets")
        os.makedirs(ngd)
        mk2 = (".PHONY: test test-behaviour test-mutants test-a test-a2 test-m test-agg test-listed test-gen test-orphan\n"
               "test: test-behaviour test-mutants\ntest-behaviour: test-a\ntest-mutants: test-m\n"
               "test-a: test-a2\n\t@true\ntest-a2:\n\t@true\ntest-m:\n\t@true\ntest-agg: test-a test-m\n"
               "test-listed:\n\t@true\ntest-gen:\n\t@true\ntest-orphan:\n\t@true\n")
        for i in range(10):                    # the database-thinness floor (>= 10 behaviour targets)
            mk2 = mk2.replace("test-a: test-a2", "test-a: test-a2 test-b%d" % i, 1) + ".PHONY: test-b%d\ntest-b%d:\n\t@true\n" % (i, i)
        open(os.path.join(ngd, "Makefile"), "w").write(mk2)
        w("port_scoping/suites/luci.tsv", "listed\tmake -s -C omci-utils-ng test-listed\n")

        def tg(exempt):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = do_targets(ng=ngd, exempt=exempt)
            return rc, buf.getvalue()
        rc, out = tg({"test-gen": "a generator"})
        checks.append(("targets: an orphan target → 1, named", rc == 1 and "ORPHAN test-orphan" in out
                       and "test-agg" not in out and "test-listed" not in out and "ORPHAN test-a2" not in out))
        rc, out = tg({"test-gen": "a generator", "test-orphan": "reason"})
        checks.append(("targets: behaviour / mutants / sub-target / suite-list row / aggregate / exemption → 0", rc == 0))
        rc, out = tg({"test-gen": "g", "test-orphan": "r", "test-gone": "x", "test-listed": "y"})
        checks.append(("targets: a stale exemption (no such target; a target a suite runs) → 1, named",
                       rc == 1 and "STALE exemption test-gone" in out and "STALE exemption test-listed" in out))
        open(os.path.join(ngd, "Makefile"), "w").write("this is not a makefile: (\n")
        checks.append(("targets: an unreadable database → 2 (BROKEN PROBE)", tg({})[0] == 2))
    finally:
        TOP = saved_top
        tempfile.tempdir = saved_tmp
        for k, v in saved_env.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        SUITES.clear()
        SUITES.update(saved)
        BUDGET_S.clear()
        BUDGET_S.update(saved_budget)
        shutil.rmtree(d, ignore_errors=True)
    for n, g in checks:                  # g None: a clause that could not discriminate here (BROKEN PROBE) — shown, never a pass
        print("  %s  %s" % ("SKIP" if g is None else ("PASS" if g else "FAIL"), n))
        ok &= g is None or bool(g)
    skipped = sum(g is None for _n, g in checks)
    print("suite_stamp: selftest %s (%d clauses%s)" % ("PASSED" if ok else "FAILED", len(checks) - skipped,
                                                       ", %d SKIPPED — BROKEN PROBE" % skipped if skipped else ""))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
