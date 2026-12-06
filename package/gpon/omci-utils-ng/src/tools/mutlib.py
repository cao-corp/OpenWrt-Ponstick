#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mutlib.py — the ONE mutation runner of omci-utils-ng's tests of tests (TASKS #658, W928; W905 F-MUTLIB + F-DISK).

A mutation harness keeps its MUTANT TABLE and says how ONE mutant is built and judged; this module does the rest, the same way
for every harness:

    import sys, os; sys.path.insert(0, os.path.join(<omci-utils-ng>, "tools")); import mutlib
    muts = [mutlib.Mutant(name, [(file, needle, replacement), ...], row) for ... in MUTANTS]
    def control(d):  ...build + run the UNMUTATED copy in d; return None (passes) or a failure text (raise mutlib.Broken too)
    def one(m, d):   ...mutlib.apply_once(<copy in d>, m); build; check; return mutlib.caught(detail) / mutlib.survived(detail)
    return mutlib.run("fh_mutate", muts, one, control=control, work=WORK, rss_mb=300)

What run() guarantees (each one a rule every harness used to re-implement, unevenly):
  * the CONTROL runs FIRST and must pass — a failing control is BROKEN (rc 2) and no mutant runs (a mutant "caught" by a test
    that fails anyway measures nothing). `control` is one callable or a list of (name, callable) run in parallel.
  * every mutant runs in its own directory <work>/<name>, in parallel through tools/test_slots.py's machine-wide pool; the
    lines are printed afterwards in TABLE order, one per mutant: `<label>: CAUGHT|SURVIVED|BROKEN|TIMEOUT|STARVED <name> <detail>`.
  * a needle that does not occur EXACTLY ONCE is BROKEN PROBE (apply_once / once), never a pass and never a skip.
  * a mutant that SURVIVES fails the run loudly (rc 1); an exception in the harness's code, or a check that exceeds its
    timeout (subprocess.TimeoutExpired), is reported on that mutant's line (BROKEN / TIMEOUT, rc 2), never a traceback that
    hides the other mutants; a check killed by a signal shows as `killed by signal N` (sh()).
  * F-DISK: a CAUGHT mutant's directory is removed as soon as it is judged, the control's once it passed, and <work> itself
    when every mutant was caught (clean_work); a surviving / broken mutant's tree is KEPT and its path printed.
  * rc 0 every mutant caught · 1 one survived · 2 BROKEN (control, needle, build, harness error, timeout) · 75 none survived or
    broke but a timed check was left unmeasured by a starved host (a mutant's or a control's starved(); tools/host_starve.py)
    — worst first: 2 > 1 > 75. A control returns None (passes), a failure text, or starved(detail) (passes, rc 75 at best).

