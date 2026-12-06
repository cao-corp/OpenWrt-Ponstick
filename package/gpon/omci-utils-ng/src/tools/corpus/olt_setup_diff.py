#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""olt_setup_diff.py - what did the OLT send one ONT that it did not send the other? (W1440 stage T, part TO.) Two recorded OMCI
sessions of ONE line under two presentations - A, the reference (the operator's own ONT, recorded), and B, a trial of ours -
compared on the OLT's side only: the REQUESTS, what the OLT decided to send. Transaction ids and timing are ignored. It prints the
first request where the two set-ups diverge, the per-class tallies on each side, the requests only A has and only B has (grouped
by class), the ones both have in another order or with other values, and one verdict line. It is the trial's verdict instrument
(W1440 design §9): does the OLT now send the module what it sent the real ONT?

    olt_setup_diff.py A B [--a-round R] [--b-round R] [--log first|latest|ring] [--values] [--persona NAME]
                      [--trace OMCI_TRACE] [--qemu QEMU]
    olt_setup_diff.py --selftest              synthetic streams through every rule (no input, no qemu), < 2 s

INPUT (A and B, each any of these; read-only):
  a RAW recording  the `seq clock_s up|down len 0xFLAGS <96 hex> [secret]` lines - what `omci_trace --raw [--mask]` prints
                   (src/trace/trace_dec.c trc_raw) and what corpus_run.py replays and oem_answer_diff.py --recording reads
                   (pcap2rec.py / ptinlog2rec.py / bcmlog2rec.py write it from an OEM ONT's capture, with a header). ONE line
                   grammar, so ONE reader: oem_answer_diff.py's `records`. Other lines (headers, text records) are skipped; a
                   RAW-shaped line it does not take (an extended-format message: more than 48 bytes) is a BROKEN PROBE when it
                   falls in the compared round (an unread request could hide a difference).
  a bounded trial's evidence archive  E<n>.tgz of omci-utils-ng src/agent/trial_collect.uc: its E<n>/omci/ holds omcid's kept
                   logs in their BINARY form (format 3). Only that member is read (a regular file, at most 4 MiB, never
                   extracted under its own name); --log picks the log: `latest` (the default: an in-process re-registration's
                   round is a LATER provisioning - trial_collect.uc's header; `first` when the archive has no latest log),
                   `first`, or `ring` (omci.log). It is decoded by THE recording reader, `omci_trace --file F --raw --mask`
                   (--trace, default build/mips/omci_trace of this tree, under --qemu, default `qemu-mips-static -cpu 34Kf`;
                   the caller runs this tool inside port_scoping/scripts/host_guard.sh), and its RAW lines read as above.
  a binary log     one of omcid's format-3 logs itself (omci_first.log, omci_latest.log, omci.log: magic 'OMLG'), decoded so.
THE ROUND: each side is cut to one provisioning round - from its R-th MIB reset request (class 2, action 15) to the next one or
the end. R = 1 (default), N, `last`, or `all` (the whole input, no cut). Requests before the round are counted, not compared.
WHAT IS COMPARED - three kinds of request:
  set-up      every request that is not a read: Create, Delete, Set, Test, MIB reset, MIB upload, Synchronize time, the
              software image actions, ... In ORDER: the two streams are aligned (difflib, no junk heuristic) on each request's
              KEY = (action, class, instance, and the attribute mask of a Set / the test select of a Test); a request one side
              has and the other does not is ONLY A / ONLY B; a key both have, not aligned (another place in the stream), is
              REORDERED. An aligned pair whose VALUES differ (attribute by attribute: a Set's by its mask, a Create's by the
              set-by-create layout of omcid's descriptor tables, src/omcid/me_desc; the sizes are oem_answer_diff.py's
              `layout`) is OTHER VALUES. Never compared: a CREDENTIAL attribute (tester_report.py cred_attr - a masked dump
              holds zeros there). Compared and reported but NOT in the verdict (PER-LINE: a value the OLT gives the line, or
              the clock): the Alloc-ID (262 attribute 1), the Port-ID (268 attribute 1), the OLT-G time of day (131
              attribute 4) and a Synchronize time's body.
  reads       Get, Get current data, Get all alarms: compared as a multiset (count per key), shown, NOT in the verdict (an
              OLT polls on its own clock: a longer recording reads more).
  paced       MIB upload next, Get all alarms next, Get next: their number follows the ONU's own answer (the upload count it
              announced, the size of a table), not an OLT decision - counted per side only.
  A retransmission (a request byte for byte equal, TCI included, to one of the 16 before it) is dropped and counted.
THE VERDICT: `SAME SET-UP` when the set-up streams align with no ONLY / REORDERED / OTHER VALUES point; else `DIFFERS at set-up
request n` - the first point, n counted from the round's first request (the equal prefix is the same n on both sides), with each
side's recording sequence number.
PRIVATE BY CONSTRUCTION: the output never holds an attribute VALUE unless --values; with --values a value is printed only where
the repository's export rule lets it out (tester_report.py: not a credential - cred_attr - and not personal - struct_masked, its
copy of the D12 table), and NEVER the Port-ID, the Alloc-ID or a pointer that may carry one (268.1, 262.1, 266.1, 281.1, 130.2-9,
47.4 - shown `[withheld]`). Instance ids of equipment and QoS entities are printed; those of the GEM port network CTP (268), GEM
interworking TP (266) and multicast GEM interworking TP (281) - an OLT may number them by the Port-ID - are printed as aliases
(`g1`, `g2`: per class, in order of first appearance over A then B; the same id gets the same alias on both sides).
Exit: 0 SAME SET-UP · 1 DIFFERS · 2 BROKEN PROBE (an input unreadable or holding no request of the round, no MIB reset for the
round asked, an unread RAW-shaped request in the round, an archive without the log, the decoder failed) · 3 usage.
LIMITS: baseline messages only (the reader's); an OLT that numbers its GEM CTPs by the Port-ID and gave the two sessions different
Port-IDs makes every GEM-side request ONLY A / ONLY B (the aliases cannot pair them); values of a class neither omcid's tables nor
the persona library lays out are compared as one body; what the OLT would send for another presentation is not here - only what
it did send these two."""
import argparse, collections, difflib, json, os, re, subprocess, sys, tarfile, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ONG = os.path.abspath(os.path.join(HERE, "..", ".."))
TOP = os.path.dirname(ONG)
sys.path.insert(0, HERE)
from oem_answer_diff import records, layout, split_attrs, frame, ACT   # noqa: E402  THE RAW reader and the attribute sizes

RAWISH = re.compile(r"^\d+ \d+ (up|down) \d+ 0x[0-9a-f]{2} [0-9a-f]+(?: \[secret\])?$")
READS = {9, 11, 28}                 # Get, Get all alarms, Get current data
PACED = {12, 14, 26}                # Get all alarms next, MIB upload next, Get next
ALIASED = {266, 268, 281}           # instance ids an OLT may number by the Port-ID
WITHHELD = {(268, 1), (262, 1), (266, 1), (281, 1), (47, 4)} | {(130, a) for a in range(2, 10)}
PER_LINE = {(262, 1): "Alloc-ID", (268, 1): "Port-ID", (131, 4): "time of day"}
NAMES = {4: "Create", 6: "Delete", 8: "Set", 9: "Get", 11: "Get all alarms", 12: "Get all alarms next", 13: "MIB upload",
         14: "MIB upload next", 15: "MIB reset", 18: "Test", 19: "Start download", 20: "Download section", 21: "End download",
         22: "Activate image", 23: "Commit image", 24: "Synchronize time", 25: "Reboot", 26: "Get next", 28: "Get current data",
         29: "Set table"}
RETX_WINDOW = 16
ARCH_MAX = 4 << 20
ARCH_LOGS = {"first": "omci_first.log", "latest": "omci_latest.log", "ring": "omci.log"}


class Broken(Exception):
    pass


# ------------------------------------------------------------------------------------------------------------ tables
_CACHE = {}


def cached(name, fn, *args):
    if (name,) + args not in _CACHE:
        _CACHE[(name,) + args] = fn(*args)
    return _CACHE[(name,) + args]


def descriptors():
    """({class: name}, {class: [(attr, size)] set-by-create, in attribute order}) - omcid's descriptor tables, the sources
    src/trace/gen_sbc.py builds the decoder's Create layouts from (property index 2 'S'; omcid819_later.json's appended rows)"""
    d = os.path.join(ONG, "src", "omcid", "me_desc")
    desc = json.load(open(os.path.join(d, "omcid751_me.json")))["classes"]
    later = json.load(open(os.path.join(d, "omcid819_later.json"))).get("append", {})
    names, sbc = {}, {}
    for c, v in desc.items():
        names[int(c)] = v.get("name") or ""
        attrs = list(v["attrs"]) + list(later.get(c, []))
        sbc[int(c)] = [(a["n"], a["size"]) for a in attrs if a["prop"][2] == "S"]
    return names, sbc


def export_rule():
    """the repository's export rule (port_scoping/scripts/tester_report.py): (cred_attr, struct_masked)"""
    sys.path.insert(0, os.path.join(TOP, "port_scoping", "scripts"))
    try:
        import tester_report
    except ImportError as e:
        raise Broken("the export rule (port_scoping/scripts/tester_report.py) cannot be loaded: %s" % e)
    return tester_report.cred_attr, tester_report.struct_masked


# ------------------------------------------------------------------------------------------------------------ input
def read_raw(path):
    """[(seq, dir, bytes)] by THE reader, plus [(line number, seq, dir)] of RAW-shaped lines it did not take"""
    recs = records(path)
    taken = {(s, d) for s, d, b in recs}
    other = []
    for i, l in enumerate(open(path, encoding="utf-8", errors="replace"), 1):
        l = l.strip()
        if RAWISH.match(l):
            w = l.split(" ")
            if (int(w[0]), w[2]) not in taken:
                other.append((i, int(w[0]), w[2]))
    return recs, other


def decode_binary(path, a, tmp):
    """a format-3 log -> RAW lines by `omci_trace --file F --raw --mask` (THE recording reader), read by read_raw"""
    trace = a.trace or os.path.join(ONG, "build", "mips", "omci_trace")
    if not os.path.isfile(trace):
        raise Broken("the recording reader %s is not built (make build/mips/omci_trace, or give --trace)" % trace)
    argv = [a.qemu, "-cpu", "34Kf", trace]
    if os.path.basename(trace) == "omng":
        argv.append("omci_trace")                       # omng's applets answer to `omng <applet>` too (src/omng/omng.c)
    out = os.path.join(tmp, "raw.txt")
    with open(os.open(out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as fh:
        p = subprocess.run(argv + ["--file", path, "--raw", "--mask"], stdout=fh, stderr=subprocess.PIPE, timeout=120,
                           env=dict(os.environ, QEMU_CPU="34Kf"))
    if p.returncode != 0:
        raise Broken("omci_trace --raw --mask on %s: rc %d (%s)" % (os.path.basename(path), p.returncode,
                                                                   p.stderr.decode("utf-8", "replace").strip()[:200]))
    return read_raw(out)


def from_archive(path, a, tmp):
    """the bounded trial's evidence archive: E<n>/omci/<log> only, read into a private temporary file -> RAW records"""
    want = [a.log] if a.log else ["latest", "first"]
    with tarfile.open(path) as t:
        mem = {}
        for m in t.getmembers():
            mm = re.match(r"^(?:\./)?E\d+/omci/([a-z_]+\.log)$", m.name)
            if mm and m.isreg():
                mem[mm.group(1)] = m
        for w in want:
            m = mem.get(ARCH_LOGS[w])
            if m is None:
                continue
            if m.size > ARCH_MAX:
                raise Broken("%s: %s is %d bytes (more than %d)" % (os.path.basename(path), m.name, m.size, ARCH_MAX))
            data = t.extractfile(m).read(ARCH_MAX + 1)
            f = os.path.join(tmp, "log.bin")
            with open(os.open(f, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as fh:
                fh.write(data)
            recs, other = decode_binary(f, a, tmp)
            os.unlink(f)
            os.unlink(os.path.join(tmp, "raw.txt"))
            return recs, other, "%s (%s)" % (os.path.basename(path), m.name)
    raise Broken("%s: no %s in E<n>/omci/ (it holds: %s)" % (os.path.basename(path), " / ".join(ARCH_LOGS[w] for w in want),
                                                           ", ".join(sorted(mem)) or "none"))


def load(path, a):
    """-> (records, unread RAW-shaped lines, a label for the output)"""
    if not os.path.isfile(path):
        raise Broken("%s: not a file" % path)
    with tempfile.TemporaryDirectory(prefix="olt_setup_diff.") as tmp:
        os.chmod(tmp, 0o700)
        if tarfile.is_tarfile(path):
            return from_archive(path, a, tmp)
        with open(path, "rb") as fh:
            magic = fh.read(4)
        if magic in (b"OMLG", b"GLMO"):
            recs, other = decode_binary(path, a, tmp)
            os.unlink(os.path.join(tmp, "raw.txt"))
            return recs, other, os.path.basename(path) + " (binary log)"
    recs, other = read_raw(path)
    return recs, other, os.path.basename(path)


def round_of(recs, other, r, side):
    """the side's requests of round r -> (requests [(seq, bytes)], requests before the round, retransmissions dropped)"""
    down = [(s, b) for s, d, b in recs if d == "down"]
    if not down:
        raise Broken("%s holds no OLT request" % side)
    resets = [i for i, (s, b) in enumerate(down) if b[2] & 0x1f == 15 and (b[4] << 8 | b[5]) == 2]
    if r == "all":
        lo, hi = 0, len(down)
    else:
        if not resets:
            raise Broken("%s holds no MIB reset request (give --%s-round all)" % (side, side.lower()))
        k = len(resets) if r == "last" else int(r)
        if not 1 <= k <= len(resets):
            raise Broken("%s holds %d MIB reset(s); round %s asked" % (side, len(resets), r))
        lo = resets[k - 1]
        hi = resets[k] if k < len(resets) else len(down)
    span = down[lo:hi]
    s0, s1 = span[0][0], (down[hi][0] if hi < len(down) else None)
    unread = [x for x in other if x[2] == "down" and x[1] >= s0 and (s1 is None or x[1] < s1)]
    if unread:
        raise Broken("%s: %d request line(s) in the round the RAW reader does not take (an extended message? first at line %d)"
                     % (side, len(unread), unread[0][0]))
    out, retx = [], 0
    for s, b in span:
        if any(b == pb for ps, pb in out[-RETX_WINDOW:]):
            retx += 1
            continue
        out.append((s, b))
    return out, lo, retx


# ------------------------------------------------------------------------------------------------------------ keys
def act_of(b):
    return b[2] & 0x1f


def cls_of(b):
    return b[4] << 8 | b[5]


def inst_of(b):
    return b[6] << 8 | b[7]


def kind_of(b):
    a = act_of(b)
    return "read" if a in READS else "paced" if a in PACED else "setup"


def key_of(b):
    a = act_of(b)
    k = (a, cls_of(b), inst_of(b))
    if a in (8, 9, 28):
        return k + (b[8] << 8 | b[9],)
    if a == 18:
        return k + (b[8],)
    if a == 11:
        return k + (b[8],)
    return k + (None,)


class Fmt:
    def __init__(self, names, sides):
        self.names = names
        self.alias = {}
        for recs in sides:
            for s, b in recs:
                c = cls_of(b)
                if c in ALIASED:
                    m = self.alias.setdefault(c, {})
                    if inst_of(b) not in m:
                        m[inst_of(b)] = "g%d" % (len(m) + 1)

    def inst(self, c, i):
        return "#" + self.alias[c][i] if c in ALIASED and i in self.alias.get(c, {}) else "#0x%04x" % i

    def cname(self, c):
        n = self.names.get(c)
        return "%d %s" % (c, n) if n else "%d" % c

    @staticmethod
    def act(a, x):
        s = NAMES.get(a, "action %d" % a)
        if a in (8, 9, 28):
            s += " mask 0x%04x" % x
        elif a == 18:
            s += " select 0x%02x" % x
        elif a == 11:
            s += " mode %d" % x
        return s

    def req(self, k):
        a, c, i, x = k
        return self.act(a, x).replace(NAMES.get(a, "action %d" % a), "%s %d %s" % (NAMES.get(a, "action %d" % a), c,
                                                                                   self.inst(c, i)), 1)


# ------------------------------------------------------------------------------------------------------------ values
def values_of(lay, sbc, b):
    """[(attr or 'body', bytes)] of a set-up request; None: nothing to compare (Synchronize time: per-line as a whole)"""
    a, c = act_of(b), cls_of(b)
    if a == 8:
        mask = b[8] << 8 | b[9]
        parts = split_attrs(lay, c, mask, b[10:40])
        if parts and parts[-1][1] is None:
            off = sum(len(v) for n, v in parts[:-1])
            parts[-1] = ("from attr %d" % parts[-1][0], bytes(b[10 + off:40]))
        return parts
    if a == 4:
        if c not in sbc:
            return [("body", bytes(b[8:40]))]
        out, o = [], 8
        for n, sz in sbc[c]:
            out.append((n, bytes(b[o:o + sz])))
            o += sz
        return out
    if a == 18:
        return [("body", bytes(b[9:40]))]
    if a == 24:
        return None
    return [("body", bytes(b[8:40]))]


def value_points(lay, sbc, cred, ba, bb):
    """-> ([(attr, A bytes, B bytes)] in the verdict, [(attr, what)] per-line) of an aligned pair"""
    c = cls_of(ba)
    va, vb = values_of(lay, sbc, ba), values_of(lay, sbc, bb)
    if va is None or vb is None:
        return [], ([("body", "the clock")] if ba[8:40] != bb[8:40] else [])
    da, db = dict(va), dict(vb)
    diff, line = [], []
    for n in list(da) + [n for n in db if n not in da]:
        x, y = da.get(n), db.get(n)
        if x == y:
            continue
        if isinstance(n, int):
            if cred(c, n, False):
                continue
        elif cred(c, 1, False) or c in (256, 247, 6):
            continue                                    # a body of a credential-bearing class: never compared
        if (c, n) in PER_LINE:
            line.append((n, PER_LINE[(c, n)]))
            continue
        diff.append((n, x, y))
    return diff, line


def shown(cred, struct, c, n, v):
    if v is None:
        return "absent"
    if not isinstance(n, int) or (c, n) in WITHHELD:
        return "[withheld]"
    if cred(c, n, False) or struct(c, n):
        return "[masked]"
    return "0x" + v.hex() if v else "(empty)"


# ------------------------------------------------------------------------------------------------------------ compare
def compare(ra, rb, lay, sbc, cred):
    """the comparison of two rounds' requests -> a dict (no output)"""
    sa = [(s, b) for s, b in ra if kind_of(b) == "setup"]
    sb = [(s, b) for s, b in rb if kind_of(b) == "setup"]
    ka, kb = [key_of(b) for s, b in sa], [key_of(b) for s, b in sb]
    sm = difflib.SequenceMatcher(None, ka, kb, autojunk=False)
    only_a, only_b, pairs = [], [], []
    for op, i1, i2, j1, j2 in sm.get_opcodes():
        if op == "equal":
            pairs += [(i1 + t, j1 + t) for t in range(i2 - i1)]
            continue
        only_a += list(range(i1, i2))
        only_b += list(range(j1, j2))
    # REORDERED: a key both sides have outside the alignment - paired in order of occurrence
    moved, pool = [], collections.defaultdict(list)
    for j in only_b:
        pool[kb[j]].append(j)
    keep_a = []
    for i in only_a:
        if pool.get(ka[i]):
            moved.append((i, pool[ka[i]].pop(0)))
        else:
            keep_a.append(i)
    mj = {j for i, j in moved}
    only_a, only_b = keep_a, [j for j in only_b if j not in mj]
    other, per_line = [], []
    for i, j in pairs + moved:
        d, ln = value_points(lay, sbc, cred, sa[i][1], sb[j][1])
        if d:
            other.append((i, j, d))
        if ln:
            per_line.append((i, j, ln))
    # the first point: the first set-up request (in A's order, or B's where B has one first) that is not an equal aligned pair
    bad_a = set(only_a) | {i for i, j in moved} | {i for i, j, d in other}
    bad_b = set(only_b) | {j for i, j in moved} | {j for i, j, d in other}
    first = None
    for n in range(max(len(sa), len(sb)) + 1):
        if n in bad_a or n in bad_b or n >= len(sa) or n >= len(sb):
            if n < len(sa) or n < len(sb):
                first = n
            break
    tal = collections.Counter()
    for side, rr in (("A", ra), ("B", rb)):
        for s, b in rr:
            tal[(cls_of(b), act_of(b), side)] += 1
    ca = collections.Counter(key_of(b) for s, b in ra if kind_of(b) == "read")
    cb = collections.Counter(key_of(b) for s, b in rb if kind_of(b) == "read")
    return {"sa": sa, "sb": sb, "ka": ka, "kb": kb, "only_a": only_a, "only_b": only_b, "moved": moved, "other": other,
            "per_line": per_line, "first": first, "tal": tal, "reads_a": ca - cb, "reads_b": cb - ca,
            "paced": (sum(1 for s, b in ra if kind_of(b) == "paced"), sum(1 for s, b in rb if kind_of(b) == "paced"))}


def ranges(xs):
    xs = sorted(set(xs))
    out, i = [], 0
    while i < len(xs):
        j = i
        while j + 1 < len(xs) and xs[j + 1] == xs[j] + 1:
            j += 1
        out.append((xs[i], xs[j]))
        i = j + 1
    return out


def grouped(keys, fmt):
    """[(class line, [detail lines])] - the keys by class (in order of first appearance), each class by action + mask / select"""
    by = collections.OrderedDict()
    for k in keys:
        by.setdefault(k[1], collections.OrderedDict()).setdefault((k[0], k[3]), []).append(k[2])
    out = []
    for c, acts in by.items():
        lines = []
        for (a, x), insts in acts.items():
            lab = fmt.act(a, x)
            if c in ALIASED:
                ids = ", ".join(fmt.inst(c, i) for i in sorted(set(insts)))
            else:
                ids = ", ".join(("#0x%04x" % lo) if lo == hi else ("#0x%04x-#0x%04x" % (lo, hi)) for lo, hi in ranges(insts))
            lines.append("%s x%d: %s" % (lab, len(insts), ids))
        out.append(("%s (%d)" % (fmt.cname(c), sum(len(v) for v in acts.values())), lines))
    return out


def report(res, fmt, la, lb, info, values, rule):
    p = print
    sa, sb, ka, kb = res["sa"], res["sb"], res["ka"], res["kb"]
    p("olt_setup_diff: A = %s, B = %s" % (la, lb))
    for side, (n, lo, retx, r) in info.items():
        p("  %s: round %s - %d requests compared (%d before the round not compared), %d retransmission(s) dropped" % (
            side, r, n, lo, retx))
    p("  set-up requests: A %d, B %d; aligned equal %d; paced by the ONU's own answers (upload next, alarms next, get next):"
      " A %d, B %d" % (len(sa), len(sb), len(sa) - len(res["only_a"]) - len(res["moved"]) - len(res["other"]),
                       res["paced"][0], res["paced"][1]))
    f = res["first"]
    if f is not None:
        ta = "A seq %d: %s" % (sa[f][0], fmt.req(ka[f])) if f < len(sa) else "A: (its set-up ended)"
        tb = "B seq %d: %s" % (sb[f][0], fmt.req(kb[f])) if f < len(sb) else "B: (its set-up ended)"
        p("FIRST DIVERGENCE at set-up request %d (after %d equal): %s | %s" % (f + 1, f, ta, tb))
    p("TALLIES per class and action (every request of the round; * = the counts differ):")
    cells = sorted({(c, a) for c, a, s in res["tal"]})
    for c, a in cells:
        x, y = res["tal"][(c, a, "A")], res["tal"][(c, a, "B")]
        p("  %s %-46s %-20s A %4d  B %4d" % ("*" if x != y else " ", fmt.cname(c)[:46], NAMES.get(a, "action %d" % a), x, y))
    for side, idx, keys in (("A", res["only_a"], ka), ("B", res["only_b"], kb)):
        p("ONLY %s - %d set-up request(s) the OLT sent %s and not %s, by class:" % (side, len(idx), side, "B" if side == "A" else "A"))
        for head, lines in grouped([keys[i] for i in idx], fmt):
            p("  %s" % head)
            for l in lines:
                p("      %s" % l)
    p("REORDERED - %d set-up request(s) both sides have, at another place:" % len(res["moved"]))
    for i, j in res["moved"]:
        p("  %s: A request %d (seq %d), B request %d (seq %d)" % (fmt.req(ka[i]), i + 1, sa[i][0], j + 1, sb[j][0]))
    p("OTHER VALUES - %d aligned request(s) whose attribute values differ:" % len(res["other"]))
    cred, struct = rule
    for i, j, d in res["other"]:
        c = ka[i][1]
        if values:
            what = "; ".join("attr %s A %s B %s" % (n, shown(cred, struct, c, n, x), shown(cred, struct, c, n, y))
                             for n, x, y in d)
        else:
            what = "attr " + ", ".join(str(n) for n, x, y in d)
        p("  %s (A seq %d, B seq %d): %s" % (fmt.req(ka[i]), sa[i][0], sb[j][0], what))
    if res["per_line"]:
        cnt = collections.Counter("%s attr %s (%s)" % (fmt.cname(ka[i][1]), n, w) for i, j, ln in res["per_line"] for n, w in ln)
        p("PER-LINE values that differ (not in the verdict): " + "; ".join("%s x%d" % kv for kv in sorted(cnt.items())))
    for side, cnt in (("A", res["reads_a"]), ("B", res["reads_b"])):
        keys = [k for k, n in sorted(cnt.items()) for t in range(n)]
        p("READS only %s (not in the verdict) - %d:" % (side, len(keys)))
        for head, lines in grouped(keys, fmt):
            p("  %s: %s" % (head, "; ".join(lines)))
    if f is None:
        p("VERDICT: SAME SET-UP")
        return 0
    p("VERDICT: DIFFERS at set-up request %d (%s | %s)" % (
        f + 1, "A seq %d" % sa[f][0] if f < len(sa) else "A ended", "B seq %d" % sb[f][0] if f < len(sb) else "B ended"))
    return 1


def run(a):
    names, sbc = cached("desc", descriptors)
    lay = cached("layout", layout, a.persona)
    rule = cached("rule", export_rule)
    ra, oa, la = load(a.A, a)
    rb, ob, lb = load(a.B, a)
    qa, loa, xa = round_of(ra, oa, a.a_round, "A")
    qb, lob, xb = round_of(rb, ob, a.b_round, "B")
    if not any(kind_of(b) == "setup" for s, b in qa) or not any(kind_of(b) == "setup" for s, b in qb):
        raise Broken("a side's round holds no set-up request")
    res = compare(qa, qb, lay, sbc, rule[0])
    fmt = Fmt(names, [qa, qb])
    return report(res, fmt, la, lb, {"A": (len(qa), loa, xa, a.a_round), "B": (len(qb), lob, xb, a.b_round)}, a.values, rule)


# ------------------------------------------------------------------------------------------------------------ selftest
def selftest():
    import io, contextlib
    bad = 0

    def expect(name, got, want):
        nonlocal bad
        ok = got == want
        bad += not ok
        print("selftest %-70s %s" % (name, "ok" if ok else "FAIL (got %r, want %r)" % (got, want)))

    def stream(reqs, tci0=0x100):
        """[(mt, cls, inst, content)] -> RAW lines with an answer after each request"""
        lines, seq = ["# omci_trace: a synthetic recording"], 0
        for k, (mt, c, i, cont) in enumerate(reqs):
            tci = tci0 + k
            seq += 1
            lines.append("%d %d down 48 0x00 %s" % (seq, seq, frame(tci, mt, c, i, cont).hex()))
            seq += 1
            lines.append("%d %d up 48 0x00 %s" % (seq, seq, frame(tci, (mt & 0x1f) | 0x20, c, i, b"\x00").hex()))
        return "\n".join(lines) + "\n"

    def go(ta, tb, extra=(), path_b=None):
        d = tempfile.mkdtemp(prefix="osd_selftest.")
        pa, pb = os.path.join(d, "a.txt"), path_b or os.path.join(d, "b.txt")
        open(pa, "w").write(ta)
        if path_b is None:
            open(pb, "w").write(tb)
        ap = parser()
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            try:
                rc = run(ap.parse_args([pa, pb] + list(extra)))
            except Broken as e:
                print("BROKEN PROBE: %s" % e)
                rc = 2
        for f in os.listdir(d):
            os.unlink(os.path.join(d, f))
        os.rmdir(d)
        return rc, out.getvalue()

    def verdict(o):
        return [l for l in o.splitlines() if l.startswith("VERDICT") or l.startswith("BROKEN")]

    base = [(0x4f, 2, 0, b""), (0x4d, 2, 0, b""), (0x4e, 2, 0, b"\x00\x00"), (0x48, 256, 0, b"\x04\x00\x01"),
            (0x44, 268, 0x0001, b"\x04\xd2\x80\x01\x03\x80\x01\x00\x00\x00\x00\x00\x00\x00"), (0x48, 262, 0x8001, b"\x80\x00\x04\x00"),
            (0x48, 277, 0x8001, b"\x10\x00\x02"), (0x44, 171, 0x0001, b"\x02\x01\x01"), (0x48, 171, 0x0001, b"\x08\x00\x00\x00"),
            (0x52, 263, 0x8001, b"\x07"), (0x49, 312, 1, b"\xff\xff")]
    rc, o = go(stream(base), stream(base, tci0=0x7000))
    expect("equal streams, other transaction ids -> SAME SET-UP, rc 0", (rc, verdict(o)), (0, ["VERDICT: SAME SET-UP"]))
    more = base[:6] + [(0x48, 11, 0x0101, b"\x28\x18\x00")] + base[6:]
    rc, o = go(stream(base), stream(more))
    expect("one request more on B -> DIFFERS at request 6, rc 1", (rc, verdict(o)), (1, ["VERDICT: DIFFERS at set-up request 6 "
                                                                                       "(A seq 13 | B seq 13)"]))
    expect("... named under ONLY B by class, action and mask", any(l.strip() == "Set mask 0x2818 x1: #0x0101" for l in
                                                                  o.splitlines()), True)
    expect("... ONLY A empty", "ONLY A - 0 set-up request(s)" in o, True)
    swap = base[:7] + [base[8], base[7]] + base[9:]
    rc, o = go(stream(base), stream(swap))
    expect("a reordered pair -> DIFFERS at request 7, rc 1", (rc, verdict(o)[0].split(" (")[0]),
           (1, "VERDICT: DIFFERS at set-up request 7"))
    expect("... named REORDERED, nothing ONLY", ("REORDERED - 1 " in o, "ONLY A - 0 " in o, "ONLY B - 0 " in o), (True, True, True))
    oth = base[:4] + [(0x44, 268, 0x0001, b"\x04\xd2\x80\x02\x03\x80\x02\x00\x00\x00\x00\x00\x00\x00")] + base[5:]
    rc, o = go(stream(base), stream(oth))
    expect("a Create pointing at another T-CONT -> DIFFERS (OTHER VALUES attr 2, 4)", (rc, "Create 268 #g1 (A seq 9, B seq 9): "
                                                                                       "attr 2, 4" in o), (1, True))
    expect("... no value printed without --values", "0x8001" in o.split("OTHER VALUES")[1].split("\n")[1], False)
    rc, o = go(stream(base), stream(oth), ["--values"])
    expect("--values: the T-CONT pointer shown, the instance aliased", "attr 2 A 0x8001 B 0x8002" in o, True)
    pid = base[:4] + [(0x44, 268, 0x0001, b"\x09\x99\x80\x01\x03\x80\x01\x00\x00\x00\x00\x00\x00\x00")] + base[5:]
    rc, o = go(stream(base), stream(pid), ["--values"])
    expect("another Port-ID -> SAME SET-UP, listed PER-LINE, the value never printed",
           (rc, "Port-ID" in o, "0999" in o, "04d2" in o), (0, True, False, False))
    cred = base[:3] + [(0x48, 256, 0, b"\x04\x00\x02")] + base[4:]
    cred_b = base[:3] + [(0x48, 256, 0, b"\x20\x00" + b"\x00" * 8)] + base[4:]
    cred_a = base[:3] + [(0x48, 256, 0, b"\x20\x00" + b"PLANTED!")] + base[4:]
    rc, o = go(stream(cred_a), stream(cred_b), ["--values"])
    expect("a credential (ONU-G 3) masked on one side -> not compared, SAME, never printed", (rc, "PLANTED" in o,
                                                                                               "504c414e" in o), (0, False, False))
    rc, o = go(stream(base), stream(cred))
    expect("a plain Set value differs (ONU-G 6) -> DIFFERS at request 3 (OTHER VALUES attr 6)",
           (verdict(o)[0].split(" (")[0], "Set 256 #0x0000 mask 0x0400 (A seq 7, B seq 7): attr 6" in o),
           ("VERDICT: DIFFERS at set-up request 3", True))
    sel = base[:9] + [(0x52, 263, 0x8001, b"\x00")] + base[10:]
    rc, o = go(stream(base), stream(sel))
    expect("the ANI-G test select differs -> ONLY A select 0x07, ONLY B select 0x00",
           ("Test select 0x07 x1: #0x8001" in o, "Test select 0x00 x1: #0x8001" in o), (True, True))
    reads = base + [(0x49, 312, 1, b"\xff\xff"), (0x5c, 24, 1, b"\xff\xff")]
    rc, o = go(stream(base), stream(reads))
    expect("more reads on B -> SAME SET-UP, the reads listed", (rc, "READS only B (not in the verdict) - 2:" in o), (0, True))
    up = base[:3] + [(0x4e, 2, 0, b"\x00\x01")] * 5 + base[3:]
    rc, o = go(stream(base), stream(up))
    expect("more MIB upload next on B (the ONU's count) -> SAME, counted", (rc, "A 1, B 6" in o), (0, True))
    pre = [(0x49, 256, 0, b"\x80\x00")] * 3
    rc, o = go(stream(base), stream(pre + base))
    expect("requests before the MIB reset -> not compared, SAME", (rc, "(3 before the round not compared)" in o), (0, True))
    t = stream(base).splitlines()
    retx = "\n".join(t[:9] + ["1000 " + t[7].split(" ", 1)[1]] + t[9:]) + "\n"
    rc, o = go(stream(base), retx)
    expect("a retransmission (same TCI, same bytes) -> dropped, SAME", (rc, "1 retransmission(s) dropped" in o), (0, True))
    ext = stream(base) + "99 99 down 60 0x00 %s\n" % ("00" * 60)
    rc, o = go(stream(base), ext)
    expect("an unread RAW-shaped request in the round -> BROKEN PROBE rc 2", (rc, "does not take" in o), (2, True))
    rc, o = go(stream(base[1:]), stream(base))
    expect("no MIB reset on A -> BROKEN PROBE rc 2 (asks for --a-round all)", (rc, "--a-round all" in o), (2, True))
    rc, o = go(stream(base[1:]), stream(base[1:]), ["--a-round", "all", "--b-round", "all"])
    expect("--a-round all --b-round all -> the whole inputs, SAME", rc, 0)
    two = base + base
    rc, o = go(stream(base), stream(two), ["--b-round", "last"])
    expect("--b-round last -> B's second round, SAME", rc, 0)
    rc, o = go(stream(base), stream(two), ["--b-round", "3"])
    expect("--b-round 3 of 2 -> BROKEN PROBE", rc, 2)
    # the archive form: a member other than E<n>/omci/<log> is never read; a missing log is named
    d = tempfile.mkdtemp(prefix="osd_selftest.")
    arch = os.path.join(d, "E1.tgz")
    with tarfile.open(arch, "w:gz") as tf:
        data = b"not a log"
        ti = tarfile.TarInfo("E1/MANIFEST.txt")
        ti.size = len(data)
        tf.addfile(ti, io.BytesIO(data))
    rc, o = go(stream(base), None, path_b=arch)
    expect("an archive without E<n>/omci/omci_latest.log or first -> BROKEN PROBE naming it", (rc, "no omci_latest.log / "
                                                                                                "omci_first.log" in o), (2, True))
    os.unlink(arch)
    os.rmdir(d)
    # the private rule's tables
    expect("withheld: Port-ID, Alloc-ID, the CTP / IWTP pointers", all(x in WITHHELD for x in ((268, 1), (262, 1), (266, 1),
                                                                                              (130, 2), (47, 4))), True)
    print("selftest: %s (%d failed)" % ("PASS" if not bad else "FAIL", bad))
    return 1 if bad else 0


def parser():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n\n", 1)[1])
    ap.add_argument("A", nargs="?", help="the reference: the operator's own ONT's recorded session")
    ap.add_argument("B", nargs="?", help="the trial: a recorded session of ours (a RAW recording, a binary log, an E<n>.tgz)")
    ap.add_argument("--a-round", default="1", help="A's round: 1 (default), N, last, all")
    ap.add_argument("--b-round", default="1", help="B's round: 1 (default), N, last, all")
    ap.add_argument("--log", choices=sorted(ARCH_LOGS), default=None,
                    help="the log of an evidence archive (default: latest, else first)")
    ap.add_argument("--values", action="store_true", help="print the differing values the export rule lets out")
    ap.add_argument("--persona", default=None, help="lay vendor classes out as this device does first (oem_answer_diff layout)")
    ap.add_argument("--trace", default=None, help="the MIPS omci_trace for a binary log (default: this tree's build/mips)")
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--selftest", action="store_true")

    def usage_error(msg):
        ap.print_usage(sys.stderr)
        print("olt_setup_diff: %s" % msg, file=sys.stderr)
        sys.exit(3)
    ap.error = usage_error
    return ap


def main(argv=None):
    ap = parser()
    a = ap.parse_args(argv)
    if a.selftest:
        if a.A or a.B:
            ap.error("--selftest takes no input")
        try:
            return selftest()
        except Broken as e:
            print("olt_setup_diff: BROKEN PROBE: %s" % e)
            return 2
    if not (a.A and a.B):
        ap.error("give A and B")
    for r in (a.a_round, a.b_round):
        if not (r in ("last", "all") or (r.isdigit() and int(r) >= 1)):
            ap.error("a round is 1, N, last or all, not %r" % r)
    try:
        return run(a)
    except (Broken, OSError, ValueError, KeyError, tarfile.TarError, subprocess.TimeoutExpired) as e:
        print("olt_setup_diff: BROKEN PROBE: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
