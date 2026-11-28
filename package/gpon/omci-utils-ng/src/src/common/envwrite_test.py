#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""envwrite_test.py — THE write sequence of every in-process env writer (src/common/omng_env.c omng_uenv_write: the credential
guard, the simulation, the tripwire, the MTD guard, the env-safety verdict and the write — W1363, TASKS #792 X2/X3; config_onu,
sfp_i2c, the monitor and ocal all write through it; W1368: its keep-a-stored-MAC condition, the outcome of every step — ok /
refused, nothing written / failed, the media touched — and omng_env.h 7., the guard a parent runs before it starts a child that
writes the env) on the MIPS build, step by step, on FILE-backed redundant envs in a
user-namespace chroot (qemu via binfmt). Each case builds an env file, runs envwrite_prog once and asserts the step that ended
the call, its code, and the OUTCOME on the file: refused / noop = byte-identical; written = U-Boot's copy now holds exactly the
batch's effect (U-Boot 2011.12's selection, modelled here independently). Then each MUTANT of the sequence (a copy of omng_env.c
with one step weakened) must fail a case — the tripwire's above all: no other test can make it fire (a correct uenv_set never
changes a variable outside the batch), so envwrite_prog's --corrupt wraps uenv_set to do exactly that.

  envwrite_test.py --mips-build "<cc cmd with {dir} {out}>" --work <.../build/scratch/envwrite> [--mutants]
rc 0 all PASS (and every mutant caught) · 1 a case FAILED or a mutant survived · 2 BROKEN PROBE (the program did not run; a
positive control wrote nothing)
"""
import argparse, os, re, shutil, struct, subprocess, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
from image_box import run_root  # noqa: E402  (W929: THE image box)

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = ["envwrite_prog.c", "omng_env.c", "omng_env.h", "omng_envsafe.h", "omng_envguard.h", "omng_paths.h"]
ES = 0x10000
OK, GUARD, FIT, TRIPWIRE, MTD, UNSAFE, WRITE, REFUSED = range(8)
EPERM, EIO, EINVAL, ENOSPC, EROFS, E2BIG, EPROTO, ENOTSUP = -1, -5, -22, -28, -30, -7, -71, -122   # MIPS errno
MTD_OK, MTD_SWITCH, MTD_EXE = 0, 1, 2
OUT_OK, OUT_REFUSED, OUT_FAILED = 0, 1, 2       # omng_uenv_wr_outcome (W1368)
VENDOR = "ac:9a:96:00:00:00"
V = [("ver", "U-Boot 2011.12"), ("asc0", "1"), ("ethaddr", "e8:68:19:00:00:01"), ("ipaddr", "192.168.1.10"),
     ("goi_config", "FAKECAL"), ("nSerial", "HWTC12345678"), ("nPassword", "0x41 0x42"), ("omci_loid", "loidA"),
     ("reboottry", "2"), ("rebootcause", "3"), ("serial#", "S1"), ("committed_image", "1")]


def data(vars_):
    return (b"".join(("%s=%s" % kv).encode() + b"\0" for kv in vars_) + b"\0").ljust(ES - 5, b"\0")


def copy(vars_, flag):
    d = data(vars_)
    return struct.pack(">I", zlib.crc32(d) & 0xffffffff) + bytes([flag]) + d


def envfile(c0, c1):
    img = bytearray(b"\xff" * 0x80000)
    img[0:ES] = c0
    img[0x40000:0x40000 + ES] = c1
    return bytes(img)


def kv(c):
    out = {}
    for e in c[5:].split(b"\0\0")[0].split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        if k:
            out[k] = v
    return out


def uboot(raw):
    """U-Boot 2011.12's choice: both CRCs good -> copy 0 only for flags (1,0), every other pair -> copy 1; one good -> it"""
    c = [raw[0:ES], raw[0x40000:0x40000 + ES]]
    ok = [struct.unpack(">I", x[:4])[0] == zlib.crc32(x[5:]) & 0xffffffff for x in c]
    if ok[0] and ok[1]:
        i = 0 if (c[0][4], c[1][4]) == (1, 0) else 1
    elif ok[0] or ok[1]:
        i = 0 if ok[0] else 1
    else:
        return None, None
    return i, kv(c[i])


