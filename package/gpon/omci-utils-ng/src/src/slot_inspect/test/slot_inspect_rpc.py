#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""slot_inspect_rpc.py — luci.gpon's SLOT-INSPECT block (rpcd `slot_inspect`) in the TARGET's ucode under qemu (TASKS #498 phase 4).

    slot_inspect_rpc.py --plugin <luci.gpon> --acl <luci-app-gpon.json> --root <rootfs with usr/bin/ucode> [--qemu Q]
                        --work <dir> [--mutants]

The WHOLE plugin is loaded (loadfile(...)()['luci.gpon'].slot_inspect.call), its SLOT-INSPECT-PATHS lines pointed at a
sandbox (and the plugin's '/proc/mtd', read by slot_names — the one reader of the slot layout, W1353): a fake /proc/mtd,
fake /dev/mtdN slot files (a uImage header + rootfs bytes), a cache dir,
and a STUB applet (a shell script run by the plugin's popen through the target's busybox) that logs its argv and prints a
canned document, garbage, or sleeps past the timeout. Checks (named rpc.*):
  miss_then_hit      first call runs the applet (cached:false), the second returns the cache (cached:true, no new run)
  cache_file_named   /tmp/omci-ng/slot_inspect.<slot>.<key>.json; key = "<hcrc 8 hex>-<crc32 of 1152 bytes at both rootfs
                     offsets>" (recomputed here) — a seeded file under that key is served without running the applet
  force              force:true runs the applet again even with a cache
  rootfs_change_misses   the slot rewritten with the same uImage header but other rootfs bytes: the second call runs the
                     applet again (a new key); stale_key_removed: only the new key's file is left
  timeout            the applet sleeping past SI_TIMEOUT -> {error:'timeout'}, nothing cached
  garbage / wrong_tool   not a slot_inspect document -> {error:'failed'}, nothing cached
  incomplete_not_cached  a document whose errors hold "timeout" is returned but not cached
  bad_args / no_slot     slot 2, "1", null -> bad_args; no slot partition -> no_slot
  dev_choice         the slot partition by its NAME (U-Boot's mtdparts: "linux" = the booting slot, "image0" / "image1" the
                     other; mtdsplit's kernel / rootfs children never); booted1: image1 boots ("linux" past image0)
  argv               the applet ran as `<bin> slot_inspect --slot N <devdir>/mtdN`
  acl_read_only      the ACL grants slot_inspect under read, not write
  static_read_only   the block opens the device only with 'r' and starts no process but the applet
--mutants: each mutation of the block must make its NAMED check fail (the unmutated block passes first).
rc 0 pass · 1 a check failed / a mutant survived · 2 BROKEN PROBE (no ucode/qemu/root, a block marker missing)
LIMITS: the methods are called directly (M.slot_inspect.call), not through rpcd/ubus (the ACL is checked as text); the stub
is not the real applet (slot_inspect_test.py covers the applet itself); `time()` has 1 s resolution, so the timeout case
uses SI_TIMEOUT = 2 with a 6 s sleep.
"""
import argparse, json, os, re, shutil, struct, subprocess, sys, zlib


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

# W909 (TASKS #658, W903 F3): luci.gpon's on-demand blocks (this test's among them) live in ONE module beside the plugin
# (root/usr/share/ucode/luci/gpon_tools.uc, the plugin's TOOLS_LIB). The test works on both as one text (TOOLS_SEP between: its
# block and PATHS lines are found wherever they live) and writes them back as a pair, the plugin's TOOLS_LIB pointed at the copy.
TOOLS_SEP = "\n// @@ luci.gpon TOOLS module @@\n"


def plugin_text(plugin):
    t = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(plugin)), "../../ucode/luci/gpon_tools.uc"))
    p = open(plugin, encoding="utf-8").read()
    return p + TOOLS_SEP + open(t, encoding="utf-8").read() if os.path.isfile(t) else p


def write_plugin(text, path):
    if TOOLS_SEP in text:
        p, t = text.split(TOOLS_SEP, 1)
        open(path + ".tools.uc", "w", encoding="utf-8").write(t)
        p, n = re.subn(r"^const TOOLS_LIB = [^\n]*;$", lambda m: "const TOOLS_LIB = %s;" % json.dumps(path + ".tools.uc"), p, flags=re.M)
        if n != 1:
            raise RuntimeError("the plugin's TOOLS_LIB line is not exactly once")
        text = p
    open(path, "w", encoding="utf-8").write(text)
    return path

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import test_slots  # noqa: E402  (#512: the machine-wide case pool)

MARK = ("// SLOT-INSPECT-BEGIN", "// SLOT-INSPECT-END")
PATHS = ("// SLOT-INSPECT-PATHS BEGIN", "// SLOT-INSPECT-PATHS END")
FAILS = []
QUIET = [False]


class Broken(Exception):
    """a BROKEN PROBE line: printed in its place by main(), then rc 2"""


def check(name, cond, detail=""):
    if not cond:
        FAILS.append(name)
        if not QUIET[0]:
            print("FAIL %s %s" % (name, str(detail)[:400]))
    elif not QUIET[0]:
        print("ok   %s" % name)
    return cond


def uimage(size, name=b"MIPS OpenWrt Linux-test", t=1700000000):
    h = bytearray(struct.pack(">IIIIIIIBBBB32s", 0x27051956, 0, t, size, 0x80002000, 0x80002000, 0x12345678, 5, 5, 2, 3,
                              name.ljust(32, b"\0")))
    struct.pack_into(">I", h, 4, zlib.crc32(bytes(h)) & 0xFFFFFFFF)
    return bytes(h)


def slot_bytes(ksize, fsbyte, total=300000):
    b = bytearray(uimage(ksize) + b"\x11" * ksize)
    b += bytes([fsbyte]) * 4096
    b += b"\xff" * (total - len(b))
    return bytes(b)


def key_of(data):
    h = data[:64]
    kend = 64 + struct.unpack(">I", h[12:16])[0]
    sb = b""
    for off in (kend, (kend + 0xFFFF) & ~0xFFFF):
        sb += data[off:off + 1152]
    return "%08x-%08x" % (struct.unpack(">I", h[4:8])[0], zlib.crc32(sb) & 0xFFFFFFFF)


def doc(slot, errors=(), version="stub"):
    return {"schema": "omci-ng/1", "tool": "slot_inspect", "version": version, "pid": 1,
            "slot_inspect": {"slot": slot, "errors": list(errors)}, "uptime_s": 0, "updated_s": 0}


STUB = r'''#!/bin/sh
echo "$*" >> %(d)s/calls.log
m=$(cat %(d)s/mode 2>/dev/null)
case "$m" in
sleep) sleep 6; echo '{}' ;;
garbage) echo 'not json at all' ;;
wrongtool) echo '{"schema":"omci-ng/1","tool":"qos_hw","qos_hw":{}}' ;;
*) cat %(d)s/answer.json ;;
esac
'''

UC = r'''
import { readfile, rename } from 'fs';
const RES = {};
for (let c in CASES) {
	let r = [];
	try {
		const M = loadfile(c[1])()['luci.gpon'];
		for (let s in c[2]) {
			if (s._swap) {                           // the slot is rewritten between two calls
				rename(s._swap[0], s._swap[1]);
				continue;
			}
			const out = M.slot_inspect.call({ args: s });
			const log = readfile(c[3] + '/calls.log') ?? '';
			push(r, { out: out, calls: length(split(log, '\n')) - 1 });
		}
	} catch (e) { r = { exception: '' + e }; }
	RES[c[0]] = r;
}
print(sprintf("%J\n", RES));
'''


def proc_mtd(path, parts):
    """the kernel's /proc/mtd for these partitions (a partition without a name — mtdNro — is no row)"""
    open(path, "w").write("dev:    size   erasesize  name\n" + "".join('%s: %08x 00010000 "%s"\n' % (p[0], p[2], p[3])
                                                                  for p in parts if len(p) > 3))


# (mtdN, offset, size, the partition's name — U-Boot's mtdparts name, /proc/mtd's last column)
PARTS = [("mtd0", 0, 0x40000, "uboot"), ("mtd1", 0x40000, 0x80000, "uboot_env"), ("mtd2", 0xC0000, 0x740000, "linux"),
         ("mtd3", 0x800000, 0x800000, "image1"), ("mtd4", 0x800000, 0x13dad9, "kernel"), ("mtd5", 0x93dad9, 0x6c2527, "rootfs"),
         ("mtd3ro", None, None)]
# W950: image1 moved to 0xB00000 (`omng flash_map layout`): the booting slot's rootfs child (past 0xC0000, larger than image1) is
# not a slot — only a partition NAMED image1 (or linux, when image1 boots) is
PARTS_MOVED = [("mtd0", 0, 0x40000, "uboot"), ("mtd1", 0x40000, 0x80000, "uboot_env"), ("mtd2", 0xC0000, 0xA40000, "linux"),
               ("mtd3", 0xC0000, 0x1F0000, "kernel"), ("mtd4", 0x2B0000, 0x850000, "rootfs"),
               ("mtd5", 0x750000, 0x3B0000, "rootfs_data"), ("mtd6", 0xB00000, 0x500000, "image1")]
# W950: the single-slot layout — linux to the end of the flash, no image1
PARTS_SINGLE = [("mtd0", 0, 0x40000, "uboot"), ("mtd1", 0x40000, 0x80000, "uboot_env"), ("mtd2", 0xC0000, 0xF40000, "linux"),
                ("mtd3", 0xC0000, 0x1F0000, "kernel"), ("mtd4", 0x2B0000, 0xD50000, "rootfs"),
                ("mtd5", 0x750000, 0x8B0000, "rootfs_data")]
# image1 boots: U-Boot names it "linux", image0 keeps its name
PARTS_BOOTED1 = [("mtd0", 0, 0x40000, "uboot"), ("mtd1", 0x40000, 0x80000, "uboot_env"), ("mtd2", 0xC0000, 0x740000, "image0"),
                 ("mtd3", 0x800000, 0x800000, "linux"), ("mtd4", 0x800000, 0x13dad9, "kernel"), ("mtd5", 0x93dad9, 0x6c2527, "rootfs")]
A = slot_bytes(100000, 0x42)
B = slot_bytes(100000, 0x43)                 # the same uImage header, other rootfs bytes


def cases():
    """(name, steps, mode, seeds{filename: doc}, parts, timeout, dev files)"""
    return [
        ("miss_hit", [{"slot": 1}, {"slot": 1}, {"slot": 1, "force": True}], "ok", {}, PARTS, 10),
        ("seeded", [{"slot": 1}], "ok", {"slot_inspect.1.%s.json" % key_of(A): doc(1, version="seeded")}, PARTS, 10),
        ("rootfs_change", [{"slot": 1}, {"_swap": ["@B", "@dev3"]}, {"slot": 1}], "ok", {}, PARTS, 10),
        ("timeout", [{"slot": 1}], "sleep", {}, PARTS, 2),
        ("garbage", [{"slot": 1}], "garbage", {}, PARTS, 10),
        ("wrongtool", [{"slot": 1}], "wrongtool", {}, PARTS, 10),
        ("incomplete", [{"slot": 1}, {"slot": 1}], "errtimeout", {}, PARTS, 10),
        ("bad_args", [{"slot": 2}, {"slot": "1"}, {}, {"slot": None}], "ok", {}, PARTS, 10),
        ("no_slot", [{"slot": 0}], "ok", {}, [("mtd0", 0, 0x40000), ("mtd1", 0x40000, 0x80000)], 10),
        ("slot0", [{"slot": 0}], "ok", {}, PARTS, 10),
        ("moved", [{"slot": 1}, {"slot": 0}], "ok", {}, PARTS_MOVED, 10),
        ("single", [{"slot": 1}, {"slot": 0}], "ok", {}, PARTS_SINGLE, 10),
        ("booted1", [{"slot": 0}, {"slot": 1}], "ok", {}, PARTS_BOOTED1, 10),
    ]


def block_of(src):
    i, j = src.find(MARK[0]), src.find(MARK[1])
    if i < 0 or j < 0 or j < i:
        return None
    return src[i:j + len(MARK[1])]


def run(a, full, work, block=None):
    orig = block_of(full)
    if orig is None:
        raise Broken("slot_inspect_rpc: BROKEN PROBE: the SLOT-INSPECT block markers are missing")
    src = full if block is None else full.replace(orig, block)
    i, j = src.find(PATHS[0]), src.find(PATHS[1])
    if i < 0 or j < 0:
        raise Broken("slot_inspect_rpc: BROKEN PROBE: SLOT-INSPECT-PATHS markers missing")
    if os.path.isdir(work):
        shutil.rmtree(work)
    os.makedirs(work)
    specs, meta = [], {}
    for name, steps, mode, seeds, parts, tmo in cases():
        d = os.path.join(work, name)
        os.makedirs(os.path.join(d, "cache"))
        os.makedirs(os.path.join(d, "dev"))
        proc_mtd(os.path.join(d, "mtd"), parts)
        for dev in ("mtd2", "mtd3", "mtd6"):
            open(os.path.join(d, "dev", dev), "wb").write(A)
        for fn, dd in seeds.items():
            open(os.path.join(d, "cache", fn), "w").write(json.dumps(dd) + "\n")
        open(os.path.join(d, "mode"), "w").write(mode + "\n")
        ans = doc(1, errors=["timeout"] if mode == "errtimeout" else [])
        open(os.path.join(d, "answer.json"), "w").write(json.dumps(ans) + "\n")
        stub = os.path.join(d, "stub")
        open(stub, "w").write(STUB % {"d": d})
        os.chmod(stub, 0o755)
        paths = ("%s\nconst SI_BIN = %s;\nconst SI_CACHE = %s;\nconst SI_DEVDIR = %s;\n"
                 "const SI_TIMEOUT = %d;\n" % (PATHS[0], json.dumps(stub), json.dumps(os.path.join(d, "cache")),
                                              json.dumps(os.path.join(d, "dev")), tmo))
        csrc = src[:i] + paths + src[j:]
        if csrc.count("'/proc/mtd'") != 1:
            raise Broken("slot_inspect_rpc: BROKEN PROBE: the plugin reads '/proc/mtd' %d times (slot_names: once)"
                         % csrc.count("'/proc/mtd'"))
        csrc = csrc.replace("'/proc/mtd'", json.dumps(os.path.join(d, "mtd")))
        pp = os.path.join(d, "luci.gpon")
        write_plugin(csrc, pp)
        for st in steps:
            if "_swap" in st:
                open(os.path.join(d, "B.img"), "wb").write(B)
                st["_swap"] = [os.path.join(d, "B.img"), os.path.join(d, "dev", "mtd3")]
        specs.append([name, pp, steps, d])
        meta[name] = d
    script = os.path.join(work, "t.uc")
    open(script, "w").write("'use strict';\nconst CASES = %s;\n%s" % (json.dumps(specs), UC))
    ucode = os.path.join(a.root, "usr/bin/ucode")
    env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
    p = subprocess.run([shutil.which(a.qemu), "-cpu", "34Kf", "-L", a.root] + qemu_target.args(a.root) + [ucode, "-L", os.path.join(a.root, "usr/lib/ucode"),
                        script], capture_output=True, text=True, timeout=600, env=env)
    try:
        res = json.loads(p.stdout.strip().splitlines()[-1])
    except (ValueError, IndexError):
        raise Broken("slot_inspect_rpc: BROKEN PROBE: ucode printed no result: %s %s" % (p.stdout[-500:], p.stderr[-800:]))
    return res, meta


def judge(res, meta, block, acl):
    before = len(FAILS)

    def out(case, k):
        r = res.get(case)
        return r[k]["out"] if isinstance(r, list) and len(r) > k else {"missing": r}

    def calls(case, k):
        r = res.get(case)
        return r[k]["calls"] if isinstance(r, list) and len(r) > k else -1

    m0, m1, m2 = out("miss_hit", 0), out("miss_hit", 1), out("miss_hit", 2)
    check("rpc.miss_then_hit", m0.get("cached") is False and calls("miss_hit", 0) == 1 and m1.get("cached") is True and
          calls("miss_hit", 1) == 1 and (m1.get("doc") or {}).get("tool") == "slot_inspect", [m0, m1])
    k = key_of(A)
    files = sorted(os.listdir(os.path.join(meta["miss_hit"], "cache")))
    check("rpc.cache_file_named", m0.get("key") == k and files == ["slot_inspect.1.%s.json" % k], (m0.get("key"), k, files))
    s0 = out("seeded", 0)
    check("rpc.cache_file_named", s0.get("cached") is True and (s0.get("doc") or {}).get("version") == "seeded" and
          calls("seeded", 0) == 0, s0)
    check("rpc.force", m2.get("cached") is False and calls("miss_hit", 2) == 2, m2)
    r0, r1 = out("rootfs_change", 0), out("rootfs_change", 1)
    rfiles = sorted(os.listdir(os.path.join(meta["rootfs_change"], "cache")))
    check("rpc.rootfs_change_misses", r0.get("cached") is False and r1.get("cached") is False and
          calls("rootfs_change", 1) == 2 and r1.get("key") == key_of(B) != r0.get("key"), [r0, r1])
    check("rpc.stale_key_removed", rfiles == ["slot_inspect.1.%s.json" % key_of(B)], rfiles)
    t0 = out("timeout", 0)
    check("rpc.timeout", t0.get("error") == "timeout" and not os.listdir(os.path.join(meta["timeout"], "cache")), t0)
    g0, w0 = out("garbage", 0), out("wrongtool", 0)
    check("rpc.garbage", g0.get("error") == "failed" and w0.get("error") == "failed" and
          not os.listdir(os.path.join(meta["garbage"], "cache")) and not os.listdir(os.path.join(meta["wrongtool"], "cache")),
          [g0, w0])
    i0, i1 = out("incomplete", 0), out("incomplete", 1)
    check("rpc.incomplete_not_cached", i0.get("cached") is False and i1.get("cached") is False and calls("incomplete", 1) == 2
          and not os.listdir(os.path.join(meta["incomplete"], "cache")), [i0, i1])
    check("rpc.bad_args", all(out("bad_args", n) == {"error": "bad_args"} for n in range(4)) and calls("bad_args", 3) == 0,
          [out("bad_args", n) for n in range(4)])
    check("rpc.no_slot", out("no_slot", 0) == {"error": "no_slot", "slot": 0}, out("no_slot", 0))
    check("rpc.dev_choice", m0.get("dev") == "mtd3" and out("slot0", 0).get("dev") == "mtd2", [m0.get("dev"), out("slot0", 0)])
    # W950: a moved boundary and the single-slot layout
    check("rpc.moved", out("moved", 0).get("dev") == "mtd6" and out("moved", 1).get("dev") == "mtd2", [out("moved", 0), out("moved", 1)])
    check("rpc.single", out("single", 0) == {"error": "no_slot", "slot": 1} and out("single", 1).get("dev") == "mtd2",
          [out("single", 0), out("single", 1)])
    check("rpc.booted1", out("booted1", 0).get("dev") == "mtd2" and out("booted1", 1).get("dev") == "mtd3",
          [out("booted1", 0), out("booted1", 1)])
    lp = os.path.join(meta["miss_hit"], "calls.log")         # (absent when the applet never ran: a mutant may do that)
    log = open(lp).read().splitlines() if os.path.exists(lp) else []
    want = "slot_inspect --slot 1 %s" % os.path.join(meta["miss_hit"], "dev", "mtd3")
    check("rpc.argv", log[:1] == [want], (log, want))
    if acl is not None:
        rd = acl["luci-app-gpon"]["read"]["ubus"]["luci.gpon"]
        wr = acl["luci-app-gpon"]["write"]["ubus"]["luci.gpon"]
        check("rpc.acl_read_only", "slot_inspect" in rd and "slot_inspect" not in wr, (rd, wr))
    opens = re.findall(r"\bopen\(([^)]*)\)", block)
    # W909 (TASKS #658, W903 F12): the applet only through the plugin's EXEC block (omng_doc: a fixed argv, every word
    # shell-quoted by exec_argv) — no popen of the block's own
    popens = re.findall(r"\bpopen\(", block)
    calls = re.findall(r"\b(omng_doc|exec_argv)\((\w+), \[([^\]]*)\]", block)
    check("rpc.static_read_only", not popens and calls == [("omng_doc", "SI_BIN", " 'slot_inspect', '--slot', '' + slot, SI_DEVDIR + '/' + dev ")]
          and all("'r'" in o or "tmp" in o for o in opens) and
          not re.search(r"\b(system|fw_setenv|mtd write|writefile)\b", block), (opens, popens, calls))
    return FAILS[before:]


# (name, needle, replacement, the check that must fail)
MUTANTS = [
    ("no_cache", "\tif (!force) {\n\t\tconst d = jparse(readfile(cache));", "\tif (false) {\n\t\tconst d = jparse(readfile(cache));",
     "rpc.miss_then_hit"),
    ("force_ignored", "call: function(req) { const a = req.args ?? {}; return slot_inspect(a.slot, a.force === true || a.force === 1); }",
     "call: function(req) { const a = req.args ?? {}; return slot_inspect(a.slot, false); }", "rpc.force"),
    ("key_header_only", "\t\tsb += si_read(dev, off, 1152) ?? '';", "\t\tsb += '';", "rpc.rootfs_change_misses"),
    ("caches_incomplete", "if (index(errs, 'timeout') < 0 && ", "if (", "rpc.incomplete_not_cached"),
    ("keeps_stale", "\t\t\t\tunlink(SI_CACHE + '/' + n);", "\t\t\t\t;", "rpc.stale_key_removed"),
    # W1353: slot_names (the plugin's one layout reader) — the other slot's device, the booting slot's, the single layout,
    # a child partition taken for a slot
    ("other_dev_lost", "\tif (other)\n\t\tdevs[+substr(other, 5)] = odev;", "\tif (false)\n\t\tdevs[+substr(other, 5)] = odev;",
     "rpc.moved"),
    ("booted_is_slot0", "\tif (current)\n\t\tdevs[+substr(current, 5)] = ldev;", "\tif (current)\n\t\tdevs[0] = ldev;",
     "rpc.booted1"),
    ("single_not_seen", "const single = !other && ldev != null;", "const single = false;", "rpc.single"),
    ("child_partition_taken", '"(image[01]|linux)"/', '"(image[01]|linux|rootfs)"/', "rpc.dev_choice"),
    ("loose_slot", "if (slot !== 0 && slot !== 1)", "if (slot > 1 || slot == null)", "rpc.bad_args"),
    ("timeout_is_failed", "return { error: r.timed_out ? 'timeout' : 'failed', slot: slot, rc: r.rc };",
     "return { error: 'failed', slot: slot, rc: r.rc };", "rpc.timeout"),
    ("exec_timeout_unmeasured", "timed_out: mono() - t0 >= secs - 1", "timed_out: false", "rpc.timeout"),   # W909: the EXEC block
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--plugin", required=True)
    ap.add_argument("--acl")
    ap.add_argument("--root", required=True)
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--work", required=True)
    ap.add_argument("--mutants", action="store_true")
    a = ap.parse_args()
    if not os.access(os.path.join(a.root, "usr/bin/ucode"), os.X_OK) or not shutil.which(a.qemu):
        print("slot_inspect_rpc: BROKEN PROBE: no target ucode under %s or no %s" % (a.root, a.qemu))
        return 2
    full = plugin_text(a.plugin)
    acl = json.load(open(a.acl)) if a.acl else None
    blk = block_of(full)
    # the method entry lives outside the block (methods table): mutants that touch it mutate the whole file
    # #512: the base run and every mutant's run (each in its own work dir, one ucode process) go through tools/test_slots.py
    # at once; they are JUDGED here in the original order — a mutant's result is only looked at once the base has passed, and
    # the report stops at the first mutant whose needle is not unique, as before
    runs = [("base", full)]
    bad_needle = None
    if a.mutants:
        for name, needle, rep, want in MUTANTS:
            if full.count(needle) != 1:
                bad_needle = "slot_inspect_rpc: BROKEN PROBE: mutant %s: needle found %d times" % (name, full.count(needle))
                break
            runs.append(("mut_" + name, full.replace(needle, rep)))

    def one(r):
        try:
            return run(a, r[1], os.path.join(a.work, r[0]))
        except Broken as e:
            return e

    got = test_slots.pmap(one, runs, rss_mb=300, label="si_rpc")
    if isinstance(got[0], Broken):
        print(got[0]); return 2
    res, meta = got[0]
    fails = judge(res, meta, blk, acl)
    if fails:
        print("slot_inspect_rpc: FAILED (%d): %s" % (len(fails), " ".join(fails)))
        return 1
    print("slot_inspect_rpc: all rpc.* checks passed")
    if not a.mutants:
        return 0
    survived = 0
    for (name, needle, rep, want), (_, mfull), rm in zip(MUTANTS, runs[1:], got[1:]):
        if isinstance(rm, Broken):
            print(rm); return 2
        r, m = rm
        QUIET[0] = True
        del FAILS[:]
        f = judge(r, m, block_of(mfull), acl)
        QUIET[0] = False
        del FAILS[:]
        if want in f:
            print("mutant %-20s caught by %s" % (name, want))
        else:
            print("mutant %-20s SURVIVED (want %s, failed: %s)" % (name, want, f))
            survived += 1
    if bad_needle:
        print(bad_needle); return 2
    print("slot_inspect_rpc: mutants %d/%d caught" % (len(MUTANTS) - survived, len(MUTANTS)))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
