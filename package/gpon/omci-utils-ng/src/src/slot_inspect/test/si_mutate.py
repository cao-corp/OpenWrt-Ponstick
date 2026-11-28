#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""si_mutate.py — every rule slot_inspect claims must be load-bearing: remove it, and a NAMED check of slot_inspect_test.py fails.

    si_mutate.py --top <omci-utils-ng> --work <dir> --mips-cc "<cc + STATICFL + includes + LDSTATIC>" --mips-lib <libng.a>
                 --mips-srcs "<the standalone program's sources>" --test-args "<slot_inspect_test.py args>" [--only name,name]

The host core is built by the Makefile's OWN rule for build/host/si_host (mutlib.compile_cmd: `make -n`'s compiler line); the
MIPS program, which no make rule builds since the applet joined omng, takes its source list from tool.mk's variables
(--mips-srcs: OMNG_SRC_slot_inspect + SI_CORE + omng_status.c) — every src/slot_inspect/*.c of either list compiled from the
mutated copy; no source list of its own (W1391, TASKS #792).

For each mutant: copy src/slot_inspect to <work>/<name>/src/slot_inspect, replace ONE needle (it must occur exactly once —
else BROKEN PROBE), rebuild the host core (kind "host") or the MIPS program (kind "mips", a standalone static build of
slot_inspect.c + the core), run slot_inspect_test.py's named group/fixtures on it, and require rc 1 with the named check
among the failures. A CONTROL (the unmutated copy, same builds, every group and fixture the mutants use) must pass first.
The fixtures are built once (by the control) and reused. rc 0 every mutant caught · 1 a mutant survived · 2 broken probe.
#512: after the fixtures, the control's groups and every mutant run in parallel through tools/test_slots.py (the machine-wide
pool); each run has a PRIVATE --work (a copy of fixtures.json, whose fixture paths are absolute and only READ), because a run writes its own
scratch files (<tag>.list, r_*.img) into --work. Lines are printed in the original order once every run has ended; a
BROKEN PROBE mutant stops the report at its place, as before.
"""
import argparse, os, re, shlex, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import test_slots                # noqa: E402  (#512: the machine-wide case pool)
import mutlib                    # noqa: E402  (W1391: make's compiler line for the host core)

# (name, file, needle, replacement, kind, group, tags, the check that must FAIL)
MUTANTS = [
    ("dcrc_ignored", "si_core.c", "s->uimg.dcrc_ok = crc == s->uimg.dcrc;", "s->uimg.dcrc_ok = true;",
     "host", "robust", "", "robust.bad_dcrc"),
    ("hcrc_ignored", "si_core.c", "if (crc32_ieee(0, z, 64) != hcrc) {", "if (0) {", "host", "robust", "", "robust.bad_hcrc"),
    ("er_lzma_skip", "si_erofs.c", "chunk = (u32)MIN(a - done, (u64)SI_OUT_CAP);\n\t\t\txb.out = NULL;",
     "chunk = (u32)MIN(a - done, (u64)SI_OUT_CAP);\n\t\t\txb.out = s->mem.out;", "host", "host", "ours", "host.ours.all_files"),
    ("sq_skip_blocks", "si_sqfs.c", "\t\tif (lo + want > off) {", "\t\tif (lo >= off) {", "host", "host", "stock2",
     "host.stock2.all_files"),
    ("no_deadline", "si_core.c", "if (s->io.now_ms && s->io.deadline_ms && s->io.now_ms() >= s->io.deadline_ms) {", "if (0) {",
     "host", "robust", "", "robust.timeout"),
    ("kernel_beyond_still_probed", "si_core.c", "if (!s->have_uimage || !s->uimg.fits) return -ENOENT;",
     "if (!s->have_uimage) return -ENOENT;", "host", "robust", "", "robust.absurd_kernel_size"),
    ("text_not_cut", "si_core.c", "\tif (n > room) {\n\t\tmemcpy(t->buf + t->len, p, room);",
     "\tif (0) {\n\t\tmemcpy(t->buf + t->len, p, room);", "host", "host", "sq_xz", "host.sq_xz.synth"),
    ("no_symlinks", "si_core.c", "if ((mode & SI_S_IFMT) == SI_S_IFLNK) {", "if (0) {", "host", "host", "sq_xz", "host.sq_xz.synth"),
    ("opkg_status_ignored", "si_pkg.c", "p->installed = (u32)(e - w) == 9u && memcmp(w, \"installed\", 9) == 0;",
     "p->installed = true;", "host", "host", "sq_xz", "host.sq_xz.synth"),
    ("apk_no_version", "si_pkg.c", "else if (l[0] == 'V' && l[1] == ':') p->version = keep(p, l + 2);", "else if (0) {}",
     "host", "host", "ours", "host.ours.packages"),
    ("sq_fragment_offset", "si_sqfs.c", "emit(sink, sctx, q->s->mem.out + i.fragoff, lo,", "emit(sink, sctx, q->s->mem.out, lo,",
     "host", "host", "stock2", "host.stock2.all_files"),
    ("sq_sparse_stale", "si_sqfs.c", "\t\t\t\tmemset(q->s->mem.out, 0, want);", "\t\t\t\t(void)0;",
     "host", "host", "sq_xz", "host.sq_xz.all_files"),
    ("sq_dir_start_block", "si_sqfs.c", "u64 ino = ((u64)start << 16) | si_le16(e);", "u64 ino = si_le16(e);",
     "host", "host", "stock2", "host.stock2.all_files"),
    ("sq_meta_uncompressed_bit", "si_sqfs.c", "if (hw & 0x8000u) {", "if (!(hw & 0x8000u)) {",
     "host", "host", "sq_plain", "host.sq_plain.all_files"),
    ("er_zero_padding", "si_erofs.c", "while (z < lim && s->mem.in[z] == 0) z++;", "(void)lim;",
     "host", "host", "ours", "host.ours.all_files"),
    ("er_fragment_offset", "si_erofs.c", "ifread(e, &e->packed, i->fragoff + a, b - a, sink, sctx);",
     "ifread(e, &e->packed, i->fragoff, b - a, sink, sctx);", "host", "host", "ours", "host.ours.all_files"),
    ("er_inline_tail", "si_erofs.c", "u64 last = nblk - (i->layout == L_FLAT_INLINE ? 1u : 0u);", "u64 last = nblk;",
     "host", "host", "er_plain", "host.er_plain.all_files"),
    ("er_compact_2b", "si_erofs.c", "if ((i->zadvise & ZA_COMPACTED_2B) && c4 < total)", "if (0)",
     "host", "host", "ours", "host.ours.all_files"),
    ("er_big_pcluster", "si_erofs.c", "map->plen = (u64)m->cblks << e->bbits;", "map->plen = (u64)1 << e->bbits;",
     "host", "host", "ours", "host.ours.all_files"),
    ("er_head_in_prev_extent", "si_erofs.c", "\t\t\tend = (m.lcn << lcb) | m.clusterofs;\n\t\t\tm.delta[0] = 1;",
     "\t\t\tend = (m.lcn << lcb) | m.clusterofs;", "host", "host", "ours", "host.ours.all_files"),
    ("er_ztail_position", "si_erofs.c", "if (findtail && ztail) i->fragoff = m.nextpackoff;",
     "if (findtail && ztail) i->fragoff = m.nextpackoff + 8u;", "host", "host", "er_tail", "host.er_tail.all_files"),
    ("er_dict_cap", "si_erofs.c", "if (e->dict > SI_MAX_DICT) {", "if (0) {", "host", "robust", "", "robust.erofs_super"),
    ("er_dir_last_name", "si_erofs.c", "nl = (u32)strnlen((const char *)c.buf + no, maxsize - no);",
     "nl = (u32)strnlen((const char *)c.buf + no, maxsize - no - 1u);", "host", "host", "ours", "host.ours.all_files"),
    # W840: slot_verify's whole-extent decode cache, checked through si_host --cache (host.<tag>.cached.all_files)
    ("er_cache_key", "si_erofs.c", "s->cache_valid && s->cache_pa == map->pa && s->cache_plen == map->plen &&",
     "s->cache_valid &&", "host", "host", "ours", "host.ours.cached.all_files"),
    ("er_cache_offset", "si_erofs.c", "int r = sink(sctx, s->mem.cache + k, n);", "int r = sink(sctx, s->mem.cache + k - a, n);",
     "host", "host", "ours", "host.ours.cached.all_files"),
    ("mips_open_rdwr", "slot_inspect.c", "open(devpath, O_RDONLY | O_CLOEXEC | O_LARGEFILE)",
     "open(devpath, O_RDWR | O_CLOEXEC | O_LARGEFILE)", "mips", "mips", "", "mips.readonly"),
    ("mips_timeout_ignored", "slot_inspect.c", "struct si_io io = { si_dev_pread, &d, 0, mono_ms, t0 + timeout_ms };",
     "struct si_io io = { si_dev_pread, &d, 0, mono_ms, 0 };", "mips", "mips", "", "mips.timeout"),
]

HOST_TARGET = "build/host/si_host"


def sh(cmd, cwd):
    return subprocess.run(cmd, cwd=cwd, shell=isinstance(cmd, str), capture_output=True, text=True)


def build(a, d, kind, log=None):
    """-> path of the built binary, or None (the build output is printed, or appended to log for the caller to print)"""
    src = os.path.join(d, "src", "slot_inspect")
    copied = lambda t: os.path.join(src, t[len("src/slot_inspect/"):]) if t.startswith("src/slot_inspect/") else t
    try:
        if kind == "host":
            out = os.path.join(d, "si_host")
            return mutlib.rebuild(a.top, a.host_base, HOST_TARGET,
                                  {t: copied(t) for t in a.host_base.split() if t.startswith("src/slot_inspect/") and
                                   t.endswith(".c")}, out)
        out = os.path.join(d, "slot_inspect")
        cmd = "%s -I%s -o %s %s %s" % (a.mips_cc, src, out, " ".join(copied(t) for t in a.mips_srcs.split()), a.mips_lib)
        p = sh(cmd, a.top)
        if p.returncode != 0:
            raise mutlib.Broken("%s" % (p.stdout + p.stderr)[-1500:])
        return out
    except mutlib.Broken as e:
        msg = "si_mutate: build failed (%s): %s" % (kind, str(e)[-1500:])
        if log is None:
            print(msg)
        else:
            log.append(msg)
        return None


def copy_tree(a, d):
    if os.path.isdir(d):
        shutil.rmtree(d)
    shutil.copytree(os.path.join(a.top, "src", "slot_inspect"), os.path.join(d, "src", "slot_inspect"),
                    ignore=shutil.ignore_patterns("__pycache__"))


def private_work(a, fixtures, name):
    """a run's own --work: the shared fixtures' stamp (absolute paths, read only), its scratch files kept apart"""
    w = os.path.join(a.work, "run." + name)
    if os.path.isdir(w):
        shutil.rmtree(w)
    os.makedirs(w)
    shutil.copy2(os.path.join(fixtures, "fixtures.json"), os.path.join(w, "fixtures.json"))
    return w


def run_test(a, host, mips, group, tags, fixtures, first=False):
    cmd = [sys.executable, os.path.join(a.top, "src", "slot_inspect", "test", "slot_inspect_test.py"), "--host", host,
           "--mips", mips, "--omng", os.path.join(a.top, "build", "mips", "omng"), "--work", fixtures, "--only", group,
           "--fuzz", "40"] + shlex.split(a.test_args)
    if tags:
        cmd += ["--tags", tags]
    if not first:
        cmd += ["--reuse-fixtures"]
    p = subprocess.run(cmd, cwd=a.top, capture_output=True, text=True, timeout=3600)
    fails = re.findall(r"^FAIL (\S+)", p.stdout, re.M)
    return p.returncode, fails, p.stdout[-800:] + p.stderr[-400:]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--mips-cc", required=True)
    ap.add_argument("--mips-lib", required=True)
    ap.add_argument("--mips-srcs", required=True)
    ap.add_argument("--test-args", required=True)
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    try:
        a.host_base = mutlib.compile_cmd(a.top, HOST_TARGET, "src/slot_inspect/si_core.c")
    except mutlib.Broken as e:
        print("si_mutate: BROKEN PROBE: %s" % e)
        return 2
    only = set(x for x in a.only.split(",") if x)
    muts = [m for m in MUTANTS if not only or m[0] in only]
    os.makedirs(a.work, exist_ok=True)
    fixtures = os.path.join(a.work, "fixtures")
    # the control: the unmutated copy, both builds, every group/fixture the mutants use
    ctl = os.path.join(a.work, "control")
    copy_tree(a, ctl)
    host0, mips0 = build(a, ctl, "host"), build(a, ctl, "mips")
    if not host0 or not mips0:
        print("si_mutate: BROKEN PROBE: the unmutated copy does not build")
        return 2
    groups = {}
    for m in muts:
        groups.setdefault(m[5], set()).update(t for t in m[6].split(",") if t)
    # the control's groups and the mutants: the fixtures are built ONCE (in <work>/fixtures) by the cheapest control group's
    # run; then every other control group and every mutant run at once, each with a private --work. The control is still
    # REPORTED first (sorted group order) and a failing control still ends the run with BROKEN PROBE before any mutant line
    # — the mutants' results are then discarded unread. The longest runs (the host control, the mutants on our/stock2's
    # whole rootfs) are submitted first so they do not end up last on the pool.
    glist = sorted(groups.items())

    def control(i, first=False):
        g, tags = glist[i]
        return run_test(a, host0, mips0, g, ",".join(sorted(tags)), fixtures if first else
                        private_work(a, fixtures, "control." + g), first)

    def mutant(m):
        """-> (status, line): status "broken" (stop the report), "caught" or "survived"; nothing is printed here"""
        name, fn, needle, rep, kind, group, tags, want = m
        d = os.path.join(a.work, name)
        copy_tree(a, d)
        path = os.path.join(d, "src", "slot_inspect", fn)
        text = open(path).read()
        if text.count(needle) != 1:
            return "broken", "si_mutate: BROKEN PROBE: mutant %s: needle occurs %d times in %s" % (name, text.count(needle), fn)
        open(path, "w").write(text.replace(needle, rep))
        log = []
        b = build(a, d, kind, log)
        if not b:
            return "survived", "\n".join(log + ["mutant %-28s does not build: counts as SURVIVED (a mutant must be a working "
                                                 "program)" % name])
        host, mips = (b, mips0) if kind == "host" else (host0, b)
        w = private_work(a, fixtures, name)
        rc, fails, tail = run_test(a, host, mips, group, tags, w)
        if rc == 1 and want in fails:
            line = "caught", "mutant %-28s caught by %s" % (name, want)
        else:
            line = "survived", "mutant %-28s SURVIVED (rc %d, want %s, failed: %s)\n%s" % (name, rc, want, fails, tail)
        shutil.rmtree(d, ignore_errors=True)
        shutil.rmtree(w, ignore_errors=True)
        return line

    ctl_res, mut_res = [None] * len(glist), [None] * len(muts)
    if glist:
        fb = next((i for i, (g, _) in enumerate(glist) if g == "robust"), 0)      # robust: the cheapest group
        ctl_res[fb] = control(fb, first=True)
        if ctl_res[fb][0] != 0:
            # the fixture builder failed: the original serial control (sorted order, the first group builds the fixtures),
            # so the report names the same group it always did
            for i, (g, tags) in enumerate(glist):
                rc, fails, tail = run_test(a, host0, mips0, g, ",".join(sorted(tags)), fixtures, i == 0)
                if rc != 0:
                    print("si_mutate: BROKEN PROBE: the control fails group %s (rc %d): %s\n%s" % (g, rc, fails, tail))
                    return 2
                print("control  %-8s %-40s passed" % (g, ",".join(sorted(tags)) or "(all)"))
            print("si_mutate: BROKEN PROBE: the control's robust group failed once and passed on its second run")
            return 2
        jobs = [("c", i) for i in range(len(glist)) if i != fb]
        cost = lambda m: 0 if m[4] == "host" and m[6].split(",")[0] in ("ours", "stock2") else 1
        jobs += [("m", i) for i in sorted(range(len(muts)), key=lambda i: cost(muts[i]))]
        jobs.sort(key=lambda j: 0 if j == ("c", next((i for i, (g, _) in enumerate(glist) if g == "host"), -1)) else 1)
        for (k, i), r in zip(jobs, test_slots.pmap(lambda j: control(j[1]) if j[0] == "c" else mutant(muts[j[1]]), jobs,
                                                     rss_mb=700, label="si_mut")):
            (ctl_res if k == "c" else mut_res)[i] = r
    for (g, tags), (rc, fails, tail) in zip(glist, ctl_res):
        if rc != 0:
            print("si_mutate: BROKEN PROBE: the control fails group %s (rc %d): %s\n%s" % (g, rc, fails, tail))
            return 2
        print("control  %-8s %-40s passed" % (g, ",".join(sorted(tags)) or "(all)"))
    survived = 0
    for status, line in mut_res:
        print(line)
        if status == "broken":
            return 2
        survived += status == "survived"
    print("si_mutate: %d/%d mutants caught" % (len(muts) - survived, len(muts)))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