DEF = envfile(copy(V, 1), copy(V, 0))
DIFFER = envfile(copy(V, 1), copy([kv_ for kv_ in V if kv_[0] != "ipaddr"], 0))   # canonical flags, the copies' data differ
DISAGREE = envfile(copy(V, 1), copy([("committed_image", "0") if k == "committed_image" else (k, v) for k, v in V], 1))
MANY = [("m%02d" % i, "x") for i in range(33)]
NOETH = envfile(copy([kv_ for kv_ in V if kv_[0] != "ethaddr"], 1), copy([kv_ for kv_ in V if kv_[0] != "ethaddr"], 0))
BADETH = envfile(copy([("ethaddr", "not-a-mac") if k == "ethaddr" else (k, v) for k, v in V], 1),
                 copy([("ethaddr", "not-a-mac") if k == "ethaddr" else (k, v) for k, v in V], 0))
FLAGS = envfile(copy(V + [(".flags", "ipaddr:i")], 1), copy(V + [(".flags", "ipaddr:i")], 0))
CFG_OVERLAP = "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x0 0x10000 0x10000\n"
CFG_CHARDEV = "/dev/zero 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n"
CFG_MISSING = "/dev/nosuch 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n"


# name, env, options, batch, want: (step, rc, outcome[, extra checks])   outcome: refused | noop | written
def cases():
    yield ("change", DEF, [], [("reboottry", "0")], (OK, 0, "written"))
    yield ("unchanged", DEF, [], [("reboottry", "2")], (OK, 0, "noop"))
    yield ("delete_absent", DEF, [], [("nosuch", "")], (OK, 0, "noop"))
    yield ("chg_mask", DEF, [], [("reboottry", "2"), ("rebootcause", "1"), ("nosuch", ""), ("omci_loid", "")],
           (OK, 0, "written", {"chg": "0101", "nb": "4"}))
    yield ("guard_nPassword", DEF, [], [("reboottry", "0"), ("nPassword", "")], (GUARD, EPERM, "refused", {"at": "1"}))
    yield ("guard_nSerial", DEF, [], [("nSerial", "")], (GUARD, EPERM, "refused"))
    yield ("guard_goi_config", DEF, [], [("goi_config", "")], (GUARD, EPERM, "refused"))
    yield ("guard_ethaddr", DEF, [], [("ethaddr", "")], (GUARD, EPERM, "refused"))
    yield ("pw_clear_nPassword", DEF, ["--pw-clear"], [("nPassword", "")], (OK, 0, "written"))
    yield ("pw_clear_not_nSerial", DEF, ["--pw-clear"], [("nSerial", "")], (GUARD, EPERM, "refused"))
    yield ("fit_overflow", DEF, [], [("big", "B" * (ES - 200))], (FIT, ENOSPC, "refused"))
    yield ("fit_serial_hash", DEF, [], [("serial#", "S2")], (FIT, EROFS, "refused"))
    yield ("fit_too_many", DEF, [], MANY, (FIT, E2BIG, "refused"))
    yield ("tripwire", DEF, ["--corrupt", "asc0"], [("reboottry", "0")], (TRIPWIRE, EIO, "refused", {"var": "asc0"}))
    yield ("tripwire_batch_is_guards", DEF, ["--corrupt", "asc0"], [("reboottry", "0"), ("asc0", "1")], (OK, 0, "written"))
    yield ("mtd_switch_off", DEF, ["--fake-mtd", "0"], [("reboottry", "0")], (MTD, EPERM, "refused", {"mtd": str(MTD_SWITCH)}))
    yield ("mtd_copy1", DEF, ["--fake-mtd", "1"], [("reboottry", "0")], (MTD, EPERM, "refused", {"mtd": str(MTD_SWITCH)}))
    yield ("mtd_exe", DEF, ["--switch", "--fake-mtd", "0"], [("reboottry", "0")], (MTD, EPERM, "refused", {"mtd": str(MTD_EXE)}))
    yield ("mtd_not_on_noop", DEF, ["--fake-mtd", "0"], [("reboottry", "2")], (OK, 0, "noop"))
    yield ("resync", DIFFER, ["--sync"], [("reboottry", "2")], (OK, 0, "written"))
    yield ("no_resync_plain", DIFFER, [], [("reboottry", "2")], (OK, 0, "noop"))
    yield ("same_ci_dropped", DEF, ["--same", "ci"], [("omci_loid", "LOIDA")], (OK, 0, "noop", {"nb": "0"}))
    yield ("same_ci_kept", DEF, ["--same", "ci"], [("omci_loid", "loidB")], (OK, 0, "written", {"nb": "1"}))
    yield ("same_repl", DEF, ["--same", "repl"], [("omci_loid", "ignored")], (OK, 0, "written", {"value": ("omci_loid", "loidAR")}))
    yield ("unsafe", DISAGREE, [], [("reboottry", "0")], (UNSAFE, EPROTO, "refused"))
    # W1368 S2: "keep this unit's MAC" decided by the write, on its own read: a stored MAC stays, the rest of the batch is written
    yield ("keep_mac_kept", DEF, ["--keep-mac", "ethaddr"], [("ipaddr", "192.168.1.1"), ("ethaddr", VENDOR)],
           (OK, 0, "written", {"kept": "2", "nb": "1", "out": str(OUT_OK)}))
    yield ("keep_mac_only_noop", DEF, ["--keep-mac", "ethaddr"], [("ethaddr", VENDOR)], (OK, 0, "noop", {"kept": "1", "nb": "0"}))
    yield ("keep_mac_absent", NOETH, ["--keep-mac", "ethaddr"], [("ethaddr", VENDOR)], (OK, 0, "written", {"kept": "0"}))
    yield ("keep_mac_unparsable", BADETH, ["--keep-mac", "ethaddr"], [("ethaddr", VENDOR)], (OK, 0, "written", {"kept": "0"}))
    yield ("keep_mac_bit_off", DEF, [], [("ethaddr", VENDOR)], (OK, 0, "written", {"kept": "0"}))   # control: the bit does it
    # W1368 S3: uenv's own refusals before the media is touched are REFUSED (nothing written), a write that touched it FAILED
    yield ("refused_flags", FLAGS, [], [("reboottry", "0")], (REFUSED, ENOTSUP, "refused", {"out": str(OUT_REFUSED)}))
    yield ("refused_overlap", DEF, [], [("reboottry", "0")], (REFUSED, EINVAL, "refused", {"out": str(OUT_REFUSED)}),
           {"cfg": CFG_OVERLAP})
    yield ("refused_guard_out", DEF, [], [("nSerial", "")], (GUARD, EPERM, "refused", {"out": str(OUT_REFUSED)}))
    yield ("failed_write", DEF, ["--fail-write"], [("reboottry", "0")], (WRITE, EIO, "failed", {"out": str(OUT_FAILED)}))
    # W1368 M1: omng_env.h 7., the guard a parent runs before it starts a child that writes the env (no /proc in the box: the
    # installed-program check always fails, as for any copy that is not /usr/sbin/omng)
    yield ("child_guard_files", DEF, ["--child-guard"], [], ("guard", MTD_OK, ""))
    yield ("child_guard_chardev_switch_off", DEF, ["--child-guard"], [], ("guard", MTD_SWITCH, "/dev/zero"), {"cfg": CFG_CHARDEV})
    yield ("child_guard_chardev_not_installed", DEF, ["--child-guard", "--switch", "--accept-deleted"], [],
           ("guard", MTD_EXE, "/dev/zero"), {"cfg": CFG_CHARDEV})
    yield ("child_guard_missing_device", DEF, ["--child-guard"], [], ("guard", MTD_OK, ""), {"cfg": CFG_MISSING})
    yield ("child_guard_no_config_switch_off", DEF, ["--child-guard"], [], ("guard", MTD_SWITCH, ""), {"cfg": None})
    yield ("child_guard_no_config_not_installed", DEF, ["--child-guard", "--switch"], [], ("guard", MTD_EXE, ""), {"cfg": None})


