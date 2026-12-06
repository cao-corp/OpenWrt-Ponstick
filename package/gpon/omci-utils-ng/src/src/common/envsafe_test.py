#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""envsafe_test.py — the env-safety layer (src/common/omng_envsafe.h + omng_env.c omng_uenv_setvars / omng_env_boot_check) on
the MIPS build, end to end, on FILE-backed redundant envs in a user-namespace chroot (qemu via binfmt), 2026-10-17.

WHY: a non-Huawei Falcon stick came back on its old firmware after one boot of ours. Our writers must never write an env
U-Boot does not boot from (DISAGREE), one laid out elsewhere than /etc/fw_env.config says (GEOMETRY), or one nobody can read
(UNREADABLE: uboot-envtools would write its DEFAULT env there). Each case builds an env file, runs envsafe_prog once, and
asserts the OUTCOME on the file and on what U-Boot 2011.12 would boot (its selection rule, modelled here independently:
both CRCs good -> copy 0 only for flags (1,0), else copy 1; one good -> that one):
  · refused  = rc -71 (-EPROTO), the file byte-identical
  · written  = rc 0 written=1, U-Boot's copy now holds exactly the batch's effect on the copy it booted before
  · noop     = rc 0 written=0, the file byte-identical
  · check    = the boot check's verdict, the flag file present with that verdict (absent when ok; a stale one removed)
then the REAL dumps (positive controls, verdict only — no value is printed): the spare's mtd1 must read ok at 0x40000, and
a pretend base of 0x50000 must read geometry.
ONE COPY (W1434 part ZB): a T&W board's env (port_scoping/scripts/pmg3000_sim.py's unit env: ONE 64 KiB copy, a 4-byte CRC,
env_offs=0x60000) under a one-line /etc/fw_env.config is read and written like the pair: a write lands (rc 0 written=1),
and the file, read back with pmg3000_sim's own parser, has a good CRC, still has no flag byte, holds the batch's change and
every other variable byte for byte; a delete likewise; the boot check reads ok; an unchanged batch is a silent noop; its
env_offs against the wrong pretend base still reads geometry (refused, nothing written).
PREINIT: omng_uenv_preinit_cfg on every /proc/mtd form of env_copies_vectors.json (no /etc/fw_env.config): the copies the
file it writes names (none = no file, a stale one removed) — the rule uboot-envtools files/lantiq applies in shell
(fwenv_safety_check.py runs that one over the same vectors); /etc/fw_env.config present -> NULL.
Then each MUTANT of the layer (a copy with one check removed) must fail a case.

  envsafe_test.py --mips-build "<cc cmd with {dir} {out}>" --work <.../build/scratch/envsafe> [--dump FILE ...] [--mutants]
