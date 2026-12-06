#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fp_diff.py — floating-point differential: omng's float AS SFP_I2C USES IT (src/sfp_i2c/sfp_flt.h, TASKS #617: plain C
float/double over the static libgcc soft-float and musl's log10 / snprintf / strtod — fp_cli, a MIPS build with omng's flags)
against stock2's OWN uClibc 0.9.33.2 printf/strtod, libm log10 and libgcc_s soft-float (uclibc_oracle run with
`qemu-mips-static -L <stock2 rootfs>`).

  fp_diff.py --oracle build/mips/sfp_oracle/uclibc_oracle --ours build/mips/fp_cli --stock2 unpacked/stock2/rootfs \
             --ledger src/sfp_i2c/test/fp_display_ledger.txt [--write-ledger] [--dump FILE] [--quick]

Input sets (deterministic, seeded; DOMAIN in brackets):
  * soft-float ops and conversions on random, edge (0, -0, inf, NaN quiet/signalling, subnormal, overflow) operands [rand]
    (f2u / d2u through sfp_flt.h's saturating conversions; f2i / d2i are not sent — no sfp_i2c site converts to signed);
  * log10 over ALL 65536 (double)((float)u16 / 10000.0f) [mw] — every TX/RX power the dBm is taken of — and random doubles;
  * "% 3.2f" over ALL 65536 (double)((float)(s16) * 2^-8) [temp], "% 3.4f" over ALL u16/10000.0f [vcc] and u16/500.0f
    [bias] — stock's -t texts;
  * "%.2f" over ALL (double)(float)(log10(mW) * 10), computed through the ORACLE [dbm] — stock's dBm chain;
  * "%f" over random float32 values [rand];
  * strtod over a fixed list of realistic and edge strings [env] and random decimal strings [rand];
  * extra flag/width/precision formats over random doubles [rand];
  * ours-only: tfmt / vfmt / bfmt <u16> (sfp_fmt_tval, the integer text `-t` prints) against the oracle's [temp] / [vcc] /
    [bias] line of the same word; dbm <u16> (sfp_fmt_dbm, the -t / status dBm) against the oracle's [dbm] line [dbm-ours];
    slope <string> ((float)sfp_strtod + "%f", the daemon's start line for temp_slope / temp_offset) against the oracle's
    strtod -> d2f -> f2d -> "%f" of the same string, over the [env] list + realistic slope / offset strings [slope];
    ddmt / ddmv / ddmb / ddmp / ddmr (sfp_flt.h's sfp_ddm_*, the five EEPROM DDM words the daemon writes) against the same
    libgcc_s operation chain run in the oracle step by step [ddm]: temperature on every raw word under the stock defaults
    and 7 NaN / inf / zero / negative slope-offset pairs + random triples, Vcc / bias on every word, RX / TX power random.
    SFP-SIGNED-TEMP (W1439 part SM, DEVIATIONS §G): stock's chain runs whole, and where its temperature x 256 (the double
    before __fixunsdfsi) is BELOW ZERO the word expected is SFF-8472's signed one — floor, saturated at 0x8000 (temp_word
    below) — instead of stock's 0; at and above zero and for a NaN stock's own word, EXACT. The sub-zero known answers
    (-0.5, -10, -40, -55 °C, -129 °C saturated, through a zero slope: d = the offset) are checked as literal words too.

Verdict per line:
  EXACT    must be byte-identical: every DDM word [ddm], every arithmetic op and conversion, the libgcc
           stages of the dBm chain, tfmt / vfmt / bfmt (so -t's temperature / Vcc / bias / mW are stock's text on every
           input), and the FLOAT of every strtod / slope answer (`(float)strtod(env temp_slope)` feeds the DDM temperature
           word — sfp_strtod keeps the sign of "-nan" as uClibc does). Any difference fails.
  LEDGER   may differ (musl vs uClibc, DEVIATIONS §G "sfp_i2c display rounding = musl", marker SFP-MUSL-FLOAT): log, fmt,
           strtod (the double), dbm, slope (the text). Every differing line must satisfy its RULE, checked here line by line —
             log     adjacent doubles, at most 2 ulp apart (the tag says which side is the correctly rounded one), or both NaN
                     (uClibc answers its default NaN, musl the operand's);
             fmt     ours is the EXACT rendering (Python's correctly rounded %-format of the same double) and the oracle's is
                     not; or a negative NaN, which uClibc prints without its '-';
             strtod  same characters consumed and ours is the correctly rounded value of them;
             dbm     ours is the exact "%.2f" of (float)(our log10 x 10) (the tag: our log10 differs, or only the rounding);
             slope   the same float, and ours is its exact "%f" (or a negative NaN: uClibc drops the '-') —
           and be PINNED in the LEDGER file: every difference in a domain a shipped output prints ([dbm-ours], [slope],
           [env]) is a ROW (request, oracle text, ours text, rule tag); the library-coverage domains ([mw], [temp],
           [vcc], [bias], [dbm] through fmt 2, [rand]) are pinned as a COUNT per (domain, op, tag) — each of their lines
           still rule-checked above. A row that no longer differs, a difference that is not a row, or a count that moved
           fails: the ledger is the record of what musl prints differently.
--write-ledger rewrites the ledger from this run, refusing when anything above fails (rc 2).
Exit 0 iff no EXACT mismatch, no rule broken and the LEDGER equal to the file. A missing oracle input set is a BROKEN PROBE
(exit 2), never a pass. (TASKS #617 retired the host build of "ours" — sfp_sf.c / sfp_fp.c for x86 — with the code it tested.)
"""
import argparse, math, os, random, struct, subprocess, sys


def _qemu_target_dir():
    """omci-utils-ng/tools (qemu_target.py), walking up from this file: a COPY of it under build/scratch finds it too (W1257)"""
    d = os.path.dirname(os.path.realpath(__file__))
    while True:
        for t in ("tools", "omci-utils-ng/tools"):
            if os.path.isfile(os.path.join(d, t, "qemu_target.py")):
                return os.path.join(d, t)
        if d == os.path.dirname(d):
            sys.exit("BROKEN PROBE: no tools/qemu_target.py above " + os.path.realpath(__file__))
        d = os.path.dirname(d)


sys.path.insert(0, _qemu_target_dir())
import qemu_target  # noqa: E402  (the image's library path under a qemu prefix — Arch's /lib is x86, 2026-11-11)
from decimal import Decimal, getcontext
from fractions import Fraction

LEDGER_OPS = ("log", "fmt", "strtod", "dbm", "slope")
ROW_DOMAINS = ("dbm-ours", "slope", "env")       # a shipped output prints these: every difference is a ledger ROW
# the formats of fp_proto.h, in its order (Python's %-format takes the same flag/width/precision syntax)
FORMATS = ["% 3.2f", "% 3.4f", "%.2f", "%f", "%3.2f", "%-9.3f", "%08.2f", "%+.1f", "%.0f", "%#.0f", "% 12.6f", "%.10f", "%5f"]
DBM_RULE = {}


def run(cmd, lines, env=None):
    data = ("\n".join(lines) + "\n").encode()
    p = subprocess.run(cmd, input=data, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env, timeout=900)
    out = p.stdout.decode("latin1").split("\n")
    if out and out[-1] == "":
        out.pop()
    return out


def gen32(r):
    k = r.randrange(8)
    if k == 0: return r.getrandbits(32)
    if k == 1: return (r.getrandbits(32) & 0x807fffff) | ((0x7f + r.randrange(-15, 16)) << 23)
    if k == 2: return r.getrandbits(32) & 0x807fffff
    if k == 3: return r.choice([0, 0x80000000, 0x7f800000, 0xff800000, 0x3f800000, 0x00800000, 0x7f7fffff, 1,
                                0x7fc00000, 0x7fbfffff, 0x7fa00001, 0xffc00001, 0x7f800001, 0x4f800000, 0xcf000000])
    if k == 4: return struct.unpack(">I", struct.pack(">f", float(r.randrange(-100000, 100000))))[0]
    if k == 5: return struct.unpack(">I", struct.pack(">f", r.randrange(65536) / 256.0))[0]
    return r.getrandbits(31)


def gen64(r):
    k = r.randrange(8)
    if k == 0: return r.getrandbits(64)
    if k == 1: return (r.getrandbits(64) & 0x800fffffffffffff) | ((0x3ff + r.randrange(-31, 32)) << 52)
    if k == 2: return r.getrandbits(64) & 0x800fffffffffffff
    if k == 3: return r.choice([0, 1 << 63, 0x7ff0000000000000, 0xfff0000000000000, 0x3ff0000000000000, 1,
                                0x7ff8000000000000, 0x7ff7ffffffffffff, 0x7ff4000000000001, 0xfff8000000000001,
                                0x41f0000000000000, 0xc1e0000000000000, 0x4071126666666666, 0x7fefffffffffffff])
    if k == 4: return struct.unpack(">Q", struct.pack(">d", float(r.randrange(-2**40, 2**40))))[0]
    if k == 5: return struct.unpack(">Q", struct.pack(">d", r.randrange(65536) / 10000.0))[0]
    return r.getrandbits(63)


def f32bits_of(fr):
    """exact rational -> nearest float32 bits (RNE); fr > 0, in normal range"""
    e = fr.numerator.bit_length() - fr.denominator.bit_length()
    while Fraction(2) ** e > fr: e -= 1
    while Fraction(2) ** (e + 1) <= fr: e += 1
    q = fr / Fraction(2) ** (e - 23)
    m = q.numerator // q.denominator
    rem = q - m
    if rem > Fraction(1, 2) or (rem == Fraction(1, 2) and m & 1): m += 1
    if m == 1 << 24: m >>= 1; e += 1
    return ((e + 127) << 23) | (m & 0x7fffff)


def d_of_bits(h):
    return struct.unpack(">d", struct.pack(">Q", int(h, 16)))[0]


def bits_of_d(x):
    return struct.unpack(">Q", struct.pack(">d", x))[0]


def f32_c(x):
    """(float)x as C rounds it (RNE; past FLT_MAX's rounding range -> +-inf), as float32 BITS — NaN keeps its sign; the
    payload is not compared"""
    if x != x:
        return 0xffc00000 if struct.pack(">d", x)[0] & 0x80 else 0x7fc00000
    try:
        return struct.unpack(">I", struct.pack(">f", x))[0]
    except OverflowError:                     # CPython packs 'f' as C's (float)x and refuses only when that is inf
        return 0xff800000 if x < 0 else 0x7f800000


def cr_log10(x):
    """the correctly rounded log10 of a positive finite double"""
    getcontext().prec = 80
    return float(Decimal(x).log10())


def c_nan(spec, neg):
    """C's rendering of a NaN under a %-spec: the sign ('-', else '+' / ' ' per flag), "nan", padded with spaces to the width"""
    flags, width = "", ""
    for ch in spec[1:]:
        if ch in "-+ 0#" and not width: flags += ch
        elif ch.isdigit(): width += ch
        else: break
    s = ("-" if neg else "+" if "+" in flags else " " if " " in flags else "") + "nan"
    w = int(width or 0)
    return s.ljust(w) if "-" in flags else s.rjust(w)


def rule(q, w, g):
    """the rule tag a LEDGER difference satisfies, or None (unexplained). q = request, w = oracle, g = ours."""
    op = q.split(" ")[0]
    if op == "log":
        if len(w) != 16 or len(g) != 16:
            return None
        wb, gb = int(w, 16), int(g, 16)
        x = d_of_bits(q.split(" ")[1])
        if d_of_bits(w) != d_of_bits(w) and d_of_bits(g) != d_of_bits(g):
            return "log-nan-payload"
        k = abs(wb - gb)
        if (wb >> 63) != (gb >> 63) or k > 2 or not (x > 0 and x != float("inf")):
            return None
        cr = bits_of_d(cr_log10(x))
        return "log-%dulp:%s" % (k, "ours-cr" if gb == cr else "oracle-cr" if wb == cr else "neither-cr")
    if op == "fmt":
        _, idx, h = q.split(" ")
        spec, x = FORMATS[int(idx)], d_of_bits(h)
        if x != x:
            neg = bool(int(h, 16) >> 63)
            return "fmt-nan-sign" if neg and g == c_nan(spec, True) + "|" and w == c_nan(spec, False) + "|" else None
        if x in (float("inf"), float("-inf")):
            return None
        exact = (spec % x) + "|"
        return "fmt-exact" if g == exact and w != exact else None
    if op == "strtod":
        s = q[len("strtod "):]
        wv, wc = w.split(" ")
        gv, gc = g.split(" ")
        if wc != gc:
            return None
        pre = s[:int(gc)].strip(" \t\n\v\f\r")
        try:
            cr = bits_of_d(float(pre))
        except ValueError:
            return None
        return "strtod-cr" if int(gv, 16) == cr and int(wv, 16) != cr else None
    if op == "dbm":
        return DBM_RULE.get(q)
    if op == "slope":                          # the float must be stock's (checked EXACT); the text the exact "%f" of it
        wf, gf = w.split(" ", 1), g.split(" ", 1)
        if len(wf) != 2 or len(gf) != 2 or wf[0] != gf[0]:
            return None
        x = struct.unpack(">f", struct.pack(">I", int(gf[0], 16)))[0]
        if x != x:
            neg = bool(int(gf[0], 16) >> 31)
            return "slope-nan-sign" if neg and gf[1] == c_nan("%f", True) + "|" and wf[1] == c_nan("%f", False) + "|" else None
        if x in (float("inf"), float("-inf")):
            return None
        return "slope-exact" if gf[1] == ("%f" % x) + "|" and wf[1] != gf[1] else None
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--oracle", required=True)
    ap.add_argument("--ours", required=True, help="the MIPS fp_cli (run under --qemu)")
    ap.add_argument("--stock2", required=True)
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--ledger", required=True)
    ap.add_argument("--write-ledger", action="store_true")
    ap.add_argument("--quick", action="store_true", help="smaller random sets (the ledger is not compared: report only)")
    ap.add_argument("--dump", help="write every differing line (domain, request, oracle, ours, rule tag | EXACT | NONE)")
    a = ap.parse_args()
    if not os.path.isfile(os.path.join(a.stock2, "lib/libuClibc-0.9.33.2.so")):
        print("fp_diff: BROKEN PROBE — no stock2 uClibc under %s" % a.stock2); return 2
    proto = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "fp_proto.h")).read()
    if not all('"%s"' % f in proto for f in FORMATS):
        print("fp_diff: BROKEN PROBE — fp_proto.h's fp_formats[] is not this script's FORMATS"); return 2
    r = random.Random(20260925)
    n = 3000 if a.quick else 40000
    L, D = [], []                              # request lines and their domain

    def add(lines, dom):
        L.extend(lines); D.extend([dom] * len(lines))
    for op in ("sadd", "ssub", "smul", "sdiv"):
        add(["%s %08x %08x" % (op, gen32(r), gen32(r)) for _ in range(n)], "rand")
    for op in ("dadd", "dsub", "dmul", "ddiv"):
        add(["%s %016x %016x" % (op, gen64(r), gen64(r)) for _ in range(n)], "rand")
    for op in ("i2f", "u2f", "i2d", "u2d"):
        add(["%s %08x" % (op, r.getrandbits(32) >> r.randrange(32)) for _ in range(n // 4)], "rand")
    for op in ("f2u", "f2i", "f2d"):
        lines = ["%s %08x" % (op, gen32(r)) for _ in range(n // 2)]
        if op != "f2i":                        # generated all the same, so the seeded sequence of the other sets is unchanged
            add(lines, "rand")
    for op in ("d2u", "d2i", "d2f"):
        lines = ["%s %016x" % (op, gen64(r)) for _ in range(n // 2)]
        if op != "d2i":
            add(lines, "rand")
    # every TX/RX power in mW as the -t display computes it: (double)((float)u16 / 10000.0f)
    mw = [0 if u == 0 else f32bits_of(Fraction(u, 10000)) for u in range(65536)]

    def d_of_f(b): return struct.unpack(">Q", struct.pack(">d", struct.unpack(">f", struct.pack(">I", b))[0]))[0]
    base = len(L)
    add(["log %016x" % d_of_f(b) for b in mw], "mw")
    add(["log %016x" % gen64(r) for _ in range(n)], "rand")
    # formats over the stock domains; the index of each word's line, for the ours-only pairs
    i_t, i_v, i_b = [], [], []
    for u in range(65536):
        s = u - 65536 if u >= 32768 else u
        i_t.append(len(L)); add(["fmt 0 %016x" % bits_of_d(s / 256.0)], "temp")                  # exact in float
        i_v.append(len(L)); add(["fmt 1 %016x" % d_of_f(mw[u])], "vcc")                            # vcc / power
        i_b.append(len(L)); add(["fmt 1 %016x" % d_of_f(0 if u == 0 else f32bits_of(Fraction(u, 500)))], "bias")
    for fi in range(13):
        add(["fmt %d %016x" % (fi, gen64(r)) for _ in range(n // 4)], "rand")
        add(["fmt %d %016x" % (fi, bits_of_d(r.uniform(-1e7, 1e7))) for _ in range(n // 8)], "rand")
    add(["strtod " + v for v in ("0.9211", "2.1916", "1", "1.0", "-0.5", "  3.25", "1e-3", "1.5e2", "abc", "", "inf", "-inf",
         "nan", "-nan", "Infinity", "INF", "nanx", "0x10", "0x1p3", "1.2.3", "5.", ".5", "-.5e+1", "1e", "1e+", "+", "-", ".",
         "00000000000000000000000000001", "123456789012345678901234567890", "1e308", "1e309", "1e-320", "4.9e-324",
         "2.2250738585072014e-308", "0.1", "0.2", "0.3", "1.7976931348623157e308", "\t\v 42",
         "0.000000000000000000000000000001234", "9007199254740993", "1.00000000000000000001")], "env")
    for _ in range(n // 2):
        k = r.randrange(4)
        if k == 0: v = "%d.%0*d" % (r.randrange(0, 1000), r.randrange(1, 8), r.randrange(0, 10 ** 7))
        elif k == 1: v = "%s%d.%de%d" % (r.choice(["", "-", "+"]), r.randrange(10 ** r.randrange(1, 18)), r.randrange(10 ** 6), r.randrange(-330, 330))
        elif k == 2: v = "".join(r.choice("0123456789") for _ in range(r.randrange(1, 30))) + "." + "".join(r.choice("0123456789") for _ in range(r.randrange(0, 30)))
        else: v = repr(struct.unpack(">d", struct.pack(">Q", gen64(r)))[0])
        add(["strtod " + v], "rand")
    env = dict(os.environ)
    oracle = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), L, env)
    if len(oracle) != len(L):
        print("fp_diff: BROKEN PROBE — oracle answered %d of %d lines" % (len(oracle), len(L))); return 2
    # stage 2: the dBm values exactly as stock computes them, taken from the ORACLE's own log10 results
    logs = oracle[base:base + 65536]
    stage2 = ["dmul %s 4024000000000000" % lg for lg in logs]
    prod = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), stage2)
    stage3 = ["d2f %s" % p for p in prod]
    fl = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), stage3)
    stage4 = ["f2d %s" % f for f in fl]
    dd = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), stage4)
    add(stage2 + stage3 + stage4, "dbm")
    i_d = len(L)                               # the oracle's "%.2f" of word u's dBm is line i_d + u
    add(["fmt 2 %s" % d for d in dd], "dbm")
    add(["fmt 3 %016x" % d_of_f(gen32(r)) for _ in range(n)], "rand")
    oracle += prod + fl + dd + run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), L[i_d:])
    if len(oracle) != len(L):
        print("fp_diff: BROKEN PROBE — the oracle's dBm stages answered %d of %d lines" % (len(oracle), len(L))); return 2
    # [slope] the daemon's start line as stock computes it, from the env STRING: (float)strtod(s) -> (double) -> "%f" —
    # the fixed env list + realistic temp_slope / temp_offset strings (a sign, 0..300, 1..7 fraction digits), oracle chain
    # strtod -> d2f -> f2d -> fmt 3; paired with ours-only "slope <s>" = "<float bits> <text>|"
    slopes = [q[len("strtod "):] for q, dom in zip(L, D) if dom == "env"]
    slopes += ["%s%d.%0*d" % (r.choice(["", "", "-"]), r.randrange(0, 301), k, r.randrange(0, 10 ** k))
               for k in (r.randrange(1, 8) for _ in range(n // 2))]
    s1 = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), ["strtod " + v for v in slopes])
    s2 = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), ["d2f %s" % x.split(" ")[0] for x in s1])
    s3 = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), ["f2d %s" % x for x in s2])
    s4 = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), ["fmt 3 %s" % x for x in s3])
    if not (len(s1) == len(s2) == len(s3) == len(s4) == len(slopes)):
        print("fp_diff: BROKEN PROBE — the oracle's slope stages answered %d/%d/%d/%d of %d lines"
              % (len(s1), len(s2), len(s3), len(s4), len(slopes))); return 2
    for v, f, t in zip(slopes, s2, s4):
        add(["slope " + v], "slope"); oracle.append("%s %s" % (f, t))
    # ours-only lines, each paired with the oracle answer it must reproduce (EXACT) or may differ from (LEDGER: dbm)
    o0 = len(L)                                # per word u: tfmt vfmt bfmt dbm at o0 + 4u ..
    for u in range(65536):
        add(["tfmt %04x" % u], "temp"); oracle.append(oracle[i_t[u]])
        add(["vfmt %04x" % u], "vcc"); oracle.append(oracle[i_v[u]])
        add(["bfmt %04x" % u], "bias"); oracle.append(oracle[i_b[u]])
        add(["dbm %04x" % u], "dbm-ours"); oracle.append(oracle[i_d + u])
    # [ddm] the five EEPROM DDM words: ours = sfp_flt.h's sfp_ddm_* (the functions sfp_daemon.c calls), stock = the same libgcc_s
    # operation chain run in the oracle step by step (one oracle run per step). EXACT. Temperature: every raw word under the
    # stock defaults, NaN / inf / zero / negative slope-offset pairs, and random (raw, slope, offset) triples.
    def chain(prog, inputs, regs_out=None):
        regs = [dict(x) for x in inputs]
        if regs_out is not None:
            regs_out.append(regs)
        for dst, op, s1, s2 in prog:
            lines = ["%s %s%s" % (op, s1[1:] if s1[0] == "#" else rg[s1],
                                  "" if s2 is None else " " + (s2[1:] if s2[0] == "#" else rg[s2])) for rg in regs]
            out = run(([a.qemu, "-L", a.stock2] + qemu_target.args(a.stock2) + [a.oracle]), lines)
            if len(out) != len(lines):
                return None
            for rg, o in zip(regs, out):
                rg[dst] = o
        return ["%04x" % (int(rg["w"], 16) & 0xffff) for rg in regs]
    F = lambda x: "%08x" % x
    pairs = [(0x3f6bcd36, 0x400c432d), (0xffbfffff, 0x7fbfffff), (0x7fbfffff, 0xffbfffff), (0xffbfffff, 0x400c432d),
             (0x3f800000, 0xffbfffff), (0x7f800000, 0xff800000), (0x00000000, 0x00000000), (0xbf800000, 0x3f000000)]
    ti = [(u, sl, of) for sl, of in pairs for u in range(65536)]
    ti += [(r.randrange(65536), gen32(r), gen32(r)) for _ in range(n // 2)]
    ti += [(r.randrange(65536), f32bits_of(Fraction(r.randrange(5000, 15000), 10000)),
            (lambda v: f32bits_of(Fraction(abs(v), 1000)) | (0x80000000 if v < 0 else 0) if v else 0)(r.randrange(-50000, 50000)))
           for _ in range(n // 2)]
    # SFP-SIGNED-TEMP known answers: a zero slope makes d the offset exactly (-0.0 + offset); the word each must be, literally
    KNOWN_T = {(0, 0, 0xbf000000): "ff80", (300, 0, 0xc1200000): "f600", (0, 0, 0xc2200000): "d800",
               (300, 0, 0xc25c0000): "c900", (0, 0, 0xc3010000): "8000", (300, 0, 0x3f000000): "0080"}
    ti += sorted(KNOWN_T)
    progs = {
        "ddmt": ([("d", "i2d", "raw", None), ("d", "dsub", "d", "#4071126666666666"), ("s", "f2d", "sl", None),
                  ("d", "dmul", "d", "s"), ("o", "f2d", "of", None), ("d", "dadd", "d", "o"),
                  ("d", "dmul", "d", "#4070000000000000"), ("w", "d2u", "d", None)],
                 [{"raw": F(u), "sl": F(sl), "of": F(of)} for u, sl, of in ti], ["ddmt %x %x %x" % t for t in ti]),
    }
    vin = list(range(65536))
    progs["ddmv"] = ([("f", "u2f", "x", None), ("f", "smul", "f", "#38800000"), ("f", "smul", "f", "#461c4000"),
                      ("w", "f2u", "f", None)], [{"x": F(v)} for v in vin], ["ddmv %x" % v for v in vin])
    progs["ddmb"] = ([("f", "u2f", "x", None), ("f", "smul", "f", "#3b800000"), ("f", "smul", "f", "#43fa0000"),
                      ("w", "f2u", "f", None)], [{"x": F(v)} for v in vin], ["ddmb %x" % v for v in vin])
    rin = vin + [r.getrandbits(32) >> r.randrange(32) for _ in range(n)]
    progs["ddmr"] = ([("f", "u2f", "x", None), ("f", "smul", "f", "#37000000"), ("f", "smul", "f", "#461c4000"),
                      ("w", "f2u", "f", None)], [{"x": F(v)} for v in rin], ["ddmr %x" % v for v in rin])
    pin = [tuple(r.getrandbits(16) >> (r.randrange(16) if k & 1 else 0) for _ in range(4)) for k in range(n)]
    progs["ddmp"] = ([("se", "u2f", "sl", None), ("se", "smul", "se", "#3c800000"), ("fb", "u2f", "b", None),
                      ("fb", "smul", "fb", "#3b800000"), ("fm", "u2f", "m", None), ("fm", "smul", "fm", "#3b800000"),
                      ("fm", "smul", "fm", "#3f000000"), ("s", "sadd", "fb", "fm"), ("t", "u2f", "t0", None),
                      ("t", "smul", "t", "#3b800000"), ("u", "ssub", "s", "t"), ("x", "smul", "se", "u"),
                      ("x", "smul", "x", "#41200000"), ("w", "f2u", "x", None)],
                     [{"sl": F(p[0]), "b": F(p[1]), "m": F(p[2]), "t0": F(p[3])} for p in pin], ["ddmp %x %x %x %x" % p for p in pin])
    def temp_word(d):
        """SFP-SIGNED-TEMP (sfp_flt.h sfp_temp_word) for d < 0: the floor as two's complement, -128 °C and below 0x8000"""
        return "8000" if d <= -32768.0 else "%04x" % (math.floor(d) & 0xffff)
    n_neg = 0
    for name, (prog, inputs, reqs) in sorted(progs.items()):
        regs = []
        want = chain(prog, inputs, regs)
        if want is None:
            print("fp_diff: BROKEN PROBE — the oracle's %s chain answered short" % name); return 2
        if name == "ddmt":
            for i, rg in enumerate(regs[0]):
                d = d_of_bits(rg["d"])                 # stock's temperature x 256, the double __fixunsdfsi was given
                if d == d and d < 0.0:
                    want[i] = temp_word(d)
                    n_neg += 1
            for i, t in enumerate(ti):
                if t in KNOWN_T and want[i] != KNOWN_T[t]:
                    print("fp_diff: BROKEN PROBE — the sub-zero known answer %s is %s by the model, %s literally" % (reqs[i], want[i], KNOWN_T[t]))
                    return 2
            if n_neg < 60000:
                print("fp_diff: BROKEN PROBE — only %d sub-zero temperatures in the ddmt set (the negative pairs fed none)" % n_neg)
                return 2
            print("fp_diff: ddmt — %d of %d words below 0 C expected as SFP-SIGNED-TEMP (%d known answers literal), the rest "
                  "stock's own word" % (n_neg, len(regs[0]), len(KNOWN_T)))
        add(reqs, "ddm"); oracle.extend(want)
    got = run([a.qemu, a.ours], L)
    if len(got) != len(L):
        print("fp_diff: BROKEN PROBE — %s answered %d of %d lines" % (a.ours, len(got), len(L))); return 2
    # the dbm rule needs OUR log10 of the same word (our answers to the [mw] log lines): ours must be the exact "%.2f" of
    # (float)(that log10 x 10.0); the tag says whether our log10 differs from stock's or only the rounding does
    for u in range(65536):
        lg = got[base + u]
        if len(lg) != 16:
            continue
        p = d_of_bits(lg) * 10.0
        try:
            p = struct.unpack(">f", struct.pack(">f", p))[0]
        except OverflowError:
            continue
        if p == p and p not in (float("inf"), float("-inf")) and got[o0 + 4 * u + 3] == ("%.2f" % p) + "|":
            DBM_RULE["dbm %04x" % u] = "dbm-exact:" + ("log10" if lg != logs[u] else "rounding")
    stat, exact_bad, unexplained, rows, counts, dump = {}, [], [], [], {}, []
    for q, dom, w, g in zip(L, D, oracle, got):
        op = q.split(" ")[0]
        key = op + (" " + q.split(" ")[1] if op == "fmt" else "")
        s = stat.setdefault(key, [0, 0]); s[0] += 1
        if op == "strtod" and len(w.split(" ")) == 2 and len(g.split(" ")) == 2 and \
                f32_c(d_of_bits(w.split(" ")[0])) != f32_c(d_of_bits(g.split(" ")[0])):
            exact_bad.append("  %s   (its FLOAT differs: the DDM temperature word would)\n    oracle %r\n    ours   %r" % (q, w, g))
            dump.append((dom, q, w, g, "EXACT-float"))
        if op == "slope" and w.split(" ", 1)[0] != g.split(" ", 1)[0]:
            exact_bad.append("  %s   (the FLOAT differs: the DDM temperature word would)\n    oracle %r\n    ours   %r" % (q, w, g))
            dump.append((dom, q, w, g, "EXACT-float"))
            continue
        if w == g:
            continue
        s[1] += 1
        if op not in LEDGER_OPS:
            exact_bad.append("  %s\n    oracle %r\n    ours   %r" % (q, w, g))
            dump.append((dom, q, w, g, "EXACT"))
            continue
        t = rule(q, w, g)
        dump.append((dom, q, w, g, t or "NONE"))
        if t is None:
            unexplained.append("  [%s] %s\n    oracle %r\n    ours   %r" % (dom, q, w, g))
        elif dom in ROW_DOMAINS:
            rows.append("ROW\t%s\t%s\t%s\t%s\t%s" % (dom, q.replace("\t", "\\t").replace("\v", "\\v"), w, g, t))
        else:
            ck = "COUNT\t%s\t%s\t%s" % (dom, key, t)
            counts[ck] = counts.get(ck, 0) + 1
    if a.dump:
        with open(a.dump, "w") as f:
            for d in dump:
                f.write("\t".join(x.replace("\t", "\\t").replace("\v", "\\v") for x in d) + "\n")
    tot = sum(v[0] for v in stat.values()); fails = sum(v[1] for v in stat.values())
    print("fp_diff [%s]: %d lines, %d differ  (%s)" % (a.ours, tot, fails,
          ", ".join("%s %d/%d" % (k, v[1], v[0]) for k, v in sorted(stat.items()))))
    rc = 0
    if exact_bad:
        print("fp_diff: %d EXACT line(s) differ — sfp_i2c's float does not compute stock's bits (first 25):" % len(exact_bad))
        for b in exact_bad[:25]: print(b)
        rc = 1
    if unexplained:
        print("fp_diff: %d LEDGER-class difference(s) break their rule (first 25):" % len(unexplained))
        for b in unexplained[:25]: print(b)
        rc = 1
    pinned = rows + sorted("%s\t%d" % (k, v) for k, v in counts.items())
    if a.quick:
        print("fp_diff: --quick — %d ROW differences, %d COUNT differences; the ledger is not compared"
              % (len(rows), sum(counts.values())))
        return rc
    if a.write_ledger:
        if rc:
            print("fp_diff: --write-ledger REFUSED (the failures above)"); return 2
        with open(a.ledger, "w") as f:
            f.write("# fp_display_ledger.txt — GENERATED by `fp_diff.py --write-ledger` (TASKS #617); never edit by hand.\n"
                    "# Where sfp_i2c's float code (sfp_flt.h: musl log10 / printf / strtod over libgcc soft-float) answers differently\n"
                    "# from stock2's uClibc 0.9.33.2 / libm / libgcc_s on fp_diff.py's seeded input set — DEVIATIONS §G \"sfp_i2c\n"
                    "# display rounding = musl\", marker SFP-MUSL-FLOAT. Every line below satisfies its rule (fp_diff.py rule()).\n"
                    "# ROW   a difference in a domain a SHIPPED output prints: dbm-ours (`sfp_i2c -t` and the status `thresholds`\n"
                    "#       dbm, all 65 536 power words), slope (the daemon's start line, \"%f\" of temp_slope / temp_offset), env\n"
                    "#       (strtod of realistic / edge env strings; its FLOAT is checked EXACT separately).\n"
                    "#       ROW <domain> <request> <oracle (stock2)> <ours (omng)> <rule>\n"
                    "# COUNT the library-coverage domains (mw: log10 of every mW; temp / vcc / bias / dbm: uClibc vs musl \"%.Nf\" of\n"
                    "#       stock's -t values, which -t no longer prints through; rand: random operands), per (domain, op, rule).\n"
                    "#       COUNT <domain> <op> <rule> <n>\n")
            for p in pinned:
                f.write(p + "\n")
        print("fp_diff: ledger written — %d ROW lines, %d COUNT lines (%d differences)"
              % (len(rows), len(counts), sum(counts.values())))
        return 0
    try:
        want = [l.rstrip("\n") for l in open(a.ledger) if l.strip() and not l.startswith("#")]
    except OSError as e:
        print("fp_diff: BROKEN PROBE — cannot read the ledger: %s" % e); return 2
    new = sorted(set(pinned) - set(want))
    gone = sorted(set(want) - set(pinned))
    if new or gone or len(want) != len(pinned):
        print("fp_diff: the LEDGER-class differences are not the pinned ledger %s: %d new, %d gone (ledger %d lines, this run "
              "%d)" % (a.ledger, len(new), len(gone), len(want), len(pinned)))
        for d in new[:15]: print("  NEW   " + d)
        for d in gone[:15]: print("  GONE  " + d)
        rc = 1
    else:
        print("fp_diff: %d ROW + %d COUNT ledger lines (%d rule-checked differences) = the pinned ledger %s"
              % (len(rows), len(counts), len(rows) + sum(counts.values()), a.ledger))
    return rc


if __name__ == "__main__":
    sys.exit(main())
