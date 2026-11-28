#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""proc_host_mutate.py — TASKS #673 (+ W1056's back-off sleep attribution, TASKS #677): tests/proc_host_test.c's checks BITE. Each MUTANT below (one needle of lib/proc/proc.c
replaced) must make its NAMED check of the native host test FAIL; the unmutated copy must pass every check first.
`no_attributes` IS the old proc_spawn (posix_spawn with no attributes: the child inherited the calling thread's mask and the
process's ignored signals).

    proc_host_mutate.py --top <omci-utils-ng> --work <dir>        (make -C omci-utils-ng test-proc-host-mutate)

The test program is built by the Makefile's OWN rule for build/host/proc_host_test (mutlib.compile_cmd: `make -n`'s compiler
line, the mutated proc.c swapped in) — no source list or flag set of its own (W1391, TASKS #792).

The runner is tools/mutlib.py (control first, mutants in parallel, caught copies removed). rc 0 every mutant caught · 1 a mutant
survived · 2 BROKEN PROBE (the control failing included). A mutant whose test DIES (a sanitizer abort, a signal) counts as
caught: keep_unchecked turns the refusal into a NULL dereference.
"""
import argparse, os, shutil, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import mutlib  # noqa: E402

PROC = "lib/proc/proc.c"
# (name, needle, replacement, the check that must FAIL)
MUTANTS = [
    ("no_attributes", "r = posix_spawn(&pid, prog, fas ? &fa : NULL, &at,", "r = posix_spawn(&pid, prog, fas ? &fa : NULL, NULL,",
     "no signal blocked in the child"),
    ("mask_inherited", "POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF |", "POSIX_SPAWN_SETSIGDEF |",
     "SIGTERM ends the child within the grace (ocal's fw_setenv path)"),
    ("ignored_inherited", "POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF |", "POSIX_SPAWN_SETSIGMASK |",
     "no signal ignored in the child"),
    ("setsid_dropped", "(setsid ? POSIX_SPAWN_SETSID : 0)", "0", "the child leads a session of its own"),
    ("setsid_always", "(setsid ? POSIX_SPAWN_SETSID : 0)", "POSIX_SPAWN_SETSID", "stays in the caller's session"),
    ("keep_dropped", "r = opt->keep[i] < 0 ? EBADF : posix_spawn_file_actions_adddup2(&fa, opt->keep[i], opt->keep[i]);",
     "r = 0;", "the named descriptor is open"),
    ("keep_unchecked", "if (nkeep && !opt->keep) return -EINVAL;", "", "without opt.keep: -EINVAL"),
    # W1056 (TASKS #677): the pidfd wait given up before its first poll (the 1-20 ms loop waits out the child's life)
    ("pidfd_abandoned", "if (ready > 2) { close(pfd); pfd = -1; break; }", "if (ready >= 0) { close(pfd); pfd = -1; break; }",
     "the pidfd wait: no back-off sleep while the child runs"),
    # ... the exit report never recorded: a tracer's reap reads as a wait while the child ran (r674's false FAIL)
    ("exit_never_reported", "PROC_TEST(exited = true;)", "PROC_TEST(exited = false;)",
     "a zombie not reapable yet (a tracer holds it)"),
    # ... every sleep attributed to an exit report (the detector that tells the two apart, removed)
    ("exit_always_reported", "wait_sleeps_exited += exited;", "wait_sleeps_exited++;",
     "the back-off fallback: its 1-20 ms loop, no sleep attributed to an exit report"),
]
TARGET = "build/host/proc_host_test"


def prepare(a, d, m=None):
    src = os.path.join(d, "proc.c")
    shutil.copy(os.path.join(a.top, PROC), src)
    if m:
        mutlib.apply_once(d, mutlib.Mutant(m.name, [("proc.c", n, r) for _, n, r in m.edits]))
    exe = os.path.join(d, "proc_host_test")
    mutlib.rebuild(a.top, a.base, TARGET, {PROC: src}, exe)
    run = os.path.join(d, "run")
    os.makedirs(run, exist_ok=True)
    return mutlib.sh([exe, run], timeout=120)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    a.top = os.path.abspath(a.top)
    a.base = mutlib.compile_cmd(a.top, TARGET, PROC)
    muts = mutlib.select([mutlib.Mutant(n, [(PROC, nd, r)], want) for n, nd, r, want in MUTANTS], a.only)

    def control(d):
        p = prepare(a, d)
        return None if p.rc == 0 else "the unmutated test failed (rc %d):\n%s" % (p.rc, p.out[-800:])

    def one(m, d):
        p = prepare(a, d, m)
        hit = [l for l in p.out.splitlines() if l.startswith("FAIL ") and m.row in l]
        if hit:
            return mutlib.verdict(p.rc == 1, hit[0])
        # the test DIED (a sanitizer abort or a signal: no summary line) — keep_unchecked's NULL dereference
        died = p.rc != 0 and "proc_host_test:" not in p.out and ("ERROR: AddressSanitizer" in p.out or "runtime error" in p.out or p.rc < 0)
        return mutlib.verdict(died, "the test died%s (%s)" % (p.signal_note(), p.out.strip().splitlines()[-1][:120] if p.out.strip() else "")
                              if died else "rc %d, no FAIL line naming %r" % (p.rc, m.row))

    return mutlib.run("proc_host_mutate", muts, one, control=control, work=a.work)


if __name__ == "__main__":
    sys.exit(mutlib.main("proc_host_mutate", main))