Helpers for the build shapes the harnesses share:
  Plan(tree, plan).rebuild({file: text}, out)   THE ORIGINAL TREE PLUS ONE CHANGED FILE (TASKS #834 part BLA): a program's
                                 build as make wrote it step by step (build/mips/omng.plan, src/omng/tool.mk), the steps the edited
                                 file reaches re-run in a shadow of the tree over its own objects — no tree copy, no make in the row
                                 (a row that copies the tree reads every file of it; one that runs make reads every tool.mk)
  Decided(check)                 THE EARLY STOP: a harness's check raises it at a mutant's first failing check (caught is
                                 decided; the run ends there); a mutant not caught runs every check
  copy_dir(src, dst, m)          a copy of one source directory with m's edits applied in it
  copy_tree(top, dst)            the tree copy of the omio method (src lib tools tests [+rt smoke] Makefile, build/mips + build/host
                                 with their mtimes, so make in the copy rebuilds only what the mutant touched)
  compile_cmd(mk, target, src)   the compiler line `make -n` prints for target with src as the changed input (make runs in the
                                 row: its harnesses' rows read every tool.mk — Plan is the form without it);
  rebuild(mk, base, target, {src: mutated_src}, out)   that line with the sources swapped and the output renamed
  dir_swaps(base, rel_dir, copy) the swaps that build that line from a mutated COPY of rel_dir (its sources and -I)
  rule_builder(mk, rel_dir, specs)   build(copy, out): the programs of specs rebuilt by the Makefile's own commands from a copy of
                                 rel_dir — a harness never keeps a source list of its own (2026-11-30)
  sh(cmd, ...)                   subprocess with combined output; Run(rc, out) — rc < 0 = killed by that signal
  oom_kills()                    processes of this run's cgroup the kernel killed for memory: run() makes a run during which
                                 the count grew BROKEN PROBE (rc 2), whatever its mutants read (TASKS #834)
  death(rc, cpu_limit)           a run ended by a signal: its own (SEGV ABRT BUS FPE ILL TRAP SYS) -> None, the harness judges;
                                 SIGXCPU under the harness's CPU limit -> caught_forever (CAUGHT, counted apart); any other
                                 (KILL TERM HUP INT …: from outside) -> BROKEN, never a catch (TASKS #834 BL5)
  applet_main(label, tool, pfx, prog, table)   the whole harness of an omng applet laid out as mgmt_probe is (three builds
                                 per mutant, rule_builder)
  FirstCatch(path).judge(m, cases, key, fails)  THE EARLY STOP OVER CASES (TASKS #834 part BL6): a mutant judged by a list of
                                 independent cases ends at the first case that fails; the case that caught it last runs first
                                 (path, in build/scratch: the order only, never a verdict)
  sh_bounded(cmd, limit)         a run BOUNDED (TASKS #834 part BL7): its own session, killed whole past the limit
                                 (TimeoutExpired -> TIMEOUT, rc 2), what it left running at its end killed too
  sh_mutant(m, cmd, limit)       THE RUN OF MUTANT m, bounded (sh_bounded; MUTLIB_PLANT_HUNG's planted mutant: its real cmd under a
                                 wrapper that then sleeps, given PLANT_HUNG_S)
  Memo(path)                     a note per mutant between runs (the check that caught it first, run first next time): an order

    mutlib.py --selftest      the runner's own clauses on a synthetic harness (rc 0 = every clause holds)

Environment (every harness on mutlib, no option of its own needed):
  MUTLIB_ONLY=a,b             run only those mutants (an unknown name is BROKEN)
  MUTLIB_PLANT_SURVIVOR=1     add `_planted_survivor`: the first mutant's first needle replaced by ITSELF (the unmutated code
                              under that mutant's check) — it must SURVIVE and the run must end rc 1; the per-harness proof that
                              this harness still reports a survivor (W928): `MUTLIB_ONLY=<one> MUTLIB_PLANT_SURVIVOR=1 make <target>`
  MUTLIB_PLANT_SURVIVOR=each  one such identity mutant per part of the test (run(plant_key=…): a group, a side), each run whole
                              beside the real mutants — every one must SURVIVE: no part fails unmutated under the run's own load
                              (a part that did would "catch" every mutant it runs, and an early stop could not tell)
  MUTLIB_PLANT_BROKEN=1       add the harness's planted build failure (run(plant_broken=…)): it must read BROKEN, never CAUGHT
  MUTLIB_PLANT_HUNG=1         add a planted hang: it must read TIMEOUT (rc 2), never CAUGHT or SURVIVED — the proof that a
                              mutant's run has a time limit. In a harness whose runs the helper bounds (run(bounded=True) +
                              sh_mutant) it is `_planted_hung`: the first mutant's identity, its REAL run started under a wrapper
                              that then sleeps, given PLANT_HUNG_S, its whole tree killed; in one with a limit of its own, the
                              mutant its plant_hung gives (a test that never ends); in neither, BROKEN PROBE (TASKS #834 BL5, BL7)
  MUTLIB_PLANT_KILLED=1       add the harness's planted run killed from outside by SIGKILL (run(plant_killed=…)): it must read
                              BROKEN, never CAUGHT — the proof that the harness judges a death with death() (TASKS #834 BL5)

Limits: the pool bounds CASES, not processes (test_slots.py). run() trusts `one` to judge its own check — the NAMED check
that must fail is the harness's business (each harness's table keeps it); run() only enforces control-first, once-only
needles, the verdict accounting and the cleanup. A harness that mutates a SHARED tree in place cannot use the parallel path
(none does: every mutant gets a directory of its own).
"""
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_slots  # noqa: E402

CAUGHT, SURVIVED, BROKEN, TIMEOUT, STARVED = "CAUGHT", "SURVIVED", "BROKEN", "TIMEOUT", "STARVED"


class Broken(Exception):
    """the probe cannot measure (a needle not exactly once, a build failing, a check producing no verdict)"""


class Decided(BaseException):
    """THE EARLY STOP (TASKS #834 part BLA): a harness's check function raises it at the FIRST failing check of a mutant's run —
    caught is decided there, the checks after it say nothing more. A BaseException, so a test's own `except Exception` never
    swallows it; the harness catches it where its run ends (the test's finally blocks have run by then: boxes closed, daemons
    stopped). A mutant that is NOT caught raises nothing and runs every check. .check = the check that decided it."""

    def __init__(self, check):
        BaseException.__init__(self, check)
        self.check = check


class Mutant:
    """name · edits = [(file, needle, replacement)] applied in order (a later edit sees the earlier ones) · row = the
    harness's own table row (its kind / side / named check), untouched"""
    __slots__ = ("name", "edits", "row")

    def __init__(self, name, edits, row=None):
        self.name, self.edits, self.row = name, list(edits), row

    def __repr__(self):
        return "Mutant(%r)" % self.name


class Outcome:
    __slots__ = ("verdict", "detail")

    def __init__(self, verdict, detail=""):
        self.verdict, self.detail = verdict, detail


def caught(detail=""):
    return Outcome(CAUGHT, detail)


def survived(detail=""):
    return Outcome(SURVIVED, detail)


def starved(detail=""):
    return Outcome(STARVED, detail)


def verdict(ok, detail=""):
    return Outcome(CAUGHT if ok else SURVIVED, detail)


# TASKS #834 BL5: HOW A RUN ENDED BY A SIGNAL IS JUDGED — one rule for every harness whose check is a program's run
class Forever(Outcome):
    """CAUGHT, but by a CPU limit, not by a check: the mutant makes the program compute for ever (caught_forever). run() counts
    these apart in its summary and names them."""
    __slots__ = ()


def caught_forever(cpu_limit, detail=""):
    """the run computed past the CPU limit the harness set (SIGXCPU): CAUGHT, said so — never an ordinary caught-by-check"""
    return Forever(CAUGHT, "(computes forever: CPU limit %s s) %s" % (cpu_limit, detail))


def _signame(n):
    import signal
    try:
        return signal.Signals(n).name
    except ValueError:
        return "signal %d" % n


def own_signals():
    """the signals a program under test raises ITSELF — its own fault or a sanitiser's / assert's abort: a death by one of them
    is the mutant's behaviour (the harness judges it as it always did)"""
    import signal
    return {signal.SIGSEGV, signal.SIGABRT, signal.SIGBUS, signal.SIGFPE, signal.SIGILL, signal.SIGTRAP, signal.SIGSYS}


def death(rc, cpu_limit=None, what="the run"):
    """judge a run's rc when it is a death by a signal (subprocess: rc = -N): None when rc is not one, or the signal is the
    program's own (own_signals(): the harness's own verdict stands) · caught_forever() for SIGXCPU when the harness set a CPU
    limit (cpu_limit) · otherwise an Outcome BROKEN — SIGKILL, SIGTERM, SIGHUP, SIGINT, SIGQUIT, SIGPIPE, SIGXCPU without a limit,
    any other: the signal came from outside (a memory cap's OOM kill, a stop, a hang-up), so the run measured nothing and is never
    a catch. A shell between the harness and the program must exec it, or the shell's 128+N exit hides the signal."""
    import signal
    if rc is None or rc >= 0:
        return None
    n = -rc
    if n in own_signals():
        return None
    if n == signal.SIGXCPU and cpu_limit:
        return caught_forever(cpu_limit, "%s ended by SIGXCPU" % what)
    return Outcome(BROKEN, "%s was killed from outside by %s: it measured nothing (a memory cap's kill, a stop, a hang-up)" % (
        what, _signame(n)))


def oom_kills():
    """how many processes of THIS process's cgroup (its children's cgroups included) the kernel has killed for memory so far
    (cgroup v2 memory.events, `oom_kill`), or None where that cannot be read. run() reads it before and after: a kill while the
    mutants ran reached a process the harness may never see die (a grandchild in a box, behind a shell) — its case then FAILS
    and would read as a catch (TASKS #834: the migrate row's cases; death() sees only the direct child's own signal)."""
    try:
        cg = [l.split(":", 2)[2].strip() for l in open("/proc/self/cgroup") if l.startswith("0::")][0]
        for line in open("/sys/fs/cgroup" + cg + "/memory.events"):
            k, _, v = line.partition(" ")
            if k == "oom_kill":
                return int(v)
    except (OSError, ValueError, IndexError):
        pass
    return None


def once(text, needle, repl, where=""):
    """text with needle replaced; the needle must occur exactly once (else Broken)"""
    n = text.count(needle)
    if n != 1:
        raise Broken("needle occurs %d times%s: %r" % (n, " in " + where if where else "", needle[:70]))
    return text.replace(needle, repl)


def mutate_texts(m, read):
    """{file: mutated text} for m.edits; read(file) gives a file's original text (edits to one file chain)"""
    texts = {}
    for f, needle, repl in m.edits:
        texts[f] = once(texts[f] if f in texts else read(f), needle, repl, f)
    return texts


def apply_once(root, m):
    """apply m.edits to the files under root in place (each needle exactly once); the files' mtimes move (make sees them)"""
    for f, t in mutate_texts(m, lambda f: open(os.path.join(root, f)).read()).items():
        p = os.path.join(root, f)
        with open(p, "w") as fh:
            fh.write(t)
        os.utime(p)


class Run:
    __slots__ = ("rc", "out")

    def __init__(self, rc, out):
        self.rc, self.out = rc, out

    def signal_note(self):
        return " (killed by signal %d)" % -self.rc if self.rc < 0 else ""


def sh(cmd, cwd=None, env=None, timeout=1800, stderr=True):
    """run cmd (a list, or a string for the shell); Run(rc, stdout [+ stderr]); TimeoutExpired propagates (run() reports it)"""
    p = subprocess.run(cmd, shell=isinstance(cmd, str), cwd=cwd, env=env, timeout=timeout, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT if stderr else subprocess.PIPE)
    return Run(p.returncode, p.stdout.decode(errors="replace"))


def rmtree_inside(path, inside):
    """remove path only if it is a real directory strictly inside `inside` (never a symlink, never `inside` itself)"""
    if not os.path.lexists(path):
        return
    rp, ri = os.path.realpath(path), os.path.realpath(inside)
    if os.path.islink(path) or not rp.startswith(ri + os.sep):
        raise Broken("refusing to remove %s (not a directory inside %s)" % (path, inside))
    shutil.rmtree(path)


def fresh_dir(path):
    """an empty directory at path (an existing one removed — refused for /, $HOME and the tree's top)"""
    rp = os.path.realpath(path)
    if rp in ("/", os.path.realpath(os.path.expanduser("~")), os.path.realpath(os.path.join(HERE, ".."))) or rp.count("/") < 3:
        raise Broken("refusing to use %s as a work directory" % path)
    if os.path.lexists(path):
        if os.path.islink(path):
            raise Broken("refusing a symlinked work directory %s" % path)
        shutil.rmtree(path)
    os.makedirs(path)
    return rp


def copy_dir(src, dst, m=None, ignore=("__pycache__",)):
    """dst = a copy of the directory src (ignore = shutil patterns), m's edits applied in it (m's files relative to dst)"""
    shutil.copytree(src, dst, ignore=shutil.ignore_patterns(*ignore))
    if m is not None:
        apply_once(dst, m)
    return dst


TREE_SUBS = ("src", "lib", "tools", "tests")


def copy_tree(top, dst, subs=TREE_SUBS, files=("Makefile",), build=("mips", "host"), ignore=("__pycache__",)):
    """dst/omci-utils-ng: a copy of the tree (subs + files + build/<build> with their mtimes); returns its path"""
    c = os.path.join(dst, "omci-utils-ng")
    os.makedirs(c)
    for sub in subs:
        if os.path.isdir(os.path.join(top, sub)):
            shutil.copytree(os.path.join(top, sub), os.path.join(c, sub), symlinks=True,
                            ignore=shutil.ignore_patterns(*ignore))
    for f in files:
        shutil.copy2(os.path.join(top, f), c)
    for sub in build:
        s = os.path.join(top, "build", sub)
        if os.path.exists(s):
            if os.path.isdir(s):
                shutil.copytree(s, os.path.join(c, "build", sub), symlinks=True)
            else:
                os.makedirs(os.path.join(c, "build"), exist_ok=True)
                shutil.copy2(s, os.path.join(c, "build", sub))
    return c


def compile_cmd(mk, target, src_rel):
    """the compiler line `make -n -W src_rel target` prints in mk (the ONE line that names src_rel and writes target) or
    raises Broken"""
    import re
    p = subprocess.run(["make", "-s", "-n", "--no-print-directory", "-W", src_rel, target], cwd=mk, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, universal_newlines=True)
    cmd = " ".join(l.rstrip("\\").strip() for l in p.stdout.splitlines() if l.strip())
    m = re.search(r"(\S*gcc .*?-o %s(?:\.full)? .*?)(?:;|$| \S*strip )" % re.escape(target), cmd)
    if p.returncode or not m or (" %s " % src_rel) not in m.group(1) + " ":
        raise Broken("cannot read the compile command of %s for %s:\n%s" % (target, src_rel, p.stdout[-1500:]))
    return m.group(1).strip()


def rebuild(mk, base, target, swaps, out):
    """base (compile_cmd's line) with every src_rel in swaps replaced by its file and `-o target[.full]` by `-o out`;
    raises Broken if it does not compile"""
    import re
    c = base + " "
    for src_rel, msrc in swaps.items():
        if (" %s " % src_rel) not in c:
            raise Broken("the compile command of %s does not name %s" % (target, src_rel))
        c = c.replace(" %s " % src_rel, " %s " % msrc)
    c = re.sub(r"-o %s(\.full)? " % re.escape(target), "-o %s " % out, c)
    b = subprocess.run(shlex.split(c), cwd=mk, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if b.returncode:
        raise Broken("does not compile\n%s" % b.stdout.decode(errors="replace")[-800:])
    return out


def dir_swaps(base, rel_dir, copy_dir):
    """compile_cmd's line -> rebuild's swaps for a mutant that edits a COPY of rel_dir (a tree directory, `src/flash_map`): every
    source the line names under rel_dir, and its `-I<rel_dir>`, taken from copy_dir — the rule's own file list, never the
    harness's (2026-11-30: two harnesses' copies of their program's list missed a file the program had gained, and their
    controls did not link). Broken if the line names no source there."""
    sw = {}
    for t in base.split():
        if t.startswith(rel_dir + "/") and t.endswith((".c", ".S")):
            sw[t] = os.path.join(copy_dir, t[len(rel_dir) + 1:])
        elif t == "-I" + rel_dir:
            sw[t] = "-I" + copy_dir
    if not any(k.endswith((".c", ".S")) for k in sw):
        raise Broken("the compile command names no source under %s" % rel_dir)
    return sw


def rule_builder(mk, rel_dir, specs):
    """THE MAKEFILE'S OWN COMMANDS for a harness that rebuilds programs from a mutated copy of rel_dir: specs = [(target, a source
    its command compiles, the output's name, a word to drop or None)] — the word dropped makes a program no rule builds from one
    that is (the real applet from the sandbox's command, `-DFH_SANDBOX` dropped). -> build(copy_dir, out) -> the outputs, in
    specs' order (Broken on a failed compile). compile_cmd runs once per spec, here."""
    bases = []
    for target, src_rel, name, drop in specs:
        base = compile_cmd(mk, target, src_rel)
        if drop:
            if (" %s " % drop) not in " %s " % base:
                raise Broken("the compile command of %s has no %s" % (target, drop))
            base = (" %s " % base).replace(" %s " % drop, " ").strip()
        bases.append((target, base, name))

    def build(src, out):
        os.makedirs(out, exist_ok=True)
        return tuple(rebuild(mk, base, target, dir_swaps(base, rel_dir, src), os.path.join(out, name))
                     for target, base, name in bases)
    return build


class Plan:
    """THE ORIGINAL TREE PLUS ONE CHANGED FILE (TASKS #834 part BLA): a program's build as make wrote it, step by step
    (<program>.plan, e.g. build/mips/omng.plan from src/omng/tool.mk), and the rebuild of a mutant from it — no tree copy and no
    `make` in the row (one tool.mk edit would unstamp every row whose driver runs make; a tree copy makes every file an input).

        plan = mutlib.Plan(tree, "build/mips/omng.plan")
        prog = plan.rebuild({"src/agent/agent.c": mutated_text}, out_dir)     # -> out_dir/root/build/mips/omng

    The plan file (one record a line, TAB-separated; written by make from the SAME command definitions its rules run):
        P <program>                      the program the plan builds (tree-relative)
        E <NAME> <value>                 an environment variable make exports to its commands (STAGING_DIR)
        H <path> <path> ...              the headers: every file the plan's compiles read besides their sources, from the
                                         compiler's own dependency files (tools/depcc.sh); a mutated one re-runs every step that
                                         names @H (a superset of what make would rebuild: every object that read it)
        S <out> <in in ... [@H]> <sh>    one step: its output, its inputs, the shell command make runs (cwd = the tree)
    The steps are in build order. rebuild() runs a SHADOW of the tree (out_dir/root): a symlink for every path the plan names
    (its sources, headers, step inputs and outputs, and the caller's `extra`), real directories only along the paths it writes;
    the mutated files written there; then every step one of whose inputs changed, in order (its output's symlink removed first: a
    step never writes through to the tree), each output a changed input of the steps after it. So the commands run exactly as
    make runs them (the same relative paths, the same shell glob over the same object names) and read the untouched objects of
    the tree's own build. Nothing is listed: a directory of the tree is never read whole, so the row's recorded inputs are the
    files the mutant's build reads (a new file elsewhere in the tree, a new build output beside the program, is not one).
    Returns the shadow's program; the plan's other files and `extra` beside it are the tree's own (symlinks).
    BROKEN (Broken): an edited file the plan does not build (no step reads it and it is not a header), a step that names the
    tree's absolute path (it could write into the tree), a step that fails (its output's tail) — a step that reads a file of a
    rewritten directory the plan does not name fails there, loudly.
    Limits: the plan is as current as the build it was written by (make rewrites it with the program): a header a source starts
    to #include after that build is in H only once make has rebuilt the program."""

    def __init__(self, tree, plan_rel):
        self.tree = os.path.realpath(tree)
        self.path = os.path.join(self.tree, plan_rel)
        self.program, self.env, self.headers, self.steps = None, {}, set(), []
        try:
            lines = open(self.path).read().split("\n")
        except OSError as e:
            raise Broken("no build plan %s (%s)" % (self.path, e.strerror))
        for n, line in enumerate(lines, 1):
            if not line or line.startswith("#"):
                continue
            f = line.split("\t")
            if f[0] == "P" and len(f) == 2:
                self.program = f[1]
            elif f[0] == "E" and len(f) == 3:
                self.env[f[1]] = f[2]
            elif f[0] == "H" and len(f) == 2:
                self.headers.update(f[1].split())
            elif f[0] == "S" and len(f) == 4 and f[1] and f[3]:
                if self.tree in f[3]:
                    raise Broken("%s:%d: step %s names the tree's own path (it could write into the tree)" % (self.path, n, f[1]))
                self.steps.append((f[1], f[2].split(), f[3]))
            else:
                raise Broken("%s:%d: not a plan record: %r" % (self.path, n, line[:120]))
        if not self.program or not self.steps or self.program not in [s[0] for s in self.steps]:
            raise Broken("%s: no step builds its program %r" % (self.path, self.program))
        self.named = self.headers | {p for o, ins, _ in self.steps for p in [o] + ins if p != "@H"}

    def sources(self):
        """every tree file a step reads that no step writes (the sources), and the headers"""
        outs = {s[0] for s in self.steps}
        return {i for s in self.steps for i in s[1] if i != "@H" and i not in outs} | self.headers

    @staticmethod
    def _children(paths):
        """{directory: {its entries on the way to a path}} ("" = the tree's top)"""
        ch = {}
        for p in paths:
            parts = p.split("/")
            for k in range(len(parts)):
                ch.setdefault("/".join(parts[:k]), set()).add(parts[k])
        return ch

    def _shadow(self, root, rel, ch):
        """make root/<dirname(rel)> a real directory, each level holding a symlink to the tree's entry for every name of ch at
        that level; remove root/rel if it is a symlink; returns root/rel"""
        parts = [p for p in rel.split("/") if p]
        for k in range(1, len(parts)):
            d = "/".join(parts[:k])
            cur = os.path.join(root, d)
            if os.path.islink(cur):
                os.unlink(cur)
            if not os.path.isdir(cur):
                os.mkdir(cur)
                for e in ch.get(d, ()):
                    if os.path.lexists(os.path.join(self.tree, d, e)):
                        os.symlink(os.path.join(self.tree, d, e), os.path.join(cur, e))
        dst = os.path.join(root, *parts)
        if os.path.islink(dst):
            os.unlink(dst)
        return dst

    def rebuild(self, edits, out, extra=(), timeout=900, warnings_ok=False):
        """edits = {tree-relative path: its mutated text}; out = an empty directory; extra = tree-relative paths the caller needs
        in the shadow beside the plan's (a program the test runs next to this one) -> the shadow's program (Broken on failure).
        warnings_ok (TASKS #834 part BL6): every re-run step that names -Werror gets -Wno-error after it — a mutant may leave what
        the tree's own build refuses as a warning (an unused function, a misleading indentation) and still be a behaviour to
        test; the default runs make's commands unchanged"""
        bad = sorted(set(edits) - self.sources())
        if bad:
            raise Broken("%s: no step of the plan builds from %s" % (os.path.basename(self.path), ", ".join(bad)))
        ch = self._children(self.named | set(extra))
        root = os.path.join(out, "root")
        os.makedirs(root)
        for e in ch[""]:
            if os.path.lexists(os.path.join(self.tree, e)):
                os.symlink(os.path.join(self.tree, e), os.path.join(root, e))
        for rel, text in edits.items():
            with open(self._shadow(root, rel, ch), "w") as f:
                f.write(text)
        dirty, hdr = set(edits), any(r in self.headers for r in edits)
        env = dict(os.environ, **self.env)
        for o, ins, cmd in self.steps:
            if not (dirty.intersection(ins) or (hdr and "@H" in ins)):
                continue
            dst = self._shadow(root, o, ch)
            if warnings_ok:
                cmd = re.sub(r"(?<=\s)-Werror(?=\s|$)", "-Werror -Wno-error", cmd)
            r = subprocess.run(cmd, shell=True, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               timeout=timeout)
            if r.returncode or not os.path.exists(dst) or os.path.islink(dst):
                raise Broken("does not build: step %s (rc %d)\n%s" % (o, r.returncode, r.stdout.decode(errors="replace")[-800:]))
            dirty.add(o)
        return os.path.join(root, self.program)


def select(mutants, only):
    """the mutants named in `only` (a comma list; empty = all) — an unknown name is Broken, never silently nothing"""
    if not only:
        return list(mutants)
    want = [w for w in only.split(",") if w]
    names = {m.name for m in mutants}
    bad = [w for w in want if w not in names]
    if bad:
        raise Broken("unknown mutant(s) %s" % ", ".join(bad))
    return [m for m in mutants if m.name in want]


def main(label, fn):
    """sys.exit(mutlib.main(label, main)): a Broken raised while a harness sets up (a compile line, a work dir, a missing
    input) is `<label>: BROKEN PROBE: …` rc 2, never a traceback whose rc 1 reads as a survivor"""
    try:
        return fn()
    except Broken as e:
        print("%s: BROKEN PROBE: %s" % (label, e))
        return 2


def _dirname(name):
    return "".join(c if c.isalnum() or c in "._-" else "_" for c in name)[:80] or "_"


def run(label, mutants, one, control=None, work=None, rss_mb=300, jobs=None, clean_work=True, retired=None, cost=None,
        out=None, plant_key=None, plant_broken=None, cost_file=None, plant_hung=None, plant_killed=None, bounded=False):
    """run the control(s) first, then every mutant; print one line per mutant in table order and a summary; return the rc.
    one(m, d) -> Outcome (d = an empty directory of its own, or None without work); control(d) -> None | failure text.
    cost(m) -> a number: the pool starts the dearest first (the printed order stays the table's). cost_file (without cost): each
    mutant's last measured run time, read before the run (a mutant it does not know starts first) and rewritten after it — the
    order alone, never a verdict; keep it where no row's inputs are read (build/scratch).
    plant_key(m) -> the part of the test a mutant runs (its group, its side): MUTLIB_PLANT_SURVIVOR=each plants one identity
    mutant per key. plant_broken(mutants) -> a Mutant whose build fails (MUTLIB_PLANT_BROKEN=1): it must read BROKEN.
    plant_hung(mutants) -> a Mutant whose test never ends (MUTLIB_PLANT_HUNG=1): it must read TIMEOUT (the harness's time limit
    raised subprocess.TimeoutExpired, its process ended), never CAUGHT. plant_killed(mutants) -> a Mutant whose run the harness
    kills with SIGKILL from outside (MUTLIB_PLANT_KILLED=1): death() must make it BROKEN, never CAUGHT. A Forever outcome
    (caught_forever) is CAUGHT and counted apart in the summary.
    bounded=True (BL7): one() runs each mutant with sh_mutant(m, cmd, its limit) — then MUTLIB_PLANT_HUNG=1 plants the helper's own
    hang (an identity mutant whose real run sleeps past PLANT_HUNG_S) and plant_hung is not asked."""
    w = out or sys.stdout

    def p(s):
        w.write(s + "\n")
        w.flush()

    try:
        mutants = select(mutants, os.environ.get("MUTLIB_ONLY", ""))
    except Broken as e:
        p("%s: BROKEN PROBE: MUTLIB_ONLY: %s" % (label, e))
        return 2
    plant = os.environ.get("MUTLIB_PLANT_SURVIVOR", "")
    if plant == "1":                                        # the per-harness proof that a survivor still fails the run
        first = next((m for m in mutants if m.edits), None)
        if first:
            f, needle, _ = first.edits[0]
            mutants = list(mutants) + [Mutant("_planted_survivor", [(f, needle, needle)], first.row)]
    elif plant == "each":
        # TASKS #834 part BLA: one identity mutant per part of the test (plant_key), each run to its end beside the others —
        # every one must SURVIVE: no part of the test fails on unmutated code under the run's own load (a part that does would
        # "catch" every mutant it runs, and an early stop could not tell)
        if plant_key is None:
            p("%s: BROKEN PROBE: MUTLIB_PLANT_SURVIVOR=each: this harness names no part of its test (plant_key)" % label)
            return 2
        firsts = {}
        for m in mutants:
            if m.edits:
                firsts.setdefault(plant_key(m), m)
        mutants = list(mutants) + [Mutant("_planted_survivor.%s" % (k,), [(m.edits[0][0], m.edits[0][1], m.edits[0][1])], m.row)
                                   for k, m in firsts.items()]
    elif plant:
        p("%s: BROKEN PROBE: MUTLIB_PLANT_SURVIVOR=%s (1 or each)" % (label, plant))
        return 2
    if os.environ.get("MUTLIB_PLANT_BROKEN") == "1":         # the proof that a mutant whose build fails reads BROKEN, not caught
        pb = plant_broken(mutants) if plant_broken else None
        if pb is None:
            p("%s: BROKEN PROBE: MUTLIB_PLANT_BROKEN=1: this harness plants no build failure (plant_broken)" % label)
            return 2
        mutants = list(mutants) + [pb]
    if os.environ.get("MUTLIB_PLANT_HUNG") == "1":           # TASKS #834 BL5, BL7: the proof that a mutant's run has a time limit
        if bounded:                                         # the helper bounds the runs (sh_mutant): its own planted hang
            first = next((m for m in mutants if m.edits), None)
            ph = None if first is None else Mutant(PLANTED_HUNG, [(first.edits[0][0], first.edits[0][1], first.edits[0][1])],
                                                   first.row)
        else:                                               # the harness has a limit of its own: the hang it plants
            ph = plant_hung(mutants) if plant_hung else None
        if ph is None:
            p("%s: BROKEN PROBE: MUTLIB_PLANT_HUNG=1: this harness plants no hang (plant_hung) and does not bound a mutant's run "
              "with the helper (run(bounded=True) + sh_mutant(m, cmd, limit))" % label)
            return 2
        mutants = list(mutants) + [ph]
    if os.environ.get("MUTLIB_PLANT_KILLED") == "1":         # TASKS #834 BL5: a run killed from outside is never a catch
        pk = plant_killed(mutants) if plant_killed else None
        if pk is None:
            p("%s: BROKEN PROBE: MUTLIB_PLANT_KILLED=1: this harness plants no run killed from outside (plant_killed)" % label)
            return 2
        mutants = list(mutants) + [pk]
    oom0 = oom_kills()
    names = [m.name for m in mutants]
    if not mutants:
        p("%s: BROKEN PROBE: no mutant to run" % label)
        return 2
    dup = sorted({n for n in names if names.count(n) > 1})
    if dup:
        p("%s: BROKEN PROBE: mutant names not unique: %s" % (label, ", ".join(dup)))
        return 2
    if work:
        try:
            work = fresh_dir(work)
        except Broken as e:
            p("%s: BROKEN PROBE: %s" % (label, e))
            return 2
    ctl = [] if control is None else ([("control", control)] if callable(control) else list(control))

    def guarded(fn, d):
        try:
            if d:
                os.makedirs(d)
            return fn(d)
        except subprocess.TimeoutExpired as e:
            return Outcome(TIMEOUT, "a check exceeded its %s s timeout: %s" % (e.timeout, _short(e.cmd)))
        except Broken as e:
            return Outcome(BROKEN, str(e))
        except Exception:                                   # a harness bug is a BROKEN line, never a lost run
            return Outcome(BROKEN, "harness error:\n" + traceback.format_exc()[-1500:])

    def ctl_one(item):
        name, fn = item
        d = os.path.join(work, "_" + _dirname(name)) if work else None
        r = guarded(fn, d)
        if r is None or (isinstance(r, Outcome) and r.verdict == STARVED):
            if d:
                rmtree_inside(d, work)
            return name, r
        if isinstance(r, Outcome):
            return name, "%s: %s" % (r.verdict, r.detail)
        return name, str(r)

    ctl_starved = []
    if ctl:
        res_ctl = test_slots.pmap(ctl_one, ctl, jobs=jobs, rss_mb=rss_mb, label=label + "_ctl")
        bad = [(n, r) for n, r in res_ctl if r is not None and not isinstance(r, Outcome)]
        if bad:
            for n, r in bad:
                p("%s: BROKEN PROBE: the unmutated %s fails: %s" % (label, n, r))
            return 2
        ctl_starved = [(n, r.detail) for n, r in res_ctl if r is not None]
        p("%s: control passes (%s)" % (label, ", ".join(n for n, _ in ctl)))
        for n, why in ctl_starved:                   # a control's timed row unmeasured: the mutants still run, the rc is 75
            p("%s: the unmutated %s left a timed row unmeasured (a starved host): %s" % (label, n, why))

    took = {}

    def mut_one(m):
        d = os.path.join(work, _dirname(m.name)) if work else None
        t0 = time.monotonic()
        r = guarded(lambda dd: one(m, dd), d)
        took[m.name] = round(time.monotonic() - t0, 1)
        if not isinstance(r, Outcome):
            r = Outcome(BROKEN, "harness error: one() returned %r, not an Outcome" % (r,))
        if r.verdict == CAUGHT and d:
            rmtree_inside(d, work)
        return r

    prev = {}
    if cost is None and cost_file:
        try:
            prev = json.load(open(cost_file))
        except (OSError, ValueError):
            prev = {}
        cost = lambda m: prev.get(m.name, float("inf")) if isinstance(prev, dict) else 0     # noqa: E731
    order = list(range(len(mutants)))
    if cost:
        order.sort(key=lambda i: -cost(mutants[i]))
    res_sorted = test_slots.pmap(lambda i: mut_one(mutants[i]), order, jobs=jobs, rss_mb=rss_mb, label=label)
    res = [None] * len(mutants)
    for i, r in zip(order, res_sorted):
        res[i] = r
    if cost_file:
        try:
            tmp = "%s.%d" % (cost_file, os.getpid())
            with open(tmp, "w") as f:
                json.dump(dict(prev if isinstance(prev, dict) else {}, **took), f, sort_keys=True, indent=0)
            os.replace(tmp, cost_file)
        except OSError as e:
            p("%s: the run times were not kept (%s): the next run starts in table order" % (label, e.strerror))
    wid = max(len(n) for n in names)
    count = {k: 0 for k in (CAUGHT, SURVIVED, BROKEN, TIMEOUT, STARVED)}
    for m, r in zip(mutants, res):
        count[r.verdict] += 1
        lines = (r.detail or "").rstrip("\n").split("\n")
        p("%s: %-8s %-*s %s" % (label, r.verdict, wid, m.name, lines[0]))
        for extra in lines[1:]:
            p("%s:   | %s" % (label, extra))
    by_why = {}
    for name, why in sorted((retired or {}).items()):         # retired = {name: verdict} (PROCESS 13): never run, said once
        by_why.setdefault(why, []).append(name)
    for why, ns in by_why.items():
        p("%s: RETIRED  %d (no subject left): %s — %s" % (label, len(ns), ", ".join(ns), why))
    rc = 2 if count[BROKEN] or count[TIMEOUT] else 1 if count[SURVIVED] else 75 if count[STARVED] or ctl_starved else 0
    oom1 = oom_kills()
    if oom0 is not None and oom1 is not None and oom1 > oom0:
        # a kill for memory while the mutants ran: any failing check may be that kill, not its mutant — no verdict stands
        p("%s: BROKEN PROBE: the kernel killed %d process(es) of this run for memory while it ran (memory.events oom_kill %d -> %d): "
          "a failing check may be that kill, not its mutant — run it again with more memory or fewer cases at once" % (
              label, oom1 - oom0, oom0, oom1))
        rc = 2
    forever = [m.name for m, r in zip(mutants, res) if isinstance(r, Forever)]     # (BL5: caught by a CPU limit, said apart)
    if forever:
        p("%s: caught by a CPU limit (the mutant computes for ever), not by a check: %s" % (label, ", ".join(forever)))
    p("%s: %d of %d mutants caught (%s%d survived, %d broken, %d timeout, %d starved) — rc %d" % (
        label, count[CAUGHT], len(mutants), "%d by a CPU limit; " % len(forever) if forever else "", count[SURVIVED],
        count[BROKEN], count[TIMEOUT], count[STARVED], rc))
    if work:
        if rc == 0 and clean_work:
            shutil.rmtree(work, ignore_errors=True)
        elif rc:
            p("%s: kept for inspection: %s" % (label, work))
    return rc


def _short(cmd):
    s = cmd if isinstance(cmd, str) else " ".join(str(x) for x in cmd)
    return s if len(s) < 160 else s[:157] + "..."


def applet_main(label, tool, pfx, prog, table):
    """the whole harness of an omng applet laid out as src/<tool>/{<pfx>.h, <pfx>_core.c, <prog>.c, test/<pfx>_test.c,
    test/<pfx>_sbx.py} (mgmt_probe): table rows (name, file, needle, replacement, side unit|sbx|mips,
    the check that must FAIL). Each mutant = a copy of src/<tool> with its needle replaced; from it the host <pfx>_test, the
    MIPS sandbox program (-D<PFX>_SANDBOX) and the real MIPS program are built; the named check must fail on its side:
      unit  the host test's "FAIL <check>" lines (stderr)      sbx / mips  <pfx>_sbx.py --only <side> (stdout "FAIL <check>")
    A side's "BRKN <check>" (a timed row a starved host left unmeasured, tools/host_starve.py, W858) is STARVED, not a verdict.
    The unmutated copy passes every side the mutants use first. The three programs are built by the Makefile's own commands
    (rule_builder: build/host/<pfx>_test, build/mips/<prog>.sbx, and that command without -D<PFX>_SANDBOX for the real program),
    src/<tool> taken from the mutant's copy. Options: --top --work --qemu [--omng (accepted, unused)] [--only NAME,…]"""
    import argparse
    import re
    ap = argparse.ArgumentParser()
    for k in ("top", "work", "qemu"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--omng", default="")
    ap.add_argument("--only", default="", help="comma list of mutant names (a targeted run; default: every mutant)")
    a = ap.parse_args()
    if not shutil.which(a.qemu):
        raise Broken("qemu %s not found" % a.qemu)
    tdir = os.path.join(a.top, "src", tool)
    rel, sbx_t = "src/" + tool, "build/mips/%s.sbx" % prog
    build = rule_builder(a.top, rel, [("build/host/%s_test" % pfx, "%s/%s_core.c" % (rel, pfx), "%s_test" % pfx, None),
                                      (sbx_t, "%s/%s.c" % (rel, prog), "%s.sbx" % prog, None),
                                      (sbx_t, "%s/%s.c" % (rel, prog), prog, "-D%s_SANDBOX" % pfx.upper())])

    def run_side(side, bins, work):
        """(rc, [failed checks], [starved checks])"""
        host, sbx, real = bins
        if side == "unit":
            r = subprocess.run([host], capture_output=True, text=True, timeout=300)
            return r.returncode, re.findall(r"^FAIL (\S+)", r.stderr, re.M), []
        r = sh([sys.executable, os.path.join(tdir, "test", "%s_sbx.py" % pfx), "--sbx", sbx, "--mips", real, "--qemu", a.qemu,
                "--work", work, "--only", side], timeout=1200, stderr=False)
        return r.rc, re.findall(r"^FAIL (\S+)", r.out, re.M), re.findall(r"^BRKN (\S+)", r.out, re.M)

    muts = select([Mutant(r[0], [(r[1], r[2], r[3])], r) for r in table], a.only)

    def control(d):
        bins = build(copy_dir(tdir, os.path.join(d, "src")), os.path.join(d, "bin"))
        starved_rows = []
        for side in sorted({m.row[4] for m in muts}):
            rc, fails, brkn = run_side(side, bins, os.path.join(d, "t." + side))
            if rc == 75 and not fails:
                starved_rows += brkn
            elif rc != 0 or fails:
                return "side %s: rc %d %s" % (side, rc, fails)
        return starved(str(starved_rows)) if starved_rows else None

    def one(m, d):
        side, want = m.row[4], m.row[5]
        rc, fails, brkn = run_side(side, build(copy_dir(tdir, os.path.join(d, "src"), m), os.path.join(d, "bin")),
                                   os.path.join(d, "t"))
        detail = "rc %d fails %s%s" % (rc, fails[:6], " starved %s" % brkn if brkn else "")
        return caught(detail) if want in fails else starved(detail) if want in brkn else survived(detail)

    return run(label, muts, one, control=control, work=a.work)


class FirstCatch:
    """ONE MUTANT, MANY CASES — THE FIRST CASE THAT FAILS DECIDES IT (TASKS #834 part BL6): for a harness whose test is a list of
    independent cases (each one run, its failures listed), a mutant is CAUGHT as soon as one of its cases fails; the cases after
    it say nothing more. A mutant not caught runs every case. The case that caught a mutant last time runs FIRST; a mutant with
    none (the first run, a new mutant) runs first the cases that caught the most mutants of its GROUP (groups={name: group}, the
    harness's parts) — in the file and so far in this run —, then the harness's order. The order alone, never a verdict: a mutant
    is caught exactly when one of its cases fails, in whatever order they run.

        fc = mutlib.FirstCatch(path, groups={m.name: m.row for m in muts})   # path: the last catches (build/scratch: no input)
        def one(m, d): ...; return fc.judge(m, cases, key=lambda c: c["name"], fails=lambda c: [failure texts of c on m])
        rc = mutlib.run(...); fc.save()

    judge() -> caught("<case>: <its first failure>") | survived("none of its N cases failed"); an exception in fails() propagates
    (run() reports it: BROKEN / TIMEOUT). A missing or unreadable file, or a remembered case the mutant no longer has, is the
    harness's own order. Thread-safe for run()'s pool (one mutant per call; the catches under a lock)."""

    def __init__(self, path=None, groups=None):
        import threading
        self.path, self.now, self.groups, self.lock = path, {}, dict(groups or {}), threading.Lock()
        try:
            prev = json.load(open(path)) if path else {}
        except (OSError, ValueError):
            prev = {}
        self.prev = prev if isinstance(prev, dict) else {}

    def order(self, name, keys):
        """keys with the one that caught `name` last first, then the ones that caught the most of its group, then as given"""
        k = self.prev.get(name)
        if k in keys:
            return [k] + [x for x in keys if x != k]
        g = self.groups.get(name)
        with self.lock:
            seen = dict(self.prev, **self.now)
        n = {}
        for other, case in seen.items():
            if other != name and g is not None and self.groups.get(other) == g:
                n[case] = n.get(case, 0) + 1
        return sorted(keys, key=lambda x: -n.get(x, 0))       # (a stable sort: ties keep the harness's order)

    def judge(self, m, cases, key, fails):
        by = {}
        for c in cases:
            if key(c) in by:
                raise Broken("FirstCatch: two cases of mutant %s share the key %r" % (m.name, key(c)))
            by[key(c)] = c
        for k in self.order(m.name, list(by)):
            f = fails(by[k])
            if f:
                with self.lock:
                    self.now[m.name] = k
                return caught("%s: %s" % (k, f[0]))
        return survived("none of its %d cases failed" % len(by))

    def save(self):
        """the catches of this run over the file's older ones (a mutant not caught keeps its old line); False if not written"""
        if not self.path:
            return False
        try:
            tmp = "%s.%d" % (self.path, os.getpid())
            with self.lock:
                seen = dict(self.prev, **self.now)
            with open(tmp, "w") as f:
                json.dump(seen, f, sort_keys=True, indent=0)
            os.replace(tmp, self.path)
            return True
        except OSError:
            return False


# TASKS #834 part BL7: THE RUN OF A MUTANT, BOUNDED — a run that hangs is neither caught nor survived, and leaves nothing running
PLANTED_HUNG = "_planted_hung"
PLANT_HUNG_S = 2.0                   # the planted mutant's limit; its wrapper sleeps past it whatever its real run takes
# (a limit alone is no plant: assist's refusals group ran whole in 0.3 s and read SURVIVED — measured, BL7)
_HANG = "import subprocess, sys, time\nsubprocess.Popen(sys.argv[1:])\ntime.sleep(3600)\n"


def _tree(pid):
    """the live processes of pid's session and below pid (/proc: a member that left the session is still reached through its
    parent chain; one that left it and lost its parent is not — say so where a harness starts such a daemon)"""
    procs = {}
    for e in os.listdir("/proc"):
        if not e.isdigit():
            continue
        try:
            st = open("/proc/%s/stat" % e).read()
        except OSError:
            continue
        f = st[st.rindex(")") + 2:].split()
        if f[0] != "Z":
            procs[int(e)] = (int(f[1]), int(f[3]))          # ppid, session
    out = {q for q, (pp, sid) in procs.items() if sid == pid and q != os.getpid()}
    grew = True
    while grew:
        grew = False
        for q, (pp, sid) in procs.items():
            if q not in out and q != os.getpid() and (pp == pid or pp in out):
                out.add(q)
                grew = True
    return out


def _kill_tree(pid):
    """SIGKILL pid's tree (_tree) until it is empty (a fork racing the kill is taken in the next round) -> how many were killed;
    Broken if one survives 5 s of rounds"""
    import signal as _sig
    seen = set()
    for _ in range(100):
        left = _tree(pid)
        if not left:
            return len(seen)
        for q in left:
            try:
                os.kill(q, _sig.SIGKILL)
            except (ProcessLookupError, PermissionError):
                pass
        seen |= left
        time.sleep(0.05)
    raise Broken("processes of a bounded run survive SIGKILL: %s" % sorted(_tree(pid)))


def sh_bounded(cmd, timeout, cwd=None, env=None):
    """cmd (a list) in a SESSION OF ITS OWN, stdout + stderr combined -> Run(rc, out). Past `timeout` seconds every process of
    the session and below it is killed (SIGKILL; a process that put itself in a process group of its own, as GNU timeout does,
    included) and subprocess.TimeoutExpired raised: run() reports the mutant TIMEOUT (rc 2), never caught, never survived. A run
    that ENDED with processes of its session still running: they are killed too (the child is left a zombie until then, so its
    pid — the session's id — cannot be reused by an unrelated process) and a last line of out says how many (`mutlib: N
    process(es) …`). Limit: a process that called setsid() AND lost its parent before the kill is not found (no harness of ours
    starts one; a cgroup would be the bound that sees it)."""
    import threading
    pr = subprocess.Popen(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
    chunks = []
    rd = threading.Thread(target=lambda: chunks.append(pr.stdout.read()))
    rd.start()
    deadline = time.monotonic() + timeout
    ended = False
    while time.monotonic() < deadline:
        if os.waitid(os.P_PID, pr.pid, os.WEXITED | os.WNOHANG | os.WNOWAIT) is not None:
            ended = True
            break
        time.sleep(0.02)
    left = _kill_tree(pr.pid)            # timed out: the whole run; ended: what it left (the zombie keeps the session's id)
    rd.join(30)
    pr.wait()
    pr.stdout.close()
    out = b"".join(c for c in chunks if c)
    if not ended:
        raise subprocess.TimeoutExpired(cmd, timeout, output=out)
    text = out.decode(errors="replace")
    if left:
        text += "\nmutlib: %d process(es) of the run were still running at its end: killed\n" % left
    return Run(pr.returncode, text)


def sh_mutant(m, cmd, limit, cwd=None, env=None):
    """THE RUN OF MUTANT m: sh_bounded(cmd, limit). MUTLIB_PLANT_HUNG's planted mutant runs its REAL cmd as the child of a
    wrapper that then sleeps, given PLANT_HUNG_S: it must read TIMEOUT, and the kill takes the real run's processes with it"""
    if m.name == PLANTED_HUNG:
        return sh_bounded([sys.executable, "-c", _HANG] + list(cmd), PLANT_HUNG_S, cwd=cwd, env=env)
    return sh_bounded(cmd, limit, cwd=cwd, env=env)


class Memo:
    """a note per mutant kept between runs (TASKS #834 part BL7) — e.g. the check that caught it first, which the harness runs
    first the next time: an ORDER, never a verdict (a mutant not caught runs every check whatever the note says). Keep the file
    where no row's inputs are read (build/scratch). get(name) -> the note or None · put(name, note) (from any thread) ·
    save() rewrites the file atomically (a failed write is said by the caller's label; the next run starts without notes)."""

    def __init__(self, path):
        self.path, self.notes = path, {}
        try:
            d = json.load(open(path)) if path else {}
            self.notes = d if isinstance(d, dict) else {}
        except (OSError, ValueError):
            self.notes = {}

    def get(self, name):
        v = self.notes.get(name)
        return v if isinstance(v, str) and v else None

    def put(self, name, note):
        self.notes[name] = note

    def save(self):
        """True when written"""
        if not self.path:
            return False
        try:
            tmp = "%s.%d" % (self.path, os.getpid())
            with open(tmp, "w") as f:
                json.dump(self.notes, f, sort_keys=True, indent=0)
            os.replace(tmp, self.path)
            return True
        except OSError:
            return False


# ---------------------------------------------------------------------------------------------------------------- selftest
def plan_selftest(t):
    """Plan's clauses on a synthetic tree whose 'compiler' is cat: two objects built from a source and the header, one program"""
    tree = os.path.join(t, "pt")
    for rel, text in (("src/a.c", "A\n"), ("src/b.c", "B\n"), ("inc/h.h", "H\n"), ("other.txt", "O\n")):
        os.makedirs(os.path.dirname(os.path.join(tree, rel)), exist_ok=True)
        with open(os.path.join(tree, rel), "w") as f:
            f.write(text)
    steps = [("obj/a.o", "src/a.c @H", "cat inc/h.h src/a.c > obj/a.o"), ("obj/b.o", "src/b.c @H", "cat inc/h.h src/b.c > obj/b.o"),
             ("prog", "obj/a.o obj/b.o", "cat obj/*.o > prog")]

    def write_plan(name, extra=()):
        with open(os.path.join(tree, name), "w") as f:
            f.write("# a plan\nP\tprog\nE\tPLAN_ST\tset\nH\tinc/h.h\n")
            for s in list(steps) + list(extra):
                f.write("S\t%s\t%s\t%s\n" % s)
    os.makedirs(os.path.join(tree, "obj"))
    for o, _, cmd in steps:                                  # the tree's own build
        subprocess.run(cmd, shell=True, cwd=tree, check=True)
    snap = {r: open(os.path.join(tree, r)).read() for r in ("obj/a.o", "obj/b.o", "prog")}
    write_plan("good.plan")
    p = Plan(tree, "good.plan")
    cases = []
    out = os.path.join(t, "pr1")

    def text_of(edits, d):
        try:
            return open(p.rebuild(edits, d)).read()
        except Broken as e:
            return "Broken: %s" % e
    root = os.path.join(out, "root")
    cases.append(("Plan: a source edit re-runs its steps — the program holds it, the other object is the tree's own (a symlink)",
                  text_of({"src/a.c": "A2\n"}, out) == "H\nA2\nH\nB\n" and os.path.islink(os.path.join(root, "obj/b.o"))
                  and not os.path.islink(os.path.join(root, "obj/a.o"))))
    cases.append(("Plan: the tree's own build is untouched (nothing written through a symlink)",
                  all(open(os.path.join(tree, r)).read() == v for r, v in snap.items())
                  and open(os.path.join(tree, "src/a.c")).read() == "A\n"))
    cases.append(("Plan: a header edit re-runs every @H step", text_of({"inc/h.h": "H2\n"}, os.path.join(t, "pr2")) ==
                  "H2\nA\nH2\nB\n"))
    # TASKS #834 part BL6: warnings_ok puts -Wno-error after each -Werror of a re-run step; by default the command is make's
    steps.append(("obj/w.o", "src/a.c", "echo cc -Wall -Werror -c src/a.c > obj/w.o"))
    write_plan("w.plan", [("prog2", "obj/w.o", "cat obj/w.o > prog2")])
    steps.pop()
    pw = Plan(tree, "w.plan")
    pw.program = "obj/w.o"
    cmd_of = lambda ok, d: open(pw.rebuild({"src/a.c": "A3\n"}, os.path.join(t, d), warnings_ok=ok)).read()   # noqa: E731
    cases.append(("Plan: warnings_ok adds -Wno-error after -Werror (%r); without it the command is make's (%r)" % (
                  cmd_of(True, "pw1").strip(), cmd_of(False, "pw2").strip()),
                  cmd_of(True, "pw3") == "cc -Wall -Werror -Wno-error -c src/a.c\n" and
                  cmd_of(False, "pw4") == "cc -Wall -Werror -c src/a.c\n"))
    for name, edits, plan, why in (("a file no step reads", {"other.txt": "x"}, "good.plan", "no step of the plan builds"),
                                   ("a failing step", {"src/b.c": "B\n"}, "fail.plan", "does not build"),
                                   ("a step naming the tree's path", {}, "abs.plan", "names the tree's own path")):
        if plan == "fail.plan":
            steps[1] = ("obj/b.o", "src/b.c @H", "false")
            write_plan(plan)
            steps[1] = ("obj/b.o", "src/b.c @H", "cat inc/h.h src/b.c > obj/b.o")
        if plan == "abs.plan":
            write_plan(plan, [("x", "prog", "cp prog %s/x" % os.path.realpath(tree))])
        try:
            Plan(tree, plan).rebuild(edits, os.path.join(t, "pr_" + plan + name.replace(" ", "_")))
            cases.append(("Plan: %s is BROKEN" % name, False))
        except Broken as e:
            cases.append(("Plan: %s is BROKEN (%s)" % (name, why), why in str(e)))
    return cases


def first_catch_selftest(t):
    """FirstCatch's clauses (TASKS #834 part BL6): a mutant 'fails' the cases named in its row"""
    cf = os.path.join(t, "catch.json")
    cs = ["c1", "c2", "c3", "c4"]
    m = Mutant("m", [], {"c3", "c4"})
    calls = []

    def fails(c):
        calls.append(c)
        return ["FAIL %s x" % c] if c in m.row else []
    out = []
    fc = FirstCatch(cf)                                       # no file: the harness's order, the first failing case decides
    r = fc.judge(m, cs, key=lambda c: c, fails=fails)
    out.append(("FirstCatch: no file — the harness's order, caught at its first failing case, the rest not run (%s)" % calls,
                r.verdict == CAUGHT and r.detail == "c3: FAIL c3 x" and calls == ["c1", "c2", "c3"]))
    out.append(("FirstCatch: save() writes the case that caught it", fc.save() and json.load(open(cf)) == {"m": "c3"}))
    with open(cf, "w") as f:
        json.dump({"m": "c4"}, f)
    calls.clear()
    r = FirstCatch(cf).judge(m, cs, key=lambda c: c, fails=fails)
    out.append(("FirstCatch: the remembered case runs first (%s)" % calls, r.verdict == CAUGHT and calls == ["c4"]))
    calls.clear()
    m2 = Mutant("m2", [], set())
    fc2 = FirstCatch(cf)
    fc2.prev["m2"] = "c2"
    r = fc2.judge(m2, cs, key=lambda c: c, fails=lambda c: calls.append(c) or [])
    out.append(("FirstCatch: a mutant no case fails runs every case once, SURVIVED (%s)" % calls,
                r.verdict == SURVIVED and sorted(calls) == cs and calls[0] == "c2" and "4 cases" in r.detail))
    fc2.save()
    out.append(("FirstCatch: a survivor keeps its older line, the others' stay", json.load(open(cf)) == {"m": "c4", "m2": "c2"}))
    with open(cf, "w") as f:
        f.write("not json")
    calls.clear()
    r = FirstCatch(cf).judge(Mutant("m", [], {"c3", "c4"}), cs, key=lambda c: c, fails=fails)
    stale = FirstCatch(None)
    stale.prev["m"] = "gone"
    out.append(("FirstCatch: an unreadable file or a stale case is the harness's order, never a verdict",
                r.verdict == CAUGHT and calls == ["c1", "c2", "c3"] and stale.order("m", cs) == cs))
    fg = FirstCatch(None, groups={"g1": "A", "g2": "A", "g3": "B", "new": "A"})
    fg.prev.update({"g1": "c4", "g3": "c2"})
    fg.now["g2"] = "c4"
    out.append(("FirstCatch: a mutant with no catch of its own runs first what caught its group (%s), not another group's" %
                fg.order("new", cs), fg.order("new", cs) == ["c4", "c1", "c2", "c3"] and fg.order("g3", cs)[0] == "c2"
                and FirstCatch(None).order("new", cs) == cs))
    try:
        FirstCatch(None).judge(m, ["a", "a"], key=lambda c: c, fails=fails)
        out.append(("FirstCatch: two cases with one key are BROKEN", False))
    except Broken:
        out.append(("FirstCatch: two cases with one key are BROKEN", True))
    return out


def bounded_selftest(t):
    """sh_bounded / sh_mutant / MUTLIB_PLANT_HUNG / Memo (TASKS #834 part BL7)"""
    import io
    cases = []
    r = sh_bounded([sys.executable, "-c", "print('hello'); raise SystemExit(3)"], 30)
    cases.append(("sh_bounded: a run that ends: its rc and output, nothing noted", r.rc == 3 and r.out == "hello\n"))
    pidf = os.path.join(t, "grandchild.pid")
    # the child starts a grandchild in a PROCESS GROUP OF ITS OWN (as GNU timeout does) and one in a SESSION of its own (found
    # through its parent only), then all three sleep past the limit
    hang = ("import os, subprocess, sys, time\n"
            "g = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], preexec_fn=lambda: os.setpgid(0, 0))\n"
            "s = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], start_new_session=True)\n"
            "open(%r, 'w').write('%%d %%d' %% (g.pid, s.pid)); time.sleep(60)" % pidf)

    def alive(q):
        try:
            st = open("/proc/%d/stat" % q).read()
            return st[st.rindex(")") + 2] != "Z"
        except (OSError, ValueError):
            return False
    t0 = time.monotonic()
    try:
        sh_bounded([sys.executable, "-c", hang], 1.5)
        timed_out = False
    except subprocess.TimeoutExpired:
        timed_out = True
    took = time.monotonic() - t0
    try:
        gs = [int(x) for x in open(pidf).read().split()]
    except (OSError, ValueError):
        gs = []
    cases.append(("sh_bounded: a run past its limit raises TimeoutExpired at the limit (%.1f s); its grandchildren — one in a "
                  "process group of its own, one in a session of its own — are gone" % took,
                  timed_out and took < 10 and len(gs) == 2 and not any(alive(q) for q in gs)))
    pidl = os.path.join(t, "left.pid")
    left = ("import subprocess, sys\n"
            "g = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], stdout=subprocess.DEVNULL)\n"
            "open(%r, 'w').write(str(g.pid))" % pidl)
    r = sh_bounded([sys.executable, "-c", left], 30)
    try:
        st = open("/proc/%d/stat" % int(open(pidl).read())).read()
        l_alive = st[st.rindex(")") + 2] != "Z"
    except (OSError, ValueError):
        l_alive = False
    cases.append(("sh_bounded: a process the run left running is killed and said", r.rc == 0 and not l_alive and
                  "1 process(es) of the run were still running" in r.out))
    good = [Mutant("a", [("p.txt", "x\n", "")], "g1"), Mutant("b", [("p.txt", "y\n", "")], "g2")]
    seen = {}
    runf = os.path.join(t, "run_pids")

    def one(m, d):                  # the "real run": quick (0.1 s — shorter than PLANT_HUNG_S), its pid noted
        rr = sh_mutant(m, [sys.executable, "-c", "import os, time; open(%r, 'a').write('%%d\\n' %% os.getpid()); "
                                                 "time.sleep(0.1); raise SystemExit(1)" % runf], 30)
        seen[m.name] = rr.rc
        return verdict(rr.rc == 1, "rc %d" % rr.rc)
    os.environ["MUTLIB_PLANT_HUNG"] = "1"
    try:
        buf = io.StringIO()
        rc = run("st", good, one, work=os.path.join(t, "wh"), out=buf, bounded=True)
        o = buf.getvalue()
        buf2 = io.StringIO()
        rc_unb = run("st", good, one, work=os.path.join(t, "wh2"), out=buf2)
    finally:
        del os.environ["MUTLIB_PLANT_HUNG"]
    pids = [int(x) for x in open(runf).read().split()] if os.path.exists(runf) else []
    cases.append(("MUTLIB_PLANT_HUNG=1: the planted mutant — its real run quicker than the limit, its wrapper sleeping — reads "
                  "TIMEOUT (never CAUGHT or SURVIVED), the real ones caught, rc 2, no run left (%d runs)" % len(pids),
                  rc == 2 and (": TIMEOUT  %s " % PLANTED_HUNG) in o and o.count(": CAUGHT ") == 2 and PLANTED_HUNG not in seen
                  and len(pids) == 3 and not any(alive(q) for q in pids)))
    cases.append(("MUTLIB_PLANT_HUNG=1 in a harness that does not say bounded: BROKEN PROBE, rc 2, nothing run",
                  rc_unb == 2 and "does not bound" in buf2.getvalue()))
    rc_plain = run("st", good, one, work=os.path.join(t, "wh3"), out=io.StringIO(), bounded=True)
    cases.append(("bounded=True without the plant: the run as before (rc 0, no planted mutant)", rc_plain == 0))
    mp = os.path.join(t, "memo.json")
    m1 = Memo(mp)
    m1.put("a", "scen_x: stage")
    saved = m1.save()
    m2 = Memo(mp)
    with open(os.path.join(t, "bad.json"), "w") as f:
        f.write("{not json")
    cases.append(("Memo: a note survives save/load; a missing or unparseable file is no notes",
                  saved and m2.get("a") == "scen_x: stage" and m2.get("b") is None and Memo(os.path.join(t, "absent_memo.json")).notes
                  == {} and Memo(os.path.join(t, "bad.json")).notes == {}))
    return cases


def selftest():
    import io
    import tempfile
    ok = True
    with tempfile.TemporaryDirectory(prefix="mutlib_st.") as t:
        os.environ["OMNG_TEST_SLOTDIR"] = os.path.join(t, "slots")
        os.environ["OMNG_TEST_SLOTS"] = "2"
        os.environ.pop("OMNG_TEST_NESTED", None)
        src = os.path.join(t, "src")
        os.makedirs(src)
        with open(os.path.join(src, "prog.txt"), "w") as f:
            f.write("check_a\ncheck_b\ncheck_b2\ndup\ndup\n")
        ran = []

        def checks_of(text):
            """the 'test': each line names a check; a check fails when its line is missing"""
            return [c for c in ("check_a", "check_b", "check_b2") if c not in text.split("\n")]

        def one(m, d):
            ran.append(m.name)
            shutil.copytree(src, os.path.join(d, "src"))
            apply_once(os.path.join(d, "src"), m)
            kind = m.row
            if kind == "timeout":
                sh([sys.executable, "-c", "import time; time.sleep(5)"], timeout=0.5)
            if kind == "kill":
                r = sh([sys.executable, "-c", "import os, signal; os.kill(os.getpid(), signal.SIGKILL)"])
                return verdict(r.rc == 1, "rc %d%s" % (r.rc, r.signal_note()))
            if kind == "starve":
                return starved("timed row unmeasured")
            if kind == "raise":
                raise ValueError("planted harness bug")
            if kind == "broken":
                raise Broken("does not build: a planted failure")
            if kind == "outside_kill":                   # (BL5) the run killed with SIGKILL by another process: death()'s case
                pr = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)"])
                pr.kill()
                rc_k = pr.wait()
                return death(rc_k) or caught("rc %d" % rc_k)
            if kind == "forever":
                return caught_forever(5, "planted")
            fails = checks_of(open(os.path.join(d, "src", "prog.txt")).read())
            return verdict(kind in fails, "fails %s" % fails)

        def ctl_ok(d):
            return None

        def go(muts, control=ctl_ok, work_name="w", only=""):
            buf = io.StringIO()
            ran.clear()
            w = os.path.join(t, work_name)
            try:
                muts = select(muts, only)
            except Broken as e:
                return -1, str(e), w
            rc = run("st", muts, one, control=control, work=w, out=buf)
            return rc, buf.getvalue(), w

        M = Mutant
        good = [M("drop_a", [("prog.txt", "check_a\n", "")], "check_a"),
                M("drop_b", [("prog.txt", "check_b\n", "")], "check_b"),
                M("two_edits", [("prog.txt", "check_b\n", "x\n"), ("prog.txt", "x\ncheck_b2\n", "y\n")], "check_b2")]
        cases = []
        rc, o, w = go(good)
        cases.append(("all caught: rc 0, a CAUGHT line each, '3 of 3 mutants caught'",
                      rc == 0 and o.count(": CAUGHT ") == 3 and "3 of 3 mutants caught" in o))
        cases.append(("all caught: the work dir is removed (F-DISK)", not os.path.exists(w)))
        cases.append(("the control runs first and its line precedes the mutants'",
                      o.find("control passes") != -1 and o.find("control passes") < o.find(": CAUGHT ")))
        rc, o, w = go(good + [M("planted_survivor", [("prog.txt", "check_a\n", "check_a\n\n")], "check_a")])
        cases.append(("a planted surviving mutant fails the run: rc 1, a SURVIVED line",
                      rc == 1 and "SURVIVED planted_survivor" in o.replace("  ", " ").replace("  ", " ")))
        cases.append(("... its tree is kept, the caught ones' are removed",
                      os.path.isdir(os.path.join(w, "planted_survivor")) and not os.path.exists(os.path.join(w, "drop_a"))))
        rc, o, w = go(good + [M("needle_missing", [("prog.txt", "no such line\n", "")], "check_a")])
        cases.append(("a needle that does not occur: BROKEN PROBE, rc 2", rc == 2 and "BROKEN" in o and "occurs 0 times" in o))
        rc, o, w = go(good + [M("needle_twice", [("prog.txt", "dup\n", "")], "check_a")])
        cases.append(("a needle that occurs twice: BROKEN PROBE, rc 2", rc == 2 and "occurs 2 times" in o))
        rc, o, w = go(good, control=lambda d: "planted control failure")
        cases.append(("a failing control: BROKEN, rc 2, no mutant run",
                      rc == 2 and "BROKEN PROBE: the unmutated control fails" in o and not ran))
        rc, o, w = go(good, control=[("unit", ctl_ok), ("sbx", lambda d: (_ for _ in ()).throw(Broken("sbx does not build")))])
        cases.append(("one of several controls broken (an exception): rc 2, named", rc == 2 and "unmutated sbx fails" in o
                      and not ran))
        rc, o, w = go(good + [M("hangs", [("prog.txt", "check_a\n", "")], "timeout")])
        cases.append(("a check that exceeds its timeout is reported TIMEOUT, rc 2", rc == 2 and ": TIMEOUT " in o))
        rc, o, w = go(good + [M("killed", [("prog.txt", "check_a\n", "")], "kill")])
        cases.append(("a check killed by a signal is reported (signal 9) and does not count as caught",
                      rc == 1 and "killed by signal 9" in o and ": SURVIVED " in o))
        rc, o, w = go(good + [M("starves", [("prog.txt", "check_a\n", "")], "starve")])
        cases.append(("a starved timed check: rc 75 when nothing survived or broke", rc == 75 and ": STARVED " in o))
        rc, o, w = go(good, control=lambda d: starved("ctl.real_rate"))
        cases.append(("a control returning starved(): the mutants still run, rc 75", rc == 75 and o.count(": CAUGHT ") == 3
                      and "unmeasured" in o))
        rc, o, w = go(good + [M("bug", [("prog.txt", "check_a\n", "")], "raise"),
                              M("planted_survivor", [("prog.txt", "check_a\n", "check_a\n\n")], "check_a")])
        cases.append(("a harness exception is a BROKEN line, the other mutants still reported, BROKEN outranks SURVIVED",
                      rc == 2 and "planted harness bug" in o and "SURVIVED" in o and o.count(": CAUGHT ") == 3))
        rc, o, w = go(good, only="drop_b")
        cases.append(("--only runs the named mutants alone", rc == 0 and ran == ["drop_b"]))
        os.environ["MUTLIB_ONLY"], os.environ["MUTLIB_PLANT_SURVIVOR"] = "drop_a", "1"
        try:
            rc, o, w = go(good)
        finally:
            del os.environ["MUTLIB_ONLY"], os.environ["MUTLIB_PLANT_SURVIVOR"]
        cases.append(("MUTLIB_ONLY + MUTLIB_PLANT_SURVIVOR: the named mutant caught, the planted identity mutant SURVIVES, rc 1",
                      rc == 1 and ran and sorted(ran) == ["_planted_survivor", "drop_a"] and "SURVIVED _planted_survivor" in o))
        rc, o, w = go(good, only="no_such")
        cases.append(("--only with an unknown name is BROKEN, not an empty pass", rc == -1 and "unknown mutant" in o))
        rc, o, w = go([M("a", [("prog.txt", "check_a\n", "")], "check_a"), M("a", [("prog.txt", "check_b\n", "")], "check_b")])
        cases.append(("duplicate mutant names: BROKEN", rc == 2 and "not unique" in o))
        try:
            fresh_dir("/tmp")
            cases.append(("fresh_dir refuses a shallow path", False))
        except Broken:
            cases.append(("fresh_dir refuses a shallow path", True))
        # TASKS #834 part BLA: the planted controls per part of the test, and a planted build failure
        os.environ["MUTLIB_PLANT_SURVIVOR"] = "each"
        try:
            buf = io.StringIO()
            ran.clear()
            rc = run("st", good, one, control=ctl_ok, work=os.path.join(t, "we"), out=buf, plant_key=lambda m: m.row)
            o = buf.getvalue()
            rc_nokey = run("st", good, one, work=os.path.join(t, "we2"), out=io.StringIO())
        finally:
            del os.environ["MUTLIB_PLANT_SURVIVOR"]
        cases.append(("MUTLIB_PLANT_SURVIVOR=each: one identity mutant per key (3), each SURVIVES, the real ones caught, rc 1",
                      rc == 1 and o.count(": SURVIVED _planted_survivor.") == 3 and o.count(": CAUGHT ") == 3))
        cases.append(("MUTLIB_PLANT_SURVIVOR=each without plant_key is BROKEN PROBE (rc 2)", rc_nokey == 2))
        os.environ["MUTLIB_PLANT_BROKEN"] = "1"
        try:
            buf = io.StringIO()
            rc = run("st", good, one, work=os.path.join(t, "wb"), out=buf,
                     plant_broken=lambda ms: Mutant("_planted_broken", [ms[0].edits[0]], "broken"))
            o = buf.getvalue()
            rc_none = run("st", good, one, work=os.path.join(t, "wb2"), out=io.StringIO())
        finally:
            del os.environ["MUTLIB_PLANT_BROKEN"]
        cases.append(("MUTLIB_PLANT_BROKEN=1: the planted build failure reads BROKEN (never CAUGHT), rc 2",
                      rc == 2 and ": BROKEN   _planted_broken" in o and o.count(": CAUGHT ") == 3))
        cases.append(("MUTLIB_PLANT_BROKEN=1 in a harness with no plant_broken is BROKEN PROBE (rc 2)", rc_none == 2))
        # Decided: a test's own `except Exception` never swallows the early stop
        try:
            try:
                raise Decided("g:check")
            except Exception:
                swallowed = True
            else:
                swallowed = False
        except Decided as e:
            swallowed = e.check != "g:check"
        cases.append(("Decided passes through `except Exception` and names its check", not swallowed))
        # cost_file: the last run's times order the next run (serial pool: the start order is the order), then are rewritten
        cf = os.path.join(t, "cost.json")
        with open(cf, "w") as f:
            json.dump({"drop_a": 1, "drop_b": 5, "two_edits": 3}, f)
        os.environ["OMNG_TEST_SLOTS"] = "1"
        try:
            ran.clear()
            rc = run("st", good, one, work=os.path.join(t, "wc"), out=io.StringIO(), cost_file=cf)
            order1 = list(ran)
            kept = json.load(open(cf))
            ran.clear()
            os.unlink(cf)
            run("st", good + [M("new_one", [("prog.txt", "check_a\n", "")], "check_a")], one, work=os.path.join(t, "wc2"),
                out=io.StringIO(), cost_file=cf)
            order2 = list(ran)
        finally:
            os.environ["OMNG_TEST_SLOTS"] = "2"
        cases.append(("cost_file: the dearest recorded first (%s), every mutant's time rewritten, a verdict unmoved (rc 0)" % order1,
                      rc == 0 and order1 == ["drop_b", "two_edits", "drop_a"] and sorted(kept) == ["drop_a", "drop_b", "two_edits"]
                      and all(isinstance(v, (int, float)) for v in kept.values())))
        cases.append(("cost_file absent: table order (%s)" % order2, order2 == ["drop_a", "drop_b", "two_edits", "new_one"]))
        cases += plan_selftest(t)
        cases += first_catch_selftest(t)
        # TASKS #834 BL5: the planted hang — the harness's time limit makes it TIMEOUT (rc 2), never CAUGHT; without a plant_hung
        # the switch is BROKEN PROBE; unset, nothing is planted (the run as before)
        os.environ["MUTLIB_PLANT_HUNG"] = "1"
        try:
            buf = io.StringIO()
            ran.clear()
            rc = run("st", good, one, work=os.path.join(t, "wh"), out=buf,
                     plant_hung=lambda ms: Mutant("_planted_hung", [ms[0].edits[0]], "timeout"))
            o = buf.getvalue()
            rc_none = run("st", good, one, work=os.path.join(t, "wh2"), out=io.StringIO())
        finally:
            del os.environ["MUTLIB_PLANT_HUNG"]
        cases.append(("MUTLIB_PLANT_HUNG=1: the planted hang reads TIMEOUT (never CAUGHT), the real ones caught, rc 2",
                      rc == 2 and ": TIMEOUT  _planted_hung" in o and o.count(": CAUGHT ") == 3))
        cases.append(("MUTLIB_PLANT_HUNG=1 in a harness with no plant_hung is BROKEN PROBE (rc 2)", rc_none == 2))
        buf = io.StringIO()
        ran.clear()
        rc = run("st", good, one, work=os.path.join(t, "wh3"), out=buf,
                 plant_hung=lambda ms: Mutant("_planted_hung", [ms[0].edits[0]], "timeout"))
        cases.append(("MUTLIB_PLANT_HUNG unset: plant_hung is not called, nothing planted (rc 0, 3 mutants)",
                      rc == 0 and "_planted_hung" not in buf.getvalue() and sorted(ran) == ["drop_a", "drop_b", "two_edits"]))
        # TASKS #834 BL5: a death by a signal — the program's own stays the harness's verdict, a CPU limit's is CAUGHT counted
        # apart, one from outside is BROKEN; the summary without a CPU-limit catch keeps its format
        import signal as _sg
        cases.append(("death: rc >= 0 and the program's own signals (SEGV ABRT BUS FPE ILL TRAP SYS) leave the verdict to the harness",
                      all(death(rc_) is None for rc_ in (0, 1, 23)) and all(death(-int(n)) is None for n in (
                          _sg.SIGSEGV, _sg.SIGABRT, _sg.SIGBUS, _sg.SIGFPE, _sg.SIGILL, _sg.SIGTRAP, _sg.SIGSYS))))
        fx = death(-_sg.SIGXCPU, cpu_limit=60)
        cases.append(("death: SIGXCPU under the harness's CPU limit is CAUGHT as computing for ever (a Forever, said so)",
                      isinstance(fx, Forever) and fx.verdict == CAUGHT and fx.detail.startswith("(computes forever: CPU limit 60 s)")))
        cases.append(("death: SIGKILL / SIGTERM / SIGHUP / SIGINT / SIGQUIT / SIGPIPE, and SIGXCPU with no CPU limit set, are BROKEN",
                      all(getattr(death(-int(n)), "verdict", None) == BROKEN for n in (
                          _sg.SIGKILL, _sg.SIGTERM, _sg.SIGHUP, _sg.SIGINT, _sg.SIGQUIT, _sg.SIGPIPE, _sg.SIGXCPU))
                      and "SIGKILL" in death(-9).detail))
        os.environ["MUTLIB_PLANT_KILLED"] = "1"
        try:
            buf = io.StringIO()
            rc = run("st", good, one, work=os.path.join(t, "wk"), out=buf,
                     plant_killed=lambda ms: Mutant("_planted_killed", [ms[0].edits[0]], "outside_kill"))
            o = buf.getvalue()
            rc_none = run("st", good, one, work=os.path.join(t, "wk2"), out=io.StringIO())
        finally:
            del os.environ["MUTLIB_PLANT_KILLED"]
        cases.append(("MUTLIB_PLANT_KILLED=1: the run killed from outside by SIGKILL reads BROKEN (never CAUGHT), rc 2",
                      rc == 2 and ": BROKEN   _planted_killed" in o and "SIGKILL" in o and o.count(": CAUGHT ") == 3))
        cases.append(("MUTLIB_PLANT_KILLED=1 in a harness with no plant_killed is BROKEN PROBE (rc 2)", rc_none == 2))
        buf = io.StringIO()
        rc = run("st", good + [M("spins", [("prog.txt", "check_a\n", "")], "forever")], one, work=os.path.join(t, "wf"), out=buf)
        o = buf.getvalue()
        cases.append(("a CPU-limit catch: its line says so, the summary counts it apart and names it, rc 0",
                      rc == 0 and ": CAUGHT   spins" in o and "(computes forever: CPU limit 5 s)" in o
                      and "4 of 4 mutants caught (1 by a CPU limit; 0 survived" in o
                      and "caught by a CPU limit (the mutant computes for ever), not by a check: spins" in o))
        buf = io.StringIO()
        rc = run("st", good, one, work=os.path.join(t, "wf2"), out=buf)
        cases.append(("no CPU-limit catch: the summary line is the old one", rc == 0 and
                      "st: 3 of 3 mutants caught (0 survived, 0 broken, 0 timeout, 0 starved) — rc 0" in buf.getvalue()
                      and "CPU limit" not in buf.getvalue()))
        # a kill for memory while the mutants ran: every mutant "caught", and the run is BROKEN PROBE (rc 2) all the same; a
        # count that did not move, or cannot be read, leaves the run as it is
        global oom_kills
        real_oom, seq = oom_kills, iter([7, 9])
        oom_kills = lambda: next(seq)
        try:
            buf = io.StringIO()
            rc = run("st", good, one, work=os.path.join(t, "wo"), out=buf)
        finally:
            oom_kills = real_oom
        cases.append(("a process of the run killed for memory while the mutants ran: BROKEN PROBE, rc 2, although all were caught",
                      rc == 2 and "BROKEN PROBE: the kernel killed 2 process(es) of this run for memory" in buf.getvalue()
                      and "3 of 3 mutants caught" in buf.getvalue()))
        for vals, what in (([7, 7], "did not move"), ([None, None], "cannot be read"), ([None, 4], "could not be read before")):
            seq = iter(vals)
            oom_kills = lambda: next(seq)
            try:
                buf = io.StringIO()
                rc = run("st", good, one, work=os.path.join(t, "wo2"), out=buf)
            finally:
                oom_kills = real_oom
            cases.append(("the kill count %s: the run stands (rc 0)" % what, rc == 0 and "BROKEN PROBE" not in buf.getvalue()))
        cases.append(("oom_kills() reads this cgroup's count, or None (%r)" % (oom_kills(),),
                      oom_kills() is None or isinstance(oom_kills(), int)))
        cases += bounded_selftest(t)
    for name, good_ in cases:
        print("%s %s" % ("PASS" if good_ else "FAIL", name))
        ok = ok and good_
    print("mutlib selftest: %s (%d clauses)" % ("OK" if ok else "FAILED", len(cases)))
    return 0 if ok else 1


if __name__ == "__main__":
    if sys.argv[1:] in (["--help"], ["-h"]):
        print(__doc__)
        sys.exit(0)
    if sys.argv[1:] == ["--selftest"]:
        sys.exit(selftest())
    sys.stderr.write("mutlib.py: a library (import it); the only options are --selftest and --help\n")
    sys.exit(2)