rc 0 all PASS · 1 a case FAILED (or a mutant survived) · 2 BROKEN PROBE (the program did not run; a positive control wrote
nothing; a dump missing; pmg3000_sim.py or the vectors missing)
"""
import argparse, json, os, re, shutil, struct, subprocess, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
from image_box import run_root  # noqa: E402  (W929: THE image box)

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
VECTORS = os.path.join(HERE, "env_copies_vectors.json")
SIM_DIR = os.path.realpath(os.path.join(HERE, "..", "..", "..", "port_scoping", "scripts"))   # pmg3000_sim.py (W1305)
CFG_PAIR = "/dev/envfile 0x0 0x10000 0x10000\n/dev/envfile 0x40000 0x10000 0x10000\n"
CFG_ONE = "/dev/envfile 0x0 0x10000 0x10000\n"
SRC = ["envsafe_prog.c", "omng_env.c", "omng_env.h", "omng_envsafe.h", "omng_envguard.h", "omng_paths.h"]
ES = 0x10000
FLAG = "/var/run/omci-ng/uboot_env_unsafe"
EPROTO = -71
NEW = "bootcmd=run flash_flash\0committed_image=1\0image0_is_valid=1\0image1_is_valid=1\0goi_config=FAKE\0rebootcause=3\0"
OLD = NEW.replace("committed_image=1", "committed_image=0")
OFFS = "env_offs=0x40000\0env_offs_redund=0x80000\0"


def image(vars_, flag, bad=False):
    data = (vars_ + "\0").encode().ljust(ES - 5, b"\0")
    crc = zlib.crc32(data) & 0xffffffff
    if bad:
        crc ^= 1
    return struct.pack(">I", crc) + bytes([flag]) + data


def envfile(c0, c1):
    img = bytearray(b"\xff" * 0x80000)
    if c0 is not None:
        img[0:ES] = c0
    if c1 is not None:
        img[0x40000:0x40000 + ES] = c1
    return bytes(img)


def kv(copy):
    out = {}
    for e in copy[5:].split(b"\0\0")[0].split(b"\0"):
        k, _, v = e.decode("latin1").partition("=")
        if k:
            out[k] = v
    return out


def uboot_copy(raw):
    """U-Boot 2011.12's selection (independent model): (index, vars) or (None, None)"""
    c = [raw[0:ES], raw[0x40000:0x40000 + ES]]
    ok = [struct.unpack(">I", x[:4])[0] == zlib.crc32(x[5:]) & 0xffffffff for x in c]
    if not any(ok):
        return None, None
    if ok[0] != ok[1]:
        i = 0 if ok[0] else 1
    else:
        i = 0 if (c[0][4] == 1 and c[1][4] == 0) else 1
    return i, kv(c[i])


# name, copy0, copy1, file base (hex str or None), request ("check" | [(name, value)...]), expectation
def cases():
    yield ("canonical_10_write", image(NEW + OFFS, 1), image(OLD + OFFS, 0), "40000", [("rebootcause", "0")], "written")
    yield ("canonical_01_write", image(OLD + OFFS, 0), image(NEW + OFFS, 1), "40000", [("rebootcause", "0")], "written")
    yield ("canonical_noop", image(NEW + OFFS, 1), image(OLD + OFFS, 0), "40000", [("rebootcause", "3")], "noop")
    yield ("canonical_check", image(NEW + OFFS, 1), image(OLD + OFFS, 0), "40000", "check", "ok")
    yield ("copy1_erased_write", image(NEW + OFFS, 1), None, "40000", [("rebootcause", "0")], "written")
    # the tester shape: another tool's counter-style flags, U-Boot boots copy 1 (the newer, committed_image=1) while
    # fw_env/uenv pick copy 0 (the older, committed_image=0)
    for f0, f1 in ((2, 3), (1, 1), (0, 0), (0xff, 0)):
        yield ("disagree_%d_%d_write" % (f0, f1), image(OLD + OFFS, f0), image(NEW + OFFS, f1), "40000",
               [("rebootcause", "0")], "refused")
    yield ("disagree_check", image(OLD + OFFS, 2), image(NEW + OFFS, 3), "40000", "check", "disagree")
    yield ("disagree_noop_silent", image(OLD + OFFS, 2), image(NEW + OFFS, 3), "40000", [("rebootcause", "3")], "noop")
    yield ("same_data_11_write", image(NEW + OFFS, 1), image(NEW + OFFS, 1), "40000", [("rebootcause", "0")], "written")
    yield ("geometry_redund_write", image(NEW + "env_offs=0x40000\0env_offs_redund=0x60000\0", 1),
           image(OLD + OFFS, 0), "40000", [("rebootcause", "0")], "refused")
    yield ("geometry_offs_check", image(NEW + "env_offs=0x20000\0env_offs_redund=0x80000\0", 1), None, "40000", "check",
           "geometry")
    yield ("geometry_single_uboot", image(NEW + "env_offs=0x40000\0", 1), None, "40000", [("rebootcause", "0")], "refused")
    yield ("no_base_known_write", image(NEW + "env_offs=0x40000\0env_offs_redund=0x60000\0", 1), None, None,
           [("rebootcause", "0")], "written")       # a regular file without the hook: offsets unknown, CRC is the proof
    yield ("unreadable_check", image(NEW + OFFS, 1, bad=True), image(OLD + OFFS, 0, bad=True), "40000", "check",
           "unreadable")
    yield ("unreadable_write", image(NEW + OFFS, 1, bad=True), None, "40000", [("rebootcause", "0")], "open_fails")
    yield ("no_offs_write", image(NEW, 1), image(OLD, 0), "40000", [("rebootcause", "0")], "written")


