#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""spdx_check.py — every source file of omci-utils-ng names its licence on its first line (the second after a shebang).

WHY (user, 2026-10-25): the package declares GPL-2.0-only (package/gpon/omci-utils-ng PKG_LICENSE); the tree now says so in
LICENSE and in each source file, so a file copied out of the tree keeps its licence. Third-party code keeps its own:
src/slot_inspect/xz-embedded/ is 0BSD (LICENSES/xz-embedded-0BSD); lib/sha512crypt/crypt_sha512.c is musl's, MIT
(LICENSES/musl-COPYRIGHT). LICENSES/README.md maps the whole tree.

WHAT is a source file (CODE): .c .h .S (`/* SPDX-License-Identifier: GPL-2.0-only */`), .uc (`// …`), .py .sh .mk .in,
Makefile and any other file whose first line is a shebang (`# …`). DATA — fixtures, goldens, JSON, rules, MIB templates, UCI
configs, docs — carries no line: LICENSE covers it, and a comment there would change bytes that tests or the unit read.
A file this tool cannot classify FAILS (UNCLASSIFIED): a new kind of file needs a decision here, never a silent skip.

Generated sources carry the line because their generators write it (gen_*.py); --fix on a generated file without that is
undone by the generator's next run, and its --check then fails — fix the generator.

USAGE (from omci-utils-ng/; `make check` runs the check):
  tools/spdx_check.py            check; rc 0 every CODE file carries its line, rc 1 a file lacks or misplaces it / an
                                 UNCLASSIFIED file, rc 2 broken (no git, not run from omci-utils-ng)
  tools/spdx_check.py --fix      insert the missing lines (CODE files of ours only; third-party files are never written)
  tools/spdx_check.py --list     every tracked file with its class
  tools/spdx_check.py --selftest the classifier and the checker on known answers, incl. a mutant per failure kind

LIMITATIONS: it reads `git ls-files` — an untracked new file is checked only once it is added. It checks the line, not the
truth of the licence: a file copied from elsewhere must be listed in THIRD_PARTY by hand. DATA is decided by path and
extension, so a code file placed under a fixtures/ directory is skipped.
"""
import os
import re
import subprocess
import sys

ID = "GPL-2.0-only"
LINE = {"c": "/* SPDX-License-Identifier: %s */", "uc": "// SPDX-License-Identifier: %s", "hash": "# SPDX-License-Identifier: %s"}

# third-party trees: path prefix -> their SPDX id (the file must carry THAT id; --fix never writes there)
THIRD_PARTY = {"src/slot_inspect/xz-embedded/": "0BSD", "lib/sha512crypt/crypt_sha512.c": "MIT"}

# DATA by directory: recorded inputs and expected outputs, byte-pinned by their tests or copies of someone else's files
DATA_DIRS = ("/fixtures/", "/golden/", "/goldens/", "/replay/profiles/", "/plan_mib_pair/", "/docfix/")
PROGRAM_EXT = {"c", "h", "py", "uc"}   # a program inside a DATA directory (a fixture extractor) is still CODE; scripts there are recordings
DATA_EXT = {"json", "txt", "tsv", "out", "gz", "raw", "md", "rules", "ini", "config", "canaries", "assist", "d", "r653",
            "gitignore", "toml", "yaml", "yml", "csv", "bin", "hex", "pcap", "po", "pot",
            "pem"}   # pem: certificates (src/gh_issue/files/gh_issue_ca.pem, W1281)
DATA_TOP = ("LICENSE", "LICENSES/")
DATA_NAMES = {"README", ".gitignore"}
CODE_EXT = {"c": "c", "h": "c", "S": "c", "uc": "uc", "py": "hash", "sh": "hash", "mk": "hash", "in": "hash", "init": "hash"}


def classify(rel, first):
    """-> (class, style, id): class CODE / THIRD / DATA / UNCLASSIFIED; first = the file's first line (bytes)."""
    for pre, tid in THIRD_PARTY.items():
        if rel.startswith(pre):
            base = os.path.basename(rel)
            ext = base.rsplit(".", 1)[1] if "." in base else ""
            if ext in ("c", "h"):
                return ("THIRD", "c", tid)
            return ("DATA", None, None)
    base = os.path.basename(rel)
    ext = base.rsplit(".", 1)[1] if "." in base[1:] else ""
    if rel.startswith(DATA_TOP) or (any(d in "/" + rel for d in DATA_DIRS) and ext not in PROGRAM_EXT):
        return ("DATA", None, None)
    if ext in CODE_EXT:
        return ("CODE", CODE_EXT[ext], ID)
    if base == "Makefile":
        return ("CODE", "hash", ID)
    if ext in DATA_EXT or base in DATA_NAMES:
        return ("DATA", None, None)
    if first.startswith(b"#!"):
        return ("CODE", "hash", ID)
    if "/rpcd/" in "/" + rel and first.startswith(b"//"):
        return ("CODE", "uc", ID)                      # an rpcd ucode plugin: rpcd loads it by its bare object name
    return ("UNCLASSIFIED", None, None)