CFG_FILES = "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n"


def build_root(R, prog, raw, cfg=CFG_FILES):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc", "dev", "proc", "tmp", "var/lock", "var/run/omci-ng", "bin"):
        os.makedirs(os.path.join(R, d))
    open(os.path.join(R, "dev/null"), "w").close()
    open(os.path.join(R, "dev/zero"), "w").close()          # the host's /dev/zero is bound over it (a CHARACTER device)
    open(os.path.join(R, "proc/mtd"), "w").write(
        'dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n')
    if cfg is not None:
        open(os.path.join(R, "etc/fw_env.config"), "w").write(cfg)
    open(os.path.join(R, "dev/envfile"), "wb").write(raw)
    shutil.copy(prog, os.path.join(R, "bin/prog"))
    os.chmod(os.path.join(R, "bin/prog"), 0o755)


def one_case(work, prog, name, raw0, opts, batch, want, setup=None):
    """-> (ok, text) or (None, text) for a broken probe"""
    R = os.path.join(work, "root")
    setup = setup or {}
    build_root(R, prog, raw0, setup.get("cfg", CFG_FILES))
    p = run_root(R, ["/bin/prog"] + opts + ["%s=%s" % b for b in batch], host_devs=("zero",))
    out = p.stdout.strip()
    if want[0] == "guard":                                  # omng_env.h 7.: the verdict and the device it names
        m = re.match(r"guard=(-?\d+) path=(\S*)$", out)
        if not m:
            return None, "no guard line: %r %r" % (out, p.stderr.strip()[-200:])
        got = (int(m.group(1)), m.group(2))
        return got == want[1:], "" if got == want[1:] else "guard %d path %r (want %d %r)" % (got + want[1:])
    m = re.match(r"rc=(-?\d+) step=(\d+) written=([01]) nb=(\d+) at=(\d+) chg=(\d*) var=(\S*) mtd=(-?\d+) kept=([0-9a-f]+) "
                 r"out=(\d) why=(.*)$", out)
    if not m:
        return None, "no result line: %r %r" % (out, p.stderr.strip()[-200:])
    rc, step, wr = int(m.group(1)), int(m.group(2)), m.group(3) == "1"
    got = {"nb": m.group(4), "at": m.group(5), "chg": m.group(6), "var": m.group(7), "mtd": m.group(8), "kept": m.group(9),
           "out": m.group(10)}
    raw1 = open(os.path.join(R, "dev/envfile"), "rb").read()
    wstep, wrc, outcome = want[:3]
    extra = want[3] if len(want) > 3 else {}
    why = []
    if (step, rc) != (wstep, wrc):
        why.append("step %d rc %d (want step %d rc %d)" % (step, rc, wstep, wrc))
    i0, before = uboot(raw0)
    i1, after = uboot(raw1)
    if outcome in ("refused", "noop"):
        if raw1 != raw0 or wr:
            why.append("the env changed (written %d)" % wr)
    elif outcome == "failed":                               # the media touched, the write not made: U-Boot boots the old env
        if wr or after != before:
            why.append("a failed write left U-Boot booting %s (written %d)" % (
                "a changed env" if after != before else "the old env", wr))
    else:
        exp = dict(before)
        kept = int(extra.get("kept", "0"), 16)
        for i, (k, v) in enumerate(batch):
            if (kept >> i) & 1:                             # the stored MAC kept: not the batch's value
                continue
            if v:
                exp[k] = v
            else:
                exp.pop(k, None)
        if "value" in extra:
            exp[extra["value"][0]] = extra["value"][1]
        if raw1 == raw0:
            return None, "positive control wrote nothing (rc %d step %d)" % (rc, step)
        if not wr:
            why.append("written not reported")
        if after != exp:
            why.append("U-Boot now boots %s changed vs the batch's effect" % sorted(
                k for k in set(exp) | set(after or {}) if exp.get(k) != (after or {}).get(k)))
    for k, v in extra.items():
        if k != "value" and got[k] != v:
            why.append("%s=%s (want %s)" % (k, got[k], v))
    return not why, "; ".join(why)


