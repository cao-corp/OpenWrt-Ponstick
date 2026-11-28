#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""slog_mutants.py — the mutation test of lib/slog/slog.c: its /dev/kmsg fallback (TASKS #591, W767) and its count and report of
the lines dropped on a full /dev/log queue (TASKS #812 follow-up).

Each mutant is a sed-like text edit (one or several) of a COPY of lib/slog/slog.c — or, for a mutant naming "ngd", of
src/omci_ngd/ngd_mod.c (the supervisor's module host, which ends a module thread's log stream) — compiled with the program
flags and linked ahead of libng.a (the archive's slog.o is then never pulled) into BOTH tests: lib_test (with lib/proc/proc.c and its test hooks,
as the Makefile's lib_test), run under qemu, and slog_drop_test, run under qemu inside `unshare -rn` (the unit's queue length,
as `make test-slog-drop`). A mutant is CAUGHT when lib_test fails a check of a [syslog*] section or slog_drop_test fails
(rc 1, "FAIL [slog-drop]"). libng.a and lib/slog/slog.c are never altered.

usage: slog_mutants.py --cc CC --cflags 'FLAGS' --ldflags 'FLAGS' --lib libng.a --qemu QEMU --work ABSDIR -- ENV_BIN STOCK2_ETC
rc 0 every mutant caught · 1 a mutant survived · 2 BROKEN (an edit did not apply, a mutant did not compile, the unmutated copy
fails either test, or slog_drop_test is a BROKEN PROBE under a mutant)
"""
import argparse, os, shlex, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(TOP, "tools"))
import test_slots                # noqa: E402  (#512: the machine-wide case pool)

# (name, what it models, old text, new text[, "ngd"]) — each old text must occur EXACTLY once in its file (lib/slog/slog.c, or
# src/omci_ngd/ngd_mod.c for "ngd"); old / new may be tuples (several edits)
MUTANTS = [
    ("no_fallback", "the fallback call removed (logd unreachable drops the line, as before #591)",
     "\t(void)log_kmsg(line, plen, len);", "\tif (0) (void)log_kmsg(line, plen, len);"),
    ("pre591_return", "the pre-#591 early return when /dev/log cannot be connected",
     "if (log_connect()) break;", "if (log_connect()) return;"),
    ("fallback_when_up", "the fallback ALSO when logd took the line",
     "if (r >= 0) return;", "if (r >= 0) { (void)log_kmsg(line, plen, len); return; }"),
    ("blocking_open", "O_NONBLOCK dropped from the kmsg open (a FIFO without a reader blocks for ever)",
     "O_WRONLY | O_APPEND | O_NONBLOCK |", "O_WRONLY | O_APPEND |"),
    ("keeps_stamp", "the 16-byte RFC 3164 stamp written to the kernel log too",
     "if (i >= plen && i < plen + 16) continue;", "if (0) continue;"),
    ("keeps_newlines", "inner newlines written as-is",
     "k[n++] = line[i] == '\\n' ? ' ' : line[i];", "k[n++] = line[i];"),
    ("cap_1024", "the 3.10 LOG_LINE_MAX cap lifted to 1024",
     "#define KMSG_LINE_MAX 992", "#define KMSG_LINE_MAX 1024"),
    # the count and the report of lines dropped on a full queue (slog_drop_test)
    ("count_lost", "a line dropped on a full queue is not counted (the silent drop before this change)",
     "\t\t\tlost_count(lost);                       /* logd's queue full", "\t\t\t;                       /* logd's queue full"),
    ("double_count", "every dropped line counted twice",
     "__atomic_fetch_add(&s->n, 1u,", "__atomic_fetch_add(&s->n, 2u,"),
    ("report_untaken", "the count ended although logd did not take the report (the line then dropped is counted afresh)",
     "\t\tif (r == 0) {\n\t\t\t/* lines other threads", "\t\tif (1) {\n\t\t\t/* lines other threads"),
    ("report_after_line", "the report sent AFTER the line logd takes, not in front of it",
     ("long r = lost_report(lost, pri, ts, REP_SOCKET, false);", "\t\tif (r >= 0) return;\n"),
     ("long r = 0;", "\t\tif (r >= 0) { (void)lost_report(lost, pri, ts, REP_SOCKET, false); return; }\n")),
    ("wait_added", "a bounded wait for room on a full queue (musl patch 960's second) before the line is dropped",
     ("#include <sys/socket.h>", "\t\tif (r == -EAGAIN) {\n\t\t\tlost_count(lost);"),
     ("#include <sys/socket.h>\n#include <poll.h>",
      "\t\tif (r == -EAGAIN) {\n\t\t\t(void)poll(&(struct pollfd){ .fd = sock_get(), .events = POLLOUT }, 1, 1000);\n"
      "\t\t\tif (send(sock_get(), line, len, MSG_DONTWAIT | MSG_NOSIGNAL) >= 0) return;\n\t\t\tlost_count(lost);")),
    ("kmsg_counted", "a line that went to the kernel log counted as dropped",
     "\t(void)log_kmsg(line, plen, len);", "\tlost_count(lost);\n\t(void)log_kmsg(line, plen, len);"),
    ("no_fork_check", "a forked child reports its parent's count",
     "if (__atomic_load_n(&s->n, __ATOMIC_SEQ_CST) && __atomic_load_n(&s->pid, __ATOMIC_SEQ_CST) != pid)", "if (0)"),
    ("no_hold", "no hold: a report whenever one fits (one per drop under a sustained overload)",
     "#define REPORT_HOLD_MS 10000u", "#define REPORT_HOLD_MS 1u"),
    ("no_exit_report", "no report at exit: a program's last count leaves with it",
     "__attribute__((destructor)) static void slog_exit_report", "__attribute__((unused)) static void slog_exit_report"),
    ("busy_kept", "the report's busy mark never cleared (every later line of the stream dropped)",
     "\t__atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);\n\treturn r;", "\treturn r;"),
    # a module thread's stream: its end and the re-use of its structure (slog_drop_test's modules scenario)
    ("end_no_close", "the stream's end leaves its socket open (one descriptor leaked per module restart)",
     "\t\tlast_report();\n\t\tslog_close();\n", "\t\tlast_report();\n"),
    ("end_no_report", "the stream's end says nothing (a module's last count leaves with it)",
     "\t\tlast_report();\n\t\tslog_close();\n", "\t\tslog_close();\n"),
    ("reuse_no_close", "a re-used structure's earlier socket left open",
     "\t\tif (t->sock > 0) close(t->sock - 1);\n", ""),
    ("ngd_no_end", "the module host does not end the thread's stream when the module's loop returns",
     "\tslog_thread(NULL);                               /* its log stream ends", "\t;                               /* its log stream ends", "ngd"),
    # a count a module stream could not say at its end: kept for its next run, or taken by the process's last report (modend)
    ("reuse_zeroes", "the re-use of a module's structure discards the count its last run could not say (the cause S2 fixed)",
     "\t\t__atomic_store_n(&t->lost.told, 0u, __ATOMIC_SEQ_CST);", "\t\tmemset(&t->lost, 0, sizeof t->lost);"),
    ("end_no_keep", "a stream that ends with a count is not kept for the process (a module never run again loses it at exit)",
     "\t\tslog_close();\n\t\tkeep_ended(T);\n", "\t\tslog_close();\n\t\tif (0) keep_ended(T);\n"),
    ("exit_no_take", "the process's last report does not take the counts the ended streams kept",
     "\ttake_kept();\n\tlast_report();", "\tif (0) take_kept();\n\tlast_report();"),
    ("end_said_twice", "the stream's end hands its count to the process AND keeps it (said by its next run and again at exit)",
     "\t\tkeep_ended(T);\n",
     "\t\tkeep_ended(T);\n\t\tif (T->lost.n) { L.lost.pid = getpid(); L.lost.since = T->lost.since; L.lost.last = T->lost.last;"
     " L.lost.n += T->lost.n; }\n"),
    ("fork_take_twice", "a forked child's exit takes its parent's kept counts (said by the child and by the parent)",
     "\t\tlost_own(s, pid);                               /* a fork()ed child does not say its parent's */\n", ""),
]


def edits(old, new):
    return list(zip(old, new)) if isinstance(old, tuple) else [(old, new)]


def mutate(src, old, new):
    for o, n in edits(old, new):
        src = src.replace(o, n)
    return src


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", required=True)
    ap.add_argument("--cflags", required=True)
    ap.add_argument("--ldflags", required=True)
    ap.add_argument("--lib", required=True)
    ap.add_argument("--qemu", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("rest", nargs="*")
    a = ap.parse_args()
    work = os.path.abspath(a.work)
    if "/build/scratch/" not in work:
        print("slog_mutants: refusing work dir %r" % work)
        return 2
    # slog_drop_test needs the unit's queue length: a fresh user + network namespace (net.unix.max_dgram_qlen 10, the laptop's
    # is 512). Not an image box (one_way_lint's box ledger): the HOST's root, a static test program, no chroot.
    try:
        ns = subprocess.run(["unshare", "-rn", "true"], capture_output=True, text=True, timeout=60)
        ns_err = (ns.stderr.strip() or "rc %d" % ns.returncode) if ns.returncode else ""
    except OSError as e:
        ns_err = str(e)
    if ns_err:
        print("slog_mutants: BROKEN PROBE — no user + network namespace for slog_drop_test (refused: %s)" % ns_err[:160])
        return 2
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    src = open(os.path.join(TOP, "lib/slog/slog.c")).read()
    ngd = open(os.path.join(TOP, "src/omci_ngd/ngd_mod.c")).read()
    cc = shlex.split(a.cc) + shlex.split(a.cflags) + ["-I" + os.path.join(TOP, "lib")]
    survived = broken = 0

    def build_run(name, text, ngd_text):
        c = os.path.join(work, name + ".c")
        nc = os.path.join(work, name + ".ngd_mod.c")
        open(nc, "w").write(ngd_text)
        o = os.path.join(work, name + ".o")
        exe = os.path.join(work, name + ".lib_test")
        dexe = os.path.join(work, name + ".slog_drop_test")
        open(c, "w").write(text)
        r = subprocess.run(cc + ["-c", c, "-o", o], capture_output=True, text=True)
        if r.returncode:
            return None, None, "compile: " + r.stderr[-400:]
        link = shlex.split(a.cc) + shlex.split(a.cflags) + shlex.split(a.ldflags)
        r = subprocess.run(link + ["-DPROC_TEST_HOOKS", "-o", exe, os.path.join(TOP, "tests/lib_test.c"), o,
                                   os.path.join(TOP, "lib/proc/proc.c"), a.lib], capture_output=True, text=True)
        if r.returncode:
            return None, None, "link: " + r.stderr[-400:]
        r = subprocess.run(link + ["-I" + os.path.join(TOP, "lib"), "-I" + os.path.join(TOP, "src/omci_ngd"), "-o", dexe,
                                   os.path.join(TOP, "tests/slog_drop_test.c"), nc, o, a.lib],
                           capture_output=True, text=True)
        if r.returncode:
            return None, None, "link slog_drop_test: " + r.stderr[-400:]
        d = name + ".d"                      # RELATIVE scratch (the socket paths stay under 108 bytes)
        dd = name + ".dd"
        try:
            r = subprocess.run([a.qemu, exe, d] + a.rest, cwd=work, capture_output=True, text=True, timeout=600)
            rd = subprocess.run(["unshare", "-rn", a.qemu, dexe, dd], cwd=work, capture_output=True, text=True, timeout=600)
        finally:
            shutil.rmtree(os.path.join(work, d), ignore_errors=True)
            shutil.rmtree(os.path.join(work, dd), ignore_errors=True)
        return r, rd, ""

    # the unmutated control and every mutant: one test_slots case each (each its own .c/.o/exe and relative run dir)
    cases = [("unmutated", "", None, None)] + MUTANTS
    for name, what, old, new, *f in MUTANTS:
        for o, n in edits(old, new):
            if (ngd if f else src).count(o) != 1:
                print("%-18s BROKEN: edit text found %d times: %r" % (name, (ngd if f else src).count(o), o[:60]))
                return 2

    def one(case):
        name, what, old, new, *f = case
        if old is None:
            return build_run(name, src, ngd)
        return build_run(name, src, mutate(ngd, old, new)) if f else build_run(name, mutate(src, old, new), ngd)

    results = test_slots.pmap(one, cases, rss_mb=150, label="slog_mutants")
    r, rd, err = results[0]
    if r is None or r.returncode != 0 or rd.returncode != 0:
        print("slog_mutants: BROKEN — the unmutated copy fails (%s)" %
              (err or (r.stdout[-600:] + r.stderr[-600:] + rd.stdout[-900:] + rd.stderr[-300:])))
        return 2
    print("%-18s PASS (unmutated copy: %s · %s)" % ("baseline", r.stdout.strip().splitlines()[-1],
                                                   rd.stdout.strip().splitlines()[-1]))
    for (name, what, *_), (r, rd, err) in zip(MUTANTS, results[1:]):
        if r is None:
            print("%-18s BROKEN: %s" % (name, err))
            broken += 1
            continue
        fails = [l for l in r.stdout.splitlines() if l.startswith("FAIL [syslog")]
        dfails = [l for l in rd.stdout.splitlines() if l.startswith("FAIL [slog-drop]")]
        if rd.returncode == 2 and not fails:
            print("%-18s BROKEN: slog_drop_test is a BROKEN PROBE under it: %s" %
                  (name, ([l for l in rd.stdout.splitlines() if "BROKEN" in l] or [rd.stderr[-200:]])[0][:120]))
            broken += 1
        elif (r.returncode != 0 and fails) or (rd.returncode == 1 and dfails):
            first = (fails or dfails)[0]
            print("%-18s CAUGHT (%d lib_test + %d slog_drop_test checks failed: %s) — %s" %
                  (name, len(fails), len(dfails), first.split(": ", 1)[-1][:90], what))
        else:
            survived += 1
            print("%-18s SURVIVED (rc %d / %d) — %s" % (name, r.returncode, rd.returncode, what))
    shutil.rmtree(work, ignore_errors=True)
    print("slog_mutants: %d mutants, %d caught, %d survived, %d broken" %
          (len(MUTANTS), len(MUTANTS) - survived - broken, survived, broken))
    return 2 if broken else 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