def want_line(style, tid):
    return LINE[style] % tid


def check_text(lines, style, tid, third=False):
    """lines: the file's lines (str, no newline). -> None when the licence line is in place, else the reason.
    third: a third-party file keeps upstream's own comment style and placement — its id in the first 12 lines is enough."""
    if third:
        pat = re.compile(r"SPDX-License-Identifier:\s*" + re.escape(tid) + r"(?![\w.+-])")
        if any(pat.search(l) for l in lines[:12]):
            return None
        return "third-party file without its own id %s in its first 12 lines" % tid
    pos = 1 if lines and lines[0].startswith("#!") else 0
    want = want_line(style, tid)
    if len(lines) > pos + 1 and lines[pos + 1].startswith("#!"):
        return "a shebang on line %d: it must be line 1, the licence line after it" % (pos + 2)
    if len(lines) > pos and lines[pos] == want:
        return None
    for i, l in enumerate(lines[:12]):
        if "SPDX-License-Identifier" in l:
            return "licence line on line %d, not %d, or not exactly %r: %r" % (i + 1, pos + 1, want, l.strip())
    return "no licence line (want %r on line %d)" % (want, pos + 1)


def fix_text(text, style, tid):
    lines = text.split("\n")
    pos = 1 if lines and lines[0].startswith("#!") else 0
    lines.insert(pos, want_line(style, tid))
    return "\n".join(lines)


def tracked():
    r = subprocess.run(["git", "ls-files", "-z", "."], capture_output=True)
    if r.returncode != 0:
        raise SystemExit("spdx_check: BROKEN: git ls-files failed: %s" % r.stderr.decode(errors="replace").strip())
    return [p for p in r.stdout.decode().split("\0") if p]


def run(mode):
    if not os.path.isfile("Makefile") or not os.path.isdir("src") or not os.path.isdir("lib"):
        print("spdx_check: BROKEN: run from omci-utils-ng/ (no Makefile/src/lib here)")
        return 2
    files = tracked()
    if not files:
        print("spdx_check: BROKEN: git lists no file")
        return 2
    bad, fixed, n = [], 0, {"CODE": 0, "THIRD": 0, "DATA": 0, "UNCLASSIFIED": 0}
    for rel in sorted(files):
        if not os.path.isfile(rel) or os.path.islink(rel):
            continue
        with open(rel, "rb") as fh:
            raw = fh.read()
        first = raw.split(b"\n", 1)[0]
        cls, style, tid = classify(rel, first)
        n[cls] += 1
        if mode == "list":
            print("%-12s %s" % (cls, rel))
            continue
        if cls == "UNCLASSIFIED":
            bad.append((rel, "UNCLASSIFIED: no rule says whether this is code or data (spdx_check.py classify)"))
            continue
        if cls == "DATA":
            continue
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            bad.append((rel, "not UTF-8 text"))
            continue
        why = check_text(text.split("\n"), style, tid, third=(cls == "THIRD"))
        if why is None:
            continue
        if mode == "fix" and cls == "CODE" and why.startswith("no licence line"):
            st = os.stat(rel)
            with open(rel, "w", encoding="utf-8", newline="") as fh:
                fh.write(fix_text(text, style, tid))
            os.chmod(rel, st.st_mode)
            fixed += 1
            continue
        bad.append((rel, why))
    if mode == "list":
        print("spdx_check: %s" % ", ".join("%s %d" % kv for kv in n.items()))
        return 0
    for rel, why in bad:
        print("spdx_check: FAIL %s: %s" % (rel, why))
    print("spdx_check: %d code files of ours, %d third-party, %d data, %d unclassified; %s%d failing"
          % (n["CODE"], n["THIRD"], n["DATA"], n["UNCLASSIFIED"], ("%d fixed, " % fixed) if mode == "fix" else "", len(bad)))
    return 1 if bad else 0