def build_root(R, prog, raw, cfg=CFG_PAIR):
    if os.path.lexists(R):
        shutil.rmtree(R)
    for d in ("etc", "dev", "proc", "tmp", "var/lock", "var/run/omci-ng", "bin"):
        os.makedirs(os.path.join(R, d))
    open(os.path.join(R, "dev/null"), "w").close()
    if cfg is not None:
        open(os.path.join(R, "etc/fw_env.config"), "w").write(cfg)
    open(os.path.join(R, "dev/envfile"), "wb").write(raw)
    shutil.copy(prog, os.path.join(R, "bin/prog"))
    os.chmod(os.path.join(R, "bin/prog"), 0o755)


def run_prog(R, args, base):
    env = {k: v for k, v in os.environ.items() if k != "OMNG_ENVSAFE_FILE_BASE"}
    if base:
        env["OMNG_ENVSAFE_FILE_BASE"] = base
    p = run_root(R, ["/bin/prog"] + args, env=env, host_devs=())
    return p.stdout.strip()


def one_case(work, prog, name, c0, c1, base, req, want, quiet=False):
    """-> (ok, text) or (None, text) for a broken probe"""
    R = os.path.join(work, "root")
    raw0 = envfile(c0, c1)
    build_root(R, prog, raw0)
    flagp = os.path.join(R, FLAG.lstrip("/"))
    if req == "check" and want == "ok":
        open(flagp, "w").write("stale\n")            # a stale flag from an earlier boot must be removed
    out = run_prog(R, ["check"] if req == "check" else ["set"] + ["%s=%s" % kv_ for kv_ in req], base)
    raw1 = open(os.path.join(R, "dev/envfile"), "rb").read()
    why = []
    if req == "check":
        m = re.match(r"verdict=(\w+)$", out)
        if not m:
            return None, "no verdict line: %r" % out
        if m.group(1) != want:
            why.append("verdict %s, want %s" % (m.group(1), want))
        has = os.path.exists(flagp)
        if want == "ok" and has:
            why.append("flag file present after ok")
        if want != "ok" and (not has or not open(flagp).read().startswith(want + ": ")):
            why.append("flag file missing or not '%s: …'" % want)
        if raw1 != raw0:
            why.append("the check WROTE the env")
        return not why, "; ".join(why)
    m = re.match(r"rc=(-?\d+) written=([01]) why=(.*)$", out)
    if not m:
        return None, "no rc line: %r" % out
    rc, wr = int(m.group(1)), m.group(2) == "1"
    ub0, before = uboot_copy(raw0)
    ub1, after = uboot_copy(raw1)
    if want == "refused":
        if rc != EPROTO or wr:
            why.append("rc %d written %d (want %d, refused)" % (rc, wr, EPROTO))
        if raw1 != raw0:
            why.append("the env file changed")
    elif want in ("noop", "open_fails"):
        if (want == "noop" and (rc != 0 or wr)) or (want == "open_fails" and rc >= 0):
            why.append("rc %d written %d (want %s)" % (rc, wr, want))
        if raw1 != raw0:
            why.append("the env file changed")
    else:                                            # written: U-Boot's env = its old env + the batch
        exp = dict(before or {})
        for k, v in req:
            if v:
                exp[k] = v
            else:
                exp.pop(k, None)
        if rc != 0 or not wr:
            why.append("rc %d written %d (want 0, written)" % (rc, wr))
        if after != exp:
            why.append("U-Boot now boots %s, want %s" % (
                sorted(k for k in set(exp) | set(after or {}) if exp.get(k) != (after or {}).get(k)), "its old env + the batch"))
        if raw1 == raw0:
            return None, "positive control wrote nothing"
    # whatever happened, what U-Boot boots must not have moved to the OTHER content
    if before is not None and after is not None and before.get("committed_image") != after.get("committed_image"):
        why.append("U-Boot's committed_image moved %s -> %s" % (before.get("committed_image"), after.get("committed_image")))
    return not why, "; ".join(why)


