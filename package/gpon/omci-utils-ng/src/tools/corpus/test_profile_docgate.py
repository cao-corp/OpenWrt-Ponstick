#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""test_profile_docgate.py — does the document gate's selftest CATCH each of its own rules undone? (profile_docgate.py)

    test_profile_docgate.py          the selftest of profile_docgate.py as it is (must pass), then each MUTANT — one rule of the
                                     gate undone in a copy of its source — whose selftest must FAIL
rc 0 the selftest passes and every mutant is caught · 1 a mutant NOT CAUGHT, or the selftest fails as it is · 2 BROKEN PROBE (a
needle not found exactly once in the source) · 3 usage.

LIMITS. A mutant is a text substitution: it proves the selftest sees THAT change of the rule, not every way the rule could break.
"""
import contextlib
import importlib.util
import io
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, 'profile_docgate.py')
NEEDLES_IN = {'MUTANTS': 'tools/corpus/profile_docgate.py'}
# (name, needle in profile_docgate.py, its replacement)
MUTANTS = (
    # W1334 part R3a: a mistyped row (a regex that does not compile) read as a good one again — the traceback comes back
    ('unreadable-row-accepted', "        if unreadable_row(row):\n            print(", "        if False:\n            print("),
    ('keyed-lists-by-position', "                if ident:\n                    self.keyed[spath]",
     "                if False:\n                    self.keyed[spath]"),
    ('repeated-identity-silent-pick', "            if not tell:\n                raise Refused('%s: %d old",
     "            if not tell:\n                continue\n                raise Refused('%s: %d old"),
    ('schema-ignored', "        if spath in self.lists:\n", "        if False:\n"),
    ('nullable-identity-accepted', "not t.split('|')[0].endswith('?')", "True"),
    ('new-row-compared-whole', "(a is None or a is ABSENT or isinstance(a, dict)) and \\\n                (b is None or b is ABSENT or isinstance(b, dict))",
     "isinstance(a, dict) and isinstance(b, dict)"),
    ('item-without-identity-keyed', "            if not isinstance(x, dict) or any(x.get(m) is None for m in req):",
     "            if not isinstance(x, dict):"),
    ('reordered-list-reports-its-container', "if not (isinstance(a, dict) and isinstance(b, dict)) and (",
     "if a != b and ("),
    # null is not absent (T5.2)
    ('absent-read-as-null', "self.walk(A.get(k, ABSENT), B.get(k, ABSENT),", "self.walk(A.get(k), B.get(k),"),
    ('absent-pin-ignored', "    if row.get('absent') == side and v is not ABSENT:\n        return False\n", ""),
    ('null-pin-takes-no-absent', "        return v is None or v is ABSENT\n", "        return v is None\n"),
    ('object-against-null-container-dropped', "isinstance(b, dict)) and (len(out) == n0 or a is None or b is None)",
     "isinstance(b, dict)) and len(out) == n0"),
    ('row-with-absent-unchecked', "        if bad_row(row):\n", "        if False:\n"),
    # an object row declares the object WHOLE (T15)
    ('object-row-matches-any-object', " and pin_ok(row, 'old', objects[q][0]) and pin_ok(row, 'new', objects[q][1])", ""),
    ('object-row-covers-direct-members-only',
     "out = [path[:i] for i, ch in enumerate(path) if ch in '.[' and path[:i] in objects]",
     "out = [path[:path.rfind('.')]] if path.rfind('.') > 0 and path[:path.rfind('.')] in objects else []"),
    ('object-row-walked-member-by-member', "    if object_row(row):\n        return any(", "    if False:\n        return any("),
    # the joined gate of a merge point (T15): SHADOWED, CANCELLED, else UNEXPLAINED; NOT DECLARED 0
    ('joined-shadow-not-seen', "            known[hit[0]] += bool(known_member(km, path, x, y))\n            for j in hit[1:]:",
     "            known[hit[0]] += bool(known_member(km, path, x, y))\n            for j in hit[1:0]:"),
    ('joined-own-part-shadow-accepted', "other = {j: n for j, n in shadow.items() if part[j][0] != part[i][0]}",
     "other = dict(shadow)"),
    ('joined-cancel-not-seen', "if there_and_back(o, row, v) or there_and_back(row, o, v):", "if False:"),
    ('joined-cancel-without-partner',
     "            for path, v in ends:\n                if not re.search(row['path'], path):\n                    continue\n",
     "            for path, v in ends:\n                if re.search(row['path'], path):\n                    return 'CANCELLED', 'unmoved'\n"),
    ('joined-cancel-ignores-pins', "    if not (pin_ok(r1, 'old', v) and pin_ok(r2, 'new', v)):\n",
     "    return True\n    if not (pin_ok(r1, 'old', v) and pin_ok(r2, 'new', v)):\n"),
    ('joined-unexplained-passes', "return 1 if bad or verdict['UNEXPLAINED'] else 0", "return 1 if bad else 0"),
    ('joined-not-declared-ignored', "return 1 if bad or verdict['UNEXPLAINED'] else 0", "return 1 if verdict['UNEXPLAINED'] else 0"),
    # (T25) a fact named by what it states, a list item by its key whatever the list's length, the document whole, the known moves
    ('facts-by-position', "),\n            (('scope', 'kind'), ()))", "))"),
    ('scalar-list-by-position', "if (A or B) and not any(isinstance(x, (dict, list)) for x in A + B):", "if False:"),
    ('scalar-reorder-unseen', "if whole and len(out) == n0 and A != B:", "if False:"),
    ('list-against-absent-whole', "(isinstance(a, list) or isinstance(b, list)) and (a is None or a is ABSENT or isinstance(a, list)) and "
     "\\\n                (b is None or b is ABSENT or isinstance(b, list))", "isinstance(a, list) and isinstance(b, list)"),
    ('list-container-dropped', "if not whole and (len(out) == n0 or a is None or b is None):", "if False:"),
    ('told-apart-by-a-moved-member', "m = (both or tell)[0]", "m = tell[0]"),
    ('document-members-ignored', "for top in TOP + tuple(sorted((set(a) | set(b)) - set(TOP))):", "for top in TOP:"),
    ('known-root-move-not-said', "            elif r in said:\n                nknown += 1", "            elif False:\n                nknown += 1"),
    ('known-count-move-not-said', "                if known_member(km, path, x, y):\n                    nknown += 1",
     "                if False:\n                    nknown += 1"),
    ('known-takeover-any-host', "if h2 != h1 and h2 not in do and h2 in dn and h1 in dn:", "if h2 != h1:"),
    ('known-count-any-delta', "isinstance(y, int) and y - x == k", "isinstance(y, int)"),
    ('redundant-row-passes', "return 1 if bad or 0 in used or redundant else 0", "return 1 if bad or 0 in used else 0"),
    ('unreadable-index-accepted', "        raise BadIndex('%s: %s' % (p, e))", "        return None"),
)


def selftest_of(src, name):
    """profile_docgate's selftest() run from SRC (its schema the tool's own); rc, its output"""
    with tempfile.TemporaryDirectory(prefix='docgate_mut_') as d:
        p = os.path.join(d, 'profile_docgate_%s.py' % name.replace('-', '_'))
        with open(p, 'w', encoding='utf-8') as f:
            f.write(src)
        spec = importlib.util.spec_from_file_location('profile_docgate_%s' % name.replace('-', '_'), p)
        m = importlib.util.module_from_spec(spec)
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            try:
                spec.loader.exec_module(m)
                m.SCHEMA = os.path.join(HERE, '..', '..', 'src', 'common', 'status_schema_v1.json')
                rc = m.selftest()
            except Exception as e:      # a mutant that crashes the selftest is caught as well
                rc = 'crash: %s' % e
        return rc, buf.getvalue()


def main(argv):
    if argv[1:] in (['-h'], ['--help']):
        print(__doc__.strip())
        return 0
    if argv[1:]:
        print('test_profile_docgate.py: no argument is taken (%s)' % ' '.join(argv[1:]), file=sys.stderr)
        return 3
    src = open(TOOL, encoding='utf-8').read()
    rc, out = selftest_of(src, 'as_is')
    if rc != 0:
        print(out)
        print('test_profile_docgate: the selftest FAILS on the tool as it is (rc %s)' % rc)
        return 1
    print('  the selftest as it is: OK')
    bad = 0
    for name, needle, repl in MUTANTS:
        if src.count(needle) != 1:
            print('test_profile_docgate: BROKEN PROBE — mutant %s: its needle occurs %d times (must be once)' % (name, src.count(needle)))
            return 2
        rc, _ = selftest_of(src.replace(needle, repl), name)
        caught = rc != 0
        bad += not caught
        print('  MUTANT %-40s %s' % (name, 'caught' if caught else 'NOT CAUGHT'))
    print('test_profile_docgate: %d mutant(s), %d NOT CAUGHT' % (len(MUTANTS), bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