def run_all(work, prog, quiet=False):
    fails = 0
    for case in cases():
        name = case[0]
        ok, txt = one_case(work, prog, *case)
        if ok is None:
            if not quiet:
                print("%-26s BROKEN PROBE: %s" % (name, txt))
            return None
        fails += not ok
        if not quiet:
            print("%-26s %s %s" % (name, "PASS" if ok else "FAIL", txt))
    return fails


# each weakens ONE step of omng_uenv_write (or its wiring); the list names the file and the exact text replaced
MUTANTS = [
    ("guard_off", "omng_env.c", "if (omng_env_refuse_delete_reset(names[w->idx[k]], v, pv && pv[0], w->pw_clear)) {",
     "if (0 && omng_env_refuse_delete_reset(names[w->idx[k]], v, pv && pv[0], w->pw_clear)) {"),
    ("pw_clear_ignored", "omng_env.c", "pv && pv[0], w->pw_clear)) {", "pv && pv[0], false)) {"),
    ("pw_clear_always", "omng_env.c", "pv && pv[0], w->pw_clear)) {", "pv && pv[0], true)) {"),
    ("fit_ignored", "omng_env.c", "if (r) return wr_end(w, OMNG_UENV_WR_FIT, r);", "(void)r;"),
    ("too_many_unbounded_step", "omng_env.c", "return wr_end(w, OMNG_UENV_WR_FIT, -E2BIG);", "return wr_end(w, OMNG_UENV_WR_OK, 0);"),
    ("noop_goes_on", "omng_env.c", "if (!memcmp(sim, cur, dlen) && !resync) return 0;", "(void)resync;"),
    ("resync_ignored", "omng_env.c", "bool resync = (e->flags & UENV_SYNC_COPIES) && e->redundant &&",
     "bool resync = false && e->redundant &&"),
    ("tripwire_off", "omng_env.c", "if (!nv || !str_eq(nv, eq + 1)) return wr_end(w, OMNG_UENV_WR_TRIPWIRE, -EIO);", "(void)nv;"),
    ("tripwire_checks_the_batch", "omng_env.c", "if (wr_in_batch(v, names, w)) continue;", "if (0 && wr_in_batch(v, names, w)) continue;"),
    ("mtd_guard_off", "omng_env.c", "\t\tif (g != OMNG_MTD_OK) {\n\t\t\tw->mtd_verdict = g;", "\t\tif (0) {\n\t\t\tw->mtd_verdict = g;"),
    ("mtd_switch_forced", "omng_env.c", "omng_mtd_guard_dev(d->path, d->is_chr, w->mtd_switch,", "omng_mtd_guard_dev(d->path, d->is_chr, true,"),
    ("same_ignored", "omng_env.c", "if (st && w->same && w->same(i, st, w->ctx, &val)) continue;", "if (st && 0) continue;"),
    ("same_value_dropped", "omng_env.c", "w->val[w->nb] = val; ", "w->val[w->nb] = values[i]; "),
    ("chg_always", "omng_env.c", "w->chg[k] = v[0] ? !pv || !str_eq(pv, v) : pv != NULL;", "w->chg[k] = true;"),
    ("unsafe_as_write", "omng_env.c", "r == -EPROTO ? OMNG_UENV_WR_UNSAFE : e->touched ? OMNG_UENV_WR_WRITE : OMNG_UENV_WR_REFUSED",
     "e->touched ? OMNG_UENV_WR_WRITE : OMNG_UENV_WR_REFUSED"),
    # W1368: the keep-MAC condition, uenv's untouched refusals, the outcome classification, the child guard (omng_env.h 7.)
    ("keep_mac_ignored", "omng_env.c", "if (keep && omng_env_is_mac(st)) {", "if (0 && omng_env_is_mac(st)) {"),
    ("keep_mac_always", "omng_env.c", "if (keep && omng_env_is_mac(st)) {", "if (keep) {"),
    ("untouched_as_failed", "omng_env.c", "e->touched ? OMNG_UENV_WR_WRITE : OMNG_UENV_WR_REFUSED", "OMNG_UENV_WR_WRITE"),
    ("every_refusal_failed", "omng_env.h", "return step == OMNG_UENV_WR_OK ? OMNG_UENV_OUT_OK : step == OMNG_UENV_WR_WRITE ?",
     "return step == OMNG_UENV_WR_OK ? OMNG_UENV_OUT_OK : step != OMNG_UENV_WR_OK ?"),
    ("child_guard_devices_skipped", "omng_env.c", "\t\tif (g != OMNG_MTD_OK) {\n\t\t\tif (path && cap) strlcpy",
     "\t\tif (0) {\n\t\t\tif (path && cap) strlcpy"),
    ("child_guard_switch_ignored", "omng_env.c", "\t\tif (!write_switch) return OMNG_MTD_SWITCH;\n\t\treturn exe_is_program",
     "\t\treturn exe_is_program"),
    ("child_guard_unreadable_allowed", "omng_env.c", "return exe_is_program(accept_deleted, &del) ? OMNG_MTD_OK : OMNG_MTD_EXE;",
     "return exe_is_program(accept_deleted, &del) ? OMNG_MTD_OK : OMNG_MTD_OK;"),
]