def tw_sim():
    """pmg3000_sim (W1305: the simulated PMG3000-D20B — its unit env is ONE 64 KiB copy, CRC32 + data, env_offs=0x60000), or None"""
    if not os.path.isfile(os.path.join(SIM_DIR, "pmg3000_sim.py")):
        return None
    sys.path.insert(0, SIM_DIR)
    import pmg3000_sim                               # noqa: E402
    return pmg3000_sim


# name, file base, request ("check" | [(name, value)...]), expectation ("written" | "refused" | "noop" | "check:<verdict>")
ONE_COPY = [
    ("onecopy_write", "60000", [("rebootcause", "0")], "written"),
    ("onecopy_two_and_delete", "60000", [("rebootcause", "1"), ("active_image", "")], "written"),
    ("onecopy_unknown_base", None, [("rebootcause", "0")], "written"),
    ("onecopy_noop_silent", "60000", [("active_image", "B")], "noop"),
    ("onecopy_check", "60000", "check", "check:ok"),
    ("onecopy_geometry", "40000", "check", "check:geometry"),
    ("onecopy_geometry_write", "40000", [("rebootcause", "0")], "refused"),
]


def one_copy_case(work, prog, sim, name, base, req, want):
    """-> (ok, text) or (None, text) for a broken probe"""
    R = os.path.join(work, "root")
    pairs0 = sim.unit_env()
    raw0 = sim.env_bytes(pairs0)
    build_root(R, prog, raw0, CFG_ONE)
    flagp = os.path.join(R, FLAG.lstrip("/"))
    if req == "check" and want == "check:ok":
        open(flagp, "w").write("stale\n")            # a stale flag from an earlier boot must be removed
    out = run_prog(R, ["check"] if req == "check" else ["set"] + ["%s=%s" % kv_ for kv_ in req], base)
    raw1 = open(os.path.join(R, "dev/envfile"), "rb").read()
    why = []
    if want.startswith("check:"):
        v = want.split(":", 1)[1]
        m = re.match(r"verdict=(\w+)$", out)
        if not m:
            return None, "no verdict line: %r" % out
        if m.group(1) != v:
            why.append("verdict %s, want %s" % (m.group(1), v))
        has = os.path.exists(flagp)
        if v == "ok" and has:
            why.append("flag file present after ok")
        if v != "ok" and (not has or not open(flagp).read().startswith(v + ": ")):
            why.append("flag file missing or not '%s: …'" % v)
        if raw1 != raw0:
            why.append("the check WROTE the env")
        return not why, "; ".join(why)
    m = re.match(r"rc=(-?\d+) written=([01]) why=(.*)$", out)
    if not m:
        return None, "no rc line: %r" % out
    rc, wr, txt = int(m.group(1)), m.group(2) == "1", m.group(3)
    if want in ("refused", "noop"):
        if want == "refused" and (rc != EPROTO or wr):
            why.append("rc %d written %d (want %d, refused)" % (rc, wr, EPROTO))
        if want == "noop" and (rc != 0 or wr or txt):
            why.append("rc %d written %d why %r (want a silent noop)" % (rc, wr, txt))
        if raw1 != raw0:
            why.append("the env file changed")
        return not why, "; ".join(why)
    # written: read back with the SIMULATOR's parser (its own model of T&W's format: CRC32 over bytes 4.., no flag byte)
    exp = dict(pairs0)
    for k, v in req:
        if v:
            exp[k] = v
        else:
            exp.pop(k, None)
    ok, pairs1 = sim.env_parse(raw1)
    if rc != 0 or not wr:
        why.append("rc %d written %d why %r (want 0, written)" % (rc, wr, txt))
    if len(raw1) != len(raw0):
        why.append("the file is %d bytes, was %d" % (len(raw1), len(raw0)))
    if not ok:
        why.append("the written copy's CRC (bytes 4.., no flag byte) is wrong")
    elif dict(pairs1) != exp:
        why.append("variables differ from the old env + the batch: %s" % sorted(
            k for k in set(exp) | set(dict(pairs1)) if exp.get(k) != dict(pairs1).get(k)))
    if raw1 == raw0:
        return None, "positive control wrote nothing"
    return not why, "; ".join(why)


