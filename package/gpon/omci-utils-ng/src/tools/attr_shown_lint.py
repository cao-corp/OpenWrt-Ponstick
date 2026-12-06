#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""attr_shown_lint.py — W1342 (W1334 step 2, TASKS #782): what the OLT is SHOWN of an attribute — is it supported, readable,
writable, set by create, uploaded — is read in ONE place, omcid_mib.c omcid_attr_shown (the stock ONT's class where the profile
states it, else omcid's). Until W1342 each property was read at its own site from stock2's model, so a restated class answered
"the OEM's attribute set ∩ stock2's properties" (W1306 A1: thirteen access differences under the G-010G-R, ME 268's attributes
6 / 8 answering 9 where MecMgr answers 0). A rule ("read it through the accessor") is this check instead (CLAUDE.md PROCESS 9).

WHAT IS A READ (src/omcid/*.c, test/ and the generated omcid_model.c excluded; comments and strings stripped):
  P1  a bit TEST of one of stock2's attribute properties  `& OMCID_AP_RD | _WR | _SBC | _NOT_SUPP | _NO_UPLOAD` (a mask that
      clears them, `& ~(…)`, and a word composed from the accessor's answer, `? OMCID_AP_RD :`, are not reads)
  P2  a bit test of stock2's class upload flags  `& OMCID_MP_NO_UPLOAD | _PM | _PM_INTERNAL`
  P3  a read of an me_attr's `readable` / `writable` (an initializer `.readable = 1`, an assignment, and the accessor's own
      answer — a `struct omcid_attr_shown` variable's members — are not)
  P4  a read of a class fact's OEM masks  `wr_on wr_off rd_on rd_off sbc_on sbc_off not_uploaded` (`x |= bit` / `x &= …` / `x = …`
      write them)
  P5  a read of a class's `sbc_mask` (an initializer `.sbc_mask = …` and an assignment write it) — W1334 C1 (TASKS #804): which
      attributes a Create's content carries is the stock ONT's class table where one in force states the class (an OEM ONT
      parses a Create by ITS table), so every reader of a Create's layout takes it from the accessor's set_by_create
      (omcid_me_datapath.c dp_sbc_layout: the parse, the validators' set-by-create refusal, a Create's update mask, the
      owner's mec). Until C1 each of those read the class's own mask, so the G-010G-R stored the 14th byte of the ISAM's
      ME 47 Create as attribute 13 (a learning limit) where CIG's table carries no attribute 13 in a Create
  allowed everywhere in omcid_mib.c's omcid_attr_shown, and in attr_valid_in (THE validity rule the accessor's `defined`
  calls).
THE LEDGER (below, LEDGER): every other read, ONE ROW PER REASON (a file and its functions) — the loader, the places that
serialise a library entry, the owner's own tools; a row that matches no read is STALE and fails (a debt register, never an
exemption list). W1334 §5.2's STOP: the ledger needing more than a handful of rows means the property is read by design in many
places — report it, never grow the list.

usage: attr_shown_lint.py [--src DIR] [--selftest]
exit 0 clean · 1 a read outside the accessor and the ledger, or a stale ledger row · 2 broken probe (no source read, or the
accessor itself not found: a check that read nothing must not pass) · 3 usage.

Limitations: lexical (a property read through a macro, a pointer to the mask, or a helper with another name is not seen); the
enclosing function is the last column-0 definition line above the read; P4 / P5 name the masks by their member names (a new
mask must join the list).
"""
import argparse
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DEF_SRC = os.path.join(HERE, '..', 'src', 'omcid')
SKIP = {'omcid_model.c'}

# ONE ROW PER REASON: (file, (functions…) | ('*',), reason) — the reads that are not what the OLT is shown
LEDGER = [
    ('omcid_library.c', ('*',), "the LOADER: it writes these facts from a class entry's words (and checks a persona capability's "
                               "layout against omcid's class)"),
    ('omcid_profile.c', ('k_class', 'x_class', 'x_restated_index', 'x_unworded'), "a profile's KEY and EXPORT: a library "
                                                                 "entry's own content hashed / written back (W1334 part O6h: "
                                                                 "and its words checked before a byte is written), not the "
                                                                 "running profile's answer"),
    ('omcid_profile.c', ('attr_row', 'attr_moved'), "an owner's persona_attr row judged against a DRAFT profile's fact (\"it is so already\" over "
                                       "p) — the accessor reads the running one"),
    ('omcid_persona.c', ('omcid_prof_attr_lay', 'omcid_prof_class_fact'), "W1334 part O6d: an owner's attribute row LAID on a "
                                                                          "class fact (the restatement's word from its stated S, else "
                                                                          "omcid's): it WRITES the fact the accessor then reads"),
    ('omcid_cli.c', ('mer_upload', 'c_md'), "the pipe's reason WORDS (no / no_pm, \"(hidden)\": a PM class is neither, stock2's): "
                                            "whether the ME is uploaded is the accessor's"),
    ('omcid_cli.c', ('omcid_core_attrs_set',), "the OWNER's write through the pipe (meads, stock2 @0x407a06): the module's own "
                                               "writable mask, not the OLT's view"),
    ('omcid_olt.c', ('own_takes',), "W1334 part M23: THE OLT'S REQUEST of OLT-G judged by omcid's OWN class (stock2's Set front "
                                    "on its properties) — what the engine learns of the OLT is its own work, never the OLT's view "
                                    "(omcid_olt.h THE OLT'S IDENTITY)"),
    ('omcid_persona.c', ('companion_make', 'omcid_persona_row_hides', 'omcid_persona_shown_row'),
     "W1334 part M3a: a `parent` row's INSTANCE flag (struct omcid_inst_row.not_uploaded, a member that shares the class mask's "
     "name) laid when the companion is made, as a template line's `?` is — the upload then reads the ME's own flag; W1435 §3.2 "
     "(part M32 (3)): a list row's of a class in its ids alone, laid on the template's line at its id the same way; W1440 S3: the "
     "same flag of a row whose instance is SHOWN (omcid_present.c: an entry the upload never holds is marked hidden)"),
]

PROP = r'OMCID_AP_(?:RD|WR|SBC|NOT_SUPP|NO_UPLOAD)\b'
FLAG = r'OMCID_MP_(?:NO_UPLOAD|PM_INTERNAL|PM)\b'
P12 = re.compile(r'(%s|%s)' % (PROP, FLAG))
P3 = re.compile(r'(?:->|\.)(readable|writable)\b')
P4 = re.compile(r'(?:->|\.)(wr_on|wr_off|rd_on|rd_off|sbc_on|sbc_off|not_uploaded|sbc_mask)\b')
FUNC = re.compile(r'^(?:static\s+|const\s+|inline\s+)*[A-Za-z_][\w\s\*]*?\b([a-z_][a-z0-9_]*)\s*\([^;]*$')
ALLOWED = {('omcid_mib.c', 'omcid_attr_shown'), ('omcid_mib.c', 'attr_valid_in')}


def strip(text):
    """comments and string / char literals blanked, line structure kept"""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r'[^\n]', ' ', text[i:j]))
            i = j
        elif text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i))
            i = j
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == '\\' else 1
            out.append(c + re.sub(r'[^\n]', ' ', text[i + 1:j]) + c)
            i = j + 1
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def is_test(line, m):
    """P1 / P2: the token is TESTED (an & before it, through parentheses and other OR'ed tokens) — not cleared (& ~), not
    composed (? X :)"""
    k = m.start() - 1
    while k >= 0:
        ch = line[k]
        if ch in ' \t(':
            k -= 1
            continue
        if ch == '|':
            # another token OR'ed in front of it: skip back over it
            j = k - 1
            while j >= 0 and (line[j].isalnum() or line[j] in '_ \t'):
                j -= 1
            k = j
            continue
        break
    if k < 0:
        return False
    if line[k] == '&' and (k == 0 or line[k - 1] != '&'):
        return True
    return False


def is_write(line, m):
    rest = line[m.end():]
    return re.match(r'\s*(?:[|&]?=)(?!=)', rest) is not None


def scan(src):
    """[(file, function, line_no, kind, text)], files read, accessor found"""
    hits, nfiles, found = [], 0, False
    for fn in sorted(os.listdir(src)):
        if not fn.endswith('.c') or fn in SKIP:
            continue
        nfiles += 1
        raw = open(os.path.join(src, fn), encoding='utf-8', errors='replace').read()
        lines = strip(raw).split('\n')
        answers = set()   # the file's struct omcid_attr_shown variables: the accessor's answer, read freely
        for dm in re.finditer(r'struct\s+omcid_attr_shown\s+([^;(){}]+);', strip(raw)):
            answers.update(x.strip().lstrip('*').strip() for x in dm.group(1).split(','))
        func = ''
        for no, line in enumerate(lines, 1):
            fm = FUNC.match(line)
            if fm and not line.rstrip().endswith(';'):
                func = fm.group(1)
                if fn == 'omcid_mib.c' and func == 'omcid_attr_shown':
                    found = True
            if (fn, func) in ALLOWED:
                continue
            for m in P12.finditer(line):
                if is_test(line, m):
                    hits.append((fn, func, no, 'P1' if m.group(1).startswith('OMCID_AP_') else 'P2', raw.split('\n')[no - 1].strip()))
            for m in P3.finditer(line):
                rv = re.search(r'([A-Za-z_]\w*)\s*$', line[:m.start()])
                if rv and rv.group(1) in answers:
                    continue
                if not is_write(line, m):
                    hits.append((fn, func, no, 'P3', raw.split('\n')[no - 1].strip()))
            for m in P4.finditer(line):
                if not is_write(line, m):
                    hits.append((fn, func, no, 'P5' if m.group(1) == 'sbc_mask' else 'P4', raw.split('\n')[no - 1].strip()))
    return hits, nfiles, found


def judge(hits, ledger):
    """(unledgered hits, stale ledger rows): a row is used when one of its functions has a read"""
    used, bad = set(), []
    for h in hits:
        row = next((i for i, (f, fns, _) in enumerate(ledger) if f == h[0] and ('*' in fns or h[1] in fns)), None)
        if row is None:
            bad.append(h)
        else:
            used.add(row)
    return bad, [ledger[i] for i in range(len(ledger)) if i not in used]


def run(src, ledger, quiet=False):
    hits, nfiles, found = scan(src)
    if not nfiles or not found:
        print('attr_shown_lint: BROKEN PROBE — %s' % ('no source read in %s' % src if not nfiles else
                                                     'the accessor omcid_attr_shown not found in omcid_mib.c'))
        return 2
    bad, stale = judge(hits, ledger)
    for h in bad:
        print('attr_shown_lint: %s:%d %s() %s — a read of what the OLT is shown outside omcid_attr_shown: %s' % (
            h[0], h[2], h[1], h[3], h[4]))
    for s in stale:
        print('attr_shown_lint: STALE ledger row %s %s — no such read any more: retire the row' % (s[0], ', '.join(s[1])))
    if not quiet:
        print('attr_shown_lint: %d file(s), %d read(s) outside the accessor, %d of them ledgered in %d row(s); %s' % (
            nfiles, len(hits), len(hits) - len(bad), len(ledger), 'FAIL' if bad or stale else 'OK'))
    return 1 if bad or stale else 0


def selftest(src):
    """each planted violation must fail, the tree as it is must pass"""
    fails = 0
    base = run(src, LEDGER, quiet=True)
    if base != 0:
        print('selftest: the tree itself does not pass (rc %d)' % base)
        return 1
    planted = [
        ('omcid_me_base.c', 'u8 omcid_get_result(', '\tif (omcid_model_of(NULL) && (omcid_model_of(NULL)->flags & OMCID_AP_RD))\n\t\t;\n',
         'P1 a property bit tested'),
        ('omcid_me_base.c', 'u8 omcid_get_result(', '\tif (((const struct me_attr *)0)->readable)\n\t\t;\n', 'P3 an me_attr flag read'),
        ('omcid_accept.c', 'static bool oem_absent(', '\tif (((const struct omcid_lib_class *)0)->wr_on & 1u)\n\t\t;\n',
         'P4 a class fact mask read'),
        ('omcid_me_base.c', 'u8 omcid_get_result(', '\tif (((const struct omcid_model_class *)0)->flags & OMCID_MP_PM)\n\t\t;\n',
         'P2 a class upload flag tested'),
        ('omcid_me_datapath.c', 'u16 dp_sbc_layout(', '\tif (((const struct me_class *)0)->sbc_mask & 1u)\n\t\t;\n',
         'P5 a class\'s Create layout read past the accessor'),
    ]
    for fn, anchor, ins, why in planted:
        d = tempfile.mkdtemp(prefix='asl_')
        try:
            for f in os.listdir(src):
                if f.endswith(('.c', '.h')):
                    shutil.copy(os.path.join(src, f), d)
            p = os.path.join(d, fn)
            t = open(p).read()
            k = t.find(anchor)
            k = t.find('{\n', k) + 2
            open(p, 'w').write(t[:k] + ins + t[k:])
            rc = run(d, LEDGER, quiet=True)
            ok = rc == 1
            fails += not ok
            print('  %-5s planted: %s (rc %d)' % ('PASS' if ok else 'FAIL', why, rc))
        finally:
            shutil.rmtree(d, ignore_errors=True)
    stale = list(LEDGER) + [('omcid_me_base.c', ('omcid_set_rsp',), 'a row that matches no read')]
    ok = run(src, stale, quiet=True) == 1
    fails += not ok
    print('  %-5s a stale ledger row fails' % ('PASS' if ok else 'FAIL'))
    d = tempfile.mkdtemp(prefix='asl_')
    try:
        ok = run(d, LEDGER, quiet=True) == 2
    finally:
        shutil.rmtree(d, ignore_errors=True)
    fails += not ok
    print('  %-5s an empty source is a BROKEN PROBE' % ('PASS' if ok else 'FAIL'))
    print('attr_shown_lint selftest: %s' % ('FAIL' if fails else 'OK'))
    return 1 if fails else 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--src', default=DEF_SRC)
    ap.add_argument('--selftest', action='store_true')
    try:
        a = ap.parse_args(argv[1:])
    except SystemExit as e:
        return 0 if e.code == 0 else 3
    if a.selftest:
        return selftest(a.src)
    return run(a.src, LEDGER)


if __name__ == '__main__':
    sys.exit(main(sys.argv))
