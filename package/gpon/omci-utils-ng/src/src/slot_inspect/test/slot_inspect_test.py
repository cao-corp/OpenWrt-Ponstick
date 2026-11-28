#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""slot_inspect_test.py — `omng slot_inspect` against fake mtd slots built NOW from real images (TASKS #498 phase 4).

    slot_inspect_test.py --host <build/host/si_host> --mips <build/mips/slot_inspect> --omng <build/mips/omng>
                         --qemu Q --stock2 <unpacked/stock2> --ours <erofs sysupgrade .bin> --hostbin <staging host/bin>
                         --work <dir> --vendor <src/slot_inspect/xz-embedded> [--only host,mips,...] [--fuzz N]
    slot_inspect_test.py --json-only --mips M --qemu Q --hostbin H --work W --status-json DIR
        the synthetic slot's document (+ canaries) for common/tool.mk's test-status-json

Fixtures (in --work, never committed): slot1 = stock2's kernel.uImage + rootfs.squashfs (squashfs 4.0, xz, 256 KiB) padded
with 0xFF to 8 MiB (image1's layout on the spare); slot0 = our newest EROFS sysupgrade image padded to 7424 KiB; SYNTH
squashfs slots (mksquashfs, several options) and SYNTH EROFS slots (mkfs.erofs from our image's own tree, several options) —
each behind a synthetic uImage with correct CRCs. Ground truth = the host's own extraction (fsck.erofs --extract,
unsquashfs), never our reader.
Check groups (every check is named; si_mutate.py keys on the names):
  vendor.*   the vendored xz-embedded files match the README's sha256 table
  host.*     the PURE core (ASan/UBSan) on each fixture: the document's fields; EVERY file (and every symlink to a file)
             of each rootfs read through our reader and byte-compared with the extraction; the synthetic trees' edge cases
             (opkg Status filter, CRLF, overlong lines, a symlinked identity file, a > 4 KiB file cut + file_truncated,
             a directory large enough for an extended directory inode, a hard link = extended file inode)
  robust.*   truncated slots, erased / zero / bad-magic / bad-CRC headers, absurd sizes in the uImage, squashfs and EROFS
             superblocks, a missing rootfs, a lost root inode, the deadline, and --fuzz N fuzzed images per rootfs type
  mips.*     the applet under qemu: the same document as the host build on every fixture (cost fields aside), read-only
             by `qemu -strace` (the device opened O_RDONLY, no write but fd 1, no ioctl, no shared mapping), usage rc 2,
             a missing device, --timeout-ms, `omng slot_inspect`
  schema.*   every document validates against the golden schema (status_check.py, tool slot_inspect)
rc 0 all passed · 1 a check failed · 2 BROKEN PROBE (a tool or an input missing: nothing was measured)
LIMITS: a synthetic EROFS/squashfs is made by today's host mkfs; an image built by another mkfs version may use a layout
none of the fixtures has (the reader then reports an error code, never guesses). The fuzz flips bytes in the metadata; it
proves no crash and a rendered document, not that every corruption is DETECTED (a flipped data byte in a file is not).
"""
import argparse, hashlib, json, os, re, shutil, struct, subprocess, sys, threading, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import test_slots  # noqa: E402  (#512: the machine-wide case pool)
for _d in (os.path.join(HERE, "..", "..", "common"),):
    if os.path.isfile(os.path.join(_d, "status_check.py")):
        sys.path.insert(0, _d)
import status_check as SC  # noqa: E402

FAILS, PASSES = [], []
FILES = ["/etc/openwrt_release", "/etc/openwrt_version", "/opt/lantiq/image_version", "/etc/peterpon_release"]
COST_KEYS = ("cost_ms", "cpu_ms", "rss_peak_kb", "dev")
CANARIES = ["PWCANARY42", "GOICANARY77"]


# #512: the check units after the fixtures run in parallel (tools/test_slots.py); a unit's lines and pass/fail names go
# to a per-thread buffer and main() replays them in the original order, so the output and the FAILS order are unchanged
_TL = threading.local()


def out(line):
    buf = getattr(_TL, "buf", None)
    if buf is None:
        print(line)
    else:
        buf.append(line)


def check(name, cond, detail=""):
    if cond:
        getattr(_TL, "passes", PASSES).append(name)
        out("ok   %s" % name)
    else:
        getattr(_TL, "fails", FAILS).append(name)
        out("FAIL %s %s" % (name, str(detail)[:600]))
    return cond


def broken(msg):
    out("slot_inspect_test: BROKEN PROBE: %s" % msg)
    sys.exit(2)


def buffered(fn):
    """fn() with its output and checks captured -> (lines, passes, fails, exit code or None, fn's result)"""
    _TL.buf, _TL.passes, _TL.fails = [], [], []
    code, res = None, None
    try:
        res = fn()
    except SystemExit as e:
        code = e.code
    finally:
        lines, passes, fails = _TL.buf, _TL.passes, _TL.fails
        del _TL.buf, _TL.passes, _TL.fails
    return lines, passes, fails, code, res


# ------------------------------------------------------------------------------------------------ fixtures
def uimage(data, name=b"MIPS OpenWrt Linux-synthetic", t=1700000000):
    h = bytearray(struct.pack(">IIIIIIIBBBB32s", 0x27051956, 0, t, len(data), 0x80002000, 0x80002000,
                              zlib.crc32(data) & 0xFFFFFFFF, 5, 5, 2, 3, name.ljust(32, b"\0")))
    struct.pack_into(">I", h, 4, zlib.crc32(bytes(h)) & 0xFFFFFFFF)
    return bytes(h)


def fix_hcrc(img):
    b = bytearray(img)
    struct.pack_into(">I", b, 4, 0)
    struct.pack_into(">I", b, 4, zlib.crc32(bytes(b[:64])) & 0xFFFFFFFF)
    return bytes(b)


def pad(b, n):
    return b + b"\xff" * (n - len(b)) if len(b) < n else b


def kernel_blob():
    x, out = 12345, bytearray()
    for _ in range(6000):
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        out.append(x >> 16 & 0xFF)
    return bytes(out)


def synth_slot(fsimg, align=False):
    k = kernel_blob()
    b = uimage(k) + k
    if align:
        b += b"\xff" * (((len(b) + 0xFFFF) & ~0xFFFF) - len(b))
    return pad(b + fsimg, len(b) + len(fsimg) + 65536)


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, **kw)


def tool(a, *names):
    for n in names:
        for d in (a.hostbin, "/usr/bin", "/usr/sbin"):
            p = os.path.join(d, n)
            if os.access(p, os.X_OK):
                return p
    broken("no %s (in %s or /usr/bin)" % ("/".join(names), a.hostbin))


def synth_tree(root, canaries=True):
    """the synthetic tree: every edge case the real images lack"""
    if os.path.isdir(root):
        shutil.rmtree(root)
    for d in ("etc/config", "usr/lib/opkg", "opt/lantiq", "big", "lib/apk"):
        os.makedirs(os.path.join(root, d))
    open(os.path.join(root, "usr/lib/os-release.real"), "w").write("DISTRIB_ID='Synth'\nDISTRIB_RELEASE='1.0'\n")
    os.symlink("../usr/lib/os-release.real", os.path.join(root, "etc/openwrt_release"))      # a relative symlink
    open(os.path.join(root, "etc/openwrt_version"), "w").write("v" * 6000 + "\n")            # > 4 KiB: cut
    os.symlink("/etc/peterpon_release.d/rel", os.path.join(root, "etc/peterpon_release"))    # absolute, through a dir link
    os.makedirs(os.path.join(root, "usr/share/pp"))
    open(os.path.join(root, "usr/share/pp/rel"), "w").write("PETERPON_NAME=Peter-Pon\nPETERPON_REVISION=r9\n")
    os.symlink("../usr/share/pp", os.path.join(root, "etc/peterpon_release.d"))
    status = ("Package: alpha\nVersion: 1.0-1\nStatus: install ok installed\nArchitecture: mips_24kc\n\n"
              "Package: beta\nVersion: 2.0\nStatus: deinstall ok not-installed\n\n"
              "Package: gamma\nVersion: 3.1\nDescription: " + "x" * 400 + "\n\n"
              "Package: delta\r\nVersion: 4.2-r3\r\nStatus: install user installed\r\n\r\n"
              "Package: epsilon\nStatus: install ok half-installed\nVersion: 9\n\n"
              "Package: zeta\nVersion: 0.1\n")
    open(os.path.join(root, "usr/lib/opkg/status"), "w", newline="").write(status)
    for i in range(3000):                                     # a directory listing > 64 KiB: extended directory inode
        open(os.path.join(root, "big", "file-with-a-long-name-%05d.txt" % i), "w").write("%d\n" % i)
    open(os.path.join(root, "opt/lantiq/hard1"), "w").write("hard link data\n")
    os.link(os.path.join(root, "opt/lantiq/hard1"), os.path.join(root, "opt/lantiq/hard2"))    # nlink 2: extended file inode
    x, big = 7, bytearray()
    for _ in range(700000):                                   # several blocks + a fragment tail
        x = (x * 69069 + 1) & 0xFFFFFFFF
        big.append((x >> 24) if (x >> 20) & 1 else 0x41)
    open(os.path.join(root, "opt/lantiq/blob.bin"), "wb").write(big)
    open(os.path.join(root, "opt/lantiq/sparse.bin"), "wb").write(b"\0" * 600000 + b"end\n")
    if canaries:                                              # files slot_inspect must NEVER read
        open(os.path.join(root, "etc/shadow"), "w").write("root:%s:1:0:99999:7:::\n" % CANARIES[0])
        open(os.path.join(root, "etc/config/gpon"), "w").write("config gpon 'onu'\n\toption ploam_password '%s'\n"
                                                               % CANARIES[1])
    return SYNTH_EXPECT


SYNTH_EXPECT = {
    "files": {"/etc/openwrt_release": "DISTRIB_ID='Synth'\nDISTRIB_RELEASE='1.0'\n", "/etc/openwrt_version": "v" * 4096,
              "/opt/lantiq/image_version": None, "/etc/peterpon_release": "PETERPON_NAME=Peter-Pon\nPETERPON_REVISION=r9\n"},
    "packages": [{"name": "alpha", "version": "1.0-1"}, {"name": "gamma", "version": "3.1"},
                 {"name": "delta", "version": "4.2-r3"}, {"name": "zeta", "version": "0.1"}],
    "package_db": "/usr/lib/opkg/status",
}


def fs_list(root):
    """every path of the tree whose content can be read: regular files, and symlinks that resolve to one inside the tree"""
    out = {}
    for dp, dns, fns in os.walk(root):
        for n in fns + [d for d in dns if os.path.islink(os.path.join(dp, d))]:
            p = os.path.join(dp, n)
            rel = "/" + os.path.relpath(p, root)
            if rel.startswith("/big/") and not rel.endswith("0.txt"):
                continue                                      # the 3000-entry directory: every 10th file is enough
            real = resolve(root, rel)
            if real and os.path.isfile(real) and not os.path.islink(real):
                out[rel] = real
            elif os.path.islink(p):
                out[rel] = None
    return out


def resolve(root, path, depth=0):
    """resolve an absolute in-image path inside root (symlinks relative to the image), or None"""
    if depth > 8:
        return None
    parts, cur = [c for c in path.split("/") if c], []
    for i, c in enumerate(parts):
        if c == ".":
            continue
        if c == "..":
            cur = cur[:-1]
            continue
        p = os.path.join(root, *(cur + [c]))
        if os.path.islink(p):
            t = os.readlink(p)
            rest = "/".join(parts[i + 1:])
            new = (t if t.startswith("/") else "/" + "/".join(cur) + "/" + t) + ("/" + rest if rest else "")
            return resolve(root, new, depth + 1)
        if not os.path.lexists(p):
            return None
        cur.append(c)
    return os.path.join(root, *cur)


def crc_compare(a, img, root, tag, work, cache=False):
    """every file through the decoders, CRC'd against the host's extraction; cache=True: through the whole-extent decode cache
    slot_verify uses (W840) — the same answer is required"""
    if not cache and ("er" in tag or tag == "ours"):
        crc_compare(a, img, root, tag, work, cache=True)
    tag_c = tag + (".cached" if cache else "")
    lst = fs_list(root)
    lf = os.path.join(work, tag_c + ".list")
    open(lf, "w").write("".join(p + "\n" for p in sorted(lst)))
    p = run([a.host, img] + (["--cache"] if cache else []) + ["--crc-list", lf, "--split", "3"], text=True, timeout=900)
    tag = tag_c
    if p.returncode != 0:
        return check("host.%s.all_files" % tag, False, "rc %d %s" % (p.returncode, p.stderr[-600:]))
    got, bad = {}, []
    for line in p.stdout.splitlines():
        if line.startswith("SPLIT-MISMATCH "):
            bad.append("%s: read in 3 parts != whole" % line[15:])
            continue
        f = line.split(" ", 2)
        got[f[-1]] = f[:-1]
    for path, real in sorted(lst.items()):
        g = got.get(path)
        if real is None:
            if not g or g[0] not in ("ABSENT",):
                bad.append("%s: want ABSENT, got %s" % (path, g))
            continue
        d = open(real, "rb").read()
        if not g or g[0] in ("ABSENT", "ERROR") or int(g[0], 16) != (zlib.crc32(d) & 0xFFFFFFFF) or int(g[1]) != len(d):
            bad.append("%s: %s (want %08x %d)" % (path, g, zlib.crc32(d) & 0xFFFFFFFF, len(d)))
    return check("host.%s.all_files" % tag, not bad and len(lst) > 0, "%d/%d wrong: %s" % (len(bad), len(lst), bad[:5]))


def host_doc(a, img, *extra):
    p = run([a.host, img] + list(extra), text=True, timeout=600)
    try:
        return json.loads(p.stdout), p
    except ValueError:
        return None, p


def section(d):
    return (d or {}).get("slot_inspect") or {}


def apk_packages(path):
    out, name, ver = [], None, None
    for line in open(path, encoding="latin1").read().split("\n") + [""]:
        if line == "":
            if name:
                out.append({"name": name, "version": ver or ""})
            name = ver = None
        elif line.startswith("P:"):
            name = line[2:].strip()
        elif line.startswith("V:"):
            ver = line[2:].strip()
    return out


def schema_ok(name, d, canaries=()):
    errs = SC.validate_doc(d, "slot_inspect", list(canaries) or ["NOCANARY-SI"]) if isinstance(d, dict) else ["not a doc"]
    return check(name, not errs, errs[:4])


# ------------------------------------------------------------------------------------------------ groups
def g_vendor(a):
    readme = open(os.path.join(a.vendor, "README.md")).read()
    rows = re.findall(r"^([0-9a-f]{64})  (\S+)$", readme, re.M)
    bad = [f for h, f in rows if hashlib.sha256(open(os.path.join(a.vendor, f), "rb").read()).hexdigest() != h]
    check("vendor.sha256", len(rows) == 6 and not bad, (len(rows), bad))


def build_fixtures(a, work):
    fx = {}
    s2 = a.stock2
    k, r = os.path.join(s2, "kernel.uImage"), os.path.join(s2, "rootfs.squashfs")
    if not (os.path.isfile(k) and os.path.isfile(r)):
        broken("stock2 kernel.uImage / rootfs.squashfs missing under %s" % s2)
    if not os.path.isfile(a.ours):
        broken("our EROFS sysupgrade image missing: %s" % a.ours)
    kb, rb = open(k, "rb").read(), open(r, "rb").read()
    fx["stock2"] = os.path.join(work, "slot1_stock2.img")
    open(fx["stock2"], "wb").write(pad(kb + rb, 0x800000))
    ob = open(a.ours, "rb").read()
    fx["ours"] = os.path.join(work, "slot0_ours.img")
    open(fx["ours"], "wb").write(pad(ob, 0x740000))
    fx["_kb"], fx["_ob"] = kb, ob
    # the ground truth: the host's own extraction
    unsq, fsck = tool(a, "unsquashfs", "unsquashfs4"), tool(a, "fsck.erofs")
    t2 = os.path.join(work, "tree_stock2")
    shutil.rmtree(t2, ignore_errors=True)
    if run([unsq, "-q", "-no-xattrs", "-d", t2, r]).returncode != 0:
        broken("unsquashfs failed on %s" % r)
    kend = 64 + struct.unpack(">I", ob[12:16])[0]
    eoff = next((o for o in (kend, (kend + 0xFFFF) & ~0xFFFF) if struct.unpack("<I", ob[o + 1024:o + 1028])[0] == 0xE0F5E1E2), None)
    if eoff is None:
        broken("no EROFS superblock after the kernel in %s" % a.ours)
    blocks, bbits = struct.unpack("<I", ob[eoff + 1060:eoff + 1064])[0], ob[eoff + 1036]
    ef = os.path.join(work, "ours.erofs")
    open(ef, "wb").write(ob[eoff:eoff + (blocks << bbits)])
    t0 = os.path.join(work, "tree_ours")
    shutil.rmtree(t0, ignore_errors=True)
    if run([fsck, "--extract=" + t0, ef]).returncode != 0:
        broken("fsck.erofs --extract failed on %s" % ef)
    fx["tree_stock2"], fx["tree_ours"], fx["eoff"] = t2, t0, eoff
    # synthetic squashfs slots
    mksq = tool(a, "mksquashfs", "mksquashfs4")
    ts = os.path.join(work, "tree_synth")
    synth_tree(ts)
    fx["tree_synth"] = ts
    for tag, opts in (("sq_xz", ["-comp", "xz"]), ("sq_xz4k", ["-comp", "xz", "-b", "4096", "-no-fragments"]),
                      ("sq_plain", ["-noI", "-noD", "-noF", "-noX"]), ("sq_frag", ["-comp", "xz", "-always-use-fragments"]),
                      ("sq_bcj", ["-comp", "xz", "-Xbcj", "x86"]), ("sq_gzip", ["-comp", "gzip"])):
        img = os.path.join(work, tag + ".sqfs")
        p = run([mksq, ts, img, "-noappend", "-all-root", "-quiet", "-no-progress"] + opts)
        if p.returncode != 0:
            broken("mksquashfs %s: %s" % (opts, p.stderr[-300:]))
        fx[tag] = os.path.join(work, tag + ".img")
        open(fx[tag], "wb").write(synth_slot(open(img, "rb").read(), align=(tag == "sq_frag")))
    # synthetic EROFS slots from OUR image's tree (+ the synthetic tree for the edge cases)
    mkfs = tool(a, "mkfs.erofs")
    for tag, src, opts in (("er_lzma4k", t0, ["-zlzma,level=6", "-C4096"]),
                           ("er_allfrag", t0, ["-zlzma,level=6", "-C65536", "-Eall-fragments,dedupe"]),
                           ("er_tail", t0, ["-zlzma,level=6", "-C131072", "-Eztailpacking", "--max-extent-bytes=16384"]),
                           ("er_plain", t0, []), ("er_plain1k", t0, ["-b1024"]),
                           ("er_synth", ts, ["-zlzma,level=6,dictsize=262144", "-C131072", "-Efragments,dedupe,ztailpacking"]),
                           ("er_lz4", t0, ["-zlz4hc"]),
                           # TASKS #566: 16 KiB blocks (the falcon rootfs since r621: block = its kernel's page), the shipped
                           # options, and uncompressed (interlaced/plain extents at a 16 KiB block)
                           ("er_16k", t0, ["-zlzma,level=6,dictsize=262144", "-C262144", "-b16384",
                                           "-Efragments,dedupe,ztailpacking"]),
                           ("er_plain16k", t0, ["-b16384"]),
                           # TASKS #578: the shipped 512 KiB pcluster (r629) and EROFS's maximum, 1 MiB (r628's 256 KiB cap
                           # refused every compressed file of r629: erofs_pcluster_too_big)
                           ("er_512k", t0, ["-zlzma,level=6,dictsize=262144", "-C524288", "-Efragments,dedupe,ztailpacking"]),
                           ("er_1m", t0, ["-zlzma,level=6,dictsize=1048576", "-C1048576", "-Efragments,dedupe,ztailpacking"])):
        img = os.path.join(work, tag + ".erofs")
        p = run([mkfs, "--quiet", "--workers=4", "--all-root", "-x-1", "-T0", img, src] + opts)
        if p.returncode != 0:
            broken("mkfs.erofs %s: %s" % (opts, (p.stderr or b"")[-300:]))
        fx[tag] = os.path.join(work, tag + ".img")
        open(fx[tag], "wb").write(synth_slot(open(img, "rb").read()))
    return fx


def want(a, tag):
    return not a.tags or tag in a.tags.split(",")


HOST_SYNTH = ("sq_xz", "sq_xz4k", "sq_plain", "sq_frag", "er_synth")
HOST_EROFS = ("er_lzma4k", "er_allfrag", "er_tail", "er_plain", "er_plain1k", "er_16k", "er_plain16k", "er_512k", "er_1m")
HOST_TAGS = ("stock2", "ours") + HOST_SYNTH + HOST_EROFS + ("unsupported",)     # g_host's order


def g_host(a, fx, work):
    for tag in HOST_TAGS:
        if want(a, tag):
            g_host_tag(a, fx, work, tag)


def g_host_tag(a, fx, work, tag):
    """one fixture of the host group (independent of the others: its own <tag>.list in work)"""
    t2, t0 = fx["tree_stock2"], fx["tree_ours"]
    rel = lambda t, f: (open(os.path.join(t, f.lstrip("/")), "rb").read().decode("latin1")
                        if os.path.isfile(os.path.join(t, f.lstrip("/"))) else None)
    if tag == "stock2":
        g_host_stock2(a, fx, work, t2, rel)
    if tag == "ours":
        g_host_ours(a, fx, work, t0, rel)
    if tag in HOST_SYNTH:
        d, p = host_doc(a, fx[tag])
        s = section(d)
        check("host.%s.synth" % tag, s.get("files") == SYNTH_EXPECT["files"] and s.get("packages") == SYNTH_EXPECT["packages"]
              and s.get("package_db") == SYNTH_EXPECT["package_db"] and s.get("errors") == ["file_truncated"], s)
        crc_compare(a, fx[tag], fx["tree_synth"], tag, work)
    if tag in HOST_EROFS:
        d, p = host_doc(a, fx[tag])
        s = section(d)
        check("host.%s.doc" % tag, s.get("files") == {f: rel(t0, f) for f in FILES} and s.get("errors") == [] and
              s.get("packages") == apk_packages(os.path.join(t0, "lib/apk/db/installed")), s.get("errors"))
        crc_compare(a, fx[tag], t0, tag, work)
    if tag == "unsupported":
        g_host_unsupported(a, fx)


def g_host_stock2(a, fx, work, t2, rel):
    d, p = host_doc(a, fx["stock2"], "--slot", "1")
    s = section(d)
    check("host.stock2.doc", s.get("slot") == 1 and (s.get("uimage") or {}).get("name") == "MIPS OpenWrt Linux-3.10.108" and
          s["uimage"].get("data_crc_ok") is True and s.get("rootfs") == {"type": "squashfs", "compression": "xz",
          "offset": len(fx["_kb"]), "bytes": s["rootfs"]["bytes"], "block_size": 262144, "created_s": s["rootfs"]["created_s"]}
          and s.get("errors") == [], s)
    check("host.stock2.files", s.get("files") == {f: rel(t2, f) for f in FILES} and s.get("packages") is None and
          s.get("package_db") is None, s.get("files"))
    schema_ok("schema.stock2", d)
    crc_compare(a, fx["stock2"], t2, "stock2", work)


def g_host_ours(a, fx, work, t0, rel):
    d, p = host_doc(a, fx["ours"], "--slot", "0")
    s = section(d)
    check("host.ours.doc", (s.get("uimage") or {}).get("data_crc_ok") is True and (s.get("rootfs") or {}).get("type") == "erofs"
          and s["rootfs"].get("compression") == "lzma" and s["rootfs"].get("offset") == fx["eoff"] and s.get("errors") == [], s)
    check("host.ours.files", s.get("files") == {f: rel(t0, f) for f in FILES}, s.get("files"))
    check("host.ours.packages", s.get("package_db") == "/lib/apk/db/installed" and
          s.get("packages") == apk_packages(os.path.join(t0, "lib/apk/db/installed")) and len(s.get("packages") or []) > 50,
          len(s.get("packages") or []))
    schema_ok("schema.ours", d)
    crc_compare(a, fx["ours"], t0, "ours", work)


def g_host_unsupported(a, fx):
    # compressors we do not decode: named, never guessed
    d, _ = host_doc(a, fx["er_lz4"])
    s = section(d)
    check("host.er_lz4.unsupported", "erofs_comp_unsupported" in s.get("errors", []) and s["rootfs"]["compression"] == "lz4", s)
    d, _ = host_doc(a, fx["sq_gzip"])
    s = section(d)
    check("host.sq_gzip.unsupported", s.get("errors") == ["sqfs_comp_unsupported"] and s["rootfs"]["compression"] == "gzip" and
          s.get("files") == {f: None for f in FILES}, s)
    d, _ = host_doc(a, fx["sq_bcj"])
    s = section(d)
    check("host.sq_bcj.unsupported", "sqfs_xz_bcj_unsupported" in s.get("errors", []), s.get("errors"))


def mutate_img(src, dst, edits):
    b = bytearray(open(src, "rb").read())
    for off, val in edits:
        b[off:off + len(val)] = val
    open(dst, "wb").write(bytes(b))
    return dst


def g_robust(a, fx, work):
    g_robust_main(a, fx, work)
    check_fuzz([fuzz_one(a, it) for it in fuzz_items(a, fx)])


def g_robust_main(a, fx, work):
    """every robust check but the fuzz"""
    ob, kb = fx["_ob"], fx["_kb"]
    kend2 = len(kb)
    sq = kend2                                         # stock2: the squashfs right after the kernel
    eo = fx["eoff"]
    img2, img0 = fx["stock2"], fx["ours"]

    def doc_of(img, *extra):
        d, p = host_doc(a, img, *extra)
        return d, section(d), p

    # truncated slots (the device ends early): a document, errors named, no crash
    bad = []
    for img, cuts in ((img2, [1, 63, 64, 70, kend2 // 2, sq + 50, sq + 96, sq + 1500000, sq + 3134000]),
                      (img0, [100, eo + 500, eo + 1100, eo + 200000, eo + 4000000])):
        for c in cuts:
            d, s, p = doc_of(img, "--size", str(c))
            if d is None or p.returncode != 0 or not s.get("errors"):
                bad.append((os.path.basename(img), c, p.returncode, s.get("errors"), p.stderr[-200:]))
    check("robust.truncated", not bad, bad)
    z = os.path.join(work, "r_erased.img")
    open(z, "wb").write(b"\xff" * 0x100000)
    d, s, _ = doc_of(z)
    check("robust.erased", s.get("errors") == ["slot_erased"] and s.get("uimage") is None and s["rootfs"]["type"] is None, s)
    open(z, "wb").write(b"\0" * 0x100000)
    d, s, _ = doc_of(z)
    check("robust.bad_magic", s.get("errors") == ["uimage_none"] and s.get("uimage") is None, s)
    schema_ok("schema.bad_magic", d)
    d, s, _ = doc_of(mutate_img(img2, os.path.join(work, "r_hcrc.img"), [(40, b"X")]))
    check("robust.bad_hcrc", s.get("errors") == ["uimage_bad_hcrc"] and s.get("uimage") is None, s)
    d, s, _ = doc_of(mutate_img(img2, os.path.join(work, "r_dcrc.img"), [(1000, bytes([kb[1000] ^ 0x55]))]))
    check("robust.bad_dcrc", s.get("errors") == ["uimage_bad_dcrc"] and (s.get("uimage") or {}).get("data_crc_ok") is False and
          s.get("files", {}).get("/etc/openwrt_version") == "7.5.3\n", s)
    schema_ok("schema.bad_dcrc", d)
    h = bytearray(kb[:64])
    struct.pack_into(">I", h, 12, 0xFFFFFF00)
    d, s, _ = doc_of(mutate_img(img2, os.path.join(work, "r_ksize.img"), [(0, fix_hcrc(bytes(h)))]))
    check("robust.absurd_kernel_size", s.get("errors") == ["uimage_beyond_slot"] and s["uimage"]["data_crc_ok"] is None, s)
    schema_ok("schema.absurd_kernel_size", d)
    d, s, _ = doc_of(mutate_img(img2, os.path.join(work, "r_nofs.img"), [(sq, b"\xff" * 4096)]))
    check("robust.rootfs_none", s.get("errors") == ["rootfs_none"] and s["rootfs"]["type"] is None, s)
    # squashfs superblock: absurd block size, bytes_used, version, compressor, table pointers, root inode
    sqcases = [("sq_block_log", [(sq + 22, struct.pack("<H", 30))], "sqfs_bad_super"),
               ("sq_bytes", [(sq + 40, struct.pack("<Q", 1 << 40))], "sqfs_bad_super"),
               ("sq_version", [(sq + 28, struct.pack("<H", 3))], "sqfs_version_unsupported"),
               ("sq_comp", [(sq + 20, struct.pack("<H", 1))], "sqfs_comp_unsupported"),
               ("sq_itable", [(sq + 64, struct.pack("<Q", 1 << 50))], "sqfs_bad_super"),
               ("sq_root", [(sq + 32, struct.pack("<Q", 0x7FFFFFFF0000))], "sqfs_inode_bad")]
    bad = []
    for tag, edits, code in sqcases:
        d, s, p = doc_of(mutate_img(img2, os.path.join(work, "r_%s.img" % tag), edits))
        if code not in s.get("errors", []) or p.returncode != 0:
            bad.append((tag, s.get("errors"), p.stderr[-200:]))
        elif not schema_ok("schema.%s" % tag, d):
            bad.append((tag, "schema"))
    check("robust.squashfs_super", not bad, bad)
    # EROFS superblock / configs / root: absurd block size, block count, unknown feature, dictionaries, root nid
    sb = eo + 1024
    cfg = eo + ((1024 + 128 + ob[sb + 13] * 16 + 3) & ~3)          # 4-aligned relative to the file system
    ercases = [("er_bbits", [(sb + 12, b"\x14")], "erofs_bad_super"),
               ("er_blocks", [(sb + 36, struct.pack("<I", 0xFFFFFFF0))], "erofs_bad_super"),
               ("er_feature", [(sb + 80, struct.pack("<I", 0x80 | struct.unpack("<I", ob[sb + 80:sb + 84])[0]))],
                "erofs_feature_unsupported"),
               ("er_dict16m", [(cfg + 2, struct.pack("<I", 16 << 20))], "erofs_bad_super"),
               ("er_dict2m", [(cfg + 2, struct.pack("<I", 2 << 20))], "erofs_dict_too_big"),
               ("er_root", [(sb + 14, struct.pack("<H", 0xFFFF))], None)]
    bad = []
    for tag, edits, code in ercases:
        d, s, p = doc_of(mutate_img(img0, os.path.join(work, "r_%s.img" % tag), edits))
        errs = s.get("errors", [])
        if p.returncode != 0 or (code and code not in errs) or (not code and (not errs or any(s["files"].values()))):
            bad.append((tag, errs, p.stderr[-200:]))
    check("robust.erofs_super", not bad, bad)
    # the deadline: the clock passes it after 3 reads -> "timeout", a document with what was read
    d, s, p = doc_of(img2, "--deadline-reads", "3")
    check("robust.timeout", p.returncode == 0 and "timeout" in s.get("errors", []) and s.get("files") == {f: None for f in FILES},
          s)
    schema_ok("schema.timeout", d)


def fuzz_items(a, fx):
    """fuzz: bytes flipped in the metadata (squashfs: the tables at the end; EROFS: the first 256 KiB = superblock, inodes,
    indexes, and the whole rootfs), every 4th run truncated too -> the five (img, seed, lo, hi) runs, in order"""
    sq, eo = len(fx["_kb"]), fx["eoff"]
    img2, img0 = fx["stock2"], fx["ours"]
    raw2 = open(img2, "rb").read(sq + 96)
    sqtab = sq + struct.unpack("<Q", raw2[sq + 64:sq + 72])[0]            # the inode table: every table after it
    sq_end = sq + struct.unpack("<Q", raw2[sq + 40:sq + 48])[0]
    return [(img2, 11, sqtab, sq_end), (img2, 12, sq, sq_end), (img0, 13, eo, eo + 262144),
            (img0, 14, eo, eo + (5 << 20)), (fx["er_synth"], 15, 64 + 6000, 64 + 6000 + 262144)]


def fuzz_one(a, item):
    """one fuzz run -> None, or its row of robust.fuzz's detail"""
    img, seed, lo, hi = item
    p = run([a.host, img, "--fuzz", str(seed), str(max(1, a.fuzz // 5)), str(lo), str(hi)], text=True, timeout=1800)
    if p.returncode != 0 or not p.stdout.startswith("fuzz:"):
        return (os.path.basename(img), seed, p.returncode, p.stdout[-200:], p.stderr[-400:])
    return None


def check_fuzz(rows):
    bad = [r for r in rows if r is not None]
    check("robust.fuzz", not bad, bad)


def mips_doc(a, img, *extra, strace=False):
    env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
    cmd = [shutil.which(a.qemu)] + (["-strace"] if strace else []) + [a.mips] + list(extra) + [img]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=900, env=env)
    try:
        return json.loads(p.stdout), p
    except ValueError:
        return None, p


def strip_cost(d):
    s = dict(section(d))
    for k in COST_KEYS:
        s.pop(k, None)
    return s


def g_mips(a, fx, work):
    bad = []
    for tag in ("stock2", "ours", "sq_xz", "er_synth", "er_allfrag", "er_tail", "sq_plain", "er_plain1k"):
        dm, pm = mips_doc(a, fx[tag], "--slot", "1")
        dh, _ = host_doc(a, fx[tag], "--slot", "1")
        if dm is None or pm.returncode != 0 or strip_cost(dm) != strip_cost(dh):
            bad.append((tag, pm.returncode, pm.stderr[-300:], {k: (v, strip_cost(dh).get(k)) for k, v in strip_cost(dm).items()
                                                               if strip_cost(dh).get(k) != v} if dm else None))
        elif not (dm["tool"] == "slot_inspect" and dm["version"].startswith("omci-utils-ng slot_inspect") and
                  section(dm)["dev"] == fx[tag] and section(dm)["cost_ms"] >= 0):
            bad.append((tag, "envelope"))
        elif not schema_ok("schema.mips.%s" % tag, dm):
            bad.append((tag, "schema"))
    check("mips.same_doc", not bad, bad)
    # read-only, by the system calls the program makes
    d, p = mips_doc(a, fx["ours"], strace=True)
    sys_lines = [l for l in p.stderr.splitlines() if re.match(r"^\d+ \w+\(", l)]
    dev_opens = [l for l in sys_lines if re.search(r" open(at)?\(.*%s" % re.escape(fx["ours"]), l)]
    writes = [l for l in sys_lines if re.search(r" (write|writev|pwrite64|pwritev)\((\d+)", l) and
              not re.search(r" (write|writev)\(1,", l)]
    forbidden = [l for l in sys_lines if re.search(r" (ioctl|unlink|unlinkat|rename|renameat2?|mkdir|mkdirat|ftruncate64|"
                                                   r"truncate64|fsync|sync|mount|umount2?|chmod|fchmod)\(", l)]
    shared = [l for l in sys_lines if " mmap" in l and "MAP_SHARED" in l]
    opens_rw = [l for l in sys_lines if re.search(r" open(at)?\(", l) and re.search(r"O_(WRONLY|RDWR|CREAT|TRUNC|APPEND)", l)]
    check("mips.readonly", d is not None and len(dev_opens) == 1 and "O_RDONLY" in dev_opens[0] and not writes and
          not forbidden and not shared and not opens_rw and len(sys_lines) > 20,
          {"opens": dev_opens, "writes": writes[:3], "forbidden": forbidden[:3], "shared": shared, "rw": opens_rw})
    env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
    rcs = []
    for args in ([], ["--slot"], ["--slot", "2", fx["ours"]], ["--bogus", fx["ours"]], [fx["ours"], fx["ours"]],
                 ["--timeout-ms", "0", fx["ours"]]):
        p = subprocess.run([shutil.which(a.qemu), a.mips] + args, capture_output=True, text=True, timeout=60, env=env)
        rcs.append((args[:1], p.returncode, p.stdout == ""))
    check("mips.usage", all(rc == 2 and empty for _, rc, empty in rcs), rcs)
    d, p = mips_doc(a, os.path.join(work, "no-such-device"))
    check("mips.open_failed", p.returncode == 0 and section(d).get("errors") == ["open_failed"] and section(d)["uimage"] is None, d)
    schema_ok("schema.open_failed", d)
    d, p = mips_doc(a, fx["stock2"], "--timeout-ms", "1")
    check("mips.timeout", p.returncode == 0 and "timeout" in section(d).get("errors", []), section(d).get("errors"))
    p = subprocess.run([shutil.which(a.qemu), a.omng, "slot_inspect", "--slot", "0", fx["ours"]], capture_output=True,
                       text=True, timeout=300, env=env)
    try:
        do = json.loads(p.stdout)
    except ValueError:
        do = None
    dh, _ = host_doc(a, fx["ours"], "--slot", "0")
    check("mips.omng_dispatch", p.returncode == 0 and do is not None and strip_cost(do) == strip_cost(dh), p.stderr[-300:])


def json_only(a):
    """the synthetic slot's document + canaries for test-status-json"""
    work = a.work
    os.makedirs(work, exist_ok=True)
    ts = os.path.join(work, "tree")
    synth_tree(ts)
    mksq = tool(a, "mksquashfs", "mksquashfs4")
    img = os.path.join(work, "synth.sqfs")
    p = run([mksq, ts, img, "-noappend", "-all-root", "-quiet", "-no-progress", "-comp", "xz"])
    if p.returncode != 0:
        broken("mksquashfs: %s" % p.stderr[-300:])
    slot = os.path.join(work, "synth.img")
    open(slot, "wb").write(synth_slot(open(img, "rb").read()))
    d, pm = mips_doc(a, slot, "--slot", "1")
    if d is None or pm.returncode != 0:
        broken("the applet printed no document: rc %s %s" % (pm.returncode, pm.stderr[-300:]))
    out = os.path.join(a.status_json, "slot_inspect")
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, "slot_inspect.json"), "w").write(pm.stdout)
    open(os.path.join(out, "slot_inspect.canaries"), "w").write("".join(c + "\n" for c in CANARIES))
    ok = schema_ok("schema.status_json", d, CANARIES) and section(d).get("packages") == SYNTH_EXPECT["packages"]
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host")
    ap.add_argument("--mips")
    ap.add_argument("--omng")
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--stock2")
    ap.add_argument("--ours")
    ap.add_argument("--hostbin", default="")
    ap.add_argument("--work", required=True)
    ap.add_argument("--vendor")
    ap.add_argument("--only", default="", help="comma list of groups: vendor,host,robust,mips")
    ap.add_argument("--tags", default="", help="(host group) comma list of fixtures: stock2,ours,sq_xz,...,unsupported")
    ap.add_argument("--fuzz", type=int, default=1200, help="fuzzed runs in total (split over the rootfs types)")
    ap.add_argument("--json-only", action="store_true")
    ap.add_argument("--status-json")
    ap.add_argument("--reuse-fixtures", action="store_true", help="(mutants) the fixtures of an earlier run in --work")
    a = ap.parse_args()
    if a.json_only:
        if not (a.mips and a.status_json):
            ap.error("--json-only needs --mips and --status-json")
        return json_only(a)
    only = set(x for x in a.only.split(",") if x) or {"vendor", "host", "robust", "mips"}
    need = [("--host", a.host)] + ([("--mips", a.mips), ("--omng", a.omng)] if "mips" in only else [])
    for flag, v in need:
        if not v or not os.path.exists(v):
            broken("%s %s missing" % (flag, v))
    if "mips" in only and not shutil.which(a.qemu):
        broken("no %s" % a.qemu)
    os.makedirs(a.work, exist_ok=True)
    stamp = os.path.join(a.work, "fixtures.json")
    if a.reuse_fixtures and os.path.isfile(stamp):
        fx = json.load(open(stamp))
        fx["_kb"] = open(os.path.join(a.stock2, "kernel.uImage"), "rb").read()
        fx["_ob"] = open(a.ours, "rb").read()
    else:
        fx = build_fixtures(a, a.work)
        json.dump({k: v for k, v in fx.items() if not k.startswith("_")}, open(stamp, "w"))
    # the check units, in the order the groups print; each runs in parallel (tools/test_slots.py) with its output buffered;
    # a "fuzz" unit only computes, robust.fuzz is checked here once the last one is replayed (it ends the robust group)
    units = []
    if "vendor" in only and a.vendor:
        units.append(("checks", lambda: g_vendor(a)))
    if "host" in only:
        units += [("checks", (lambda t: lambda: g_host_tag(a, fx, a.work, t))(t)) for t in HOST_TAGS if want(a, t)]
    if "robust" in only:
        units.append(("checks", lambda: g_robust_main(a, fx, a.work)))
        units += [("fuzz", (lambda it: lambda: fuzz_one(a, it))(it)) for it in fuzz_items(a, fx)]
    if "mips" in only:
        units.append(("checks", lambda: g_mips(a, fx, a.work)))
    res = test_slots.pmap(lambda u: buffered(u[1]), units, rss_mb=600, label="si_test")
    fuzz_rows = []
    for i, ((kind, _), (lines, passes, fails, code, r)) in enumerate(zip(units, res)):
        for line in lines:
            print(line)
        PASSES.extend(passes)
        FAILS.extend(fails)
        if code is not None:
            sys.stdout.flush()
            sys.exit(code)
        if kind == "fuzz":
            fuzz_rows.append(r)
            if i + 1 == len(units) or units[i + 1][0] != "fuzz":
                check_fuzz(fuzz_rows)
    if not PASSES and not FAILS:
        broken("no check ran")
    print("slot_inspect_test: %d passed, %d failed%s" % (len(PASSES), len(FAILS), (": " + " ".join(FAILS)) if FAILS else ""))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
