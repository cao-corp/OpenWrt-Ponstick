#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""sio_spawn_mutate.py — TASKS #673: sio_spawn_test.c's checks BITE. Each MUTANT below (one needle of src/sfp_i2c/sfp_io_rt.c
replaced, or of src/omci_ngd/ngd_mod.h's idle reap; lib/proc/proc.c is copied unmutated) must make its NAMED check of the host test FAIL; the unmutated copy must pass every check first.

    sio_spawn_mutate.py --top <omci-utils-ng> --work <dir>      (make -C omci-utils-ng test-sfp_i2c-spawn-mutate)

The test program is built by the Makefile's OWN rule for build/host/sio_spawn_test (mutlib.compile_cmd: `make -n`'s compiler
line, the two mutated .c swapped in, the copies' directory first on the include path for ngd_mod.h) — no source list or flag set
of its own (W1391, TASKS #792).

Each mutant: a copy of the two files with ONE needle replaced (exactly once — else BROKEN PROBE), the test rebuilt from the
copy with the same command as the control, run in a fresh directory. The runner is tools/mutlib.py (control first, mutants in
parallel, caught copies removed). rc 0 every mutant caught · 1 a mutant survived · 2 BROKEN PROBE (the control failing included).
LIMITS: the checks are behavioural (session, signal state, waits, zombies) — a fork() that kept those (an intermediate whose
grandchild gets the same state) would pass them; the no-fork rule itself is omci-utils-ng/tools/no_fork_check.py's.
"""
import argparse, os, shutil, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402

RT, PROC, MOD = "src/sfp_i2c/sfp_io_rt.c", "lib/proc/proc.c", "src/omci_ngd/ngd_mod.h"
# (name, file, needle, replacement, the check that must FAIL)
MUTANTS = [
    ("detach_no_setsid", RT, "struct proc_opt detached = { .setsid = true };", "struct proc_opt detached = { .setsid = false };",
     "the child leads its own session"),
    ("detach_waits", RT, "\tkids[i].pid = pid;\n", "\t(void)proc_wait(pid, 5000);\n\tkids[i].pid = 0;\n",
     "did not wait for the child"),
    ("reap_noop", RT, "\t\twhile ((w = waitpid(kids[i].pid, &st, WNOHANG)) < 0 && errno == EINTR) {}\n", "\t\tw = 0;\n",
     "no zombie left"),
    ("reap_no_log", RT, "\t\t\tslog(LOG_ERR, \"%s ended with status 0x%x\", kids[i].what, (u32)st);\n", "",
     "status logged"),
    ("reboot_not_reboot_unit", RT, '"reboot_unit", "--who", "sfp_i2c"', '"reboot_unit", "--who", "omng"',
     "argv = reboot_unit --who sfp_i2c"),
    # W1038 (R4 #8): the host reaps a STOPPED module's children, and only then
    ("idle_reap_never", MOD, "\tif (m->reap && !ngd_mod_running(m)) m->reap();", "\t(void)m;",
     "a STOPPED module's exited child is reaped by the host"),
    ("idle_reap_while_running", MOD, "\tif (m->reap && !ngd_mod_running(m)) m->reap();", "\tif (m->reap) m->reap();",
     "a RUNNING module's children are its own loop's"),
]
# (the child's clean start — no blocked / ignored signal — is lib/proc's: tests/proc_host_test.c and its mutants,
#  tests/proc_host_mutate.py; this test still checks it on the seam's children, with the unmutated proc.c)
TARGET = "build/host/sio_spawn_test"


def build(a, src_dir, out):
    """the Makefile's rule for the test, the two files under src_dir swapped in and src_dir first on the include path (its
    ngd_mod.h copy); raises Broken on a failed compile"""
    base = a.base.replace(" -I", " -I%s -I" % src_dir, 1)
    mutlib.rebuild(a.top, base, TARGET, {RT: os.path.join(src_dir, os.path.basename(RT)),
                                         PROC: os.path.join(src_dir, os.path.basename(PROC))}, out)


def prepare(a, d, m=None):
    src = os.path.join(d, "src")
    os.makedirs(src, exist_ok=True)
    for f in (RT, PROC, MOD):                     # ngd_mod.h: the test includes "ngd_mod.h" — this copy (-I src first)
        shutil.copy(os.path.join(a.top, f), os.path.join(src, os.path.basename(f)))
    if m:
        mutlib.apply_once(src, mutlib.Mutant(m.name, [(os.path.basename(f), n, r) for f, n, r in m.edits]))
    exe = os.path.join(d, "sio_spawn_test")
    build(a, src, exe)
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
    a.base = mutlib.compile_cmd(a.top, TARGET, RT)
    muts = [mutlib.Mutant(n, [(f, nd, r)], want) for n, f, nd, r, want in MUTANTS]
    muts = mutlib.select(muts, a.only)

    def control(d):
        p = prepare(a, d)
        return None if p.rc == 0 else "the unmutated test failed (rc %d):\n%s" % (p.rc, p.out[-800:])

    def one(m, d):
        p = prepare(a, d, m)
        hit = [l for l in p.out.splitlines() if l.startswith("FAIL ") and m.row in l]
        return mutlib.verdict(p.rc == 1 and bool(hit), hit[0] if hit else "rc %d, no FAIL line naming %r" % (p.rc, m.row))

    return mutlib.run("sio_spawn_mutate", muts, one, control=control, work=a.work)


if __name__ == "__main__":
    sys.exit(mutlib.main("sio_spawn_mutate", main))
