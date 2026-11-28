#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""omcid_coverage.py — which of stock2's omcid behaviours has OUR omcid not ported? (TASKS #375; the omcid analogue of the driver
port's coverage_ledger.py). DATA-driven: no hand list of classes, handlers, functions or ioctls.

usage: omcid_coverage.py [--stock2 ELF] [--model JSON] [--src DIR] [--ledger MD] [--registry-bin BIN] [--roots records|all]
                         [--list | --all] [--json OUT] [--selftest]
   make -C omci-utils-ng test-omcid-coverage      (tools/omcid_coverage.mk: builds the registry dump, --selftest, the check)
   make -C omci-utils-ng omcid-coverage-report    (--all: every item, PORTED included)

WHAT IT MEASURES — stock2 side (DATA, read from the binary, md5 5a40144b; found under unpacked/stock2/ of this tree or of the
main checkout when run from a git worktree)
  (a) every ME class record (the model JSON's `record` VA per class, its class id re-read at record+0) and every code pointer in
      it: the attribute get handler at +0x18+(k-1)*0x58 (k = 1..16), the 30 action slots at +0x588 (index = OMCI action
      number), init +0x600, shutdown +0x604, validate +0x608, update +0x60c, tbl_copy +0x610, tbl_ops +0x614, PM
      counters_get +0x618, PM thr_set +0x61c. A code pointer at any other offset of a record is a BROKEN PROBE (a layout
      change, not a silent miss). A VA in the same slot of >= GENERIC_MIN classes is that slot's GENERIC handler.
  (b) every function reachable from those pointers: an own recursive-descent MIPS16e decoder (MIPS32 for jalx targets)
      follows jal / jalx / a branch to a known function start (tail call) / a fall-through into one / a MIPS16 switch
      (`sltiu rY,N; la rZ,TABLE; lh; addu; jr(c)` -> TABLE + sext16(entry), ISA bit set) / an odd code pointer loaded from a
      literal pool (a callback handed to a timer, a thread, a walker). It stops at omci_api_dev_ctl — located by DATA (the
      function whose FIRST instruction is the _IOC_DIR test `srl rX,a2,29`, most-called; SPEC_ioctl_abi §2 names 0x432244,
      which --selftest asserts) — and at the PLT (named from DT_JMPREL); a noreturn PLT call (abort, exit, __assert) ends
      a path.
  (c) every ioctl id a reachable function loads: its `lw rX,pc` literal-pool words that decode as an ioctl (dir 1/2/4/6, a
      GPON magic 1-8 / 0x53 / 0xc8-0xdc, size 1..8191 = the 13-bit MIPS _IOC_SIZE, or 0 for dir 1); named from the ONU driver's live GE() table when
      the built tree is there. Also every id the WHOLE binary loads (all jal targets + every address-taken function), so
      the reverse diff (ours issues it, stock2 never does) is complete, and the ids stock2 issues only outside the records
      are printed (informational).
OUR side
  · citations: every 0x4xxxxx in src/omcid/*.c *.h + src/omcid/sysglue/*.c *.h (code), src/omcid/test/ (test), src/omcid/*.md and
    port_scoping/omcid_build/*.md (doc). A stock2 function is CITED when its entry or any address inside its decoded body,
    its literal pools or its switch tables is named (either ISA-bit spelling). A citation is TODO when its line or one of
    the TODO_SPAN lines before it, in the same comment paragraph, says TODO / deferred / not ported / not implemented /
    stub / later group / not modelled.
    A 0x4xxxxx its paragraph attributes to ANOTHER binary is no citation of stock2 (its address only overlaps stock2's text):
    the NEAREST binary name before it in the paragraph decides — a FOREIGN_RE name (omciMgr, MecMgr, libmib, Nokia,
    G-010G-x, G-010S-A, Sercomm, Zyxel, configd, CIG, …) or stock2's own (`stock2` / `stock`); the summary counts them.
  · the registry (--registry-bin = build/host/omcid_coverage_dump, tools/omcid_coverage_dump.c linked with the PURE tier):
    the class each group registers (else the model's store-only fallback) with every non-NULL hook and action, named
    through `nm`.
  · our ioctl ids: every #define of an ioctl-shaped 0x........ whose name is used, and every such literal, in the code
    (comments stripped; omcid_model.c excluded — its action bitmasks look like _IO ids).
STATUS per item
  fn      PORTED (a non-TODO code citation) · CITED-ONLY (only TODO / test / doc citations) · MISSING (never cited) ·
          AUTO-TRACE / AUTO-THUNK / AUTO-NOOP (three DATA rules, see auto_classify; no row needed)
  class   UNREGISTERED (only the model fallback, but stock2's record has a class-specific handler or an action outside
          4/6/8/9) · ACTION-DIFF (an action slot one side answers) · HOOK-SHAPE (informational: a non-generic stock2 hook
          with no hook of that kind in our class — the hook FUNCTION is its own item)
  ioctl   NOT-ISSUED (handler-reachable in stock2, never issued by ours) · OURS-ONLY (ours issues it, the whole stock2
          binary never loads it)
  Every item not PORTED / AUTO-* / HOOK-SHAPE needs ONE ledger row: `| ITEM | what | VERDICT | reason |`, ITEM = `0x4xxxxx`
  (the entry VA, even), `class N`, `class N actA` or `ioctl 0x........`. Verdicts: DEAD · UNREACHABLE · STORE-ONLY ·
  OMCID-FIX · DEFERRED · GAP · FRAMEWORK · UTILITY · EQUIVALENT · LIBC (their meaning: the ledger's own header).
EXIT 0 every unported item has a row and no row is stale · 1 an unported item without a row, a row whose item is PORTED /
  AUTO / unreachable now (retire it), a duplicate row, an unknown verdict word or a row with no reason · 2 BROKEN PROBE (no
  ELF / wrong md5 / model not pinned to it / 0 records / a code pointer outside the record layout / dev_ctl not found / 0
  reachable functions / 0 code citations / 0 of our ioctls / registry dump missing or unreadable / no ledger or 0 rows) ·
  3 usage. Measured 2026-10-14: real run rc 0; a ledger missing a row rc 1; no ledger, a non-ELF, no registry dump rc 2;
  a bad flag rc 3.
--selftest (rc 0 / 1): the decoder against the OpenWrt GNU objdump (port_scoping/scripts/mips16_dis.py) on every 4th
  reachable function — every instruction start of ours must be objdump's, every jal / jalx / branch target and pool
  address equal (objdump's own "unreliable" delay-slot test — the halfword at pc-4 looks like a JAL — is recognised and
  not counted: it fired 6 times, each time naming a code word as the pool); SKIPPED when the toolchain is not built.
  Known answers (dev_ctl 0x432244, FIO_GPE_TCONT_SET reachable, FIO_GPE_OMCI_WINDOW_SET 0x9f040477 (7940 B) in the
  whole binary's ioctls, 0x40f644 PORTED); the real ledger passes; mutants that
  must fail: a ledger missing a row, a ledger with a stale row, a row with an unknown verdict (rc 1), a code pointer at
  record+0x620, an empty model (BROKEN); the other-binary rule on eight texts and on the tree (omcid_olt.h's G-010G-D
  range 0x40d63c is foreign; stock2's 0x40d5a4 / 0x40d810 it overlaps do not read PORTED) — with FOREIGN_RE matching
  nothing the selftest and the real ledger fail (measured 2026-11-21).

LIMITS (read these — a coverage tool's blind spot is where the next gap hides)
  · reachability is from the CLASS RECORDS: daemon-wide code no record reaches (main, the RX loop, the event / alarm / PM
    threads, the MIB-template loader, the CLI pipe) is not an item unless a reached function hands a pointer to it.
    `--roots all` makes every address-taken function a root (items then cover the whole binary; the ledger is written
    for the records).
  · an INDIRECT call (jalr through a register loaded from a struct — the framework calling a class hook, the debug hook)
    is not followed; the summary counts the functions that contain one. Hooks are roots, so that loses no handler.
  · a citation is a STRING MATCH. A VA cited for another reason counts; another binary's VA counts unless a FOREIGN_RE
    name is the nearest binary name before it IN ITS PARAGRAPH — a code line's trailing comment ("parser 0x40db3c",
    omcid_me_onu3g.c, where the file's header names Nokia's parser) names none, so it credits stock2 (the file scope was
    measured and refused: it re-attributes stock2 citations below any comment naming another binary — 20 statuses moved,
    me_counters_get's among them); a body citation of one call site credits the whole function; a mis-typed VA (one was
    found: 0x424cf6 for 0x424cf8) is a miss. PORTED means "someone read it and wrote code that names it", not "behaves
    identically" — tools/omcid_exec_diff/omcid_exec_diff.py is the behaviour axis.
    A TODO more than TODO_SPAN lines above the citation, or in another paragraph, is not seen (the citation reads PORTED).
  · the AUTO rules read stores, loops, constants and callees, not the RETURN value: a getter that traces and returns a
    loaded field (no constant, no store) would read AUTO-TRACE. Class-record handlers are excluded for that reason.
  · ioctl ids are literal-pool loads: an id computed at run time (OR-ed, table-indexed, passed in) is invisible except as a
    dev_ctl site with no literal cmd (counted in the summary). Only ONU-driver ids are named (optic / SFP by magic).
  · the decoder's MIPS32 side is minimal (the PLT, crt); a MIPS32 function body is walked but not cross-checked.
"""
import argparse, bisect, collections, glob, hashlib, json, os, re, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.abspath(os.path.join(HERE, '..', '..'))
STOCK2_MD5 = '5a40144bb68f036c68cf30a45bef1d79'
GENERIC_MIN = 10
VERDICTS = ('DEAD', 'UNREACHABLE', 'STORE-ONLY', 'OMCID-FIX', 'DEFERRED', 'GAP', 'FRAMEWORK', 'UTILITY', 'EQUIVALENT', 'LIBC')
TODO_RE = re.compile(r'\b(TODO|deferred|DEFERRED|not ported|NOT ported|not yet|not implemented|NOT implemented|unported|'
                     r'stub(?:bed)?|later group|later round|left out|not modelled|not modeled)\b')
# the AUTO rules (featurised triage, CLAUDE.md PROCESS 9): libc entries a TRACE function may call / a THUNK may wrap
TRACE_LIBC = {'vfprintf', 'fprintf', 'printf', 'puts', 'fputc', '__fputc_unlocked', 'fflush', 'time', 'localtime',
              '__assert', 'abort'}
THUNK_LIBC = {'malloc', 'calloc', 'realloc', 'free', 'sem_init', 'sem_destroy', 'sem_post', 'sem_wait', 'sem_trywait',
              'sem_timedwait', 'sem_getvalue', 'pthread_mutex_init', 'pthread_mutex_destroy', 'pthread_mutex_lock',
              'pthread_mutex_unlock', 'pthread_mutexattr_init', 'pthread_mutexattr_destroy', 'pthread_mutexattr_settype',
              'pthread_rwlock_init', 'pthread_rwlock_destroy', 'pthread_rwlock_rdlock', 'pthread_rwlock_wrlock',
              'pthread_rwlock_trywrlock', 'pthread_rwlock_unlock', 'pthread_self', 'nanosleep', 'usleep', 'sleep', 'getpid',
              'open', 'close', 'fopen', 'fclose', 'fmemopen', 'fgets', 'fread', 'feof', 'stat', 'vsnprintf', 'kill',
              'gettimeofday', 'clock_gettime',
              '__errno_location'}   # the IFXOS OS-abstraction wrappers (IFXOS_MemAlloc, IFXOS_LockGet, IFXOS_FOpen, ...;
#                                     fread / feof / stat since 2026-10-15: IFXOS_FRead 0x447c10, IFXOS_PipeRead 0x4484bc,
#                                     IFXOS_FEof 0x447c34 and IFXOS_Stat 0x447c40 are 12-B `jalx <libc>` wrappers)
THUNK_MAX = 64
TODO_SPAN = 3          # a TODO word marks the citations on its line and the next TODO_SPAN lines of the same comment
NO_ROW = ('PORTED', 'AUTO-TRACE', 'AUTO-THUNK', 'AUTO-NOOP', 'HOOK-SHAPE')   # statuses that need no ledger row
NORETURN = {'exit', '_exit', 'abort', '__assert', '__assert_fail', 'pthread_exit', 'longjmp', 'siglongjmp', '__stack_chk_fail'}


def main_tree(top):
    try:
        r = subprocess.run(['git', '-C', top, 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                           capture_output=True, text=True, timeout=10)
        if r.returncode == 0 and r.stdout.strip():
            return os.path.dirname(r.stdout.strip())
    except (OSError, subprocess.SubprocessError):
        pass
    return top


def resolve(rel):
    for base in (TOP, main_tree(TOP)):
        p = os.path.join(base, rel)
        if glob.glob(p):
            return sorted(glob.glob(p))[0]
    return None


class Broken(Exception):
    pass


# ================================================================================================================ ELF ==
class Elf:
    def __init__(self, path):
        self.path = path
        self.d = open(path, 'rb').read()
        d = self.d
        if d[:4] != b'\x7fELF' or d[4] != 1 or d[5] != 2:
            raise Broken('%s is not a 32-bit big-endian ELF' % path)
        phoff, = struct.unpack_from('>I', d, 28)
        phentsize, phnum = struct.unpack_from('>HH', d, 42)
        self.segs, dyn = [], None
        for i in range(phnum):
            t, off, va, pa, fsz, msz, fl, al = struct.unpack_from('>8I', d, phoff + i * phentsize)
            if t == 1:
                self.segs.append((va, off, fsz, msz, fl))
            elif t == 2:
                dyn = (va, fsz)
        if not self.segs or not dyn:
            raise Broken('no LOAD / DYNAMIC program header')
        self.dt = {}
        for i in range(dyn[1] // 8):
            tag, val = struct.unpack_from('>iI', d, self.off(dyn[0]) + 8 * i)
            if tag == 0:
                break
            self.dt.setdefault(tag, val)
        self.init, self.fini = self.dt.get(12), self.dt.get(13)
        if not self.init or not self.fini:
            raise Broken('no DT_INIT / DT_FINI (the text bounds)')
        hi = self.fini
        while hi < self.fini + 0x200 and self.u32(hi) != 0x03e00008:
            hi += 4
        self.text_lo, self.text_hi = self.init, hi + 8
        self.plt = self._plt()

    def off(self, va):
        for v, o, fsz, msz, fl in self.segs:
            if v <= va < v + fsz:
                return o + va - v
        return None

    def u16(self, va):
        o = self.off(va)
        return None if o is None else struct.unpack_from('>H', self.d, o)[0]

    def u32(self, va):
        o = self.off(va)
        return None if o is None or o + 4 > len(self.d) else struct.unpack_from('>I', self.d, o)[0]

    def is_code(self, va):
        return self.text_lo <= va < self.text_hi

    def data_words(self):
        """every 4-aligned word OUTSIDE the text range (rodata, data): (va, value)"""
        for v, o, fsz, msz, fl in self.segs:
            for va in range(v, v + fsz - 3, 4):
                if not self.is_code(va):
                    yield va, struct.unpack_from('>I', self.d, o + va - v)[0]

    def cstr(self, va, n=200):
        o = self.off(va)
        if o is None:
            return None
        e = self.d.find(b'\0', o, o + n)
        return self.d[o:e if e >= 0 else o + n].decode('latin-1')

    def _plt(self):
        """{stub VA: symbol name} from the MIPS PLT stubs (lui t7 / lw t9,(t7) / jr t9 / addiu t8) and DT_JMPREL"""
        got2name = {}
        jr, sz, symtab, strtab = self.dt.get(23), self.dt.get(2), self.dt.get(6), self.dt.get(5)
        if jr and sz and symtab and strtab:
            for i in range(sz // 8):
                r_off, r_info = struct.unpack_from('>II', self.d, self.off(jr) + 8 * i)
                st_name, = struct.unpack_from('>I', self.d, self.off(symtab) + 16 * (r_info >> 8))
                got2name[r_off] = self.cstr(strtab + st_name)
        plt = {}
        for va in range(self.text_lo, self.text_hi, 4):
            w0 = self.u32(va)
            if w0 is None or (w0 >> 16) != 0x3c0f:
                continue
            w1, w2 = self.u32(va + 4), self.u32(va + 8)
            if w1 is not None and (w1 >> 16) == 0x8df9 and w2 == 0x03200008:
                got = ((w0 & 0xffff) << 16) + sext(w1 & 0xffff, 16)
                plt[va] = got2name.get(got, 'plt@%x' % got)
        return plt


def sext(v, bits):
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


# ==================================================================================================== MIPS16e decoder ==
M16REG = ('s0', 's1', 'v0', 'v1', 'a0', 'a1', 'a2', 'a3')


class Ins:
    __slots__ = ('va', 'size', 'kind', 'target', 'reg', 'pool', 'delay', 'raw', 'note')

    def __init__(self, va, size, kind='op', target=None, reg=None, pool=None, delay=False, raw=0, note=''):
        self.va, self.size, self.kind, self.target, self.reg = va, size, kind, target, reg
        self.pool, self.delay, self.raw, self.note = pool, delay, raw, note


def dec16(elf, va, in_delay_of=None):
    """decode the MIPS16e instruction at va. kinds: op · jal (target MIPS16) · jalx (target MIPS32) · b · bc (conditional,
    target) · jr_ra · jr (register, reg) · jalr (indirect call) · lwpc (pool = word VA, reg) · addiupc (pool = VA, reg) ·
    srl29a2 (the _IOC_DIR test that identifies dev_ctl) · bad"""
    hw = elf.u16(va)
    if hw is None:
        return Ins(va, 2, 'bad')
    op = hw >> 11
    if op == 0x03:                                   # JAL / JALX
        lo = elf.u16(va + 2)
        if lo is None:
            return Ins(va, 4, 'bad')
        t26 = (((hw & 0x1f) << 21) | (((hw >> 5) & 0x1f) << 16) | lo) << 2
        tgt = ((va + 4) & 0xf0000000) | t26
        return Ins(va, 4, 'jalx' if hw & 0x400 else 'jal', target=tgt, delay=True, raw=hw)
    if op == 0x1e:                                   # EXTEND
        e = hw
        i2 = elf.u16(va + 2)
        if i2 is None:
            return Ins(va, 4, 'bad')
        op2 = i2 >> 11
        imm16 = sext(((e & 0x1f) << 11) | (((e >> 5) & 0x3f) << 5) | (i2 & 0x1f), 16)
        if op2 == 0x02:
            return Ins(va, 4, 'b', target=va + 4 + (imm16 << 1), raw=i2)
        if op2 in (0x04, 0x05):
            return Ins(va, 4, 'bc', target=va + 4 + (imm16 << 1), raw=i2)
        if op2 == 0x0c and ((i2 >> 8) & 7) in (0, 1):
            return Ins(va, 4, 'bc', target=va + 4 + (imm16 << 1), raw=i2)
        if op2 == 0x16:
            return Ins(va, 4, 'lwpc', pool=(va & ~3) + imm16, reg=(i2 >> 8) & 7, raw=i2)
        if op2 == 0x01:
            return Ins(va, 4, 'addiupc', pool=(va & ~3) + imm16, reg=(i2 >> 8) & 7, raw=i2)
        if op2 in (0x03, 0x1e):
            return Ins(va, 4, 'bad', raw=i2)        # JAL / EXTEND cannot be extended
        if op2 == 0x06 and (i2 & 3) == 2 and ((i2 >> 5) & 7) == 6 and ((e >> 6) & 0x1f) == 29:
            return Ins(va, 4, 'srl29a2', raw=i2)    # srl rX, a2, 29: the _IOC_DIR test (SHIFT, f=10 SRL, sa5 in EXTEND)
        return Ins(va, 4, 'op', raw=i2, note=e)
    base = in_delay_of if in_delay_of is not None else va
    if op == 0x02:
        return Ins(va, 2, 'b', target=va + 2 + (sext(hw & 0x7ff, 11) << 1), raw=hw)
    if op in (0x04, 0x05):
        return Ins(va, 2, 'bc', target=va + 2 + (sext(hw & 0xff, 8) << 1), reg=(hw >> 8) & 7, raw=hw)
    if op == 0x0c and ((hw >> 8) & 7) in (0, 1):
        return Ins(va, 2, 'bc', target=va + 2 + (sext(hw & 0xff, 8) << 1), raw=hw)
    if op == 0x16:
        return Ins(va, 2, 'lwpc', pool=(base & ~3) + ((hw & 0xff) << 2), reg=(hw >> 8) & 7, raw=hw)
    if op == 0x01:
        return Ins(va, 2, 'addiupc', pool=(base & ~3) + ((hw & 0xff) << 2), reg=(hw >> 8) & 7, raw=hw)
    if op == 0x1d and (hw & 0x1f) == 0:              # JR / JRC / JALR / JALRC
        ry = (hw >> 5) & 7
        nd, link, ra = (ry >> 2) & 1, (ry >> 1) & 1, ry & 1
        if link:
            return Ins(va, 2, 'jalr', reg=(hw >> 8) & 7, delay=not nd, raw=hw)
        if ra:
            return Ins(va, 2, 'jr_ra', delay=not nd, raw=hw)
        return Ins(va, 2, 'jr', reg=(hw >> 8) & 7, delay=not nd, raw=hw)
    return Ins(va, 2, 'op', raw=hw)


def dec32(elf, va):
    w = elf.u32(va)
    if w is None:
        return Ins(va, 4, 'bad')
    op = w >> 26
    if op in (2, 3, 0x1d):
        tgt = ((va + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)
        return Ins(va, 4, {2: 'b', 3: 'jal32', 0x1d: 'jalx32'}[op], target=tgt, delay=True, raw=w)
    if op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17):
        k = 'b' if op == 4 and ((w >> 16) & 0x3ff) == 0 else 'bc'
        return Ins(va, 4, k, target=va + 4 + (sext(w & 0xffff, 16) << 2), delay=True, raw=w)
    if op == 1:
        rt = (w >> 16) & 0x1f
        if rt in (0x10, 0x11, 0x12, 0x13):
            return Ins(va, 4, 'jal32', target=va + 4 + (sext(w & 0xffff, 16) << 2), delay=True, raw=w)
        return Ins(va, 4, 'bc', target=va + 4 + (sext(w & 0xffff, 16) << 2), delay=True, raw=w)
    if op == 0 and (w & 0x3f) == 8:
        rs = (w >> 21) & 0x1f
        return Ins(va, 4, 'jr_ra' if rs == 31 else 'jr', reg=rs, delay=True, raw=w)
    if op == 0 and (w & 0x3f) == 9:
        return Ins(va, 4, 'jalr', reg=(w >> 21) & 0x1f, delay=True, raw=w)
    return Ins(va, 4, 'op', raw=w)


# =========================================================================================================== the graph ==
class Func:
    def __init__(self, va, isa):
        self.va, self.isa = va, isa                  # va = even entry; isa 16 / 32
        self.ins = {}                                # va -> Ins
        self.calls = set()                           # (kind, target VA even, isa)
        self.pools = []                              # (ins va, pool va, value, reg)
        self.indirect = []                           # jalr sites
        self.jr_unresolved = []
        self.tables = []                             # (switch table VA, bytes)
        self.devctl_sites = []                       # (call va, a2 value or None)
        self.end = va
        self.bad = 0


class Graph:
    def __init__(self, elf):
        self.elf = elf
        self.funcs = {}
        self.starts = {}                             # even va -> isa
        self.devctl = None

    def fn_isa(self, va_isa_bit, default16=True):
        return (va_isa_bit & ~1, 16) if va_isa_bit & 1 else (va_isa_bit, 32)

    def walk(self, va, isa):
        """recursive descent of ONE function. Branch targets that are known starts are tail calls."""
        elf = self.elf
        f = Func(va, isa)
        work, seen, pools = [va], set(), set()
        while work:
            pc = work.pop()
            delay_of = None
            while True:
                if pc in seen or pc in pools or not elf.is_code(pc):
                    break
                if pc != va and pc in self.starts:
                    f.calls.add(('fallthrough', pc, self.starts[pc]))
                    break
                seen.add(pc)
                i = dec16(elf, pc, delay_of) if isa == 16 else dec32(elf, pc)
                f.ins[pc] = i
                f.end = max(f.end, pc + i.size)
                k = i.kind
                if k == 'bad':
                    f.bad += 1
                    break
                if k in ('lwpc', 'addiupc'):
                    pools.add(i.pool)
                    if k == 'lwpc':
                        pools.update((i.pool + 2,))
                        val = elf.u32(i.pool)
                        f.pools.append((pc, i.pool, val, i.reg))
                    else:
                        f.pools.append((pc, i.pool, None, i.reg))
                nxt = pc + i.size
                if k in ('jal', 'jalx', 'jal32', 'jalx32'):
                    tisa = {'jal': 16, 'jalx': 32, 'jal32': 32, 'jalx32': 16}[k]
                    f.calls.add(('call', i.target, tisa))
                    name = elf.plt.get(i.target)
                    # the delay slot executes; a noreturn PLT call ends the path
                    dl = dec16(elf, nxt, pc) if isa == 16 else dec32(elf, nxt)
                    f.ins[nxt] = dl
                    seen.add(nxt)
                    self._pool(f, dl, pools)
                    if name in NORETURN:
                        break
                    pc = nxt + dl.size
                    continue
                if k == 'jalr':
                    f.indirect.append(pc)
                    if i.delay:
                        dl = dec16(elf, nxt, pc) if isa == 16 else dec32(elf, nxt)
                        f.ins[nxt] = dl
                        seen.add(nxt)
                        self._pool(f, dl, pools)
                        nxt += dl.size
                    pc = nxt
                    continue
                if k in ('jr_ra', 'jr'):
                    if i.delay:
                        dl = dec16(elf, nxt, pc) if isa == 16 else dec32(elf, nxt)
                        f.ins[nxt] = dl
                        seen.add(nxt)
                        self._pool(f, dl, pools)
                    if k == 'jr':
                        sw = self._switch(f, isa, pc)
                        if sw:
                            cases, tva, tlen = sw
                            pools.update(range(tva, tva + tlen, 2))
                            f.tables.append((tva, tlen))
                            work.extend(cases)
                        else:
                            f.jr_unresolved.append(pc)
                    break
                if k == 'b':
                    if isa == 32:            # MIPS32 'b' / 'j' has a delay slot
                        dl = dec32(elf, nxt)
                        f.ins[nxt] = dl
                        seen.add(nxt)
                    t = i.target
                    if t in self.starts and t != va:
                        f.calls.add(('tail', t, isa))
                        break
                    pc = t
                    continue
                if k == 'bc':
                    t = i.target
                    if t in self.starts and t != va:
                        f.calls.add(('tail', t, isa))
                    else:
                        work.append(t)
                    if isa == 32:
                        dl = dec32(elf, nxt)
                        f.ins[nxt] = dl
                        seen.add(nxt)
                        nxt += 4
                    pc = nxt
                    continue
                pc = nxt
        # odd code pointers loaded from a literal pool = callbacks / function pointers handed on
        for (iva, pva, val, reg) in f.pools:
            if val is not None and val & 1 and elf.is_code(val):
                f.calls.add(('ptr', val & ~1, 16))
        return f

    def _pool(self, f, dl, pools):
        if dl.kind in ('lwpc', 'addiupc'):
            pools.add(dl.pool)
            f.pools.append((dl.va, dl.pool, self.elf.u32(dl.pool) if dl.kind == 'lwpc' else None, dl.reg))

    def _switch(self, f, isa, jr_va):
        """a MIPS16 `jr(c) rX` switch (DATA, e.g. 0x42a9d0-0x42a9e0): `sltiu rY,N` (the case count), `la rZ,TABLE`
        (addiupc), `lh` of a 16-bit offset, `addu rX,rZ` -> jump to TABLE + sext16(entry). Returns (case VAs, table VA,
        table bytes) or None."""
        if isa != 16:
            return None
        elf = self.elf
        prev = sorted(v for v in f.ins if v < jr_va and jr_va - v <= 24)
        la = [f.ins[v] for v in prev if f.ins[v].kind == 'addiupc']
        if not la:
            return None
        base = la[-1].pool
        n = None
        for v in sorted((v for v in f.ins if v < jr_va and jr_va - v <= 40), reverse=True):
            i = f.ins[v]
            if i.kind == 'op' and (i.raw >> 11) == 0x0b:          # SLTIU rx, imm8 (or extended imm16)
                if i.size == 4:
                    e = elf.u16(v)
                    n = ((e & 0x1f) << 11) | (((e >> 5) & 0x3f) << 5) | (i.raw & 0x1f)
                else:
                    n = i.raw & 0xff
                break
        if n is None or not 0 < n <= 512:
            return None
        cases = []
        for k in range(n):
            h = elf.u16(base + 2 * k)
            if h is None:
                return None
            t = base + sext(h, 16)                              # odd: jr(c) keeps MIPS16 mode through the ISA bit
            if not elf.is_code(t) or not t & 1:
                return None
            cases.append(t & ~1)
        return cases, base, 2 * n


def jal_census(elf):
    """{target VA (even): number of MIPS16 jal sites} from a linear halfword scan of the text (a census, not a decode:
    a false hit only inflates a count)"""
    cnt = collections.Counter()
    for va in range(elf.text_lo, elf.text_hi - 2, 2):
        hw = elf.u16(va)
        if hw is not None and hw >> 11 == 3 and not hw & 0x400:
            i = dec16(elf, va)
            if elf.is_code(i.target):
                cnt[i.target] += 1
    return cnt


def find_devctl(elf, census):
    """omci_api_dev_ctl: a MIPS16 function whose FIRST instruction is the _IOC_DIR test `srl rX,a2,29` (DATA,
    SPEC_ioctl_abi §2), the most-called such. Located by the instruction, never by a hard-coded VA."""
    cands = []
    for va in range(elf.text_lo, elf.text_hi - 4, 2):
        if elf.u16(va) is not None and elf.u16(va) >> 11 == 0x1e and dec16(elf, va).kind == 'srl29a2':
            cands.append((census.get(va, 0), va))
    cands.sort(reverse=True)
    return cands[0][1] if cands and cands[0][0] > 0 else None


# ========================================================================================================= analysis ==
ATTR_HANDLER = [0x18 + k * 0x58 for k in range(16)]
SLOTS = {0x600: 'init', 0x604: 'shutdown', 0x608: 'validate', 0x60c: 'update', 0x610: 'tbl_copy', 0x614: 'tbl_ops',
         0x618: 'counters_get', 0x61c: 'thr_set'}
ACTION_NAMES = {4: 'Create', 6: 'Delete', 8: 'Set', 9: 'Get', 11: 'GetAllAlarms', 12: 'GetAllAlarmsNext', 13: 'MIBUpload',
                14: 'MIBUploadNext', 15: 'MIBReset', 18: 'Test', 19: 'StartSwDownload', 20: 'DownloadSection',
                21: 'EndSwDownload', 22: 'ActivateSw', 23: 'CommitSw', 24: 'SyncTime', 25: 'Reboot', 26: 'GetNext',
                28: 'GetCurrentData', 29: 'SetTable'}
IOC_MAGICS = set(range(1, 9)) | {0x53} | set(range(0xc8, 0xdd))


def is_ioctl(v):
    if v is None:
        return False
    d, size, magic, nr = v >> 29, (v >> 16) & 0x1fff, (v >> 8) & 0xff, v & 0xff
    if d not in (1, 2, 4, 6) or magic not in IOC_MAGICS:
        return False
    if d == 1:
        return size == 0
    # the WHOLE 13-bit MIPS _IOC_SIZE field (8191): until 2026-10-15 this capped at 4096 and FIO_GPE_OMCI_WINDOW_SET
    # 0x9f040477 (7940 B, stock2 loads it @0x440cbc in 0x440c6c) was invisible on both sides
    return 0 < size <= 0x1fff


def records(elf, model):
    """[(class id, record VA, name)] from the model JSON, each class id re-read at record+0"""
    out = []
    for cid, c in sorted(model['classes'].items(), key=lambda x: int(x[0])):
        rva = int(c['record'], 16)
        got = elf.u16(rva)
        if got != int(cid):
            raise Broken('class %s: record 0x%x holds class id %r' % (cid, rva, got))
        out.append((int(cid), rva, c.get('name', '')))
    if not out:
        raise Broken('0 class records parsed from the model')
    return out


def record_slots(elf, recs):
    """every code pointer in every record: [(cid, slot name, record offset, VA with ISA bit)]. Any code pointer at an
    offset outside the documented layout is a BROKEN PROBE."""
    known = set(ATTR_HANDLER) | set(range(0x588, 0x588 + 30 * 4, 4)) | set(SLOTS)
    rows = []
    for cid, rva, name in recs:
        for o in range(0, 0x628, 4):
            v = elf.u32(rva + o)
            if v is None or not elf.is_code(v):
                continue
            if o not in known:
                raise Broken('class %d record 0x%x+0x%x holds a code pointer 0x%x outside the known layout' % (cid, rva, o, v))
            if o in SLOTS:
                slot = SLOTS[o]
            elif o >= 0x588:
                a = (o - 0x588) // 4
                slot = 'act%d %s' % (a, ACTION_NAMES.get(a, '?'))
            else:
                slot = 'attr%d get' % ((o - 0x18) // 0x58 + 1)
            rows.append((cid, slot, o, v))
    return rows


def build_graph(elf, roots, devctl):
    """walk every function reachable from `roots` (VAs with the ISA bit). dev_ctl and the PLT are leaves. A start found
    late can turn an earlier internal branch into a tail call, so the walk repeats until the start set is stable."""
    g = Graph(elf)
    g.devctl = devctl
    for va in elf.plt:
        g.starts[va] = 32
    for v in roots:
        g.starts.setdefault(v & ~1, 16 if v & 1 else 32)
    for _ in range(8):
        before = len(g.starts)
        g.funcs = {}
        todo = sorted({(v & ~1, 16 if v & 1 else 32) for v in roots})
        while todo:
            va, isa = todo.pop()
            if va in g.funcs or va in elf.plt:
                continue
            f = g.walk(va, isa)
            g.funcs[va] = f
            if va == devctl:
                continue
            for (k, t, tisa) in sorted(f.calls):
                g.starts.setdefault(t, tisa)
                if t not in g.funcs and t not in elf.plt:
                    todo.append((t, tisa))
        if len(g.starts) == before:
            break
    return g


def reachable(g, roots):
    """{fn VA: (root VA it was first reached from)} over call / tail / fallthrough / ptr edges, dev_ctl a leaf"""
    seen = {}
    st = [(v & ~1, v & ~1) for v in sorted(roots)]
    while st:
        v, r = st.pop()
        if v in seen or v not in g.funcs:
            continue
        seen[v] = r
        if v == g.devctl:
            continue
        for (k, t, i) in sorted(g.funcs[v].calls):
            st.append((t, r))
    return seen


IDENT = re.compile(r'^[A-Za-z_][A-Za-z0-9_]{3,}$')
PRINTABLE = re.compile(r'^[\x20-\x7e\t\n]{3,}$')


def describe(elf, g, f):
    """(name, one-line description) from the DATA a function carries: the __func__-style identifier strings it loads,
    its message strings, the libc / dev_ctl calls, the ioctl ids."""
    idents, msgs, iocs = collections.Counter(), [], []
    for (iva, pva, val, reg) in f.pools:
        if val is None or elf.is_code(val):
            continue
        if is_ioctl(val):
            iocs.append(val)
            continue
        sv = elf.cstr(val, 120)
        if not sv or not PRINTABLE.match(sv):
            continue
        if IDENT.match(sv):
            idents[sv] += 1
        elif not sv.startswith(('%p', '[omci', 'OUT - ', 'IN - ', '%02u')) and sv not in msgs:
            msgs.append(sv.strip().replace('\n', ' ').replace('|', '/')[:60])
    generic = {'me_update', 'me_init', 'me_shutdown', 'me_validate'}
    name = next((n for n, c in idents.most_common() if n not in generic and not n.endswith('_c')), '')
    libc = sorted({elf.plt[t] for (k, t, i) in f.calls if t in elf.plt} - {'time', 'localtime', '__assert'})
    parts = []
    if any(t == g.devctl for (k, t, i) in f.calls):
        parts.append('dev_ctl')
    if iocs:
        parts.append('ioctl ' + ','.join('0x%08x' % v for v in sorted(set(iocs))))
    if libc:
        parts.append('libc ' + ','.join(libc[:6]))
    if msgs:
        parts.append('"' + msgs[0] + '"')
    ncall = len({t for (k, t, i) in f.calls if t not in elf.plt and k != 'ptr'})
    parts.append('%d B, %d callee(s)' % (f.end - f.va, ncall))
    return name, '; '.join(parts)


def mem_stores(f):
    """stores through a non-sp base: MIPS16 SB / SH / SW (op 0x18 / 0x19 / 0x1b, extended or not); sp-relative stores
    are SWSP / SWRASP / SAVE. MIPS32 functions: any sb/sh/sw/swl/swr (op 0x28-0x2e) not based on sp."""
    n = 0
    for i in f.ins.values():
        if i.kind != 'op':
            continue
        if f.isa == 16 and (i.raw >> 11) in (0x18, 0x19, 0x1b):
            n += 1
        elif f.isa == 32 and (i.raw >> 26) in (0x28, 0x29, 0x2a, 0x2b, 0x2e) and ((i.raw >> 21) & 0x1f) != 29:
            n += 1
    return n


def const_v0(f):
    """a constant written to v0 (MIPS16 `li v0,imm` op 0x0d, or `neg v0` RR funct 0x0b) — the hallmark of a function that
    RETURNS a status code; a trace helper never sets one"""
    for i in f.ins.values():
        if i.kind != 'op' or f.isa != 16:
            continue
        r = i.raw
        if (r >> 11) == 0x0d and ((r >> 8) & 7) == 2:
            return True
        if (r >> 11) == 0x1d and (r & 0x1f) == 0x0b and ((r >> 8) & 7) == 2:
            return True
    return False


def v0_consts(f):
    """the constants a MIPS16 function writes to v0: `li v0,imm` (imm8, or the extended imm16), and -1 for a `neg v0`"""
    out = set()
    for va, i in f.ins.items():
        if i.kind != 'op' or f.isa != 16:
            continue
        r = i.raw
        if (r >> 11) == 0x0d and ((r >> 8) & 7) == 2:
            e = i.note if i.size == 4 else None              # the EXTEND halfword (dec16 keeps it in .note)
            out.add(r & 0xff if e is None else (((e & 0x1f) << 11) | (((e >> 5) & 0x3f) << 5) | (r & 0x1f)))
        if (r >> 11) == 0x1d and (r & 0x1f) == 0x0b and ((r >> 8) & 7) == 2:
            out.add(-1)
    return out


def has_loop(f):
    return any(i.kind in ('b', 'bc') and i.target is not None and i.target <= va and f.va <= i.target
               for va, i in f.ins.items())


def auto_classify(elf, g, R, items):
    """the three AUTO statuses (DATA predicates on stock2's code; an item they match needs no ledger row):
    AUTO-TRACE  no store through a non-sp register, no jalr, no dev_ctl, no code pointer handed on, no backward branch (a
                walker loops), no constant written to v0 (a status-returning function does), >= 1 call, every callee a
                TRACE_LIBC entry (printers, time/localtime, __assert/abort) or another AUTO-TRACE function — the per-file
                debug printers, IN/OUT tracers and assert stubs our omcid replaces with its own logging;
    AUTO-THUNK  no store / jalr / loop / pointer handed on, <= THUNK_MAX bytes, every callee a THUNK_LIBC or TRACE_LIBC entry
                or an AUTO-TRACE function, >= 1 THUNK_LIBC — the IFXOS memory / lock / file / sleep wrappers our rt runtime
                replaces (a constant return — NULL, an error code — is allowed here);
    AUTO-NOOP   a class-record shutdown / update / validate hook with no store / jalr / loop, every callee AUTO-TRACE, and 0 the
                only constant it writes to v0 — "trace, return 0" = stock2's own generic shutdown, and a NULL update /
                validate hook in ours. An init no-op is NOT this (it replaces default_me_init): it gets a row.
    No other class-record handler is ever AUTO (an attribute getter returns a value without storing), nor is a function
    with no call at all. MIPS16 only."""
    handlers = {it['va'] for it in items.values() if it.get('kind') == 'fn' and it['handler']}
    trace = set()
    cand = {}
    for va in R:
        f = g.funcs[va]
        if va in handlers or va == g.devctl or f.isa != 16 or f.indirect or mem_stores(f):
            continue
        if const_v0(f) or has_loop(f):
            continue
        if any(k == 'ptr' for (k, t, i) in f.calls) or not f.calls:
            continue
        cand[va] = f
    changed = True
    while changed:
        changed = False
        for va, f in cand.items():
            if va in trace:
                continue
            if all((elf.plt.get(t) in TRACE_LIBC) or (t in trace) for (k, t, i) in f.calls):
                trace.add(va)
                changed = True
    # AUTO-NOOP: a shutdown / update / validate hook whose only calls are AUTO-TRACE functions, with no store, no loop, and
    # 0 the only constant it puts in v0 — "trace and return 0": what stock2's own generic shutdown does, and what a NULL
    # update / validate hook does in ours. (An init no-op is NOT this: it replaces default_me_init — it needs a row.)
    noop_slots = {'shutdown', 'update', 'validate'}
    for it in items.values():
        if it.get('kind') != 'fn' or it['status'] == 'PORTED' or not it['handler']:
            continue
        if not {h.split()[1] for h in it['handler']} <= noop_slots:
            continue
        f = g.funcs[it['va']]
        if f.indirect or mem_stores(f) or has_loop(f) or not f.calls:
            continue
        if any(k == 'ptr' for (k, t, i) in f.calls) or not all(t in trace for (k, t, i) in f.calls):
            continue
        if v0_consts(f) <= {0}:
            it['status'] = 'AUTO-NOOP'
    for va, f in cand.items():
        key = '0x%06x' % va
        if items[key]['status'] == 'PORTED':
            continue
        if va in trace:
            items[key]['status'] = 'AUTO-TRACE'
    # AUTO-THUNK may return a constant (NULL / an error code); it still stores nothing, loops nowhere, calls no driver
    for va in R:
        f = g.funcs[va]
        key = '0x%06x' % va
        if items[key]['status'] != 'MISSING' or va in handlers or f.isa != 16 or f.indirect or mem_stores(f):
            continue
        if f.end - f.va > THUNK_MAX or has_loop(f) or any(k == 'ptr' for (k, t, i) in f.calls):
            continue
        if any(elf.plt.get(t) in THUNK_LIBC for (k, t, i) in f.calls) and \
                all(elf.plt.get(t) in TRACE_LIBC | THUNK_LIBC or t in trace for (k, t, i) in f.calls):
            items[key]['status'] = 'AUTO-THUNK'


def devctl_sites(elf, g, f):
    """[(call VA, ioctl id or None)]: a jal to dev_ctl and the latest `lw a2,pc` before it (<= 24 bytes back, or in the
    delay slot)"""
    out = []
    for va in sorted(f.ins):
        i = f.ins[va]
        if i.kind != 'jal' or i.target != g.devctl:
            continue
        cand = None
        for v in sorted(f.ins):
            if va - 24 <= v <= va + 4 and f.ins[v].kind == 'lwpc' and f.ins[v].reg == 6:
                val = elf.u32(f.ins[v].pool)
                if is_ioctl(val):
                    cand = val
        out.append((va, cand))
    return out


# ============================================================================================================ OUR side ==
VA_RE = re.compile(r'(?<![0-9A-Za-z_])0x(4[0-9a-fA-F]{5})(?![0-9A-Za-z_])')
# other binaries our comments cite by address (their 0x4xxxxx overlap stock2's text): the names of PROGRAMS, IMAGES and
# their makers' software — never an OLT vendor code (ALCL, HWTC, ZTEG) nor a maker whose name also qualifies an ME or an OLT
# stock2 handles (ZTE ME 65282, a Huawei OLT): those stay stock2 citations
FOREIGN_RE = re.compile(r'\b(omciMgr|MecMgr|libmib|Nokia|G-010G-[A-Z]|G-010S-A|Sercomm|FGS202|Zyxel|configd|OMCI_PRO_\w+|'
                        r'Skyworth|MitraStar|Leox|Realtek|Broadcom|CIG)\b')
STOCK2_NAME_RE = re.compile(r'\bstock2\b|\bstock\b')
HEX8_RE = re.compile(r'(?<![0-9A-Za-z_])0x([0-9a-fA-F]{8})[uU]?(?![0-9A-Za-z_])')
DEFINE_RE = re.compile(r'^[ \t]*#[ \t]*define[ \t]+([A-Z][A-Z0-9_]*)[ \t]+0x([0-9a-fA-F]{8})[uU]?\b', re.M)


def strip_c_comments(text):
    return re.sub(r'/\*.*?\*/|//[^\n]*', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text, flags=re.S)


def foreign_before(text):
    """the name of ANOTHER binary a citation at the end of `text` is attributed to, else None: the NEAREST binary name
    before it in its paragraph decides — a FOREIGN_RE name, or stock2's own (STOCK2_NAME_RE)"""
    best = None
    for rx, foreign in ((FOREIGN_RE, True), (STOCK2_NAME_RE, False)):
        for m in rx.finditer(text):
            if best is None or m.start() > best[0]:
                best = (m.start(), foreign, m.group(0))
    return best[2] if best and best[1] else None


def scan_citations(src, docs, foreign=None):
    """{va (even): [(where, file:line, todo)]}; where = code (src/omcid + sysglue/ *.c *.h, test/ excluded) · test · doc.
    A 0x4xxxxx its paragraph attributes to ANOTHER binary (foreign_before) cites nothing of stock2: it is appended to
    `foreign` as (file:line, va, name) instead"""
    cites = collections.defaultdict(list)
    files = []
    for fn in sorted(os.listdir(src)):
        if fn.endswith(('.c', '.h')):
            files.append((os.path.join(src, fn), 'code'))
        elif fn.endswith('.md'):
            files.append((os.path.join(src, fn), 'doc'))
    gdir = os.path.join(src, 'sysglue')     # OUR omcid's libuci / libubus glue is daemon code too (until 2026-10-15 its
    if os.path.isdir(gdir):                  # citations were invisible: uci_glue.c named 0x428858 / 0x428870 for nothing)
        files += [(os.path.join(gdir, fn), 'code') for fn in sorted(os.listdir(gdir)) if fn.endswith(('.c', '.h'))]
    tdir = os.path.join(src, 'test')
    if os.path.isdir(tdir):
        files += [(os.path.join(tdir, fn), 'test') for fn in sorted(os.listdir(tdir)) if fn.endswith(('.c', '.h', '.py'))]
    files += [(p, 'doc') for p in docs]
    ncode = 0
    for p, where in files:
        lines = open(p, encoding='utf-8', errors='replace').read().split('\n')
        para = []                       # the lines of the current comment / prose paragraph, up to TODO_SPAN back
        whole = []                      # the same paragraph, every line of it (whose binary a citation names)
        for n, line in enumerate(lines, 1):
            st = line.strip()
            if not st or (whole and whole[-1].rstrip().endswith('*/')) or \
                    (where != 'doc' and not st.startswith(('*', '/*', '//'))):
                para, whole = [], []    # a blank line, the end of a comment, or a code line starts a new paragraph
            para = (para + [line])[-(TODO_SPAN + 1):]
            whole.append(line)
            ms = list(VA_RE.finditer(line))
            if ms:
                todo = any(TODO_RE.search(x) for x in para)
                for m in ms:
                    who = foreign_before('\n'.join(whole[:-1] + [line[:m.start()]]))
                    if who:
                        if foreign is not None:
                            foreign.append(('%s:%d' % (os.path.basename(p), n), int(m.group(1), 16), who))
                        continue
                    cites[int(m.group(1), 16) & ~1].append((where, '%s:%d' % (os.path.basename(p), n), todo))
                    ncode += where == 'code'
    return cites, ncode


def scan_our_ioctls(src):
    """{ioctl id: [macro or 'literal <file>']} — ids our omcid's code uses (comments stripped, test/ excluded; a macro
    counts when its name appears outside its #define)"""
    texts = {}
    for fn in sorted(os.listdir(src)):
        if fn.endswith(('.c', '.h')):
            texts[fn] = strip_c_comments(open(os.path.join(src, fn), encoding='utf-8', errors='replace').read())
    macros = {}
    for fn, t in texts.items():
        for m in DEFINE_RE.finditer(t):
            macros[m.group(1)] = (int(m.group(2), 16), fn)
    used = collections.defaultdict(list)
    alltext = '\n'.join(texts.values())
    for name, (v, fn) in sorted(macros.items()):
        if is_ioctl(v) and len(re.findall(r'\b%s\b' % name, alltext)) > 1:
            used[v].append(name)
    for fn, t in texts.items():
        if fn == 'omcid_model.c':
            continue                       # generated class tables: action bitmasks look like _IO ids (0x20000350)
        t2 = DEFINE_RE.sub('', t)
        for m in HEX8_RE.finditer(t2):
            v = int(m.group(1), 16)
            if is_ioctl(v) and 'literal ' + fn not in used[v]:
                used[v].append('literal ' + fn)
    return dict(used)


def read_registry(binpath):
    """{class id: {'group': name, 'hooks': {hook: our function name}}} from build/host/omcid_coverage_dump"""
    if not binpath or not os.path.isfile(binpath):
        raise Broken('registry dump binary %r not found (make build/host/omcid_coverage_dump)' % binpath)
    r = subprocess.run([binpath], capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        raise Broken('registry dump rc %d: %s' % (r.returncode, r.stderr.strip()[:300]))
    nm = subprocess.run(['nm', binpath], capture_output=True, text=True, timeout=60)
    if nm.returncode != 0:
        raise Broken('nm failed on %s' % binpath)
    addr2name, base = {}, None
    for line in nm.stdout.split('\n'):
        p = line.split()
        if len(p) == 3 and p[1] in 'tTwW':
            a = int(p[0], 16)
            addr2name.setdefault(a, p[2])
            if p[2] == 'omcid_group_count':
                base = a
    if base is None:
        raise Broken('nm: no omcid_group_count in %s' % binpath)
    reg, end = {}, None
    for line in r.stdout.split('\n'):
        p = line.split()
        if not p:
            continue
        if p[0] == 'CLASS':
            cid, grp, hook, off = int(p[1]), p[2], p[3], int(p[4], 16)
            e = reg.get(cid)
            if e is None:
                e = reg[cid] = {'group': grp, 'hooks': {}}
            if e['group'] != grp:
                continue                                   # a group's class wins over the model fallback
            if hook != 'present':
                if off >= 1 << 63:
                    off -= 1 << 64
                a = base + off
                e['hooks'][hook] = addr2name.get(a, '?%x' % a)
        elif p[0] == 'END':
            end = (int(p[1]), int(p[2]))
    if not end or not reg:
        raise Broken('registry dump unreadable (no END line / no class)')
    return reg


OUR_HOOKS = {'init': ('init', 'init_ex'), 'shutdown': ('shutdown', 'shutdown_ex'), 'validate': ('validate', 'validate_ex'),
             'update': ('update', 'update_ex', 'tbl.update'), 'tbl_copy': ('tbl.copy',), 'tbl_ops': ('tbl.ops',)}


# ============================================================================================================== ledger ==
ROW_RE = re.compile(r'^\|\s*`?((?:0x4[0-9a-f]{5})|(?:class \d+(?: [a-z_0-9]+)?)|(?:ioctl 0x[0-9a-f]{8}))`?\s*\|([^|\n]*)\|'
                    r'\s*([A-Z][A-Z-]*)\s*\|([^\n]*)\|[ \t]*$', re.M)


def read_ledger(path):
    rows, dups = {}, []
    if not os.path.isfile(path):
        return None, []
    for m in ROW_RE.finditer(open(path, encoding='utf-8').read()):
        k = m.group(1)
        if k in rows:
            dups.append(k)
        rows[k] = (m.group(3), m.group(2).strip(), m.group(4).strip())
    return rows, dups


IOC_TYPE = {1: 'ONU', 2: 'ONU_EVENT', 3: 'GTC', 4: 'GPE', 5: 'GPE_TABLE', 6: 'PLOAM', 7: 'LAN', 8: 'PSM', 0x53: 'SFP',
            0xcb: 'OPTIC_MM', 0xcf: 'OPTIC_BOSA', 0xd2: 'OPTIC_DCDC', 0xdc: 'OPTIC_EVENT'}


_GE_NAMES = None


def ge_names():
    """{ioctl id: FIO name} from the ONU driver's live dispatch table (drv_onu_abi751_tables.c `GE(id, "name", ...)`, the
    built tree; SPEC_ioctl_abi §0) — naming only, {} when the tree is not there"""
    global _GE_NAMES
    if _GE_NAMES is None:
        _GE_NAMES = {}
        p = resolve('openwrt-build/openwrt/build_dir/target-*/linux-lantiq_falcon/gpon_onu_drv-*/src/drv_onu_abi751_tables.c')
        if p:
            for m in re.finditer(r'GE\((0x[0-9a-fA-F]{8}),\s*"(\w+)"', open(p, errors='replace').read()):
                _GE_NAMES[int(m.group(1), 16)] = m.group(2)
    return _GE_NAMES


def ioc_name(v):
    d = {1: 'IO', 2: 'IOR', 4: 'IOW', 6: 'IOWR'}[v >> 29]
    if v in ge_names():
        return ge_names()[v]
    return '%s %s nr 0x%02x %d B' % (d, IOC_TYPE.get((v >> 8) & 0xff, 'magic 0x%02x' % ((v >> 8) & 0xff)), v & 0xff,
                                    (v >> 16) & 0x1fff)


# ============================================================================================================ analysis ==
def analyse(a):
    elf_path = a.stock2 or resolve('unpacked/stock2/rootfs/opt/lantiq/bin/omcid')
    if not elf_path or not os.path.isfile(elf_path):
        raise Broken('stock2 omcid not found (%r)' % elf_path)
    md5 = hashlib.md5(open(elf_path, 'rb').read()).hexdigest()
    if md5 != STOCK2_MD5:
        raise Broken('stock2 omcid md5 %s != %s' % (md5, STOCK2_MD5))
    elf = Elf(elf_path)
    model = json.load(open(a.model))
    if model.get('md5') != STOCK2_MD5:
        raise Broken('model %s is pinned to md5 %r, not stock2 %s' % (a.model, model.get('md5'), STOCK2_MD5))
    recs = records(elf, model)
    slots = record_slots(elf, recs)
    census = jal_census(elf)
    devctl = find_devctl(elf, census)
    if devctl is None:
        raise Broken('omci_api_dev_ctl (srl rX,a2,29 at a function entry) not found')
    rec_roots = sorted({v for (_, _, _, v) in slots})
    allr = sorted(set(rec_roots) | {t | 1 for t in census} |
                  {w for va, w in elf.data_words() if w & 1 and elf.is_code(w)})
    roots = allr if a.roots == 'all' else rec_roots
    g = build_graph(elf, roots, devctl)
    R = reachable(g, roots)
    if not R:
        raise Broken('0 reachable functions')
    gall = build_graph(elf, allr, devctl) if a.roots != 'all' else g
    # ---- per-slot generic handlers (DATA: the same VA in the same slot of >= GENERIC_MIN class records)
    per_slot = collections.defaultdict(collections.Counter)
    for cid, slot, o, v in slots:
        per_slot[o][v] += 1
    generic = {o: {v for v, c in cnt.items() if c >= GENERIC_MIN} for o, cnt in per_slot.items()}
    # ---- ours
    foreign = []
    cites, ncode = scan_citations(a.src, a.docs, foreign)
    if not ncode:
        raise Broken('0 stock2 VA citations in %s' % a.src)
    reg = read_registry(a.registry_bin)
    ours_ioc = scan_our_ioctls(a.src)
    if not ours_ioc:
        raise Broken('0 ioctl ids found in our omcid source')
    cited_vas = sorted(cites)

    def cites_in(lo, hi, extra=()):
        out = []
        i = bisect.bisect_left(cited_vas, lo)
        while i < len(cited_vas) and cited_vas[i] < hi:
            out += cites[cited_vas[i]]
            i += 1
        for x in set(extra):
            if not lo <= (x & ~1) < hi:
                out += cites.get(x & ~1, [])
        return out

    items = collections.OrderedDict()
    handler_of = collections.defaultdict(list)
    for cid, slot, o, v in slots:
        handler_of[v & ~1].append((cid, slot, v in generic.get(o, ())))
    # ---- (b) functions
    for va in sorted(R):
        f = g.funcs[va]
        f.devctl_sites = devctl_sites(elf, g, f)
        extra = [p for (_, p, _, _) in f.pools] + [t for (t, n) in f.tables]
        cs = cites_in(va, max(f.end, va + 2), extra)
        code = [c for c in cs if c[0] == 'code']
        if any(not c[2] for c in code):
            st = 'PORTED'
        elif cs:
            st = 'CITED-ONLY'
        else:
            st = 'MISSING'
        name, desc = describe(elf, g, f)
        items['0x%06x' % va] = {
            'kind': 'fn', 'va': va, 'status': st, 'name': name, 'desc': desc,
            'entry_cited': bool(cites.get(va)), 'cites': ['%s%s' % (c[1], ' (TODO)' if c[2] else '') for c in cs[:6]],
            'handler': ['%d %s%s' % (c, s, ' (generic)' if gen else '') for (c, s, gen) in handler_of.get(va, [])],
            'root': '0x%06x' % R[va], 'indirect': len(f.indirect), 'size': f.end - f.va,
            'callers': sorted('0x%06x' % c for c in R if any(t == va for (k, t, i) in g.funcs[c].calls)),   # every caller (S3 2026-10-15: the old [:8] cap hid 26 of 0x40cee0's 34)
        }
    auto_classify(elf, g, R, items)
    # ---- (a) classes: unregistered classes with class-specific stock2 hooks; registered classes missing a hook/action
    for cid, rva, cname in recs:
        mine = [(slot, o, v) for (c, slot, o, v) in slots if c == cid]
        specific = [(slot, o, v) for (slot, o, v) in mine if v not in generic.get(o, ())]
        r = reg.get(cid)
        acts_stock = {(o - 0x588) // 4 for (slot, o, v) in mine if 0x588 <= o < 0x600}
        if r is None or r['group'] == 'fallback':
            if specific or acts_stock - {4, 6, 8, 9}:
                items['class %d' % cid] = {
                    'kind': 'class', 'status': 'UNREGISTERED', 'name': cname,
                    'desc': 'model fallback only; stock2 class-specific: ' +
                            (', '.join('%s 0x%x (%s)' % (s, v & ~1, items.get('0x%06x' % (v & ~1), {}).get('status', '?'))
                                       for (s, o, v) in specific) or 'none') +
                            ('; actions %s' % sorted(acts_stock - {4, 6, 8, 9}) if acts_stock - {4, 6, 8, 9} else '')}
            continue
        hooks = r['hooks']
        for (slot, o, v) in specific:
            if slot in OUR_HOOKS and not any(h in hooks for h in OUR_HOOKS[slot]):
                # informational: the hook FUNCTION is an item of its own (and needs its row when it is not PORTED); a
                # PORTED one lives in another shape of ours (inside an action, a group table, the framework)
                items['class %d %s' % (cid, slot)] = {
                    'kind': 'hook', 'status': 'HOOK-SHAPE', 'name': cname,
                    'desc': 'stock2 %s 0x%x (%s); ours (group %s) has no %s hook' %
                            (slot, v & ~1, items.get('0x%06x' % (v & ~1), {}).get('status', '?'), r['group'],
                             '/'.join(OUR_HOOKS[slot]))}
        acts_ours = {int(h[3:]) for h in hooks if h.startswith('act')}
        for act in sorted(acts_stock ^ acts_ours):
            items['class %d act%d' % (cid, act)] = {
                'kind': 'action', 'status': 'ACTION-DIFF', 'name': cname,
                'desc': '%s (%d) answered by %s only' % (ACTION_NAMES.get(act, '?'), act,
                                                          'stock2' if act in acts_stock else 'ours')}

    # ---- (c) ioctls
    def ioc_users(graph, fset):
        u = collections.defaultdict(set)
        for va in fset:
            for (iva, pva, val, reg_) in graph.funcs[va].pools:
                if is_ioctl(val):
                    u[val].add(va)
        return u
    s2 = ioc_users(g, R)
    s2all = ioc_users(gall, gall.funcs)
    for v in sorted(s2):
        if v not in ours_ioc:
            items['ioctl 0x%08x' % v] = {
                'kind': 'ioctl', 'status': 'NOT-ISSUED', 'name': ioc_name(v),
                'desc': 'stock2 loads it in ' + ', '.join('0x%06x' % x for x in sorted(s2[v])[:5])}
    for v in sorted(ours_ioc):
        if v not in s2all:
            items['ioctl 0x%08x' % v] = {
                'kind': 'ioctl', 'status': 'OURS-ONLY', 'name': ioc_name(v),
                'desc': 'ours: %s; no stock2 function loads it' % ', '.join(ours_ioc[v][:3])}
    unresolved = [(va, s) for va in sorted(R) for (s, cmd) in g.funcs[va].devctl_sites if cmd is None]
    return {
        'elf': elf, 'g': g, 'R': R, 'recs': recs, 'slots': slots, 'generic': generic, 'items': items, 'reg': reg,
        'devctl': devctl, 's2': s2, 's2all': s2all, 'ours_ioc': ours_ioc, 'unresolved': unresolved, 'ncode': ncode,
        'foreign': foreign, 'nfuncs_all': len(gall.funcs),
    }


def check(res, ledger_path, out=print):
    items = res['items']
    rows, dups = read_ledger(ledger_path)
    if rows is None:
        out('omcid_coverage: BROKEN PROBE — no ledger %s' % ledger_path)
        return 2
    need = {k: it for k, it in items.items() if it['status'] not in NO_ROW}
    if not rows:
        out('omcid_coverage: BROKEN PROBE — 0 rows read from %s (a ledger that parsed nothing vouches for nothing)'
            % ledger_path)
        return 2
    vc = collections.Counter(v for (v, w_, r_) in rows.values())
    out('ledger: %d rows for %d unported items — %s' % (len(rows), len(need), ', '.join(
        '%s %d' % (v, vc[v]) for v in sorted(vc))))
    gaps = sorted(k for k, (v, w_, r_) in rows.items() if v == 'GAP')
    if gaps:
        out('ledger GAP rows: ' + ', '.join(gaps))
    bad = 0
    for k in dups:
        out('LEDGER DUPLICATE %s' % k)
        bad += 1
    for k, (verdict, what, why) in sorted(rows.items()):
        if verdict not in VERDICTS:
            out('LEDGER BAD VERDICT %s: %r (one of %s)' % (k, verdict, ' '.join(VERDICTS)))
            bad += 1
        if k not in need:
            st = items[k]['status'] if k in items else 'not an item (unreachable / renamed)'
            out('LEDGER STALE %s: the item is %s — retire the row' % (k, st))
            bad += 1
        elif not why:
            out('LEDGER NO REASON %s' % k)
            bad += 1
    for k, it in need.items():
        if k not in rows:
            out('UNLEDGERED %-22s %-12s %s — %s' % (k, it['status'], it.get('name', ''), it['desc'][:110]))
            bad += 1
    return 1 if bad else 0


def summary(res, out=print):
    items, g = res['items'], res['g']
    by = collections.Counter((it['kind'], it['status']) for it in items.values())
    fn = [it for it in items.values() if it['kind'] == 'fn']
    out('stock2 omcid md5 %s: %d class records, %d handler pointers (%d distinct), dev_ctl @0x%x' %
        (STOCK2_MD5[:8], len(res['recs']), len(res['slots']), len({v for (_, _, _, v) in res['slots']}), res['devctl']))
    out('generic handlers (same slot in >= %d classes): %s' % (GENERIC_MIN, ', '.join(
        '+0x%x 0x%x' % (o, v & ~1) for o in sorted(res['generic']) for v in sorted(res['generic'][o]))))
    out('reachable functions from the roots: %d of %d walked in the whole binary (%d with an indirect call; '
        '%d switch tables resolved, %d jr unresolved)' % (
            len(res['R']), res['nfuncs_all'], sum(1 for va in res['R'] if g.funcs[va].indirect),
            sum(len(g.funcs[va].tables) for va in res['R']), sum(len(g.funcs[va].jr_unresolved) for va in res['R'])))
    out('functions: ' + ', '.join('%s %d' % (s, by[('fn', s)]) for s in ('PORTED', 'AUTO-TRACE', 'AUTO-THUNK',
                                                                          'AUTO-NOOP', 'CITED-ONLY', 'MISSING')) +
        '  (entry cited: %d)' % sum(1 for it in fn if it['entry_cited']))
    out('classes: %s' % (', '.join('%s %d' % (s, c) for (k, s), c in sorted(by.items())
                                   if k in ('class', 'hook', 'action')) or 'no difference'))
    out('ioctls: stock2 handler-reachable %d, whole binary %d, ours %d; NOT-ISSUED %d, OURS-ONLY %d; dev_ctl sites with '
        'no literal cmd %d' % (len(res['s2']), len(res['s2all']), len(res['ours_ioc']), by[('ioctl', 'NOT-ISSUED')],
                               by[('ioctl', 'OURS-ONLY')], len(res['unresolved'])))
    outside = [v for v in sorted(res['s2all']) if v not in res['ours_ioc'] and v not in res['s2']]
    out('ioctls stock2 issues only OUTSIDE the records (daemon start, CLI, threads) that ours never issues — '
        'informational, no row: %s' % (', '.join('0x%08x %s @%s' % (v, ioc_name(v), '/'.join(
            '0x%x' % x for x in sorted(res['s2all'][v])[:2])) for v in outside) or 'none'))
    out('our citations of stock2 VAs in src/omcid code: %d' % res['ncode'])
    fr = res.get('foreign', [])
    out("citations of ANOTHER binary's VAs (the nearest binary name before them, FOREIGN_RE; not stock2's): %d — %s" % (
        len(fr), ', '.join(sorted({w for (_, _, w) in fr})) or 'none'))


def listing(res, all_items, out=print):
    for k, it in res['items'].items():
        if not all_items and it['status'] in NO_ROW:
            continue
        extra = ''
        if it['kind'] == 'fn':
            extra = ' | handler[%s] callers[%s] cites[%s]' % ('; '.join(it['handler']), ' '.join(it['callers']),
                                                            '; '.join(it['cites'][:3]))
        out('%-22s %-12s %-34s %s%s' % (k, it['status'], it.get('name', '')[:34], it['desc'], extra))


# ============================================================================================================ selftest ==
def selftest(a):
    fails = []
    res = analyse(a)
    elf = res['elf']
    # 1. the decoder vs the OpenWrt GNU objdump (mips16_dis.py) on a sample of the decoded functions, when it is built
    dis = resolve('port_scoping/scripts/mips16_dis.py')
    m16 = None
    if dis:
        sys.path.insert(0, os.path.dirname(dis))
        try:
            import mips16_dis as m16
            if not m16.OBJDUMPS:
                m16 = None
        except Exception:
            m16 = None
    if m16:
        checked = mism = heur = 0
        offpos = []
        for va in sorted(res['R'])[::4]:
            f = res['g'].funcs[va]
            if f.isa != 16:
                continue
            ln = min(f.end - va, 0x400)
            try:
                text = m16.disasm(elf.path, va, ln)
            except SystemExit:
                fails.append('objdump probe failed at 0x%x' % va)
                continue
            ob = {}
            for line in (text if isinstance(text, list) else text.split('\n')):
                m = re.match(r'\s*([0-9a-f]+):\s+[0-9a-f]{4}(?: [0-9a-f]{4})?\s+(\S+)\s*(.*)', line)
                if m:
                    ob[int(m.group(1), 16)] = (m.group(2), m.group(3))
            for v, i in sorted(f.ins.items()):
                if v >= va + ln:
                    continue
                if v not in ob:
                    offpos.append(v)            # objdump's linear decode never started an instruction here
                    continue
                checked += 1
                mn, ops = ob[v]
                want = None
                if i.kind in ('jal', 'jalx'):
                    want = (i.kind, i.target, ops.split()[-1] if ops else '', True)
                elif i.kind == 'lwpc':
                    want = ('lw', i.pool, ops.split(',')[-1] if ops else '', False)
                elif i.kind in ('b', 'bc'):
                    want = (None, i.target, ops.split(',')[-1] if ops else '', True)
                if want:
                    try:
                        t = int(want[2], 16)
                    except ValueError:
                        t = None
                    if t is not None and want[3]:
                        t &= ~1
                    if i.kind == 'lwpc' and t is not None and t != want[1] and i.size == 2 and \
                            (elf.u16(v - 4) or 0) & 0xf800 == 0x1800 and \
                            (v - 4 not in f.ins or f.ins[v - 4].kind not in ('jal', 'jalx')) and \
                            t == ((v - 4) & ~3) + ((i.raw & 0xff) << 2):
                        # binutils' own "unreliable" delay-slot test (print_mips16_insn_arg: the halfword at pc-4
                        # looks like a JAL) fired on the SECOND halfword of a jal two instructions back — objdump is
                        # wrong, not us (the word it names is code, e.g. 0x42b408 = e8a06500 jrc ra; nop)
                        heur += 1
                        continue
                    if (want[0] and mn != want[0]) or t != want[1]:
                        mism += 1
                        fails.append('decoder 0x%x: ours %s 0x%x, objdump %s %s' % (v, i.kind, want[1], mn, ops))
        print('selftest: decoder vs objdump: %d of our instruction starts are objdump\'s too (%d are not: %s), %d '
              'control / pool operand mismatches (+%d objdump delay-slot-heuristic artefacts)' % (
                  checked, len(offpos), ' '.join('0x%x' % v for v in offpos[:6]), mism, heur))
        if offpos:
            fails.append('%d decoded instruction starts objdump never decodes (a desync of ours or of its linear sweep '
                         'past inline data — inspect them)' % len(offpos))
        if checked == 0:
            fails.append('decoder cross-check compared 0 instructions (BROKEN PROBE)')
    else:
        print('selftest: decoder cross-check SKIPPED (no OpenWrt objdump for mips16_dis.py)')
    # 2. known answers (DATA, SPEC_ioctl_abi §2/§3): dev_ctl 0x432244; FIO_GPE_TCONT_SET 0x8010041c reachable
    if res['devctl'] != 0x432244:
        fails.append('dev_ctl found at 0x%x, SPEC_ioctl_abi says 0x432244' % res['devctl'])
    if 0x8010041c not in res['s2']:
        fails.append('FIO_GPE_TCONT_SET 0x8010041c not among the handler-reachable ioctls')
    if 0x9f040477 not in res['s2all']:
        fails.append('FIO_GPE_OMCI_WINDOW_SET 0x9f040477 (7940 B, loaded by 0x440c6c) is not among the whole binary\'s '
                     'ioctls — the _IOC_SIZE cap is narrower than the field')
    if res['items'].get('0x40f644', {}).get('status') != 'PORTED':
        fails.append('pm_interval_end_time_get 0x40f644 (cited by omcid_pm.h) is not PORTED')
    # the AUTO rules on known answers (DATA, read 2026-10-14): 0x40fe70 = the vfprintf printer (AUTO-TRACE); 0x42c0bc
    # mcc_clt_next walks a list and returns a node, 0x434654 returns 0 / -1 — neither may be AUTO; no AUTO item may
    # call dev_ctl or load an ioctl id
    st = lambda k: res['items'].get(k, {}).get('status')
    if st('0x40fe70') != 'AUTO-TRACE':
        fails.append('the printer 0x40fe70 is %s, not AUTO-TRACE' % st('0x40fe70'))
    for k in ('0x42c0bc', '0x434654'):
        if (st(k) or '').startswith('AUTO'):
            fails.append('%s (returns a value) was classified %s' % (k, st(k)))
    for k, it in res['items'].items():
        if it['kind'] == 'fn' and it['status'].startswith('AUTO'):
            f = res['g'].funcs[it['va']]
            if any(t == res['devctl'] for (_, t, _) in f.calls) or any(is_ioctl(v) for (_, _, v, _) in f.pools):
                fails.append('AUTO item %s reaches the driver' % k)
    # 3. the real ledger passes; mutants (one row removed / a stale row / an unknown verdict) fail
    quiet = lambda *x: None
    rc0 = check(res, a.ledger, quiet)
    if rc0 != 0:
        fails.append('the real ledger does not pass (rc %d) — run without --selftest for the list' % rc0)
    text = open(a.ledger, encoding='utf-8').read() if os.path.isfile(a.ledger) else ''
    rows = list(ROW_RE.finditer(text))
    if not rows:
        fails.append('the ledger has no rows')
    else:
        with tempfile.TemporaryDirectory() as td:
            m = rows[len(rows) // 2]
            p1 = os.path.join(td, 'missing_row.md')
            open(p1, 'w').write(text[:m.start()] + text[m.end():])
            if check(res, p1, quiet) != 1:
                fails.append('mutant ledger without row %s did not fail' % m.group(1))
            p2 = os.path.join(td, 'extra_row.md')
            open(p2, 'w').write(text + '\n| 0x4ffffe | bogus | GAP | a row for no item |\n')
            if check(res, p2, quiet) != 1:
                fails.append('mutant ledger with a stale row did not fail')
            p3 = os.path.join(td, 'bad_verdict.md')
            line = m.group(0)
            vpos = line.index('| %s' % m.group(3), len(m.group(1)) + 2)
            open(p3, 'w').write(text[:m.start()] + line[:vpos] + '| PORTEDISH ' + line[vpos + 2 + len(m.group(3)):]
                                + text[m.end():])
            if check(res, p3, quiet) != 1:
                fails.append('mutant ledger with an unknown verdict did not fail')
    # 4. a code pointer at an undocumented record offset must be a BROKEN PROBE
    elf2 = Elf(elf.path)
    rva = res['recs'][0][1]
    o = elf2.off(rva + 0x620)
    d = bytearray(elf2.d)
    d[o:o + 4] = struct.pack('>I', res['devctl'] | 1)
    elf2.d = bytes(d)
    try:
        record_slots(elf2, res['recs'])
        fails.append('a code pointer at record+0x620 was not reported BROKEN')
    except Broken:
        pass
    # 5. an empty model must be a BROKEN PROBE
    try:
        records(elf, {'classes': {}})
        fails.append('an empty model was not reported BROKEN')
    except Broken:
        pass
    # 6. a citation of ANOTHER binary credits no stock2 function (foreign_before): known answers on text, then on the tree —
    #    omcid_olt.h names the G-010G-D's parser range 0x40d63c-0x40d894, inside stock2's debug-dump formatters 0x40d5a4 /
    #    0x40d810 (UTILITY rows: they read PORTED before the rule, and the r683 ledger lost seven rows that way)
    for text, want in (('stock2 @0x', None), ("the Nokia G-010G-D's parser: 0x", 'G-010G-D'),
                       ("Nokia's omciMgr does X; stock2 does Y @0x", None),
                       ('a ZTE ME 65282 (stock2 @0x4438f0), then 0x', None), ('ALCL -> table 0x', None),
                       ("CIG's MecMgr, its SingleGet @0x", 'MecMgr'), ('the stock ONT (Nokia) and\n * stock2 0x', None),
                       ('no binary named 0x', None)):
        got = foreign_before(text)
        if got != want:
            fails.append('foreign_before(%r) = %r, want %r' % (text, got, want))
    fr = {(w, va) for (w, va, _) in res.get('foreign', [])}
    if not any(w.startswith('omcid_olt.h:') and va == 0x40d63c for (w, va) in fr):
        fails.append("omcid_olt.h's G-010G-D citation 0x40d63c was not read as another binary's (known answer)")
    for k in ('0x40d5a4', '0x40d810'):
        if st(k) == 'PORTED':
            fails.append("%s (a stock2 debug-dump formatter, cited only by another binary's range) reads PORTED" % k)
    for f in fails:
        print('SELFTEST FAIL: ' + f)
    print('selftest: %s' % ('FAIL' if fails else 'PASS'))
    return 1 if fails else 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--stock2', help='stock2 omcid ELF (default unpacked/stock2/rootfs/opt/lantiq/bin/omcid, main tree)')
    ap.add_argument('--model', default=os.path.join(TOP, 'omci-utils-ng', 'src', 'omcid', 'me_desc', 'omcid751_me.json'))
    ap.add_argument('--src', default=os.path.join(TOP, 'omci-utils-ng', 'src', 'omcid'))
    ap.add_argument('--ledger', default=os.path.join(TOP, 'port_scoping', 'omcid_build', 'COVERAGE_LEDGER.md'))
    ap.add_argument('--registry-bin', default=os.path.join(TOP, 'omci-utils-ng', 'build', 'host', 'omcid_coverage_dump'))
    ap.add_argument('--roots', choices=('records', 'all'), default='records')
    ap.add_argument('--all', action='store_true', help='list every item, PORTED included')
    ap.add_argument('--list', action='store_true', help='list every non-PORTED item')
    ap.add_argument('--json', help='write every item as JSON')
    ap.add_argument('--selftest', action='store_true')
    try:
        a = ap.parse_args(argv)
    except SystemExit as e:
        return 3 if e.code else 0
    a.docs = sorted(p for p in glob.glob(os.path.join(TOP, 'port_scoping', 'omcid_build', '*.md'))
                    if os.path.basename(p) != 'COVERAGE_LEDGER.md')
    try:
        if a.selftest:
            return selftest(a)
        res = analyse(a)
    except Broken as e:
        print('omcid_coverage: BROKEN PROBE — %s' % e)
        return 2
    summary(res)
    if a.all or a.list:
        listing(res, a.all)
    if a.json:
        json.dump({k: {x: y for x, y in it.items() if x != 'va'} for k, it in res['items'].items()},
                  open(a.json, 'w'), indent=1, sort_keys=True)
    rc = check(res, a.ledger)
    print('omcid_coverage: %s' % {0: 'OK — every unported item has a ledger verdict', 1: 'FAIL', 2: 'BROKEN PROBE'}[rc])
    return rc


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
