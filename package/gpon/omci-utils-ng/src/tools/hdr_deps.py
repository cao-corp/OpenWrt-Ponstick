#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""hdr_deps.py — can a built make target that compiles C go STALE: is every file its compile REALLY reads (its sources and
headers, and any .c it #includes) one of its prerequisites?
(W1334 T5.4: build/host/keys_tsv read src/common/profile_fields.h through gpon_keys_tsv.c and did not depend on it, so a
changed header left the helper — and the agent reference gen_ref.py makes from its output — stale. W1334 T6: hand-written
header lists failed that way in 21 of the 46 host helpers; since then the COMPILER writes their dependencies — tools/depcc.sh,
the Makefile's `$(BH)/%: override HOSTCC` and `-include $(BH)/*.d` — and this tool checks every host helper.)

    hdr_deps.py [-C DIR] TARGET…      rc 0 nothing can go stale (each built target's prerequisites cover what it reads; each
                                      not-built or out-of-date one compiles through the dependency writer, or lists what it
                                      reads) · 1 a file read is not a prerequisite, a target built through the writer has no
                                      dependency file, or a .d exists for a compile that no longer writes it (named) ·
                                      2 BROKEN PROBE (a target with no rule, no compile command, a -MM that fails or reads no
                                      file, `make -q` erring, a compile of it still running after FLIGHT_MAX s or the
                                      temporary of a killed one) · 3 usage
    hdr_deps.py [-C DIR] --under PREFIX  the same for every target make knows under PREFIX (`--under build/host`: every
                                      host helper, `make check-hdr-deps`; none found is BROKEN)
    hdr_deps.py --selftest            synthetic Makefiles: a complete hand list, a missing header (also behind an #include
                                      chain), a missing #included .c, the dependency writer built / not built / out of date /
                                      without its `-include` / without its .d / gone from the command, `--under`, a target with
                                      no rule, a strip (one and two steps) after the compile, a link of objects, a line whose
                                      -MM reads nothing, a compile in flight that ends / whose process is gone / that runs on

HOW. The prerequisites are make's own (`make -pn TARGET`: the rule as make read it, with every `-include`d .d file merged,
variables expanded); the files read are the compiler's own: the target's compile command (the line of `make -n -B TARGET`
with `-o TARGET`; where that line compiles no source and reads ONE file another line of the recipe writes — `$(STRIP) -o T
T.full` after `$(CC) … -o T.full src.c …`, build/mips/*.sbx — the line writing that file, followed until one compiles a
source; the dependency writer `depcc.sh` in front of it dropped) run again with -MM instead of -o (libraries, -L / -l /
-Wl, objects and archives dropped). Files outside the tree (absolute paths: the system's, the staging dir's) are not
judged. Paths are compared after realpath, relative to DIR.
A target whose command runs through `depcc.sh` gets its header prerequisites from its OWN last compile (TARGET.d): when it
is not built there is nothing to go stale and it is counted "not built" (its compile will write the file); when it is built
its .d must exist and make must have read it (the prerequisites must cover the -MM set) — so a Makefile that stopped reading
the .d files fails on any tree that has built a helper. A built one that make would REBUILD (`make -q` rc 1: a source changed
since its last compile — an edit, a merge that gave a source a new #include) is "out of date", never failing for a file its
OLD .d does not name: that compile rewrites the .d; what it must still show is that make reads the .d (every file the .d
names is a prerequisite). (A merged tree's `make check` named the header a merged source gained "NOT a prerequisite" of
build/host/omcid_mibdump, built before the merge.) A -MM that names no file means the line found is not a compile:
BROKEN, never "every one a prerequisite". A command WITHOUT the writer is judged by its hand-written list,
built or not. The target's state (the file, its .d, a depcc.sh temporary = a compile in flight) is read before and after the
examination; a change repeats it (TRIES) and one that never settles is a BROKEN PROBE (W1334 T12: run beside check-gen, which
builds build/host/keys_tsv, it read the prerequisites before the .d existed and the state after). A compile in flight (the
temporary's process, named in its file name, alive) is WAITED for, up to FLIGHT_MAX s, before each try: the bless pre-flight
runs `make check` beside `make test-omcid-coverage`, which compiles build/host/omcid_coverage_dump for tens of seconds. A
temporary whose process is gone (a killed compile) is BROKEN, named.

LIMITS. Only a target ONE command of which compiles its sources (`… -o TARGET src.c …`, the host helpers' shape, or that
command followed by a strip / copy of its output; a single-source `-c` object rule reads the same way): a target linked from
several objects is BROKEN here. A compile running longer than FLIGHT_MAX (420 s) is BROKEN, not waited out. It reads what make WOULD run (-n): a recipe
that computes its sources at run time is read as printed. A file reached only under a define the command does not pass is
not seen (the compiler's -MM sees what that command compiles). On a tree where nothing is built, a writer-built target says
only that the writer is in its command ("not built"): the .d half is proved on a tree that built it. The MIPS programs and
objects (build/mips) get their dependencies from the same writer (`depcc.sh --flat build/mips --target $@`: one file per
compile, build/mips/<its output's path, each / a ,>.d, naming the make target) since 2026-11-30; this tool reads TARGET.d
only, so it checks build/host and not build/mips.
"""
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

ENV = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES",
                                                        "DEPENDENCIES_OUTPUT", "SUNPRO_DEPENDENCIES")}
WRITER = "depcc.sh"


class Broken(Exception):
    pass


def prerequisites(d, t):
    db = subprocess.run(["make", "-C", d, "-pn", t], capture_output=True, text=True, env=ENV).stdout
    for l in db.splitlines():
        if l.startswith(t + ":") and not l.startswith(t + "::"):
            return l[len(t) + 1:].split("|")[0].split()
    raise Broken("%s: no rule in make's database" % t)


SOURCE_EXT = (".c", ".cc", ".cpp", ".S", ".s")


def command(d, t):
    """the target's COMPILE command (the words of a line of `make -n -B TARGET`): the line `… -o TARGET …`; where that line
    compiles no source and reads ONE file another line of the recipe writes (`$(STRIP) -o T T.full` after `$(CC) … -o T.full
    src.c …`; an objcopy alike), the line that writes that file, followed until a line compiles a source. A line that compiles
    none and reads no such single file (a link of several objects) is returned as it is: its -MM reads nothing -> BROKEN"""
    out = subprocess.run(["make", "-C", d, "-n", "-B", t], capture_output=True, text=True, env=ENV).stdout
    lines = []
    for l in out.replace("\\\n", " ").splitlines():
        if "-o" not in l:
            continue
        try:
            w = shlex.split(l)
        except ValueError:
            continue
        if "-o" in w and w.index("-o") + 1 < len(w):
            lines.append(w)
    by_out = {}
    for w in lines:
        by_out.setdefault(w[w.index("-o") + 1], w)   # (the first line writing a file: the recipe's order)
    if t not in by_out:
        raise Broken("%s: no command `… -o %s …` in `make -n -B %s`" % (t, t, t))
    w, seen = by_out[t], {t}
    while not any(x.endswith(SOURCE_EXT) for x in w):
        i = w.index("-o")
        made = [x for x in w[1:i] + w[i + 2:] if not x.startswith("-") and x in by_out and x not in seen]
        if len(made) != 1:   # hdr-mutant:no_follow
            break
        seen.add(made[0])
        w = by_out[made[0]]
    return w


def targets_under(d, prefix):
    """every target in make's database (`make -pn`) whose name starts with PREFIX/ — files that are only mentioned (make's
    "# Not a target:") and the .d dependency files left out"""
    db = subprocess.run(["make", "-C", d, "-pn", "__hdr_deps_nothing__"], capture_output=True, text=True, env=ENV).stdout
    out, skip = set(), False
    pre = prefix.rstrip("/") + "/"
    for l in db.splitlines():
        if l.startswith("# Not a target:"):
            skip = True
            continue
        if l.startswith(pre) and ":" in l and not l.startswith(("%s:" % pre)):
            name = l.split(":", 1)[0]
            if not skip and "%" not in name and not name.endswith(".d") and not l.startswith(name + "::"):
                out.add(name)
        skip = False
    return sorted(out)


class Changing(Exception):
    """the target, its .d or a compile of it in flight changed while it was examined"""


# W1334 T12: a target is examined in several reads (make's prerequisites first, its state last); a build of it running at the
# same time (`make check` ran this beside check-gen, whose gen_ref.py builds build/host/keys_tsv) put the reads on two sides
# of the build: the prerequisites without the .d, the state with it — every header "NOT a prerequisite". So the target's state
# (the file, its .d, a depcc.sh temporary = a compile in flight) is read before and after; a change, or a compile in flight,
# repeats the examination (TRIES, DELAY s apart), and one that never settles is a BROKEN PROBE, never a verdict.
# A compile IN FLIGHT is waited for, not counted as a try (r684, the bless pre-flight: its rows run in parallel, and
# `make test-omcid-coverage` compiled build/host/omcid_coverage_dump — an ASan build of some 170 files — while `make check`
# examined it: five tries one second apart all saw the temporary, BROKEN, and the gate was red whenever the two rows met). The
# temporary's name carries depcc.sh's process id: while that process lives the compile is running and is waited for, up to
# FLIGHT_MAX s (a compile still running then is BROKEN, named); a temporary whose process is gone is the leftover of a killed
# compile — BROKEN, named, never waited on.
TRIES, DELAY = 5, 1.0
FLIGHT_MAX, FLIGHT_POLL = 420.0, 0.5


def state(d, t):
    """(the target's (mtime, size) | None, its .d's, the depcc.sh temporaries of a compile in flight)"""
    out = []
    for p in (t, t + ".d"):
        try:
            st = os.stat(os.path.join(d, p))
            out.append((st.st_mtime_ns, st.st_size))
        except FileNotFoundError:
            out.append(None)
    dd, base = os.path.split(os.path.join(d, t + ".d.tmp."))
    out.append(tuple(sorted(f for f in (os.listdir(dd) if os.path.isdir(dd) else []) if f.startswith(base))))
    return tuple(out)


def alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def wait_flight(d, t):
    """return once no compile of TARGET is in flight (FLIGHT_MAX, above); -> the seconds waited"""
    t0 = time.monotonic()
    while True:
        tmps = state(d, t)[2]
        if not tmps:
            return time.monotonic() - t0
        for f in tmps:
            pid = f.rsplit(".", 1)[1]
            if not pid.isdigit() or not alive(int(pid)):   # hdr-mutant:stale_tmp
                raise Broken("%s: %s is the temporary of a compile whose process is gone (a killed build): remove it" % (
                    t, os.path.join(os.path.dirname(t), f)))
        if time.monotonic() - t0 >= FLIGHT_MAX:
            raise Broken("%s: a compile of it is still running after %g s (%s)" % (t, FLIGHT_MAX, tmps[0]))
        time.sleep(FLIGHT_POLL)


def examine(d, t, between=None):
    """the examination of one target, repeated until its reads see one state (TRIES, above), each try after any compile of it
    in flight has ended (wait_flight); `between` (the selftest's) runs after the first read of each try"""
    last = None
    for _ in range(TRIES):
        wait_flight(d, t)   # hdr-mutant:no_wait
        try:
            return examine_once(d, t, between)
        except Changing as e:
            last = e
            time.sleep(DELAY)
    raise Broken("%s: %s, on each of %d examinations (a build of it is running in this tree)" % (t, last, TRIES))


def examine_once(d, t, between=None):
    """{'read': files the compile reads, 'missing': those not prerequisites, 'writer': the command runs through depcc.sh,
    'built': the target exists, 'depfile': TARGET.d exists}"""
    s0 = state(d, t)
    if s0[2]:
        raise Changing("a compile of it is in flight (%s)" % s0[2][0])
    pre = prerequisites(d, t)
    if between:
        between()
    cmd = command(d, t)
    writer = os.path.basename(cmd[0]) == WRITER
    if writer:
        cmd = cmd[1:]
    i = cmd.index("-o")
    mm = [w for w in cmd[:i] + cmd[i + 2:] if not (w.startswith(("-l", "-L", "-Wl,", "-static")) or w.endswith((".a", ".o")))]
    r = subprocess.run(mm + ["-MM"], capture_output=True, text=True, cwd=d, env=ENV)
    if r.returncode:
        raise Broken("%s: the compile with -MM failed (rc %d): %s" % (t, r.returncode, r.stderr.strip()[-300:]))

    def rel(p):
        return os.path.relpath(os.path.realpath(os.path.join(d, p)), os.path.realpath(d))
    read = {rel(f) for f in r.stdout.replace("\\\n", " ").split() if not f.endswith(":") and not f.startswith("/")}
    if not read:   # hdr-mutant:empty_read
        # a compile reads at least its source: none read = the line found is not a compile (MK1: the strip line `$(STRIP) -o T
        # T.full` was taken for the compile and read as "every one a prerequisite"; command() now follows it to the compile)
        raise Broken("%s: the command `%s … -o %s` read no file under -MM (not a compile)" % (t, cmd[0], cmd[cmd.index("-o") + 1]))
    if state(d, t) != s0:
        raise Changing("it changed while it was examined")
    return {"read": read, "missing": sorted(read - {rel(p) for p in pre}), "writer": writer,
            "built": os.path.exists(os.path.join(d, t)), "depfile": os.path.exists(os.path.join(d, t + ".d"))}


def depfile_files(d, t):
    """the files TARGET.d names as TARGET's prerequisites (depcc.sh's `TARGET: src hdr …` rules; its -MP `hdr:` rules skipped)"""
    out = []
    for rule in open(os.path.join(d, t + ".d")).read().replace("\\\n", " ").splitlines():
        if rule.startswith(t + ":"):
            out += rule[len(t) + 1:].split()
    return out


def out_of_date(d, t):
    """make's own answer (`make -q TARGET`): True = it would rebuild TARGET, False = up to date; another answer is BROKEN"""
    rc = subprocess.run(["make", "-C", d, "-q", t], capture_output=True, text=True, env=ENV).returncode
    if rc not in (0, 1):
        raise Broken("%s: `make -q` answered rc %d" % (t, rc))
    return rc == 1


def stale_ok(d, t):
    """a writer-built target whose -MM set has a file its prerequisites lack is NOT a failure when make would rebuild it
    (`make -q`) AND make read its .d (every file the .d names is among make's prerequisites of it)"""
    pre = set(prerequisites(d, t))
    return out_of_date(d, t) and all(f in pre for f in depfile_files(d, t))


def run(d, targets, quiet=False, between=None):
    bad = broken = notbuilt = outdated = 0
    for t in targets:
        try:
            e = examine(d, t, between)
        except Broken as x:
            print("hdr_deps: BROKEN PROBE — %s" % x)
            broken += 1
            continue
        if e["writer"] and not e["built"]:
            notbuilt += 1
            verdict = "not built (its compile writes %s.d)" % t
        elif e["writer"] and not e["depfile"]:
            bad += 1
            verdict = "BUILT WITHOUT ITS DEPENDENCY FILE %s.d" % t
        elif not e["writer"] and e["depfile"]:
            bad += 1
            verdict = "%s.d exists but its compile no longer writes it (the dependency writer left the command)" % t
        elif e["missing"] and e["writer"] and stale_ok(d, t):
            # its .d is its LAST compile's list, and a source changed since (a merge, an edit): make rebuilds it, and that compile
            # rewrites the .d — nothing can go stale. What still must hold is that make reads the .d (every file it names is a
            # prerequisite: stale_ok), so a Makefile that stopped reading the .d files still fails on an out-of-date helper.
            outdated += 1
            verdict = "out of date (make rebuilds it; its compile rewrites %s.d — reads now unlisted: %s)" % (t, " ".join(e["missing"]))
        elif e["missing"]:
            bad += 1
            verdict = "NOT a prerequisite: " + " ".join(e["missing"])
        else:
            verdict = "every one a prerequisite" + (" (from %s.d)" % t if e["writer"] else " (a hand-written list)")
        if not quiet:
            print("hdr_deps: %s: %d file(s) read; %s" % (t, len(e["read"]), verdict))
    if not quiet:
        print("hdr_deps: %d target(s): %d checked, %d not built, %d out of date, %d failing, %d BROKEN" %
              (len(targets), len(targets) - notbuilt - outdated - broken, notbuilt, outdated, bad, broken))
    return 2 if broken else 1 if bad else 0


def selftest():
    fails = 0
    here = os.path.dirname(os.path.abspath(__file__))
    cases = []
    with tempfile.TemporaryDirectory(prefix="hdr_deps_") as d:
        for name, text in (("a.h", "#define A 1\n"), ("b.h", "#include \"a.h\"\n"), ("q.inc.c", "static int q(void){return 0;}\n"),
                           ("p.c", "#include \"b.h\"\n#include \"q.inc.c\"\nint main(void){return A-1+q();}\n")):
            open(os.path.join(d, name), "w").write(text)
        shutil.copy(os.path.join(here, WRITER), os.path.join(d, WRITER))
        mk = ("CC ?= gcc\nfull: p.c b.h a.h q.inc.c\n\t$(CC) -o full p.c\nshort: p.c b.h q.inc.c\n\t$(CC) -o short p.c\n"
              "noinc: p.c b.h a.h\n\t$(CC) -o noinc p.c\n"
              "dep: p.c\n\t./%s $(CC) -o dep p.c\nout/x: p.c\n\t$(CC) -o out/x p.c\nmentioned: out/y\n"
              "stripped: p.c b.h a.h q.inc.c\n\t$(CC) -o stripped.full p.c\n\ttrue -o stripped stripped.full\n"
              "strip_short: p.c b.h q.inc.c\n\t$(CC) -o strip_short.full p.c\n\ttrue -o strip_short strip_short.full\n"
              "strip_two: p.c b.h a.h q.inc.c\n\t$(CC) -o strip_two.full p.c\n\ttrue -o strip_two.mid strip_two.full\n"
              "\ttrue -o strip_two strip_two.mid\n"
              "notcc: p.c\n\ttrue -o notcc p.c\n"
              "linked: p.c b.h a.h q.inc.c\n\t$(CC) -c -o l1.o p.c\n\t$(CC) -c -o l2.o p.c\n\t$(CC) -o linked l1.o l2.o\n" % WRITER)
        open(os.path.join(d, "Makefile"), "w").write(mk + "-include dep.d\n")

        def make(*a):
            return subprocess.run(["make", "-C", d] + list(a), capture_output=True, text=True, env=ENV).returncode
        cases += [("a hand list naming every file read -> 0", run(d, ["full"], True), 0),
                  ("a hand list missing a header (a.h, through b.h) -> 1", run(d, ["short"], True), 1),
                  ("a hand list missing an #included .c -> 1", run(d, ["noinc"], True), 1),
                  ("a target with no rule -> 2", run(d, ["nosuch"], True), 2),
                  ("a strip after the compile (`-o T T.full`): the compile's reads judged, every one listed -> 0",
                   run(d, ["stripped"], True), 0),
                  ("the same, a header missing from the list -> 1", run(d, ["strip_short"], True), 1),
                  ("two steps after the compile (strip of a strip) -> 0", run(d, ["strip_two"], True), 0),
                  ("a link of several objects (no one compile) -> 2", run(d, ["linked"], True), 2),
                  ("a line naming a source whose -MM reads nothing (not a compiler) -> 2", run(d, ["notcc"], True), 2),
                  ("the writer, not built -> 0 (nothing to go stale)", run(d, ["dep"], True), 0)]
        cases.append(("--under out: the rule out/x, not the merely mentioned out/y", targets_under(d, "out"), ["out/x"]))
        try:
            cases.append(("the missing header is named (a.h)", examine(d, "short")["missing"], ["a.h"]))
        except Broken as e:
            cases.append(("the missing header is named (a.h)", str(e), ["a.h"]))
        # W1334 T12: the race of `make check` — the target built (and its .d written) between the examination's reads
        global TRIES, DELAY, FLIGHT_MAX, FLIGHT_POLL
        tries = TRIES, DELAY
        TRIES, DELAY = 3, 0
        # r684 (the pre-flight's parallel rows): a compile in flight is WAITED for — its process alive — and a temporary whose
        # process is gone (a killed compile) is BROKEN, named, never waited on
        flight = FLIGHT_MAX, FLIGHT_POLL
        FLIGHT_MAX, FLIGHT_POLL = 30.0, 0.1
        sh = subprocess.Popen(["sh", "-c", "sleep 1.5; rm -f dep.d.tmp.$$"], cwd=d)
        open(os.path.join(d, "dep.d.tmp.%d" % sh.pid), "w").close()
        t0 = time.monotonic()
        rc = run(d, ["dep"], True)
        cases.append(("a compile in flight that ends: waited for, then examined (not built) -> 0, after it ended",
                      (rc, time.monotonic() - t0 >= 1.0), (0, True)))
        sh.wait()
        gone = subprocess.Popen(["true"])
        gone.wait()
        tmp = os.path.join(d, "dep.d.tmp.%d" % gone.pid)
        open(tmp, "w").close()
        FLIGHT_MAX = 1.0
        try:
            examine(d, "dep")
            why = "examined"
        except Broken as e:
            why = str(e)
        cases.append(("a temporary whose process is gone -> BROKEN naming it, not waited on",
                      (run(d, ["dep"], True), "process is gone" in why), (2, True)))
        os.unlink(tmp)
        sh = subprocess.Popen(["sleep", "30"])
        open(os.path.join(d, "dep.d.tmp.%d" % sh.pid), "w").close()
        FLIGHT_MAX = 0.5
        try:
            examine(d, "dep")
            why = "examined"
        except Broken as e:
            why = str(e)
        cases.append(("a compile still running after FLIGHT_MAX -> BROKEN, named", (run(d, ["dep"], True), "still running" in why),
                      (2, True)))
        sh.kill()
        sh.wait()
        os.unlink(os.path.join(d, "dep.d.tmp.%d" % sh.pid))
        FLIGHT_MAX, FLIGHT_POLL = flight
        built = []
        cases.append(("the target built between the reads -> examined again on the built state, 0",
                      run(d, ["dep"], True, between=lambda: built or built.append(make("dep"))), 0))
        TRIES, DELAY = tries
        cases.append(("make builds the writer's target", (built, make("dep")), ([0], 0)))
        cases.append(("the writer, built, its .d read -> 0", run(d, ["dep"], True), 0))
        cases.append(("its .d names a.h, which no rule lists", "a.h" in open(os.path.join(d, "dep.d")).read().split(), True))
        os.utime(os.path.join(d, "a.h"))
        cases.append(("a touched a.h makes it out of date", subprocess.run(["make", "-C", d, "-q", "dep"], env=ENV).returncode, 1))
        open(os.path.join(d, "Makefile"), "w").write(mk)
        cases.append(("the writer, built, the Makefile not reading its .d -> 1", run(d, ["dep"], True), 1))
        # a source gains a header after the build (a merge, an edit): its .d is the last compile's and lacks it, but make
        # rebuilds the target and that compile rewrites the .d — out of date, never stale; unless make does not read the .d
        open(os.path.join(d, "Makefile"), "w").write(mk + "-include dep.d\n")
        open(os.path.join(d, "c.h"), "w").write("#define C 0\n")
        open(os.path.join(d, "p.c"), "w").write("#include \"b.h\"\n#include \"c.h\"\n#include \"q.inc.c\"\n"
                                                 "int main(void){return A-1+C+q();}\n")
        os.utime(os.path.join(d, "p.c"), (time.time() + 2, time.time() + 2))
        cases.append(("the writer, built, a source gained a header since (out of date, its .d read) -> 0", run(d, ["dep"], True), 0))
        open(os.path.join(d, "Makefile"), "w").write(mk)
        cases.append(("the same, the Makefile not reading its .d -> 1", run(d, ["dep"], True), 1))
        open(os.path.join(d, "Makefile"), "w").write(mk.replace("./%s $(CC) -o dep" % WRITER, "$(CC) -o dep") + "-include dep.d\n")
        cases.append(("built with its .d, the writer gone from the command -> 1", run(d, ["dep"], True), 1))
        open(os.path.join(d, "Makefile"), "w").write(mk + "-include dep.d\n")
        os.unlink(os.path.join(d, "dep.d"))
        cases.append(("the writer, built, no .d -> 1", run(d, ["dep"], True), 1))
        open(os.path.join(d, "bad.c"), "w").write("int main(void){return nosuch;}\n")
        r = subprocess.run(["./" + WRITER, "gcc", "-o", "bad", "bad.c"], cwd=d, capture_output=True, env=ENV)
        cases.append(("a failed compile through the writer: rc != 0, no target, no .d, no temporary",
                      (r.returncode != 0, sorted(f for f in os.listdir(d) if f.startswith("bad") and f != "bad.c")), (True, [])))
    for why, got, want in cases:
        ok = got == want
        fails += not ok
        print("  %-4s %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else " (got %r)" % (got,)))
    print("hdr_deps selftest: %s" % ("FAIL" if fails else "OK"))
    return 1 if fails else 0


def main(argv):
    a = argv[1:]
    if a in (["-h"], ["--help"]):
        print(__doc__.strip())
        return 0
    if a == ["--selftest"]:
        return selftest()
    d = "."
    if a[:1] == ["-C"]:
        if len(a) < 2:
            print("hdr_deps: -C needs a directory", file=sys.stderr)
            return 3
        d, a = a[1], a[2:]
    if a[:1] == ["--under"]:
        if len(a) != 2:
            print("hdr_deps: --under needs one PREFIX and nothing else", file=sys.stderr)
            return 3
        ts = targets_under(d, a[1])
        if not ts:
            print("hdr_deps: BROKEN PROBE — no target under %s in make's database" % a[1])
            return 2
        return run(d, ts)
    bad = [x for x in a if x.startswith("-")]
    if bad or not a:
        print("hdr_deps: %s (usage: hdr_deps.py [-C DIR] TARGET… | [-C DIR] --under PREFIX | --selftest)" %
              ("unknown option %s" % bad[0] if bad else "no target given"), file=sys.stderr)
        return 3
    return run(d, a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
