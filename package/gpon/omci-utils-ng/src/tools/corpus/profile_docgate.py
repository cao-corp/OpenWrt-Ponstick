#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_docgate.py — THE RESOLVED-DOCUMENT GATE of the identity redesign (W1334 §5.0 / §5.1 C8; W1343 S1; T25): every resolved
profile document a tree's own round trip produces — omcid's `persona` member, its `owner` member (owner.json's, W1419 P1), its
export, the policy in force as the resolver laid it, per case — compared with an earlier tree's, member by member, against an
ALLOW-LIST written from the step's contract BEFORE the run. A difference no row names is NOT DECLARED; a row that matches nothing
is UNUSED; both fail. Built from W1334's docdump.py and W1343's docdiff_gate.py: the first form of step 1's proof let three
planted wrong values through (its rows allowed whole documents) — here a row that would allow a whole document is refused.

    profile_docgate.py dump --tree T --out D [--stock2 DIR]
        T = a built checkout (`make -s library` in T/omci-utils-ng): T's own tools/corpus/profile_roundtrip.py runs every case
        and each resolve is kept as D/<root>.json ({persona, owner, export, policy_in_force, …}) and THE INDEX D/_index (the
        library's devices in its order, every root's case name: what the gate reads to say the known moves); rc = the round
        trip's (2 = no dump: a tree without `resolve`, or a BROKEN round trip). --stock2: stock2's rootfs for a tree that is no
        git checkout (an archive copy).
    profile_docgate.py gate OLD NEW ALLOW.json
        ALLOW.json: [{"roots": REGEX, "path": REGEX, "old": JSON?, "new": JSON?, "absent": "old" | "new"?, "why": TEXT} |
                     {"roots": REGEX, "only": "old" | "new", "why": TEXT}, …] — a member path is dot-separated from a member of
        the document (`persona`, `owner`, `export`, `policy_in_force`, …); a list item is named BY ITS KEY (below) — `[m=v,…]`
        for an object item, `[=v]` for a scalar one — and, in a list of objects with no identity, `[i]` by position;
        `old` / `new` pin the value where given.
        NULL IS NOT ABSENT: a member one document lacks prints `(absent)`, a member present with null prints `null`, and the
        two are a difference. `absent: old|new` = the member is not there on that side (never with a pin of that side); a pin
        of null takes null or absent (no value either way — the form of every list written before the gate told them apart).
        AN OBJECT ROW (T15): a row whose `old` or `new` is an OBJECT declares the object WHOLE — it takes every member at or
        under an object its `path` matches when the object there equals its pin exactly (a member arriving inside a new
        object is walked member by member: this row is how such an arrival — a new fact — is declared in one row); a member
        under the path where the object differs from the pin is not taken by it.
        Every differing member of a common root must match ONE row (the first that does), else a KNOWN MOVE (below); every root
        only one side has, one `only` row or a known move. A row every member of which a known move takes is REDUNDANT and
        fails: the tool says those moves, a coder never writes them. Before the count line it names the known moves it said,
        the lists it compared by identity (and from where), the repeated identities it told apart, and the lists it compared
        by position.
    profile_docgate.py gate OLD NEW --joined ROWS.json…
        A MERGE POINT (T15): the row files of every part merged since OLD's commit, joined in the order given (each row
        tagged with its file and its index there). NOT DECLARED must be 0. A row is never failed as UNUSED here — each file
        was gated 0 unused on its own part's dumps; a row that takes no member is reported, one line each: SHADOWED (a member
        it would take was taken by an earlier row of ANOTHER part: both declared it), CANCELLED (a member it names is EQUAL at
        both ends on a root it names, and a row of another part names the same member with pins that chain — one moved it
        away, the other back) or UNEXPLAINED (neither: it matches nothing, or only its own part's rows shadow it); only an
        UNEXPLAINED row fails. A row the known moves make redundant is noted, not failed (its file predates them).
    profile_docgate.py --selftest      synthetic dumps: a clean pair, an undeclared member, a wrong pinned value, an unused row,
                                       an undeclared new root, a whole-document row, a mistyped row (rc 3 through main: a
                                       roots / path that does not compile, no roots, no object, a row file that is no JSON);
                                       by identity: the tree's schema (persona.cells by id; a cells[] row inserted is its
                                       members alone), the schema's keys, a reordered
                                       list (0), an inserted row (one row), an identity that changes (gone + new), a repeated
                                       identity told apart, two items nothing tells apart (refused), a list with no identity;
                                       the facts and the lists (T25): a fact inserted, a fact moved, a fact's list growing, a
                                       word joining, the same words reordered, a list arriving against an absent one and against
                                       a present null, a list leaving, a repeated scope + kind told apart by a member that did
                                       not move, a repeated scalar; the policy in force; the known moves (a new first device and
                                       one more device said, a row naming them REDUNDANT, no index, a host that is no new
                                       device, a count moving by 2, an unreadable index); null against absent: a new null
                                       member, a null member leaving, an object against a present null, rows with `absent`, a
                                       pin of null, the refused row forms; object rows (the object equal, another object, a
                                       nested one, one that leaves); the joined gate (a shadow by another part / only by its
                                       own, a move and its return, two moves that do not chain, an unmoved member no other part
                                       names, a row naming nothing, a member undeclared)
    test_profile_docgate.py            the selftest against each rule of the gate undone (its mutants)
rc 0 nothing undeclared, no unused and no redundant row (--joined: no UNEXPLAINED row) · 1 otherwise · 2 BROKEN PROBE (a dump
with no root, no common root, a row whose `path` matches an arbitrary member of BOTH documents, a list it cannot key, an
unreadable status schema or index, a row with `absent` naming no side or beside a pin of that side, or no dump at all) · 3 usage
(the arguments; a row file that is no JSON; a row that is no object, has no `roots`, or whose `roots` / `path` is no regular
expression).

