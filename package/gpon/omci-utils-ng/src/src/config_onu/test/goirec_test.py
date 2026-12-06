#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""goirec_test.py --gr GR_HOST --gd GD_HOST --defaults GOI_DEFAULTS --sim DIR --work DIR [--real FILE…]
                  [--mutants --src DIR --hostcc CC --hostfl FLAGS --pure "FILES"]
— the calibration RECORD block (src/config_onu/co_goirec.c, W1434 ZA) against the simulator's reference
(port_scoping/scripts/pmg3000_sim.py goi_files / goi_normal: the reference of W1305's on-module converter).

  shapes      synthetic records (pmg3000_sim.egis_tar / egis_block: the member names and order of a real unit's archive, its
              directory entries, fake values) in every layout: goi_config in the `uci export` form, the vendor's commented
              template (double-quoted values with comments, bare values, CR line ends), with and without the archive's own
              APD table, several seeds — the C path's five files == pmg3000_sim.goi_files byte for byte, in its order, with
              the env path's modes; then gd_host --record (the document goi_decode prints for such a board): source
              "record", calibrated, no error.
  refusals    each extracts NOTHING (no file) and names its reason: the record's CRC (a damaged byte; an erased block), the
              boot loader's rewrite of an erased block (egis_reinit: defaults, no archive), a store of length 0 / past the
              block, the archive's own CRC (a damaged archive the boot loader then re-CRC'd), a gzip that does not unpack,
              a tar with a link, a member missing (the reference fails too), a goi_config line of an unknown kind (the
              reference refuses too), the declared differences (no Tref / VAPD_bd_ref: the reference writes "; "; a table
              over 16 KiB), a block of the wrong size; and the boot loader's rewrite of a block whose archive survived
              (egis_reinit after a damaged parameter byte): the archive is taken, == the reference.
  normal      co_goirec_normal (gr_host --normal) == pmg3000_sim.goi_normal on a generated corpus (seeded: every line kind,
              quote and comment form, blanks of the latin-1 set the reference strips) and on hand-written edge lines: both
              convert to the same bytes or both refuse.
  --real F…   private records (a whole 8 MiB flash dump: its last 64 KiB; or a 64 KiB SECTION_EGIS dump): the C path's files
              == the reference's, gd_host: calibrated, no error. Prints verdicts and FILE NAMES only — nothing of a record's
              content; the work copies are removed at once. No file means nothing measured: it says SKIP.
  --mutants   each defect below in a copy of co_goirec.c / co_goi.c, gr_host rebuilt from it, the cases above (no --real)
              must FAIL; the unmutated copy built the same way must PASS (the control).