def preinit_cfg_copies(text):
    """the copies a written config names: [[dev, offset]...]; every line must be <dev> <off> 0x10000 0x10000"""
    out = []
    for l in text.splitlines():
        f = l.split()
        if len(f) != 4 or f[2:] != ["0x10000", "0x10000"]:
            return None
        out.append(f[:2])
    return out


def preinit_cases(work, prog):
    """-> [(name, ok, text)] or None (broken probe)"""
    try:
        vec = json.load(open(VECTORS))["vectors"]
    except (OSError, ValueError, KeyError):
        return None
    res = []
    for v in vec:
        R = os.path.join(work, "root")
        build_root(R, prog, b"", None)
        open(os.path.join(R, "proc/mtd"), "w").write(v["proc_mtd"])
        tmpc = os.path.join(R, "tmp/pre.cfg")
        open(tmpc, "w").write("stale\n")             # a config left by an earlier run must not stand for this unit's
        out = run_prog(R, ["preinit", "/tmp/pre.cfg"], None)
        if out != "cfg=/tmp/pre.cfg":
            return None
        got = preinit_cfg_copies(open(tmpc).read()) if os.path.exists(tmpc) else []
        res.append(("preinit_" + v["name"], got == v["copies"], "" if got == v["copies"] else "names %r, want %r" % (got, v["copies"])))
    R = os.path.join(work, "root")
    build_root(R, prog, b"", CFG_PAIR)
    open(os.path.join(R, "proc/mtd"), "w").write(vec[0]["proc_mtd"])
    out = run_prog(R, ["preinit", "/tmp/pre.cfg"], None)
    res.append(("preinit_config_present", out == "cfg=none" and not os.path.exists(os.path.join(R, "tmp/pre.cfg")), out))
    return res


def run_all(work, prog, dumps, quiet=False):
    fails = 0
    for name, c0, c1, base, req, want in cases():
        ok, txt = one_case(work, prog, name, c0, c1, base, req, want)
        if ok is None:
            if not quiet:
                print("%-26s BROKEN PROBE: %s" % (name, txt))
            return None
        fails += not ok
        if not quiet:
            print("%-26s %s %s" % (name, "PASS" if ok else "FAIL", txt))
    tw = tw_sim()
    if tw is None:
        if not quiet:
            print("one copy: BROKEN PROBE: no %s/pmg3000_sim.py" % SIM_DIR)
        return None
    for name, base, req, want in ONE_COPY:
        ok, txt = one_copy_case(work, prog, tw, name, base, req, want)
        if ok is None:
            if not quiet:
                print("%-26s BROKEN PROBE: %s" % (name, txt))
            return None
        fails += not ok
        if not quiet:
            print("%-26s %s %s" % (name, "PASS" if ok else "FAIL", txt))
    pre = preinit_cases(work, prog)
    if pre is None:
        if not quiet:
            print("preinit: BROKEN PROBE (no vectors %s, or the program gave no cfg= line)" % VECTORS)
        return None
    for name, ok, txt in pre:
        fails += not ok
        if not quiet:
            print("%-26s %s %s" % (name, "PASS" if ok else "FAIL", txt))
    for d in dumps:
        raw = open(d, "rb").read()
        if len(raw) < 0x50000:
            if not quiet:
                print("dump %s: BROKEN PROBE (short)" % d)
            return None
        for base, want in (("40000", "ok"), ("50000", "geometry")):
            ok, txt = one_case(work, prog, "dump", raw[0:ES], raw[0x40000:0x40000 + ES], base, "check", want)
            if ok is None:
                return None
            fails += not ok
            if not quiet:
                print("%-26s %s %s" % ("dump@%s %s" % (base, os.path.basename(d)), "PASS" if ok else "FAIL", txt))
    return fails