def build(cmd, d, out):
    p = subprocess.run(cmd.format(dir=d, out=out), shell=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return p.returncode == 0, p.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mips-build", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--mutants", action="store_true")
    a = ap.parse_args()
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/envwrite"):
        print("envwrite_test: refusing work dir %r (must end in /build/scratch/envwrite)" % work)
        return 2
    if os.path.lexists(work):
        shutil.rmtree(work)
    os.makedirs(work)
    srcd = os.path.join(work, "src")
    os.makedirs(srcd)
    for f in SRC:
        shutil.copy(os.path.join(HERE, f), srcd)
    prog = os.path.join(work, "envwrite_prog")
    ok, log = build(a.mips_build, srcd, prog)
    if not ok:
        print("envwrite_test: BROKEN PROBE: the build failed\n" + log)
        return 2
    fails = run_all(work, prog)
    if fails is None:
        return 2
    print("envwrite_test: %s" % ("all cases PASS" if not fails else "%d case(s) FAIL" % fails))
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
            print("mutant %-26s BROKEN PROBE: the text to replace occurs %d times in %s" % (mname, t.count(old), f))
            return 2
        open(p, "w").write(t.replace(old, new))
        mp = os.path.join(md, "envwrite_prog")
        ok, log = build(a.mips_build, md, mp)
        if not ok:
            print("mutant %-26s BROKEN PROBE: does not build\n%s" % (mname, log))
            return 2
        r = run_all(os.path.join(md, "w"), mp, quiet=True)
        if r is None:
            print("mutant %-26s CAUGHT (a positive control broke)" % mname)
        elif r:
            print("mutant %-26s CAUGHT (%d case(s) failed)" % (mname, r))
        else:
            print("mutant %-26s SURVIVED" % mname)
            survived += 1
    print("envwrite_test: %d mutants, %d survived" % (len(MUTANTS), survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