def selftest():
    ok = True

    def expect(cond, what):
        nonlocal ok
        print("spdx_check selftest: %s %s" % ("ok  " if cond else "FAIL", what))
        ok = ok and cond

    expect(classify("src/omcid/omcid_main.c", b"/* x */")[0:2] == ("CODE", "c"), "a .c file is CODE with C comments")
    expect(classify("src/assist/engine.uc", b"// x")[0:2] == ("CODE", "uc"), "a .uc file is CODE with // comments")
    expect(classify("src/fwguard/files/mtd", b"#!/bin/sh")[0:2] == ("CODE", "hash"), "a shebang file is CODE")
    expect(classify("src/agent/rpcd/omci.agent", b"// SPDX")[0:2] == ("CODE", "uc"), "an rpcd ucode plugin is CODE with // comments")
    expect(classify("src/agent/files/omci.agent", b"// x")[0] == "UNCLASSIFIED", "a // file outside rpcd/ with no known extension stays unclassified")
    expect(classify("Makefile", b"# x")[0] == "CODE", "the Makefile is CODE")
    expect(classify("src/slot_inspect/xz-embedded/xz.h", b"/* SPDX")[0:3] == ("THIRD", "c", "0BSD"), "xz-embedded is 0BSD")
    expect(classify("src/trace/test/golden/trace.raw", b"1 200")[0] == "DATA", "a golden is DATA")
    expect(classify("src/vlan_me/sbx/fixtures/real_stock2_writes/cap1.sh", b"P=")[0] == "DATA", "a fixture script is DATA")
    expect(classify("src/omcid/mibequiv/omcid.sh.r653", b"#!/bin/sh")[0] == "DATA", "a pinned donor copy is DATA")
    expect(classify("src/assist/test/fixtures/r599_extract.py", b"#!")[0] == "CODE", "a program in a fixtures dir is CODE")
    expect(classify("src/mib/me751.json", b"{")[0] == "DATA", "JSON is DATA")
    expect(classify("src/x/strange_blob", b"\x00\x01")[0] == "UNCLASSIFIED", "an unknown file is UNCLASSIFIED (fails)")
    c = want_line("c", ID)
    expect(check_text([c, "/* body */"], "c", ID) is None, "the line in place passes")
    expect(check_text(["#!/bin/sh", want_line("hash", ID), "x"], "hash", ID) is None, "after a shebang passes")
    expect(check_text(["/* body */"], "c", ID) is not None, "MUTANT a missing line fails")
    expect(check_text(["/* body */", c], "c", ID) is not None, "MUTANT a line on the wrong row fails")
    expect(check_text(["/* SPDX-License-Identifier: GPL-2.0-or-later */"], "c", ID) is not None, "MUTANT a wrong id fails")
    expect(check_text(["/* SPDX-License-Identifier: GPL-2.0-only */"], "c", "0BSD", third=True) is not None,
           "MUTANT our id on a 0BSD file fails")
    expect(check_text(["// SPDX-License-Identifier: 0BSD", "/*"], "c", "0BSD", third=True) is None,
           "a third-party file in upstream's own style passes")
    expect(check_text(["// SPDX-License-Identifier: 0BSD-x"], "c", "0BSD", third=True) is not None,
           "MUTANT a third-party id that only starts with the right one fails")
    expect(check_text([want_line("hash", ID), "#!/bin/sh"], "hash", ID) is not None, "MUTANT the line above a shebang fails")
    t = fix_text("#!/bin/sh\necho hi\n", "hash", ID)
    expect(t.split("\n")[:3] == ["#!/bin/sh", want_line("hash", ID), "echo hi"], "--fix puts the line after a shebang")
    expect(check_text(fix_text("/* a */\nint x;\n", "c", ID).split("\n"), "c", ID) is None, "--fix output passes")
    return 0 if ok else 1


def main(argv):
    if argv[1:] in ([], ["--check"]):
        return run("check")
    if argv[1:] == ["--fix"]:
        return run("fix")
    if argv[1:] == ["--list"]:
        return run("list")
    if argv[1:] == ["--selftest"]:
        return selftest()
    if argv[1:2] in (["-h"], ["--help"]):
        print(__doc__)
        return 0
    sys.stderr.write("spdx_check: unknown arguments %s (see --help)\n" % " ".join(argv[1:]))
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