# each removes ONE check; the list names the file and the exact text replaced
MUTANTS = [
    ("no_disagree", "omng_envsafe.h", "ub >= 0 && ub != fw_sel", "0"),
    ("no_geo_copy1", "omng_envsafe.h", "geo[1].known && geo[1].abs != o1", "0"),
    ("no_geo_copy0", "omng_envsafe.h", "geo[0].known && geo[0].abs != o0", "0"),
    ("no_single_uboot_rule", "omng_envsafe.h", "if (red && p0 && !p1) {", "if (0) {"),
    ("setvars_skips_check", "omng_env.c", "if (v != OMNG_ENVSAFE_OK) {\n\t\tif (why && cap)", "if (v < 0) {\n\t\tif (why && cap)"),
    ("bootcheck_no_flag", "omng_env.c", "if (v == OMNG_ENVSAFE_OK) {\n\t\tunlink(f);", "if (1) {\n\t\tunlink(f);"),
    ("noop_refused", "omng_env.c", "if (!any && !(e->flags & UENV_SYNC_COPIES)) return 0;", ""),
    ("file_base_ignored", "omng_env.c", "g->abs = base + (u64)d->offset;\n\t\tg->known = true;\n\t}\n#endif",
     "g->abs = base + (u64)d->offset;\n\t\tg->known = false;\n\t}\n#endif"),
    ("preinit_always_pair", "omng_env.c", "u32 copies = at >= 0 ? omng_envsafe_copies(r[at].size) : 0;",
     "u32 copies = at >= 0 ? 2 : 0;"),
    ("pair_rule_too_early", "omng_envsafe.h", "size >= OMNG_ENVSAFE_COPY1_OFF + OMNG_ENVSAFE_COPY_SIZE ? 2",
     "size >= OMNG_ENVSAFE_COPY1_OFF ? 2"),
    ("preinit_stale_kept", "omng_env.c", "\tif (!copies) {\n\t\tunlink(tmpcfg);", "\tif (!copies) {\n\t\t(void)0;"),
]


def build(cmd, d, out):
    p = subprocess.run(cmd.format(dir=d, out=out), shell=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return p.returncode == 0, p.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mips-build", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--dump", action="append", default=[])
    ap.add_argument("--mutants", action="store_true")
    a = ap.parse_args()
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/envsafe"):
        print("envsafe_test: refusing work dir %r (must end in /build/scratch/envsafe)" % work)
        return 2
    for d in a.dump:
        if not os.path.isfile(d):
            print("envsafe_test: BROKEN PROBE: dump %s missing" % d)
            return 2
    if os.path.lexists(work):
        shutil.rmtree(work)
    os.makedirs(work)
    srcd = os.path.join(work, "src")
    os.makedirs(srcd)
    for f in SRC:
        shutil.copy(os.path.join(HERE, f), srcd)
    prog = os.path.join(work, "envsafe_prog")
    ok, log = build(a.mips_build, srcd, prog)
    if not ok:
        print("envsafe_test: BROKEN PROBE: the build failed\n" + log)
        return 2
    fails = run_all(work, prog, a.dump)
    if fails is None:
        return 2
    print("envsafe_test: %s" % ("all cases PASS" if not fails else "%d case(s) FAIL" % fails))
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
            print("mutant %-22s BROKEN PROBE: the text to replace occurs %d times in %s" % (mname, t.count(old), f))
            return 2
        open(p, "w").write(t.replace(old, new))
        mp = os.path.join(md, "envsafe_prog")
        ok, log = build(a.mips_build, md, mp)
        if not ok:
            print("mutant %-22s BROKEN PROBE: does not build\n%s" % (mname, log))
            return 2
        r = run_all(os.path.join(md, "w"), mp, a.dump, quiet=True)
        if r is None:
            print("mutant %-22s CAUGHT (a positive control broke)" % mname)
        elif r:
            print("mutant %-22s CAUGHT (%d case(s) failed)" % (mname, r))
        else:
            print("mutant %-22s SURVIVED" % mname)
            survived += 1
    print("envsafe_test: %d mutants, %d survived" % (len(MUTANTS), survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