BY ITS KEY, WHATEVER THE LIST'S LENGTH (W1334 §5.5: a new row is a member of its own and every member of an old row is still
compared; T25: a row names no position). An object item's identity is the first of `id` · `field` (+ `row` where the item carries
one) · `class` + `attr` · `name` · `uci` (+ `n`) · `scope` + `kind` that it declares: for a list of the `persona` and `owner`
members the STATUS SCHEMA (src/common/status_schema_v1.json, the tool's own tree) decides — the members declared, never nullable;
persona.cells by `id`, owner.changes by `uci` (+ `n`: the item's place in its list), persona.facts by `scope` + `kind` (a fact
is named by what it states) — and for a list the schema does not describe (the export) the items of both lists decide (every item
carries the members, none null: export.changes by `field` + `row`). A list of SCALARS is keyed by each value (`[=240]`; the k-th
repeat of a value `[=v#k]`; a string as it is when every item of both lists is one, else each item's JSON); the same values in
another order are ONE member, the list whole. Keyed, an inserted or reordered item is that item's members, never a cascade; an item
whose identity changes is the old item gone and a new one; a list ARRIVING or LEAVING against an absent or null one is keyed too
(each item's members; the container itself only where no item says it — [] against absent — or against a PRESENT null). An
identity repeated on either side (a row option: one entry per item; a fact of two grades) is told apart on both sides by the
first further member, in the item's order, whose values differ within each side and are the SAME on both sides (the items pair
by what did not move: a count that moved is that item's member, never a gone + new) — else the first whose values differ within
each side (a list item's text, where nothing else does); two items nothing tells apart, or a schema-keyed item without its
identity, is BROKEN PROBE (never a silent pick). An object against null (a new row, a new member object) is walked member by
member, so each member can be pinned.

THE KNOWN MOVES OF A LANDING (T25; the recipe's step 7), said by the tool from the two dumps' indexes, never rows: (1) a root's
persona.library.devices moving by EXACTLY the library's device count new - old (one more device: +1 on every root, A and B alike);
(2) a family's cases whose host is a NEW device (absent from the old library) while the old host is still in the new one — the
old host's `family:<s>@<old>[:switch]` roots only old and the new host's same cases only new, case for case and side for side.
Rows are read first; a member no row takes is then a known move or NOT DECLARED. Without an index on both sides nothing is said.

LIMITS. It sees what the round trip's cases resolve — the documents — not the wire (the corpus gate's) and not a device no case
resolves. It loads the tree's own profile_roundtrip.py and wraps its `resolve` (and `one_case`, for the index), so a tree without
`resolve`, or whose round trip is BROKEN, gives no dump (rc 2), and one without `one_case` gives no index (no known move said). A
list of OBJECTS without an identity is compared by position where the lengths agree and WHOLE where they do not (the gate names
those lists); a scalar list's order is one member, so a pure reorder needs its row even where the order means nothing. The known
moves are only the two above: a rows case's B root, a new device's own roots, `base.instances.words` stay rows; a row file holds no
row of a known move, so it reads rc 0 only where BOTH dumps carry an index (an old dump: re-dump its tree with this tool). An
OBJECT ROW pins the object as its part saw it: a member a later part adds to every such object (O5a (4)'s `switch` on every fact)
makes the end-to-end object another one at a merge point and the row takes nothing there — member rows survive it. The
identity rule reads the gate's own tree's schema: documents of a
tree whose schema keyed a list differently are compared by this tree's keys. The joined gate shows a CANCELLED move only where
the member is PRESENT and equal at both ends: a member that arrived and left again (absent at both ends) reads UNEXPLAINED; a
member two parts moved in sequence (A -> B, then B -> C) has two rows of which at most one matches the end-to-end move — a chain no
joined list holds (the other row reads SHADOWED or UNEXPLAINED, never passes quietly).
"""
import importlib.util
import json
import os
import re
import shutil
import sys
import tempfile


def dump(tree, out, stock2=None):
    p = os.path.join(tree, 'omci-utils-ng', 'tools', 'corpus', 'profile_roundtrip.py')
    if not os.path.exists(p):
        print('profile_docgate: BROKEN PROBE — %s does not exist' % p)
        return 2
    spec = importlib.util.spec_from_file_location('pr_docgate_%x' % abs(hash(tree)), p)
    pr = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pr)
    if not hasattr(pr, 'resolve') or not hasattr(pr, 'main'):
        print('profile_docgate: BROKEN PROBE — the tree\'s round trip has no resolve() / main()')
        return 2
    work = os.path.join(out, 'work')
    os.makedirs(work, exist_ok=True)
    orig = pr.resolve
    n = [0]
    index = {'devices': None, 'roots': {}}
    case = [None]

    def rec(binary, root):
        r = orig(binary, root)
        key = os.path.relpath(root, work).replace(os.sep, '__')
        with open(os.path.join(out, key + '.json'), 'w', encoding='utf-8') as f:
            json.dump(r, f, sort_keys=True, indent=1)
        if case[0] is not None:
            index['roots'][key] = case[0]
        n[0] += 1
        return r
    pr.resolve = rec
    if hasattr(pr, 'one_case'):   # (the case each root belongs to, and the library the round trip ran on: THE INDEX)
        one = pr.one_case

        def one_case(binary, w, name, library, *a, **k):
            if index['devices'] is None:
                index['devices'] = [d.get('name') for d in library.get('devices') or []]
            case[0] = name
            try:
                return one(binary, w, name, library, *a, **k)
            finally:
                case[0] = None
        pr.one_case = one_case
    if stock2:
        pr.stock2_dir = lambda: (pr._load('corpus_run_rt', os.path.join(pr.HERE, 'corpus_run.py')), stock2)
    rc = pr.main(['--work', work])
    if index['devices'] is not None:
        with open(os.path.join(out, INDEX), 'w', encoding='utf-8') as f:
            json.dump(index, f, sort_keys=True, indent=1)
    print('profile_docgate: %d resolved document(s) in %s; the round trip rc %s; the index: %s' % (
        n[0], out, rc, '%d device(s), %d root(s) named' % (len(index['devices']), len(index['roots']))
        if index['devices'] is not None else 'NONE (the tree\'s round trip has no one_case: no known move can be said)'))
    if not n[0]:
        return 2
    return rc


# THE IDENTITY RULE: what makes a list item the same item in two documents — the first of these whose REQUIRED members the item
# declares, with its OPTIONAL ones where the item carries them. Which lists it keys is DERIVED, never named: a list the status
# schema describes (the `persona` member: its persona.json section) by the schema's item, its identity members never nullable; a list it does not describe
# (the export) by the items of both lists, each carrying the members, never null. `scope` + `kind`: a fact of persona.facts (W1334
# part T25 — a fact row is named by what it states, never by its place in the list).
IDENTITY = ((('id',), ()), (('field',), ('row',)), (('class', 'attr'), ()), (('name',), ()), (('uci',), ('n',)),
            (('scope', 'kind'), ()))
# A LIST OF SCALARS (every item a string, number, bool or null) is keyed by each VALUE: a member `[=v]` (the k-th repeat of a value
# `[=v#k]`), so an item that joins or leaves is ONE member whatever the list's length; the same values in another order are ONE
# member, the list whole (its order moved: W1334 part T25)
SCALAR_KEY = 'value (scalars)'
TOP = ('persona', 'owner', 'export')   # (compared first; every other member of a dumped document after them)
# THE DUMP'S INDEX (beside its roots; no `.json`: never a root): the library's devices in its order and every root's case name, as
# the tree's own round trip ran it — what the gate reads to say a landing's KNOWN MOVES itself (W1334 part T25)
INDEX = '_index'
SCHEMA = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'common', 'status_schema_v1.json')


class Refused(Exception):
    """a list the gate cannot key: two items no member tells apart, or a schema-keyed item without its identity"""


def schema_lists(schema):
    """{list path: (required, optional, member order) | None} for every list of objects under the schema's `persona`
    section (persona.json, W1408)
    ('persona.cells', 'persona.facts[].rows', …); None = its item declares no identity (compared by position)"""
    defs = schema.get('defs') or {}
    out = {}

    def never_null(t):
        return isinstance(t, str) and not t.startswith('$') and not t.split('|')[0].endswith('?')

    def visit(x, path):
        if isinstance(x, dict):
            for k, v in x.items():
                if not k.startswith('__'):
                    visit(v, '%s.%s' % (path, k))
        elif isinstance(x, list) and x[:1] == ['list'] and len(x) >= 2:
            it = x[1]
            if isinstance(it, str) and it.startswith('$'):
                it = defs.get(it[1:])
            if isinstance(it, dict):
                out[path] = None
                for req, opt in IDENTITY:
                    if all(never_null(it.get(m)) for m in req):
                        out[path] = (req, tuple(m for m in opt if m in it), tuple(k for k in it if not k.startswith('__')))
                        break
                visit(it, path + '[]')
    for sec in ('persona', 'owner'):   # persona.json's section (W1408) and owner.json's (W1419 P1: the owner's settings as read)
        x = (schema.get('tools') or {}).get(sec)
        if isinstance(x, dict):
            visit(x, sec)
    return out


def scalar_keys(lst, strs):
    """{`[=v]` (its k-th repeat `[=v#k]`): v} of a list of scalars, in the list's order — v a string as it is when every item of BOTH
    lists is one (strs), else each item's JSON (1 and "1", null and "null" never one key)"""
    out, seen = {}, {}
    for x in lst:
        t = x if strs else json.dumps(x)
        seen[t] = seen.get(t, 0) + 1
        out['[=%s%s]' % (t, '#%d' % seen[t] if seen[t] > 1 else '')] = x
    return out


class _Absent:
    """a member a document does not have: never equal to null (present with the value null is another state)"""

    def __repr__(self):
        return '(absent)'


ABSENT = _Absent()


def show(v):
    return v if isinstance(v, str) else json.dumps(v, sort_keys=True)


def shown(v):
    """a member's value as the gate prints it: JSON, or (absent) for a member the document does not have"""
    return '(absent)' if v is ABSENT else json.dumps(v)[:120]


class Walk:
    """one comparison: the walk of two documents, and what it did with each list — keyed (by what, from where), compared by
    position (no identity), a repeated identity told apart (by which member)"""

    def __init__(self, lists):
        self.lists = lists
        self.keyed = {}
        self.positional = set()
        self.told_apart = {}
        self.objects = {}   # {path: (old, new)} of every object the walk met (one root at a time: the gate resets it)

    def identity(self, spath, a, b):
        """(required, optional, member order, source) of the two lists, or None: by position"""
        if spath in self.lists:
            ent = self.lists[spath]
            return ent + ('schema',) if ent else None
        items = a + b
        if not items or not all(isinstance(x, dict) for x in items):
            return None
        for req, opt in IDENTITY:
            if all(x.get(m) is not None for x in items for m in req):
                order = []
                for x in items:
                    order += [k for k in sorted(x) if k not in order]
                return req, tuple(m for m in opt if any(m in x for x in items)), tuple(order), 'items'
        return None

    def keyed_items(self, path, spath, a, b, ident):
        """({key: item}, {key: item}): key = `[m=v,…]` of the identity; an identity repeated on either side is told apart, on both,
        by the first further member (the item's order) whose values differ within it on each side — a row option's items, one
        entry per item (a synthetic row option's: the item's text, its `value`); nothing tells them apart: Refused, never a silent pick"""
        req, opt, order, _ = ident
        for x in a + b:
            if not isinstance(x, dict) or any(x.get(m) is None for m in req):
                raise Refused('%s: an item without its identity (%s): %s' % (path, '+'.join(req), json.dumps(x)[:120]))

        def ident_of(x):
            return json.dumps([x.get(m) for m in req + opt])

        def text(x, members):
            return ','.join('%s=%s' % (m, show(x[m])) for m in members if m in x)
        groups = {}
        for side, lst in ((0, a), (1, b)):
            for x in lst:
                groups.setdefault(ident_of(x), ([], []))[side].append(x)
        ext = {}

        def vals(grp, m):
            return sorted(json.dumps(x[m], sort_keys=True) for x in grp)
        for g, (ga, gb) in groups.items():
            if len(ga) < 2 and len(gb) < 2:
                continue
            tell = [m for m in order if m not in req + opt and all(all(m in x for x in grp) and
                                                                    len(set(vals(grp, m))) == len(grp) for grp in (ga, gb))]
            # (W1334 part T25: first a member whose values are the SAME on both sides — the items pair by what did not move; a
            # member that moved, a count above all, would read the moved item as gone + new)
            both = [m for m in tell if ga and gb and vals(ga, m) == vals(gb, m)]
            if not tell:
                raise Refused('%s: %d old / %d new items share the identity [%s] and no member tells them apart'
                              % (path, len(ga), len(gb), text((ga + gb)[0], req + opt)))
            m = (both or tell)[0]
            ext[g] = (m,)
            self.told_apart.setdefault('%s by %s' % (spath, m), set()).add(text((ga + gb)[0], req + opt))
        out = ({}, {})
        for side, lst in ((0, a), (1, b)):
            for x in lst:
                out[side]['[%s]' % text(x, req + opt + ext.get(ident_of(x), ()))] = x
        return out

    def walk(self, a, b, path, spath, out, same=None):
        """every differing member of a against b as (path, old, new) into out; spath = the path with every list index as [];
        a member one document does not have is ABSENT — a different state from a member present with null. `same`: a list
        that gets every EQUAL leaf as (path, value) — the joined gate's reading of a member that did not move. Every object
        met is kept in self.objects (an object row's declaration is of the object whole)"""
        if (isinstance(a, dict) or isinstance(b, dict)) and (a is None or a is ABSENT or isinstance(a, dict)) and \
                (b is None or b is ABSENT or isinstance(b, dict)):
            # an object against null or absent (a new row, a new member object): each member is a member, absent on the other side
            self.objects[path] = (a, b)
            A, B = (a if isinstance(a, dict) else {}), (b if isinstance(b, dict) else {})
            n0 = len(out)
            for k in sorted(set(A) | set(B)):
                self.walk(A.get(k, ABSENT), B.get(k, ABSENT), '%s.%s' % (path, k), '%s.%s' % (spath, k), out, same)
            # the container itself: {} against null / absent (no member says it), and an object against a PRESENT null (its
            # members read absent on the null side, which alone would not tell a null object from an absent one)
            if not (isinstance(a, dict) and isinstance(b, dict)) and (len(out) == n0 or a is None or b is None):
                out.append((path, a, b))
            return
        if (isinstance(a, list) or isinstance(b, list)) and (a is None or a is ABSENT or isinstance(a, list)) and \
                (b is None or b is ABSENT or isinstance(b, list)):
            # a list against a list — or against null or absent (a list that arrives or leaves: keyed too, W1334 part T25)
            A, B = (a if isinstance(a, list) else []), (b if isinstance(b, list) else [])
            whole = isinstance(a, list) and isinstance(b, list)
            n0 = len(out)
            if (A or B) and not any(isinstance(x, (dict, list)) for x in A + B):
                self.keyed[spath] = SCALAR_KEY
                strs = all(isinstance(y, str) for y in A + B)
                ka, kb = scalar_keys(A, strs), scalar_keys(B, strs)
                for k in list(ka) + [k for k in kb if k not in ka]:
                    self.walk(ka.get(k, ABSENT), kb.get(k, ABSENT), path + k, spath + '[]', out, same)
                if whole and len(out) == n0 and A != B:
                    out.append((path, a, b))   # (the same values in another order: the list whole, ONE member)
            else:
                ident = self.identity(spath, A, B)
                if ident:
                    self.keyed[spath] = '%s%s (%s)' % ('+'.join(ident[0]), ''.join('(+%s)' % m for m in ident[1]), ident[3])
                    ka, kb = self.keyed_items(path, spath, A, B, ident)
                    for k in list(ka) + [k for k in kb if k not in ka]:
                        self.walk(ka.get(k, ABSENT), kb.get(k, ABSENT), path + k, spath + '[]', out, same)
                elif whole and len(A) == len(B):
                    if A:
                        self.positional.add(spath)
                    for i, (x, y) in enumerate(zip(A, B)):
                        self.walk(x, y, '%s[%d]' % (path, i), spath + '[]', out, same)
                    return
                else:   # (no identity, a length that differs or one side no list: the list whole, ONE member)
                    if A or B:
                        self.positional.add(spath)
                    if a != b:
                        out.append((path, a, b))
                    elif same is not None:
                        same.append((path, a))
                    return
            # the container itself, as an object's: [] against null / absent (no item says it), and a list against a PRESENT null
            if not whole and (len(out) == n0 or a is None or b is None):
                out.append((path, a, b))
            return
        if a != b:
            out.append((path, a, b))
        elif same is not None:
            same.append((path, a))


def pin_ok(row, side, v):
    """does the row's pin of SIDE ('old' / 'new') take the value v? `absent: SIDE` = the member is not there; a pin of null takes
    null OR absent (no value either way: every list written before the gate told the two apart says null)"""
    if row.get('absent') == side and v is not ABSENT:
        return False
    if side not in row:
        return True
    if row[side] is None:
        return v is None or v is ABSENT
    return v is not ABSENT and row[side] == v


def bad_row(row):
    """a row the gate cannot read: its fault, or None"""
    if 'absent' in row and row['absent'] not in ('old', 'new'):
        return '`absent` is %r (old | new)' % (row['absent'],)
    if 'absent' in row and row['absent'] in row:
        return '`absent: %s` and a pin of %s' % (row['absent'], row['absent'])
    return None


def unreadable_row(row):
    """W1334 part R3a: a row the file's author mistyped — not an object, no `roots`, or a `roots` / `path` that is no string
    or no regular expression (Python's): its fault, or None. The usage error (rc 3), never a traceback"""
    if not isinstance(row, dict):
        return 'not an object'
    if 'roots' not in row:
        return 'no `roots`'
    for k in ('roots', 'path'):
        if k in row:
            if not isinstance(row[k], str):
                return '`%s` is no string' % k
            try:
                re.compile(row[k])
            except re.error as e:
                return '`%s` %r is no regular expression (%s)' % (k, row[k], e)
    return None


def roots(d):
    return {f[:-5] for f in os.listdir(d) if f.endswith('.json')} if os.path.isdir(d) else set()


def whole_document(row):
    """a row that would allow ANY member of both documents (what let step 1's planted values through)"""
    if 'path' not in row:
        return False
    r = re.compile(row['path'])   # (unreadable_row has refused a path that does not compile)
    return all(r.search(p) for p in ('persona.zz_any_member', 'owner.zz_any_member', 'export.zz_any_member', 'persona.zz[3].x',
                                     'owner.zz[3].x', 'export.zz.y'))


def load_lists(schema_path=None):
    schema_path = schema_path or SCHEMA
    try:
        lists = schema_lists(json.load(open(schema_path, encoding='utf-8')))
    except (OSError, ValueError) as e:
        print('profile_docgate: BROKEN PROBE — the status schema %s cannot be read: %s' % (schema_path, e))
        return None
    if not any(lists.values()):
        print('profile_docgate: BROKEN PROBE — the status schema %s states no keyed list under its persona section' % schema_path)
        return None
    return lists


def object_row(row):
    """a row whose `old` or `new` is an OBJECT declares the object WHOLE (T15): it takes every member at or under an object path
    its `path` matches when the object there equals its pin exactly; a member under it that differs from the declared object
    is not taken by it"""
    return isinstance(row.get('old'), dict) or isinstance(row.get('new'), dict)


def containers(path, objects):
    """the object paths a member lies at or under (each one the walk met): the path itself and each prefix that ends before a
    `.` or a `[`"""
    out = [path[:i] for i, ch in enumerate(path) if ch in '.[' and path[:i] in objects]
    return out + ([path] if path in objects else [])


def takes(row, root, path, x, y, objects):
    """does the row take the differing member (root, path, old x, new y)? objects: the root's objects (Walk.objects)"""
    if 'path' not in row or not re.search(row['roots'], root):
        return False
    if object_row(row):
        return any(re.search(row['path'], q) and pin_ok(row, 'old', objects[q][0]) and pin_ok(row, 'new', objects[q][1])
                   for q in containers(path, objects))
    return bool(re.search(row['path'], path)) and pin_ok(row, 'old', x) and pin_ok(row, 'new', y)


def there_and_back(r1, r2, v):
    """could row r1 have moved a member from v and row r2 moved it back to v? (each pin taking it; r1's new and r2's old, where
    both are pinned, the one value between; neither pin of a side a no-op)"""
    if not (pin_ok(r1, 'old', v) and pin_ok(r2, 'new', v)):
        return False
    if r1.get('new', ABSENT) is not ABSENT and r2.get('old', ABSENT) is not ABSENT and r1['new'] != r2['old']:
        return False
    return r1.get('new', ABSENT) != v and r2.get('old', ABSENT) != v


def load_rows(paths):
    """[(rows, part of each row)]: the rows of every file in order, each row's part = (its file's name, its index there)"""
    rows, part = [], []
    for p in paths:
        x = json.load(open(p, encoding='utf-8'))
        if not isinstance(x, list):
            return None, None
        name = os.path.basename(p)[:-5] if p.endswith('.json') else os.path.basename(p)
        rows += x
        part += [(name, k) for k in range(len(x))]
    return rows, part


class BadIndex(Exception):
    """a dump's index that cannot be read"""


def load_index(d):
    """the dump's index ({devices: [names, the library's order], roots: {root: case name}}), None where the dump has none (made
    before part T25, or by a round trip without one_case); BadIndex where it is there and unreadable"""
    p = os.path.join(d, INDEX)
    if not os.path.exists(p):
        return None
    try:
        x = json.load(open(p, encoding='utf-8'))
    except (OSError, ValueError) as e:
        raise BadIndex('%s: %s' % (p, e))
    if not (isinstance(x, dict) and isinstance(x.get('devices'), list) and isinstance(x.get('roots'), dict)):
        raise BadIndex('%s: not {devices: [...], roots: {...}}' % p)
    return x


FAMILY_CASE = re.compile(r'^family:([^@:]+)@([^:]+)(:.*)?$')   # (profile_roundtrip's `family:<s>@<d>[:<switch>]`)


def known_moves(io, inn, only_old, only_new):
    """THE KNOWN MOVES OF A LANDING, said by the tool from the two dumps' indexes (W1334 part T25; the recipe's step 7): (k, said,
    text) — k = the library's devices new - old (persona.library.devices moves by k on a root: one more device, +1 on every
    root), None without both indexes; said = {root only one side has: why} — a family's cases whose host is now a NEW device (in
    the new library, not the old) while the old host is still there: the old host's root and the new host's root of the same
    case (the family, the switch, the side) both said"""
    if io is None or inn is None:
        return None, {}, 'not said: %s (a dump made before part T25) — the moves are rows there' % (
            'neither dump has an index' if io is None and inn is None else 'OLD has no index' if io is None else
            'NEW has no index')
    do, dn = set(io['devices']), set(inn['devices'])
    k = len(inn['devices']) - len(io['devices'])

    def fam(index, rs):
        out = {}
        for r in rs:
            m = FAMILY_CASE.match(index['roots'].get(r) or '')
            if m:
                out[(m.group(1), m.group(3) or '', r.rsplit('__', 1)[-1])] = (r, m.group(2))
        return out
    fo, fn = fam(io, only_old), fam(inn, only_new)
    said, hosts = {}, {}
    for key, (r1, h1) in sorted(fo.items()):
        if key not in fn:
            continue
        r2, h2 = fn[key]
        if h2 != h1 and h2 not in do and h2 in dn and h1 in dn:
            why = 'family %s: its cases move from %s to %s, a new device' % (key[0], h1, h2)
            said[r1] = said[r2] = why
            hosts.setdefault(why, 0)
            hosts[why] += 1
    text = 'the library\'s devices %d -> %d (persona.library.devices %+d on a root)%s' % (
        len(io['devices']), len(inn['devices']), k, ''.join('; %s (%d case(s))' % kv for kv in sorted(hosts.items())))
    return k, said, text


def known_member(k, path, x, y):
    """is the differing member (path, old x, new y) THE KNOWN MOVE of the library's device count?"""
    return k and path == 'persona.library.devices' and isinstance(x, int) and isinstance(y, int) and y - x == k


def gate(old, new, allow_path, lists=None, joined=None):
    """the gate over ONE allow-list (allow_path), or — `joined`, a list of row files (a merge point: each part's own file, in
    the order given) — over their rows joined: NOT DECLARED must be 0; a row that takes no member is reported, SHADOWED (a
    member it would take was taken by an earlier row of another part), CANCELLED (a member it names is equal at both ends and
    a row of another part declares the move away or back) or UNEXPLAINED — and only an unexplained one fails"""
    lists = lists if lists is not None else load_lists()
    if lists is None:
        return 2
    try:
        if joined:
            allow, part = load_rows(joined)
        else:
            allow = json.load(open(allow_path, encoding='utf-8'))
            part = [('', k) for k in range(len(allow))] if isinstance(allow, list) else None
    except (OSError, ValueError) as e:
        print('profile_docgate: a row file does not read as JSON: %s' % e, file=sys.stderr)
        return 3
    if not isinstance(allow, list):
        print('profile_docgate: BROKEN PROBE — the allow-list is not a list of rows')
        return 2
    for i, row in enumerate(allow):
        if unreadable_row(row):
            print('profile_docgate: row %d of the allow-list: %s' % (i, unreadable_row(row)), file=sys.stderr)
            return 3
    for i, row in enumerate(allow):
        if whole_document(row):
            print('profile_docgate: BROKEN PROBE — row %d (%s) allows a whole document: path %r' % (i, row.get('why'), row['path']))
            return 2
        if bad_row(row):
            print('profile_docgate: BROKEN PROBE — row %d (%s): %s' % (i, row.get('why'), bad_row(row)))
            return 2
    ro, rn = roots(old), roots(new)
    if not ro or not rn:
        print('profile_docgate: BROKEN PROBE — a dump with no root (%s: %d, %s: %d)' % (old, len(ro), new, len(rn)))
        return 2
    common = ro & rn
    if not common:
        print('profile_docgate: BROKEN PROBE — no common root')
        return 2
    try:
        km, said, km_text = known_moves(load_index(old), load_index(new), ro - rn, rn - ro)
    except BadIndex as e:
        print('profile_docgate: BROKEN PROBE — an unreadable index: %s' % e)
        return 2
    known = [0] * len(allow)   # members / roots a row took that a known move would have taken: a row the tool says itself
    nknown = 0
    used = [0] * len(allow)
    shadow = [{} for _ in allow]   # (joined) {row that took it: members} per row that would take a member taken earlier
    unmoved = {}                   # (joined) {root: (the equal leaves, the objects)} — read only for a row that took nothing
    bad = []
    ndiff = nmem = 0
    for side, only in (('old', ro - rn), ('new', rn - ro)):
        for r in sorted(only):
            hit = [i for i, row in enumerate(allow) if row.get('only') == side and re.search(row['roots'], r)]
            if hit:
                used[hit[0]] += 1
                known[hit[0]] += r in said
                for j in hit[1:]:
                    shadow[j][hit[0]] = shadow[j].get(hit[0], 0) + 1
            elif r in said:
                nknown += 1
            else:
                bad.append('NOT DECLARED root only in %s: %s' % (side, r))
    w = Walk(lists)
    for r in sorted(common):
        a = json.load(open(os.path.join(old, r + '.json'), encoding='utf-8'))
        b = json.load(open(os.path.join(new, r + '.json'), encoding='utf-8'))
        d, same = [], [] if joined else None
        w.objects = {}
        try:
            # (persona, owner — owner.json's, W1419 P1 —, export, then every other member of the document: the policy in force as
            # the resolver laid it and the export's refusal — part T25: a member the gate does not compare is no member it sees)
            for top in TOP + tuple(sorted((set(a) | set(b)) - set(TOP))):
                w.walk(a.get(top, ABSENT), b.get(top, ABSENT), top, top, d, same)
        except Refused as e:
            print('profile_docgate: BROKEN PROBE — %s: %s' % (r, e))
            return 2
        if joined:
            unmoved[r] = (same, w.objects)
        ndiff += bool(d)
        nmem += len(d)
        for path, x, y in d:
            hit = [i for i, row in enumerate(allow) if takes(row, r, path, x, y, w.objects)] if joined else \
                next(([i] for i, row in enumerate(allow) if takes(row, r, path, x, y, w.objects)), [])
            if not hit:
                if known_member(km, path, x, y):
                    nknown += 1
                    continue
                bad.append('NOT DECLARED %s %s: %s -> %s' % (r, path, shown(x), shown(y)))
                continue
            used[hit[0]] += 1
            known[hit[0]] += bool(known_member(km, path, x, y))
            for j in hit[1:]:
                shadow[j][hit[0]] = shadow[j].get(hit[0], 0) + 1
    for b in bad:
        print(b)
    verdict = {'SHADOWED': 0, 'CANCELLED': 0, 'UNEXPLAINED': 0}
    redundant = [i for i, row in enumerate(allow) if used[i] and known[i] == used[i]]
    for i in redundant:
        print('%s row %d: every member it takes is a KNOWN MOVE the tool says itself (never a row: W1334 part T25) — %s' % (
            'NOTE (joined: not failed)' if joined else 'REDUNDANT', i, allow[i].get('why')))
    for i, row in enumerate(allow):
        if used[i]:
            continue
        if not joined:
            print('UNUSED row %d: %s' % (i, row.get('why')))
            continue
        kind, text = unmatched(i, row, allow, part, shadow[i], unmoved)
        verdict[kind] += 1
        print('%s row %d (%s row %d): %s — %s' % (kind, i, part[i][0], part[i][1], text, (row.get('why') or '')[:100]))
    print('profile_docgate: KNOWN MOVES (said by the tool): %s; %d member(s) / root(s) taken by them' % (km_text, nknown))
    print('profile_docgate: lists compared BY IDENTITY: %s' % ('; '.join('%s by %s' % kv for kv in sorted(w.keyed.items())) or 'none'))
    for k, ids in sorted(w.told_apart.items()):
        print('profile_docgate: a repeated identity told apart, %s: %s' % (k, ', '.join(sorted(ids))))
    print('profile_docgate: lists compared BY POSITION (no identity; a length change is one member): %s'
          % (', '.join(sorted(w.positional)) or 'none'))
    if joined:
        print('profile_docgate: JOINED %d row file(s): %d common root(s), %d differ in %d member(s); %d root(s) only old, %d only '
              'new; %d by a known move; %d NOT DECLARED; %d row(s) of %d took no member: %d SHADOWED, %d CANCELLED, %d UNEXPLAINED' % (
                  len(joined), len(common), ndiff, nmem, len(ro - rn), len(rn - ro), nknown, len(bad), used.count(0), len(allow),
                  verdict['SHADOWED'], verdict['CANCELLED'], verdict['UNEXPLAINED']))
        return 1 if bad or verdict['UNEXPLAINED'] else 0
    print('profile_docgate: %d common root(s), %d differ in %d member(s); %d root(s) only old, %d only new; %d by a known move; '
          '%d NOT DECLARED, %d UNUSED row(s) of %d, %d REDUNDANT' % (len(common), ndiff, nmem, len(ro - rn), len(rn - ro), nknown,
                                                                   len(bad), used.count(0), len(allow), len(redundant)))
    return 1 if bad or 0 in used or redundant else 0


def unmatched(i, row, allow, part, shadow, unmoved):
    """(SHADOWED | CANCELLED | UNEXPLAINED, what shows it) for a joined row that took no member"""
    other = {j: n for j, n in shadow.items() if part[j][0] != part[i][0]}
    if other:
        return 'SHADOWED', 'by ' + ', '.join('row %d (%s row %d) %d member(s)' % (j, part[j][0], part[j][1], n)
                                            for j, n in sorted(other.items()))
    if 'path' in row:
        for r, (same, objects) in sorted(unmoved.items()):
            if not re.search(row['roots'], r):
                continue
            ends = [(q, o[0]) for q, o in objects.items() if o[0] == o[1]] if object_row(row) else same
            for path, v in ends:
                if not re.search(row['path'], path):
                    continue
                for j, o in enumerate(allow):
                    if part[j][0] == part[i][0] or 'path' not in o or not re.search(o['roots'], r) or \
                            not re.search(o['path'], path) or object_row(o) != object_row(row):
                        continue
                    if there_and_back(o, row, v) or there_and_back(row, o, v):
                        return 'CANCELLED', 'with row %d (%s row %d): %s on %s is %s at both ends' % (
                            j, part[j][0], part[j][1], path, r, shown(v))
    why = ('shadowed only by its own part\'s row(s) %s' % ', '.join(str(j) for j in sorted(shadow))) if shadow else \
        'it takes no member, no other part\'s row takes one it would, and no member it names moved and came back'
    return 'UNEXPLAINED', why


def selftest():
    fails = 0
    d = tempfile.mkdtemp(prefix='docgate_')
    try:
        def put(side, root, persona, export=None):
            os.makedirs(os.path.join(d, side), exist_ok=True)
            json.dump({'persona': persona, 'export': export or {}}, open(os.path.join(d, side, root + '.json'), 'w'))

        def allow(rows):
            p = os.path.join(d, 'allow.json')
            json.dump(rows, open(p, 'w'))
            return p
        put('a', 'device__x__name', {'omcc': 160, 'key': 'k1'}, {'device': {'omcc': 160}})
        put('a', 'device__y__name', {'omcc': 128})
        put('b', 'device__x__name', {'omcc': 162, 'key': 'k2'}, {'device': {'omcc': 162}})
        put('b', 'device__y__name', {'omcc': 128})
        A, B = os.path.join(d, 'a'), os.path.join(d, 'b')
        good = [{'roots': '^device__x__', 'path': r'^(persona|export\.device)\.omcc$', 'old': 160, 'new': 162, 'why': 'the OMCC'},
                {'roots': '^device__x__', 'path': r'^persona\.key$', 'why': 'the key follows'}]
        cases = [
            ('a clean pair (every difference declared, every row used) -> 0', gate(A, B, allow(good)), 0),
            ('an undeclared member -> 1', gate(A, B, allow(good[:1])), 1),
            ('a declared path whose new value is another -> 1', gate(A, B, allow([dict(good[0], new=161), good[1]])), 1),
            ('an unused row -> 1', gate(A, B, allow(good + [{'roots': 'zz', 'path': r'^persona\.x$', 'why': 'nothing'}])), 1),
        ]
        put('b', 'device__z__name', {'omcc': 1})
        cases.append(('an undeclared new root -> 1', gate(A, B, allow(good)), 1))
        cases.append(('a whole-document row -> 2', gate(A, B, allow(good + [{'roots': '.', 'path': '.', 'why': 'all'}])), 2))
        # W1334 part R3a: a mistyped row is the usage error (rc 3), never a traceback — through main(), as the shell sees it
        bad_json = os.path.join(d, 'bad.json')
        open(bad_json, 'w').write('[{"roots": ')
        for what, rows_or_file, want in (
                ('a roots regex that does not compile (an unterminated class)', [{'roots': '^x__[A$', 'only': 'new', 'why': 'w'}], 3),
                ('a path regex that does not compile', good + [{'roots': '.', 'path': '(persona', 'why': 'w'}], 3),
                ('a row with no roots', good + [{'path': r'^persona\.x$', 'why': 'w'}], 3),
                ('a row that is no object', good + ['^persona'], 3),
                ('a row file that is no JSON', bad_json, 3)):
            f = rows_or_file if isinstance(rows_or_file, str) else allow(rows_or_file)
            cases.append(('%s -> %d (gate)' % (what, want), main(['profile_docgate.py', 'gate', A, B, f]), want))
            cases.append(('%s -> %d (--joined)' % (what, want), main(['profile_docgate.py', 'gate', A, B, '--joined', f]), want))
        os.remove(os.path.join(d, 'b', 'device__z__name.json'))
        cases.append(('a dump with no root -> 2', gate(A, os.path.join(d, 'empty'), allow(good)), 2))
        # BY IDENTITY: a synthetic schema — `cells` keyed by id, `changes` by field, `facts` none, `local` a NULLABLE name
        sch = {'tools': {'persona': {
            'cells': ['list', {'id': 'str|diagnostic', 'v': 'int|diagnostic'}, None],
            'changes': ['list', {'uci': 'str|diagnostic', 'value': 'str|own', 'field': 'str|diagnostic'}, None],
            'facts': ['list', {'kind': 'str|diagnostic', 'name': 'str?|diagnostic', 'n': 'int|diagnostic'}, None]}}}
        L = schema_lists(sch)
        cases.append(('the schema: cells by id, changes by field, a list whose name is nullable by position',
                      L == {'persona.cells': (('id',), (), ('id', 'v')),
                            'persona.changes': (('field',), (), ('uci', 'value', 'field')), 'persona.facts': None}, True))
        R = schema_lists(json.load(open(SCHEMA, encoding='utf-8')))
        cases.append(('the tree\'s schema: persona.cells by id, owner.changes by uci (+n), no persona.changes',
                      ((R.get('persona.cells') or ())[:2], (R.get('owner.changes') or ())[:2], 'persona.changes' in R) ==
                      ((('id',), ()), (('uci',), ('n',)), False), True))
        # W1334 part R3a: on the tree's own schema, a cells[] list that gains a row is a member of its own — every new member
        # under that row's id, no other row's member moved (the rows reordered too)
        CR = [{'id': i, 'model': {'class': 'diagnostic', 'value': v, 'hex': None, 'state': 'value', 'source': 'module',
                                  'words': None, 'inferred': None}, 'owner': None,
               'in_force': {'class': 'diagnostic', 'value': v, 'hex': None, 'from': 'module'}, 'same': None, 'runs': None}
              for i, v in (('vendor_id', 'SPGA'), ('omcc', '160'))]
        wt, out = Walk(R), []
        wt.walk({'cells': CR}, {'cells': [CR[1], dict(CR[0], id='tm_option'), CR[0]]}, 'persona', 'persona', out)
        cases.append(('the tree\'s schema: a cells[] row inserted (the list reordered too) -> its members alone, under its id',
                      (len(out) > 0 and all(p.startswith('persona.cells[id=tm_option].') and x is ABSENT for p, x, _ in out),
                       wt.keyed.get('persona.cells')), (True, 'id (schema)')))

        def diffs(pa, pb, ea=None, eb=None):
            w, out = Walk(L), []
            w.walk(pa, pb, 'persona', 'persona', out)
            w.walk(ea, eb, 'export', 'export', out)
            return w, out
        P0 = [{'id': 'a', 'v': 1}, {'id': 'b', 'v': 2}]
        w, out = diffs({'cells': P0}, {'cells': P0[::-1]})
        cases.append(('a reordered keyed list -> 0 differences', out, []))
        w, out = diffs({'cells': P0}, {'cells': P0[:1] + [{'id': 'c', 'v': 3}] + P0[1:]})
        cases.append(('an inserted row -> ONE row, each member its own: [id=c].id, [id=c].v',
                      sorted(p for p, _, _ in out), ['persona.cells[id=c].id', 'persona.cells[id=c].v']))
        w, out = diffs({'cells': P0}, {'cells': [{'id': 'z', 'v': 1}, P0[1]]})
        cases.append(('a row whose identity changes -> the old row gone, a new one',
                      sorted({p.split('].')[0] + ']' for p, _, _ in out}), ['persona.cells[id=a]', 'persona.cells[id=z]']))
        C0 = [{'uci': 'u', 'value': '1', 'field': 'f'}, {'uci': 'u', 'value': '2', 'field': 'f'}, {'uci': 'w', 'value': 'x', 'field': 'g'}]
        w, out = diffs({'changes': C0}, {'changes': C0[::-1]})
        cases.append(('a repeated identity (a row option\'s items) told apart by value; reordered -> 0 differences',
                      (out, w.told_apart), ([], {'persona.changes by value': {'field=f'}})))
        w, out = diffs({'changes': C0}, {'changes': [dict(C0[0], value='3')] + C0[1:]})
        cases.append(('a repeated identity whose item changes -> [field=f,value=1] gone, [field=f,value=3] new',
                      sorted({p.split('].')[0] + ']' for p, _, _ in out}),
                      ['persona.changes[field=f,value=1]', 'persona.changes[field=f,value=3]']))
        try:
            diffs({'changes': C0 + C0[:1]}, {'changes': C0})
            cases.append(('two items no member tells apart -> refused', 'not refused', 'Refused'))
        except Refused:
            cases.append(('two items no member tells apart -> refused', 'Refused', 'Refused'))
        try:
            diffs({'cells': P0 + [{'v': 9}]}, {'cells': P0})
            cases.append(('a schema-keyed item without its identity -> refused', 'not refused', 'Refused'))
        except Refused:
            cases.append(('a schema-keyed item without its identity -> refused', 'Refused', 'Refused'))
        F0 = [{'kind': 'k', 'name': 'a', 'n': 1}, {'kind': 'k', 'name': 'b', 'n': 2}]
        w, out = diffs({'facts': F0}, {'facts': F0[::-1]})
        cases.append(('a list the schema keys by nothing stays positional (named so), whatever its items carry',
                      (len(out), sorted(w.positional)), (4, ['persona.facts'])))
        E0 = [{'field': 'policy', 'row': '+a'}, {'field': 'policy', 'row': '+b'}, {'field': 'omcc', 'to': '160'}]
        w, out = diffs({}, {}, {'changes': E0}, {'changes': E0[::-1] + [{'field': 'policy', 'row': '+c'}]})
        cases.append(('an export list (no schema) keyed by its items: field (+row)',
                      (sorted(p for p, _, _ in out), w.keyed.get('export.changes')),
                      (['export.changes[field=policy,row=+c].field', 'export.changes[field=policy,row=+c].row'], 'field(+row) (items)')))
        put('a', 'device__x__name', {'omcc': 160, 'key': 'k1', 'cells': P0 + [{'id': 'c', 'v': 0}]}, {'device': {'omcc': 160}})
        put('b', 'device__x__name', {'omcc': 162, 'key': 'k2', 'cells': [{'id': 'b', 'v': 2}, {'id': 'a', 'v': 5}, {'id': 'c', 'v': 0}, {'id': 'd', 'v': 4}]},
            {'device': {'omcc': 162}})
        rows = good + [{'roots': '.', 'path': r'^persona\.cells\[id=a\]\.v$', 'old': 1, 'new': 5, 'why': 'a moved'},
                       {'roots': '.', 'path': r'^persona\.cells\[id=d\]\.(id|v)$', 'old': None, 'why': 'a new row d'}]
        cases.append(('the gate on keyed rows: a reordered list, one changed member, one new row, each declared -> 0',
                      gate(A, B, allow(rows), L), 0))
        cases.append(('… the new row undeclared -> 1', gate(A, B, allow(rows[:-1]), L), 1))
        put('a', 'device__y__name', {'omcc': 128, 'cells': P0 + P0[:1]})
        put('b', 'device__y__name', {'omcc': 128, 'cells': P0})
        cases.append(('… two rows with one identity -> 2 (refused, never a silent pick)', gate(A, B, allow(rows), L), 2))
        # NULL IS NOT ABSENT: a member present with null and a member the document lacks are two states
        w, out = diffs({'family': {'name': 'x'}}, {'family': {'name': 'x', 'label': None}, 'code': None})
        cases.append(('a new member whose value is null -> a difference (absent -> null), at every depth',
                      out, [('persona.code', ABSENT, None), ('persona.family.label', ABSENT, None)]))
        w, out = diffs({'family': {'name': 'x', 'label': None}}, {'family': {'name': 'x'}})
        cases.append(('a member present with null that leaves -> a difference (null -> absent)',
                      out, [('persona.family.label', None, ABSENT)]))
        w, out = diffs({'cells': P0}, {'cells': P0 + [{'id': 'c', 'v': None}]})
        cases.append(('a new keyed row whose member is null -> that member too',
                      out, [('persona.cells[id=c].id', ABSENT, 'c'), ('persona.cells[id=c].v', ABSENT, None)]))
        w, out = diffs({'family': None}, {'family': {'name': 'x'}})
        cases.append(('an object against a PRESENT null -> its members and the container',
                      out, [('persona.family.name', ABSENT, 'x'), ('persona.family', None, {'name': 'x'})]))
        w, out = diffs({}, {'family': {}})
        cases.append(('{} against absent -> the container', out, [('persona.family', ABSENT, {})]))
        put('a', 'device__x__name', {'omcc': 160, 'key': 'k1'}, {'device': {'omcc': 160}})
        put('b', 'device__x__name', {'omcc': 162, 'key': 'k2', 'label': None}, {'device': {'omcc': 162}})
        put('a', 'device__y__name', {'omcc': 128, 'label': None})
        put('b', 'device__y__name', {'omcc': 128})
        nul = [{'roots': '^device__x__', 'path': r'^persona\.label$', 'absent': 'old', 'new': None, 'why': 'a new member, null'},
               {'roots': '^device__y__', 'path': r'^persona\.label$', 'old': None, 'absent': 'new', 'why': 'a null member leaves'}]
        cases.append(('the gate: a new null member and a leaving null member, each declared with `absent` -> 0',
                      gate(A, B, allow(good + nul), L), 0))
        cases.append(('… undeclared -> 1 (two NOT DECLARED, where the walk that read null for absent saw nothing)',
                      gate(A, B, allow(good), L), 1))
        cases.append(('… a pin of null takes absent too (the form lists before this one were written in) -> 0',
                      gate(A, B, allow(good + [{'roots': '^device__', 'path': r'^persona\.label$', 'old': None, 'new': None,
                                                'why': 'null either way'}]), L), 0))
        cases.append(('… `absent` on the side that HAS the member -> 1',
                      gate(A, B, allow(good + [{'roots': '^device__x__', 'path': r'^persona\.label$', 'absent': 'new', 'why': 'w'},
                                               nul[1]]), L), 1))
        cases.append(('… a row with `absent` and a pin of that side -> 2', gate(A, B, allow(good + [dict(nul[0], old=None)] + nul[1:]), L), 2))
        cases.append(('… `absent` naming no side -> 2', gate(A, B, allow(good + [dict(nul[0], absent='x')] + nul[1:]), L), 2))
        # (T15) AN OBJECT ROW: a row whose `new` (or `old`) is an object declares the object WHOLE
        inst = {'held': False, 'known': 'no', 'source': 'module', 'words': None}
        put('a', 'device__x__name', {'omcc': 160, 'key': 'k1', 'base': {'by': 'owner'}}, {'device': {'omcc': 160}})
        put('b', 'device__x__name', {'omcc': 162, 'key': 'k2', 'base': {'by': 'owner', 'instances': inst,
                                                                        'deep': {'a': 1, 'b': {'c': 2}}}}, {'device': {'omcc': 162}})
        put('a', 'device__y__name', {'omcc': 128})
        put('b', 'device__y__name', {'omcc': 128})
        orow = {'roots': '^device__x__', 'path': r'^persona\.base\.instances$', 'new': inst, 'why': 'arrives, the object whole'}
        drow = {'roots': '^device__x__', 'path': r'^persona\.base\.deep$', 'new': {'a': 1, 'b': {'c': 2}}, 'why': 'nested, whole'}
        cases.append(('an object row: its object equal at the path -> every member under it taken (null words included) -> 0',
                      gate(A, B, allow(good + [orow, drow]), L), 0))
        cases.append(('… the object row declaring ANOTHER object (one member differs) -> its members NOT DECLARED -> 1',
                      gate(A, B, allow(good + [dict(orow, new=dict(inst, known='text')), drow]), L), 1))
        cases.append(('… a nested object declared whole: the member two levels under it is taken too -> 0',
                      gate(A, B, allow(good + [orow, drow]), L) == 0 and gate(A, B, allow(good + [orow]), L) == 1, True))
        put('a', 'device__y__name', {'omcc': 128, 'gone': {'p': 1}})
        cases.append(('… an object row pinning `old` (an object that leaves) -> 0',
                      gate(A, B, allow(good + [orow, drow, {'roots': '^device__y__', 'path': r'^persona\.gone$',
                                                           'old': {'p': 1}, 'why': 'leaves'}]), L), 0))
        put('a', 'device__y__name', {'omcc': 128})
        # (T15) THE JOINED GATE (a merge point): NOT DECLARED must be 0; a row that takes nothing is SHADOWED, CANCELLED or fails
        put('a', 'device__x__name', {'omcc': 160, 'key': 'k1', 'tm': 0, 'pad': 'n'}, {'device': {'omcc': 160}})
        put('b', 'device__x__name', {'omcc': 162, 'key': 'k2', 'tm': 0, 'pad': 'n'}, {'device': {'omcc': 162}})

        def parts(*files):
            out = []
            for k, rows in enumerate(files):
                p = os.path.join(d, 'P%d.json' % k)
                json.dump(rows, open(p, 'w'))
                out.append(p)
            return out
        key2 = dict(good[1], why='the key, again')
        cases.append(('joined: a member two parts declare -> the later row SHADOWED by the earlier part\'s -> 0',
                      gate(A, B, None, L, joined=parts(good, [key2])), 0))
        cases.append(('joined: a row shadowed only by its OWN part\'s row -> UNEXPLAINED -> 1',
                      gate(A, B, None, L, joined=parts(good + [key2])), 1))
        there = {'roots': '^device__x__', 'path': r'^persona\.tm$', 'old': 0, 'new': 2, 'why': 'retired: the template\'s 2'}
        back = {'roots': '^device__x__', 'path': r'^persona\.tm$', 'old': 2, 'new': 0, 'why': 'the profile\'s cell: 0 again'}
        cases.append(('joined: a member one part moved and a later part moved back (equal at both ends) -> CANCELLED -> 0',
                      gate(A, B, None, L, joined=parts(good, [there], [back])), 0))
        cases.append(('joined: … the two moves do not chain (0 -> 2, then 3 -> 0) -> UNEXPLAINED -> 1',
                      gate(A, B, None, L, joined=parts(good, [there], [dict(back, old=3)])), 1))
        cases.append(('joined: a row naming an unmoved member, no other part\'s row -> UNEXPLAINED -> 1',
                      gate(A, B, None, L, joined=parts(good, [back])), 1))
        cases.append(('joined: a row naming nothing at all -> UNEXPLAINED -> 1',
                      gate(A, B, None, L, joined=parts(good, [{'roots': 'zz', 'path': r'^persona\.x$', 'why': 'nothing'}])), 1))
        cases.append(('joined: an undeclared member (every other row explained) -> NOT DECLARED -> 1',
                      gate(A, B, None, L, joined=parts(good[:1], [there], [back])), 1))
        # (T25) A FACT IS NAMED BY WHAT IT STATES: persona.facts keyed by scope + kind (the tree's schema: no position names a fact)
        cases.append(('the tree\'s schema: persona.facts by scope + kind', (R.get('persona.facts') or ())[:2],
                      (('scope', 'kind'), ())))
        FL = {'persona.facts': (('scope', 'kind'), (), ('scope', 'kind', 'n', 'items', 'evidence'))}

        def fct(kind, n, items=None, ev='model', scope='model'):
            return {'scope': scope, 'kind': kind, 'n': n, 'items': items, 'evidence': ev}
        F1 = [fct('policy', 2, ['unknown_class=4', 'absent_instance=5']), fct('classes', 3, [2, 5, 6])]

        def fdiffs(fa, fb):
            w, out = Walk(FL), []
            w.walk(fa, fb, 'persona', 'persona', out)
            return w, out
        w, out = fdiffs({'facts': F1}, {'facts': F1[:1] + [fct('instances', 9, None, 'provisional')] + F1[1:]})
        cases.append(('a fact inserted -> its own members only, keyed [scope=model,kind=instances] (never a cascade of positions)',
                      sorted({p.split('].')[0] + ']' for p, _, _ in out}), ['persona.facts[scope=model,kind=instances]']))
        w, out = fdiffs({'facts': F1}, {'facts': F1[::-1]})
        cases.append(('a fact moved (the same facts in another order) -> 0 differences', out, []))
        w, out = fdiffs({'facts': F1}, {'facts': [F1[0], fct('classes', 5, [2, 5, 6, 240, 244])]})
        cases.append(('a fact\'s list grows (3 -> 5 classes) -> n, and each class that joins its own member [=240], [=244]',
                      out, [('persona.facts[scope=model,kind=classes].items[=240]', ABSENT, 240),
                            ('persona.facts[scope=model,kind=classes].items[=244]', ABSENT, 244),
                            ('persona.facts[scope=model,kind=classes].n', 3, 5)]))
        w, out = fdiffs({'facts': F1}, {'facts': [fct('policy', 3, ['unknown_class=4', 'absent_instance=5', 'cp_type_any']), F1[1]]})
        cases.append(('a word joins a fact\'s word list -> ONE member [=cp_type_any] (and n)',
                      out, [('persona.facts[scope=model,kind=policy].items[=cp_type_any]', ABSENT, 'cp_type_any'),
                            ('persona.facts[scope=model,kind=policy].n', 2, 3)]))
        w, out = fdiffs({'facts': F1}, {'facts': [fct('policy', 2, ['absent_instance=5', 'unknown_class=4']), F1[1]]})
        cases.append(('the same words in another order -> ONE member, the list whole',
                      [p for p, _, _ in out], ['persona.facts[scope=model,kind=policy].items']))
        w, out = fdiffs({}, {'facts': F1[:1]})
        cases.append(('a list arriving against an absent one is keyed too -> each fact\'s members, no container',
                      sorted({p.split('].')[0] + ']' for p, _, _ in out}), ['persona.facts[scope=model,kind=policy]']))
        w, out = fdiffs({'facts': [fct('classes', 3, None)]}, {'facts': [fct('classes', 3, [7])]})
        cases.append(('a list arriving against a PRESENT null -> its items and the container',
                      out, [('persona.facts[scope=model,kind=classes].items[=7]', ABSENT, 7),
                            ('persona.facts[scope=model,kind=classes].items', None, [7])]))
        w, out = fdiffs({'facts': [fct('classes', 1, [7])]}, {})
        cases.append(('a list leaving -> keyed: each item gone', out,
                      [('persona.facts[scope=model,kind=classes].evidence', 'model', ABSENT),
                       ('persona.facts[scope=model,kind=classes].items[=7]', 7, ABSENT),
                       ('persona.facts[scope=model,kind=classes].kind', 'classes', ABSENT),
                       ('persona.facts[scope=model,kind=classes].n', 1, ABSENT),
                       ('persona.facts[scope=model,kind=classes].scope', 'model', ABSENT)]))
        D2 = [fct('classes', 162, None, 'model'), fct('classes', 13, None, 'provisional')]
        w, out = fdiffs({'facts': D2}, {'facts': [fct('classes', 13, None, 'provisional'), fct('classes', 163, None, 'model')]})
        cases.append(('a repeated scope + kind told apart by a member the same on both sides (evidence), not by the count that '
                      'moved -> ONE member', (out, w.told_apart),
                      ([('persona.facts[scope=model,kind=classes,evidence=model].n', 162, 163)],
                       {'persona.facts by evidence': {'scope=model,kind=classes'}})))
        w, out = fdiffs({'l': [1, 1, 2]}, {'l': [1, 2, 1, 1]})
        cases.append(('a repeated value of a scalar list: its repeats counted -> [=1#3]', out, [('persona.l[=1#3]', ABSENT, 1)]))
        # (T25) EVERY MEMBER OF THE DOCUMENT: the policy in force (and every other top-level member) is compared
        P = os.path.join(d, 'p')

        def pdoc(side, root, pif, devices=95, extra=None):
            os.makedirs(os.path.join(P, side), exist_ok=True)
            doc = {'persona': {'library': {'devices': devices}}, 'export': {}, 'owner': {}, 'policy_in_force': pif}
            doc.update(extra or {})
            json.dump(doc, open(os.path.join(P, side, root + '.json'), 'w'))
        pdoc('a', 'cases__device_m_name__A', ['unknown_class=4'])
        pdoc('b', 'cases__device_m_name__A', ['unknown_class=4', 'cp_type_any'])
        PA, PB = os.path.join(P, 'a'), os.path.join(P, 'b')
        prow = {'roots': '^cases__device_m_', 'path': r'^policy_in_force\[=cp_type_any\]$', 'absent': 'old', 'new': 'cp_type_any',
                'why': 'the model states cp_type_any'}
        cases.append(('policy_in_force compared: a word laid -> NOT DECLARED without its row -> 1', gate(PA, PB, allow([]), FL), 1))
        cases.append(('… with its row ([=cp_type_any], no position) -> 0', gate(PA, PB, allow([prow]), FL), 0))
        # (T25) THE KNOWN MOVES, said by the tool from the dumps' indexes: one more device (+1 on every root) and a family's
        # cases taken over by a new first device
        K = os.path.join(d, 'k')

        def kdump(side, devices, roots_cases):
            os.makedirs(os.path.join(K, side), exist_ok=True)
            for r, (case, n) in roots_cases.items():
                json.dump({'persona': {'library': {'devices': n}}, 'export': {}}, open(os.path.join(K, side, r + '.json'), 'w'))
            json.dump({'devices': devices, 'roots': {r: c for r, (c, _) in roots_cases.items()}},
                      open(os.path.join(K, side, INDEX), 'w'))
        old_dev = ['m_old', 'z_host', 'lab']
        new_dev = ['a_new', 'm_old', 'z_host', 'lab']
        OLDR = {'cases__device_m_old_name__A': ('device:m_old:name', 3), 'cases__device_m_old_name__B': ('device:m_old:name', 4),
                'cases__family_x_z_host__A': ('family:x@z_host', 3),
                'cases__family_x_z_host__family.policy__A': ('family:x@z_host:+family.policy', 3)}
        kdump('a', old_dev, OLDR)
        kdump('b', new_dev, {'cases__device_m_old_name__A': ('device:m_old:name', 4), 'cases__device_m_old_name__B': ('device:m_old:name', 5),
                             'cases__family_x_a_new__A': ('family:x@a_new', 4),
                             'cases__family_x_a_new__family.policy__A': ('family:x@a_new:+family.policy', 4),
                             'cases__device_a_new_name__A': ('device:a_new:name', 4)})
        KA, KB = os.path.join(K, 'a'), os.path.join(K, 'b')
        newdev = {'roots': '^cases__device_a_new_', 'only': 'new', 'why': 'the new device\'s own cases'}
        cases.append(('known moves: library.devices +1 on every root and the family\'s cases taken over by the new first device, '
                      'said by the tool — only the new device\'s own roots a row -> 0', gate(KA, KB, allow([newdev]), FL), 0))
        cases.append(('… a row naming the device count (a move the tool says) -> REDUNDANT -> 1',
                      gate(KA, KB, allow([newdev, {'roots': '^cases__', 'path': r'^persona\.library\.devices$', 'why': 'w'}]), FL), 1))
        os.remove(os.path.join(KA, INDEX))
        cases.append(('… OLD without an index (a dump before part T25): the moves are NOT said -> NOT DECLARED -> 1',
                      gate(KA, KB, allow([newdev]), FL), 1))
        kdump('a', ['a_new'] + old_dev[:2], OLDR)   # (the new host already in the old library: no NEW device takes over)
        cases.append(('… the new host already in the OLD library (no new device took the cases over): the family\'s roots NOT '
                      'DECLARED -> 1', gate(KA, KB, allow([newdev]), FL), 1))
        kdump('a', old_dev, dict(OLDR, cases__device_m_old_name__A=('device:m_old:name', 2)))
        cases.append(('… a root whose count moves by 2 where the library gained 1 -> NOT DECLARED -> 1',
                      gate(KA, KB, allow([newdev]), FL), 1))
        with open(os.path.join(KA, INDEX), 'w') as f:
            f.write('{not json')
        cases.append(('… an unreadable index -> 2', gate(KA, KB, allow([newdev]), FL), 2))
        for why, got, want in cases:
            ok = got == want
            fails += not ok
            print('  %-4s %s%s' % ('PASS' if ok else 'FAIL', why, '' if ok else ' (got %r)' % (got,)))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    print('profile_docgate selftest: %s' % ('FAIL' if fails else 'OK'))
    return 1 if fails else 0


def main(argv):
    a = argv[1:]
    if a == ['--selftest']:
        return selftest()
    if a in (['-h'], ['--help']):
        print(__doc__.strip())
        return 0
    if len(a) == 4 and a[0] == 'gate':
        return gate(a[1], a[2], a[3])
    if len(a) >= 5 and a[0] == 'gate' and a[3] == '--joined':
        return gate(a[1], a[2], None, joined=a[4:])
    if a[:1] == ['dump'] and '--tree' in a and '--out' in a:
        try:
            tree = a[a.index('--tree') + 1]
            out = a[a.index('--out') + 1]
            s2 = a[a.index('--stock2') + 1] if '--stock2' in a else None
        except IndexError:
            print('profile_docgate: dump --tree T --out D [--stock2 DIR]', file=sys.stderr)
            return 3
        os.makedirs(out, exist_ok=True)
        return dump(os.path.abspath(tree), os.path.abspath(out), s2)
    print('profile_docgate: not understood: %s' % (' '.join(a) or '(no arguments)'), file=sys.stderr)
    print('usage: profile_docgate.py dump --tree T --out D [--stock2 DIR] | gate OLD NEW ALLOW.json | '
          'gate OLD NEW --joined ROWS.json… | --selftest', file=sys.stderr)
    return 3


if __name__ == '__main__':
    sys.exit(main(sys.argv))
