#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""envlock_test.py — omng_env.c's bounded wait for the U-Boot environment lock (TASKS #732, W1147) on the MIPS build, end to end:
envlock_prog (src/common/envlock_prog.c) opens a FILE-backed env in an image box whose /proc is the host's, while a HOLDER process
on the host (named "envholder" by prctl) holds /var/lock/fw_printenv.lock of the box's root with flock(2) — the lock every fw_*
tool and every omci-utils-ng env reader takes.

THE CASES (each asserts the outcome AND the log lines; the holder's pid is the one /proc/locks must name):
  free      nobody holds the lock: read at once, no lock line
  short     the holder lets go after 300 ms (a reader's normal hold is ≤ ~70 ms on the unit: omng_env.h): read, NO lock line —
            until W1147 any contention printed the notice
  long      held 2.5 s, a 5 s bound: read; ONE notice naming "pid <holder> (envholder)" after 1000 ms, "waiting up to 4000 ms
            more"; no warning
  stuck     held 4 s, a 2 s bound: not read (-ETIMEDOUT, -145 on MIPS), within the bound; the notice, then the warning "still held by pid <holder> (envholder)
            after 2000 ms: gave up waiting"
--mutants: each MUTANT of lock_take / lock_holder (a copy of the sources with one rule removed) must fail a case.

    envlock_test.py --mips-build "<cc cmd with {dir} {out}>" --work <.../build/scratch/envlock> [--mutants]
rc 0 all PASS · 1 a case FAILED (or a mutant survived) · 2 BROKEN PROBE (the build failed, the program printed no result line,
the holder never took the lock) · 3 usage
THE BOX ROOT is on tmpfs (/dev/shm), like the unit's /var/lock (/tmp): lock_holder matches /proc/locks by the file's st_dev and
inode, and on btrfs stat() reports the SUBVOLUME's anonymous device while /proc/locks prints the superblock's (W1248, measured on
the Arch laptop: stat 0:54, /proc/locks 00:1e for one file) — with the root under build/scratch on btrfs the holder could never be
named. Every case with a holder first checks that /proc/locks names the holder's pid with the file's own device and inode (else
BROKEN PROBE: this filesystem's stat device is not the one /proc/locks prints), so a host where the instrument cannot work says so.
LIMITS: timing cases on a loaded host — the short case's holder lets go at 300 ms against a 1000 ms quiet wait (3x), the long
case's at 2500 against 5000; a host starved for seconds can still fail them (the run says the waited ms).
"""
import argparse, os, re, shutil, struct, subprocess, sys, tempfile, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
from image_box import ImageBox  # noqa: E402  (W929: THE image box)

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = ["envlock_prog.c", "omng_env.c", "omng_env.h", "omng_envsafe.h", "omng_envguard.h", "omng_paths.h"]
ES = 0x10000
VARS = "bootcmd=run flash_flash\0committed_image=0\0image0_is_valid=1\0"
HOLDER = r'''
import ctypes, fcntl, os, sys, time
ctypes.CDLL(None).prctl(15, b"envholder", 0, 0, 0)          # PR_SET_NAME: /proc/<pid>/comm
os.sched_setaffinity(0, {int(sys.argv[3])})                 # the decoy's CPU (see DECOY)
fd = os.open(sys.argv[1], os.O_WRONLY | os.O_CREAT, 0o666)
fcntl.flock(fd, fcntl.LOCK_EX)
sys.stdout.write("held %d\n" % os.getpid()); sys.stdout.flush()
time.sleep(float(sys.argv[2]))
fcntl.flock(fd, fcntl.LOCK_UN)
'''

# W1248: a DECOY flock on another file of the SAME filesystem, by another process, listed in /proc/locks BEFORE the holder's line:
# a matcher that ignores the inode (mutant holder_wrong_inode) then names the decoy. The kernel lists /proc/locks per CPU, each
# CPU's list newest first (fs/locks.c locks_insert_global_locks: hlist_add_head on this CPU's list), so the decoy runs on the
# holder's CPU and locks AFTER it (told on stdin); the order is checked, never assumed (BROKEN PROBE otherwise). On the Mint host
# the root filesystem's own locks happened to play this part; on a tmpfs root nothing else holds a lock.
DECOY = r'''
import fcntl, os, sys
os.sched_setaffinity(0, {int(sys.argv[2])})
fd = os.open(sys.argv[1], os.O_WRONLY | os.O_CREAT, 0o666)
sys.stdin.readline()
fcntl.flock(fd, fcntl.LOCK_EX)
sys.stdout.write("held %d\n" % os.getpid()); sys.stdout.flush()
sys.stdin.readline()
'''


def copy(flag):
    data = VARS.encode().ljust(ES - 5, b"\0")
    return struct.pack(">I", zlib.crc32(data) & 0xffffffff) + bytes([flag]) + data


def build_root(R, prog):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc", "dev", "proc", "tmp", "var/lock", "bin"):
        os.makedirs(os.path.join(R, d))
    open(os.path.join(R, "dev/null"), "w").close()
    open(os.path.join(R, "etc/fw_env.config"), "w").write("/dev/envfile 0x0 0x10000 0x10000\n"
                                                           "/dev/envfile 0x40000 0x10000 0x10000\n")
    img = bytearray(b"\xff" * 0x80000)
    img[0:ES] = copy(1)
    img[0x40000:0x40000 + ES] = copy(0)
    open(os.path.join(R, "dev/envfile"), "wb").write(bytes(img))
    open(os.path.join(R, "var/lock/fw_printenv.lock"), "w").close()
    shutil.copy(prog, os.path.join(R, "bin/prog"))
    os.chmod(os.path.join(R, "bin/prog"), 0o755)


SHM = "/dev/shm"     # tmpfs: the box root's filesystem (see THE BOX ROOT)


def proc_locks_lines(dev):
    """[(pid, maj:min:inode)] of /proc/locks' holder lines (no waiter "->" line) on the device `dev`, in the file's order"""
    want = "%02x:%02x:" % (os.major(dev), os.minor(dev))
    out = []
    for l in open("/proc/locks"):
        f = l.split()
        if len(f) >= 6 and f[1] != "->" and f[5].startswith(want):
            out.append((int(f[4]), f[5]))
    return out


def proc_locks_names(path, pid):
    """W1248: does /proc/locks hold a line for `path` (by stat's device and inode, as lock_holder matches) naming `pid`?"""
    st = os.stat(path)
    want = "%02x:%02x:%d" % (os.major(st.st_dev), os.minor(st.st_dev), st.st_ino)
    for l in open("/proc/locks"):
        f = l.split()
        if len(f) >= 6 and f[1] != "->" and f[4] == str(pid) and f[5] == want:
            return True
    return False


def one_case(work, prog, name, hold_s, lock_ms):
    """-> (ok, text) or (None, text) for a broken probe"""
    os.makedirs(work, exist_ok=True)
    R = tempfile.mkdtemp(prefix="envlock_root.", dir=SHM)
    try:
        return _one_case(R, prog, name, hold_s, lock_ms)
    finally:
        shutil.rmtree(R, ignore_errors=True)


def _one_case(R, prog, name, hold_s, lock_ms):
    build_root(R, prog)
    procs = []
    try:
        return _run_case(R, name, hold_s, lock_ms, procs)
    finally:
        for q in procs:
            if q.poll() is None:
                q.kill()
                q.wait(timeout=30)


def _run_case(R, name, hold_s, lock_ms, procs):
    holder = decoy = None
    hpid = None
    cpu = min(os.sched_getaffinity(0))
    if hold_s:
        lk = os.path.join(R, "var/lock/fw_printenv.lock")
        decoy = subprocess.Popen([sys.executable, "-c", DECOY, os.path.join(R, "var/lock/decoy.lock"), str(cpu)],
                                 stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        holder = subprocess.Popen([sys.executable, "-c", HOLDER, lk, str(hold_s), str(cpu)], stdout=subprocess.PIPE, text=True)
        procs += [holder, decoy]
        line = holder.stdout.readline()
        m = re.match(r"held (\d+)$", line.strip())
        if not m:
            return None, "the holder never took the lock (%r)" % line
        hpid = int(m.group(1))
        decoy.stdin.write("go\n"); decoy.stdin.flush()
        line = decoy.stdout.readline()
        m = re.match(r"held (\d+)$", line.strip())
        if not m:
            return None, "the decoy never took its lock (%r)" % line
        dpid = int(m.group(1))
        st = os.stat(lk)
        if not proc_locks_names(lk, hpid):
            return None, ("/proc/locks does not name the holder (pid %d) by the lock file's stat device %d:%d and inode %d on %s: "
                          "this filesystem's stat device is not the one /proc/locks prints (btrfs subvolume?) — lock_holder "
                          "cannot name a holder here" % (hpid, os.major(st.st_dev), os.minor(st.st_dev), st.st_ino, R))
        on_dev = proc_locks_lines(st.st_dev)
        if not on_dev or on_dev[0][0] != dpid:
            return None, ("the decoy's lock (pid %d) is not the first /proc/locks line on the lock file's device (%r): a "
                          "matcher ignoring the inode could not be told apart" % (dpid, on_dev[:4]))
    box = ImageBox(R, root=R, binds=(), bare=True, pidns=False, proc="host", netns=True, host_devs=(), passwd=False,
                   fixed_urandom=False)
    p = box.run(["/bin/prog", "read", str(lock_ms), "committed_image"], env=None, text=True, errors="replace", timeout=120,
                wrap=("timeout", "-s", "KILL", "60"))
    if holder:
        holder.wait(timeout=30)
        decoy.stdin.close()
        decoy.wait(timeout=30)
    out, err = (p.stdout or "").strip(), p.stderr or ""
    m = re.match(r"rc=(-?\d+) ms=(\d+) value=(\S+)$", out)
    if not m:
        return None, "no result line (rc %s): %r %r" % (p.returncode, out, err[-300:])
    rc, ms, val = int(m.group(1)), int(m.group(2)), m.group(3)
    # slog's stderr copy is "TAG: MSG" (slog.h SLOG_STDERR) and the message itself starts with the caller's tag
    notices = [l[len("envlock: "):] if l.startswith("envlock: ") else l for l in err.splitlines() if "U-Boot environment lock" in l]
    who = "pid %d (envholder)" % hpid if hpid else None
    why = []
    if name in ("free", "short", "long") and (rc != 0 or val != "0"):
        why.append("not read: rc %d value %s" % (rc, val))
    if name in ("free", "short") and notices:
        why.append("a lock line for a wait of %d ms: %r" % (ms, notices))
    if name == "long":
        want = "envlock: U-Boot environment lock /var/lock/fw_printenv.lock held by %s for 1000 ms already: waiting up to " \
               "4000 ms more" % who
        if notices != [want]:
            why.append("the lines %r, not [%r]" % (notices, want))
        if ms < 2000:
            why.append("read after %d ms: the holder let go at 2500" % ms)
    if name == "stuck":
        want = ["envlock: U-Boot environment lock /var/lock/fw_printenv.lock held by %s for 1000 ms already: waiting up to "
                "1000 ms more" % who,
                "envlock: U-Boot environment lock /var/lock/fw_printenv.lock still held by %s after 2000 ms: gave up waiting" % who]
        if rc != -145 or val != "-":
            why.append("rc %d value %s (want -145 = -ETIMEDOUT on MIPS, nothing read)" % (rc, val))
        if ms > 2600:
            why.append("waited %d ms: the 2000-ms bound not kept" % ms)
        if notices != want:
            why.append("the lines %r, not %r" % (notices, want))
    return not why, "waited %d ms%s" % (ms, ("; " + "; ".join(why)) if why else "")


CASES = [("free", 0, 5000), ("short", 0.3, 5000), ("long", 2.5, 5000), ("stuck", 4.0, 2000)]

# each removes ONE rule; the file and the exact text replaced
MUTANTS = [
    ("notice_on_any_wait", "omng_env.c", "\t\tu32 quiet = lock_ms < OMNG_UENV_LOCK_NOTICE_MS ? lock_ms : OMNG_UENV_LOCK_NOTICE_MS;",
     "\t\tu32 quiet = 1;"),
    ("holder_unnamed", "omng_env.c", "\tif (fstat(fd, &st)) return;", "\treturn;"),
    ("holder_wrong_inode", "omng_env.c", " && ino == (unsigned long long)st.st_ino && p > 0)", " && p > 0)"),
    ("no_giveup_warning", "omng_env.c", "\t\tif (r == -ETIMEDOUT) {\n\t\t\tlock_holder(fd, who, sizeof who);",
     "\t\tif (0) {\n\t\t\tlock_holder(fd, who, sizeof who);"),
    ("bound_not_kept", "omng_env.c", "\t\t\tr = io_flock_timeout(fd, LOCK_EX, lock_ms - quiet);",
     "\t\t\tr = io_flock_timeout(fd, LOCK_EX, lock_ms);"),
]


def run_all(work, prog, quiet=False):
    fails = 0
    for name, hold, ms in CASES:
        ok, txt = one_case(work, prog, name, hold, ms)
        if ok is None:
            if not quiet:
                print("%-8s BROKEN PROBE: %s" % (name, txt))
            return None
        fails += not ok
        if not quiet:
            print("%-8s %s %s" % (name, "PASS" if ok else "FAIL", txt))
    return fails


def build(cmd, d, out):
    p = subprocess.run(cmd.format(dir=d, out=out), shell=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return p.returncode == 0, p.stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--mips-build", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--mutants", action="store_true")
    a = ap.parse_args()
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/envlock"):
        print("envlock_test: refusing work dir %r (must end in /build/scratch/envlock)" % work)
        return 3
    if os.path.lexists(work):
        shutil.rmtree(work)
    os.makedirs(work)
    srcd = os.path.join(work, "src")
    os.makedirs(srcd)
    for f in SRC:
        shutil.copy(os.path.join(HERE, f), srcd)
    prog = os.path.join(work, "envlock_prog")
    ok, log = build(a.mips_build, srcd, prog)
    if not ok:
        print("envlock_test: BROKEN PROBE: the build failed\n" + log)
        return 2
    fails = run_all(work, prog)
    if fails is None:
        return 2
    print("envlock_test: %s" % ("all cases PASS" if not fails else "%d case(s) FAIL" % fails))
    if fails:
        return 1
    if not a.mutants:
        return 0
    survived = 0
    for mname, f, old, new in MUTANTS:
        md = os.path.join(work, "mut_" + mname)
        shutil.copytree(srcd, md)
        p = os.path.join(md, f)
        t = open(p).read()
        if t.count(old) != 1:
            print("mutant %-20s BROKEN PROBE: the text to replace occurs %d times in %s" % (mname, t.count(old), f))
            return 2
        open(p, "w").write(t.replace(old, new))
        mp = os.path.join(md, "envlock_prog")
        ok, log = build(a.mips_build, md, mp)
        if not ok:
            print("mutant %-20s BROKEN PROBE: does not build\n%s" % (mname, log))
            return 2
        r = run_all(os.path.join(md, "w"), mp, quiet=True)
        if r is None:
            print("mutant %-20s CAUGHT (a case could not run)" % mname)
        elif r:
            print("mutant %-20s CAUGHT (%d case(s) failed)" % (mname, r))
        else:
            print("mutant %-20s SURVIVED" % mname)
            survived += 1
    print("envlock_test: %d mutants, %d survived" % (len(MUTANTS), survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