rc 0 all passed · 1 a check failed / a mutant survived · 2 BROKEN (a binary or the simulator missing)."""
import argparse, gzip, io, json, os, random, re, shutil, struct, subprocess, sys, tarfile, zlib

FMT = ("65536", "8192", "8328", "egis")
MODES = {"etc/optic/goi_table_laser_ref_base.csv": 0o644, "etc/optic/goi_table_laser_ref.csv": 0o644,
         "etc/optic/goi_table_vapd_bd.csv": 0o644, "etc/optic/goi_age": 0o755, "etc/config/goi_config": 0o755}


class Broken(Exception):
    pass


def crc(b):
    return zlib.crc32(b) & 0xffffffff


class T:
    def __init__(self, a, gr, S, quiet=False):
        self.a, self.gr, self.S, self.quiet = a, gr, S, quiet
        self.fails, self.n = [], 0
        self.k = 0

    def ok(self, name, cond, detail=""):
        self.n += 1
        if not self.quiet:
            print("  %-4s %s%s" % ("ok" if cond else "FAIL", name, "" if cond or not detail else " — " + str(detail)[:300]))
        if not cond:
            self.fails.append(name)

    def tmp(self):
        self.k += 1
        d = os.path.join(self.a.work, "c%d" % self.k)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        return d

    def extract(self, block):
        d = self.tmp()
        try:
            open(os.path.join(d, "rec"), "wb").write(block)
            p = subprocess.run([self.gr, "--extract", os.path.join(d, "rec")] + list(FMT) + [os.path.join(d, "out")],
                               capture_output=True, text=True, timeout=60)
            if p.returncode:
                return {"rc": "crash %d" % p.returncode, "why": p.stderr[-200:], "files": []}, {}, False
            j = json.loads(p.stdout)
            got = {f: open(os.path.join(d, "out", f), "rb").read() for f, _, _ in j["files"]}
            out_exists = os.path.exists(os.path.join(d, "out"))
            j["order"] = [f for f, _, _ in j["files"]]
            j["modes"] = {f: m for f, _, m in j["files"]}
            return j, got, out_exists
        finally:
            shutil.rmtree(d, ignore_errors=True)

    def normal(self, text):
        d = self.tmp()
        try:
            open(os.path.join(d, "in"), "wb").write(text)
            p = subprocess.run([self.gr, "--normal", os.path.join(d, "in"), os.path.join(d, "out")], capture_output=True,
                               text=True, timeout=60)
            if p.returncode:
                return "crash %d" % p.returncode, None
            j = json.loads(p.stdout)
            return j["rc"], open(os.path.join(d, "out"), "rb").read() if j["rc"] == 0 else None
        finally:
            shutil.rmtree(d, ignore_errors=True)

    def doc(self, block):
        d = self.tmp()
        try:
            open(os.path.join(d, "rec"), "wb").write(block)
            p = subprocess.run([self.a.gd, "--record", os.path.join(d, "rec")] + list(FMT) + ["--defaults", self.a.defaults],
                               capture_output=True, text=True, timeout=60)
            return json.loads(p.stdout) if p.returncode == 0 else None
        finally:
            shutil.rmtree(d, ignore_errors=True)


# ------------------------------------------------------------------------------------------------ the synthetic records
def retar(S, tgz, edit):
    """the archive with edit(name, data) -> bytes | None (dropped) applied to each regular member"""
    tf = tarfile.open(fileobj=io.BytesIO(gzip.decompress(tgz)))
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w", format=tarfile.GNU_FORMAT) as tw:
        for ti in tf.getmembers():
            data = tf.extractfile(ti).read() if ti.isfile() else None
            if ti.isfile():
                data = edit(ti.name, data)
                if data is None:
                    continue
                ti.size = len(data)
            tw.addfile(ti, io.BytesIO(data) if data is not None else None)
    return gzip.compress(out.getvalue(), mtime=0)


def template_of(cfg):
    """the vendor's commented template form of a `uci export` goi_config (pmg3000_convert_test.py's construction, plus CR ends)"""
    t = "# FALCON GOI configuration values\r\n# -- this is an example --\n\n"
    for ln in cfg.split("\n"):
        m = re.match(r"config goi '(\w+)'", ln)
        if m:
            t += "config goi %s      # a comment #\r\n" % m.group(1)
            continue
        m = re.match(r"\toption (\w+) '(.*)'", ln)
        if m:
            k, v = m.groups()
            t += ("\toption %-36s %s\n" % (k, v) if k.endswith("_delay") or k.startswith("Tci") else
                  "\toption %-30s \"%s\" # [K] a comment\n" % (k, v))
            continue
        t += ln + "\n"
    return t


def shapes(S):
    out = []
    for seed in (0, 1, 5):
        cfg = S.fake_goi_config(seed).decode()
        out.append(("uci export form, seed %d" % seed, S.egis_tar(seed)))
        out.append(("commented template, seed %d" % seed,
                    retar(S, S.egis_tar(seed), lambda n, d: template_of(cfg).encode() if n == "egis/config/goi_config" else d)))
        out.append(("own APD table, seed %d" % seed, S.egis_tar(seed, with_vapd=True)))
    cfg = S.fake_goi_config(2).decode()
    out.append(("commented template with its own APD table",
                retar(S, S.egis_tar(2, with_vapd=True), lambda n, d: template_of(cfg).encode() if n == "egis/config/goi_config" else d)))
    return out


def with_store(S, block, flen=None, fcrc=None):
    b = bytearray(block)
    c, n = struct.unpack_from(">II", b, 0x2000)
    struct.pack_into(">II", b, 0x2000, c if fcrc is None else fcrc, n if flen is None else flen)
    struct.pack_into(">I", b, 0, crc(bytes(b[4:])))
    return bytes(b)


def store_file(S, file_bytes, seed=0):
    """a valid record whose store holds file_bytes (CRCs right), whatever they are"""
    return S.egis_block(file_bytes, seed)


def run_cases(t):
    S = t.S
    # ---- shapes
    for name, tgz in shapes(S):
        blk = S.egis_block(tgz)
        j, got, _ = t.extract(blk)
        want = S.goi_files(tgz)
        t.ok("shapes: %s: the five files == the reference" % name, j["rc"] == 0 and got == want and j["order"] == list(S.GOI_MEMBERS),
             (j["rc"], j.get("why"), sorted(n for n in want if got.get(n) != want[n])))
        t.ok("shapes: %s: the env path's modes" % name, j.get("modes") == MODES if j["rc"] == 0 else False, j.get("modes"))
        has_vapd = "egis/optic/goi_table_vapd_bd.csv" in tarfile.open(fileobj=io.BytesIO(gzip.decompress(tgz))).getnames()
        t.ok("shapes: %s: the APD table %s" % (name, "the archive's own" if has_vapd else "built from Tref / VAPD_bd_ref"),
             j.get("vapd_built") == (0 if has_vapd else 1), j.get("vapd_built"))
    for name, tgz in shapes(S)[:2]:
        d = t.doc(S.egis_block(tgz))
        t.ok("decode: %s: goi_decode's document reads the record: calibrated, no error" % name,
             d is not None and d["source"]["kind"] == "record" and d["calibration"]["calibrated"] and d["errors"] == []
             and [m["name"] for m in d["source"]["members"]] == list(S.GOI_MEMBERS),
             d and (d["source"], d["calibration"].get("calibrated"), d["errors"]))
    # ---- refusals
    tgz = S.egis_tar(3)
    good = S.egis_block(tgz)

    def refused(name, block, rc, words):
        j, got, out = t.extract(block)
        t.ok("refusals: %s: nothing extracted (rc %s), the reason names it" % (name, rc),
             j["rc"] == rc and not got and not out and words in j["why"], (j["rc"], j.get("why")))
        d = t.doc(block)
        t.ok("refusals: %s: goi_decode's document: an error naming why, no calibration" % name,
             d is not None and d["source"]["kind"] == "record" and not d["calibration"]["calibrated"]
             and [(e["code"], words in e.get("detail", "")) for e in d["errors"]] == [("no_record_calibration", True)],
             d and d["errors"])

    b = bytearray(good); b[100] ^= 1
    refused("a damaged parameter byte (the record's CRC)", bytes(b), -2, "checksum that does not match")
    refused("an erased block", b"\xff" * 65536, -2, "checksum that does not match")
    refused("the boot loader's defaults over an erased block (egis_reinit)", S.egis_reinit(b"\xff" * 65536), -3,
            "no calibration archive")
    b = bytearray(good); b[0x2088 + len(tgz) // 2] ^= 1
    refused("a damaged archive the boot loader re-CRC'd (egis_reinit)", S.egis_reinit(bytes(b)), -4,
            "archive whose checksum does not match")
    refused("a store of length 0", with_store(S, good, flen=0), -3, "no calibration archive")
    refused("a store past the block", with_store(S, good, flen=0x10000 - 0x2088 + 1), -3, "no calibration archive")
    refused("an all-ones store (an erased store under a valid CRC)", with_store(S, good, flen=0xffffffff, fcrc=0xffffffff), -3,
            "no calibration archive")
    refused("a gzip that does not unpack (CRCs right)", store_file(S, b"\x1f\x8b\x08\x00" + b"\x00" * 60), -5, "does not unpack")
    refused("a gzip member followed by more bytes", store_file(S, tgz + b"\x00"), -5, "does not unpack")
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.GNU_FORMAT) as tw:
        ti = tarfile.TarInfo("egis/config/goi_config"); ti.type = tarfile.SYMTYPE; ti.linkname = "/etc/passwd"; tw.addfile(ti)
    refused("a tar with a link", store_file(S, gzip.compress(raw.getvalue(), mtime=0)), -5, "not a regular file")
    nogoiage = retar(S, tgz, lambda n, d: None if n == "egis/optic/goi_age" else d)
    try:
        S.goi_files(nogoiage); ref_refuses = False
    except Exception:
        ref_refuses = True
    t.ok("refusals: without goi_age: the reference refuses too", ref_refuses)
    refused("an archive without goi_age", S.egis_block(nogoiage), -6, "without egis/optic/goi_age")
    bad = retar(S, tgz, lambda n, d: d + b"\tinclude 'x'\n" if n == "egis/config/goi_config" else d)
    try:
        S.goi_files(bad); ref_refuses = False
    except S.ModelError:
        ref_refuses = True
    t.ok("refusals: a goi_config line of an unknown kind: the reference refuses too", ref_refuses)
    refused("a goi_config line of an unknown kind", S.egis_block(bad), -6, "is not a section, an option or a comment")
    notref = retar(S, tgz, lambda n, d: re.sub(rb"\toption Tref '[^']*'\n", b"", d) if n == "egis/config/goi_config" else d)
    ref_row = S.goi_files(notref)["etc/optic/goi_table_vapd_bd.csv"].split(b"\n")[3]
    t.ok("refusals: no Tref (declared): the reference writes the row %r" % ref_row, ref_row.startswith(b";"))
    refused("no Tref and no APD table (declared: ours refuses)", S.egis_block(notref), -6, "neither an APD table nor the Tref")
    big = retar(S, tgz, lambda n, d: d + b"#" * 20000 if n == "egis/optic/goi_table_laser_ref.csv" else d)
    refused("a laser table over 16 KiB (declared: ours refuses)", S.egis_block(big), -6, "larger than the firmware reads")
    refused("a block of the wrong size", good[:-1], -1, "not the 65536")
    # ---- the boot loader's rewrite over a block whose archive survived: taken (its own CRC proves it)
    b = bytearray(good); b[0x30] ^= 0x55
    rb = S.egis_reinit(bytes(b))
    j, got, _ = t.extract(rb)
    t.ok("reinit: the boot loader's defaults over damaged parameters, the archive intact: taken, == the reference",
         S.egis_ok(rb) and rb[12:18] == S.EGIS_DEFAULT_MAC and j["rc"] == 0 and got == S.goi_files(S.egis_file(rb)),
         (j["rc"], j.get("why")))
    # ---- the normaliser
    norm_cases(t)


EDGE = [b"config goi 'global'\n\toption a '1'\n", b"config goi \"global\"\n\toption a \"1\"\n", b"config goi global\n\toption a 1\n",
        b"config  goi   global   # c\n\toption   'a'   '1'   # c\n", b"config goi 'g'\n\toption a ''\n",
        b"config goi 'g'\n\toption a '1\"\n", b"config goi 'g'\n\toption a \"1'\n", b"config goi 'g'\n\toption a 1 2\n",
        b"config goi 'g'\n\toption a\n", b"\toption a '1'\nconfig goi 'g'\n", b"configgoi 'g'\n\toption a '1'\n",
        b"config goix 'g'\n\toption a '1'\n", b"config goi 'g'\n\toption a 1#c\n", b"config goi 'g'\n\toption a '1'x\n",
        b"config goi 'g'\r\n\toption a '1'\r\n", b"\xa0config goi 'g'\xa0\n\x85\toption a '1'\x0b\n", b"config goi 'g'\n\toptiona '1'\n",
        b"config goi 'g'\n\toption a '#1 2'\n", b"config goi 'g' x\n\toption a '1'\n", b"config goi 'g'\n\toption a\xa0'1'\n",
        b"config goi 'g\n\toption 'a\" 1\n", b"config goi 'g'\n\toption a \"\"\n", b"# only\n\nconfig goi 'g'\n\n\n\toption a 1\n\n",
        b"config goi 'g'\nconfig goi 'h'\n\toption a 1\n", b"config goi 'g'\n\toption a 1\nconfig goi 'h'\n",
        b"config goi 'g'\n\toption a 1\n# trailing comment", b"config goi 'g'\n\toption a 1\n\t#\n", b"config goi g#c\n\toption a 1\n"]


def gen_corpus(n, seed=1434):
    """seeded goi_config texts mixing every line form; ASCII names, no NUL, at least one option (the declared differences
    are the hand-written cases' business)"""
    rnd = random.Random(seed)
    blanks = [" ", "\t", "  ", "\t ", "\xa0", "\x0b", "\x0c", "\x85"]
    names = ["global", "ranges", "Tref", "VAPD_bd_ref", "a_1", "X9"]
    vals = ["1", "0.468", "-3", "38.125", "default", "0x1f", "abc def", "#x", "", "a#b", "v'", "v\"", "1 2"]

    def b():
        return rnd.choice(blanks) if rnd.random() < 0.6 else ""

    out = []
    for _ in range(n):
        lines = []
        nopt = 0
        for _ in range(rnd.randint(1, 6)):
            r = rnd.random()
            if r < 0.15:
                lines.append(b() + "# " + rnd.choice(vals) + b())
            elif r < 0.25:
                lines.append(b())
            elif r < 0.45:
                q = rnd.choice(["'", "\"", ""])
                q2 = q if rnd.random() < 0.9 else rnd.choice(["'", "\"", ""])
                lines.append(b() + "config" + (rnd.choice(blanks) or " ") + "goi" + (rnd.choice(blanks) or " ") + q
                             + rnd.choice(names) + q2 + b() + (("#" + rnd.choice(vals)) if rnd.random() < 0.3 else ""))
            else:
                q = rnd.choice(["'", "\"", ""])
                v = rnd.choice(vals)
                vq = rnd.choice(["'", "'", "\"", ""])
                vq2 = vq if rnd.random() < 0.95 else rnd.choice(["'", "\"", ""])
                if rnd.random() < 0.7:
                    v = rnd.choice(vals[:6])
                lines.append(b() + "option" + (rnd.choice(blanks) or " ") + q + rnd.choice(names) + q
                             + (rnd.choice(blanks) or " ") + vq + v + vq2 + b() + (("#" + rnd.choice(vals)) if rnd.random() < 0.3 else ""))
                nopt += 1
        if not nopt:
            lines.append("option a '1'")
        out.append(("\r\n" if rnd.random() < 0.1 else "\n").join(lines).encode("latin-1") + (b"\n" if rnd.random() < 0.8 else b""))
    return out


def norm_cases(t):
    S = t.S
    same = refused_both = 0
    diff = []
    for i, text in enumerate(EDGE + gen_corpus(400)):
        try:
            ref = S.goi_normal(text.decode("latin-1")).encode("latin-1")
        except S.ModelError:
            ref = None
        # the declared difference: a text with no option the reference converts to "\n", ours refuses
        if ref == b"\n":
            ref = None
        rc, got = t.normal(text)
        if ref is None and rc != 0 and rc == -1:
            refused_both += 1
        elif ref is not None and rc == 0 and got == ref:
            same += 1
        else:
            diff.append((i, rc, ref is None))
    t.ok("normal: %d texts converted to the reference's bytes, %d refused by both, %d differ" % (same, refused_both, len(diff)),
         not diff and same > 100 and refused_both > 30, diff[:5])
    rc, _ = t.normal(b"config goi 'g'\n\toption a '1\x002'\n")
    t.ok("normal: a NUL byte is refused (declared)", rc == -1, rc)
    rc, _ = t.normal(b"config goi 'g\xe9'\n\toption a '1'\n")
    t.ok("normal: a non-ASCII name is refused (declared: the reference's \\w is Unicode)", rc == -1, rc)
    rc, _ = t.normal(b"# nothing\nconfig goi 'g'\n")
    t.ok("normal: a goi_config without any option is refused (declared: the reference writes a blank file)", rc == -1, rc)
    rc, _ = t.normal(("config goi 'g'\n" + "\toption k '%s'\n" % ("x" * 60) * 300).encode())
    t.ok("normal: a result over 16 KiB is refused", rc == -1, rc)


def real_cases(t, files):
    S = t.S
    for k, p in enumerate(files):
        if not os.path.isfile(p):
            print("  SKIP real #%d: no file (nothing measured)" % k)
            continue
        d = open(p, "rb").read()
        blk = d[-65536:] if len(d) in (8 << 20, 65536) else None
        if blk is None:
            t.ok("real #%d: a whole 8 MiB flash or a 64 KiB record" % k, False)
            continue
        ref = S.goi_files(S.egis_file(blk))
        j, got, _ = t.extract(blk)
        t.ok("real #%d: the C path's five files == the reference (differing: %s)" % (k, sorted(n for n in ref if got.get(n) != ref[n])),
             j["rc"] == 0 and got == ref, j["rc"])
        doc = t.doc(blk)
        t.ok("real #%d: goi_decode's document: calibrated, no error" % k,
             doc is not None and doc["calibration"]["calibrated"] and doc["errors"] == [],
             doc and [e["code"] for e in doc["errors"]])
        del d, blk, ref, got, doc


MUTANTS = [
    ("the record's CRC not checked", "co_goirec.c", "if (get_be32(rec) != crc32_ieee(0, rec + 4, len - 4)) {", "if (0) {"),
    ("the archive's CRC not checked", "co_goirec.c", "if (fcrc != crc32_ieee(0, file, flen)) {", "if (0) {"),
    ("an empty store taken for an archive", "co_goirec.c", "if (!flen || flen > len - fmt->file) {", "if (flen > len - fmt->file) {"),
    ("the APD table always built", "co_goirec.c", "\tif (mm[2]) {", "\tif (0) {"),
    ("the built APD table empty", "co_goirec.c", "\t\tvn = r->vapdlen;", "\t\tvn = 0;"),
    ("comments kept as lines", "co_goirec.c", "if (!n || p[0] == '#') continue;", "if (!n) continue;"),
    ("an unknown line accepted", "co_goirec.c", "\t\tif (!ok) {\n\t\t\tsb_printf(why, \"line %u of its goi_config is not",
     "\t\tif (0) {\n\t\t\tsb_printf(why, \"line %u of its goi_config is not"),
    ("a value's closing quote of either kind", "co_goirec.c", "ok = i < n && p[i] == q;", "ok = i < n;"),
    ("the line's tail not checked", "co_goirec.c", "\t\t\tok = ok && tail_ok(p, i, n);", "\t\t\tok = ok;"),
    ("an option before any section", "co_goirec.c", "if (!sect) { sb_printf", "if (0) { sb_printf"),
    ("the latin-1 blanks not stripped", "co_goirec.c", " || c == 0x85 || c == 0xa0;", ";"),
    ("the 16 KiB file limit gone", "co_goirec.c", "if (mm[i] && i != 4 && mm[i]->size > CO_GOIREC_FILE_MAX) {", "if (0) {"),
    ("no goi_config without options refused", "co_goirec.c", "if (!nopt) {", "if (0) {"),
    ("directories not passed over", "co_goirec.c", "r->tarlen, CO_TAR_SKIP_DIRS, NULL", "r->tarlen, 0, NULL"),
    ("a directory taken for a file", "co_goi.c", "bool dir = (flags & CO_TAR_SKIP_DIRS) && h[156] == '5';", "bool dir = false;"),
]


def mutants(a, S):
    srcs = a.pure.split()
    mutfiles = ("src/config_onu/co_goirec.c", "src/config_onu/co_goi.c")

    def build(name, edit):
        d = os.path.join(a.work, "mut", re.sub(r"\W+", "_", name))
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        files = []
        for f in ["src/config_onu/test/gr_host.c"] + srcs:
            if f in mutfiles:
                s = open(os.path.join(a.src, f)).read()
                if edit and os.path.basename(f) == edit[0]:
                    if s.count(edit[1]) != 1:
                        raise Broken("mutant %r: its needle is in %s %d times" % (name, f, s.count(edit[1])))
                    s = s.replace(edit[1], edit[2])
                dst = os.path.join(d, os.path.basename(f))
                open(dst, "w").write(s)
                files.append(dst)
            else:
                files.append(os.path.join(a.src, f))
        out = os.path.join(d, "gr_host")
        cmd = a.hostcc.split() + a.hostfl.split() + ["-I" + os.path.join(a.src, "src/config_onu"), "-I" + os.path.join(a.src, "lib"),
                                                     "-o", out] + files
        p = subprocess.run(cmd, capture_output=True, text=True, cwd=a.src)
        if p.returncode:
            raise Broken("mutant %r does not compile: %s" % (name, p.stderr[-400:]))
        return out

    caught = []
    ctl = T(a, build("control", None), S, quiet=True)
    run_cases(ctl)
    print("  %-4s mutants: the control (the sources unmutated, built the same way) passes %d checks" %
          ("ok" if not ctl.fails else "FAIL", ctl.n))
    if ctl.fails:
        return 1
    bad = 0
    for name, f, old, new in MUTANTS:
        m = T(a, build(name, (f, old, new)), S, quiet=True)
        run_cases(m)
        got = bool(m.fails)
        caught.append(got)
        print("  %-4s mutant caught: %s (%d checks fail, first: %s)" % ("ok" if got else "FAIL", name, len(m.fails),
                                                                         m.fails[0] if m.fails else "-"))
        bad += not got
    print("goirec_test mutants: %d of %d caught" % (sum(caught), len(caught)))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser()
    for o in ("gr", "gd", "defaults", "sim", "work"):
        ap.add_argument("--" + o, required=True)
    ap.add_argument("--real", nargs="*", default=[])
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--src")
    ap.add_argument("--hostcc", default="gcc")
    ap.add_argument("--hostfl", default="")
    ap.add_argument("--pure", default="")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    os.makedirs(a.work, exist_ok=True)
    try:
        for f in (a.gr, a.gd, a.defaults, os.path.join(a.sim, "pmg3000_sim.py")):
            if not os.path.isfile(f):
                raise Broken("no %s" % f)
        sys.path.insert(0, os.path.abspath(a.sim))
        import pmg3000_sim as S
        if a.mutants:
            if not (a.src and a.pure):
                raise Broken("--mutants needs --src and --pure")
            return mutants(a, S)
        t = T(a, a.gr, S)
        run_cases(t)
        if a.real:
            real_cases(t, a.real)
    except Broken as e:
        print("goirec_test: BROKEN: %s" % e)
        return 2
    print("goirec_test: %d checks, %d failed" % (t.n, len(t.fails)))
    for f in t.fails:
        print("  FAIL " + f)
    return 1 if t.fails else 0


if __name__ == "__main__":
    sys.exit(main())
