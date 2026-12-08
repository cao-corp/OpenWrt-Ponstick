#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""uboot_vec.py — test/uboot_vectors.json (TASKS #497, shared with luci-app-gpon's gpon_uboot.js) -> the line format
test/uboot_test.c reads (no JSON parser in C), plus synthetic slot images for the slot-checker cases.

usage: uboot_vec.py <uboot_vectors.json> <out.txt>     (images go to <out.txt>.d/)
Line format (one record per line, values escaped: \\\\ = backslash, \\n = newline):
  case NAME · env N=V · fact slot S present ok size kernel kind(o|s|e|b|-) · fact identical 1|0|- · [fact board ID] ·
  fact console 1|0|- · dflash [TOK…] · dmisc [TOK…] · daddip S 0|1 · dset N=V · ddel N · xparse flash|misc 1|0 [TOK…] ·
  xparse addip A0 A1 · xdiff N=V · xdiffdel N · xfind LEVEL CODE[:ARG] · xexpand S TEXT · end
  batch NAME · btext ESCAPED · bok 1|0 · bitem N=V | N · end
  allow NAME 0|1|2|3 · base ENVNAME HASH (followed by that env's env lines and "endbase")
  sf NAME · (env and fact lines as in a case) · smode fast|fast-only|stock|defaults · cok 1|0 · cwhy TEXT · cdiff N=V ·
  cdiffdel N · end      (W735: the C-only "sf" section, config_onu uboot_sf's composer; mode defaults = W1453 BD's
  cu_defaults_compose, config_onu uboot_defaults: W735's fast batch + bootdelay 3 -> 1)
  hex V|- TEXT     (W1186: the "uboot_hex" section — cu_uboot_hex(TEXT) = V, decimal, or refused "-"; TEXT escaped, to the end)
  slotimg PATH SIZE ok kind kernel reason NAME
A token or value holding whitespace where the format cannot carry it is refused here (BROKEN VECTOR, rc 2).
"""
import json, os, struct, sys, zlib

sys.dont_write_bytecode = True


def esc(s):
    return s.replace("\\", "\\\\").replace("\n", "\\n")


def tok(t):
    if not t or any(c.isspace() for c in t):
        raise SystemExit("uboot_vec: BROKEN VECTOR: token %r" % t)
    return t


KIND = {"ours": "o", "stock": "s", "empty": "e", "bad": "b", None: "-"}


def env_of(doc, c):
    env = dict(doc["envs"][c["env"]])
    env.update(c.get("env_set", {}))
    for k in c.get("env_del", []):
        env.pop(k, None)
    return env


def facts_of(doc, c):
    f = json.loads(json.dumps(doc["facts"][c["facts"]]))
    for k, v in c.get("facts_set", {}).items():
        if k.startswith("slot"):
            f["slots"][int(k[4])] = v
        else:
            f[k] = v
    return f


# ------------------------------------------------------------------------------------------ synthetic slot images
def uimage(kernel_len, name, arch=5, typ=2, badcrc=False):
    h = bytearray(64)
    struct.pack_into(">IIIIIIIBBBB", h, 0, 0x27051956, 0, 0x5f000000, kernel_len, 0x80002000, 0x80002000, 0, 5, arch, typ, 3)
    h[32:32 + len(name)] = name.encode()
    struct.pack_into(">I", h, 4, zlib.crc32(bytes(h)) & 0xffffffff)
    if badcrc:
        h[40] ^= 1
    return bytes(h)


def image(size, kernel_len, name, rootfs="squashfs", used=0x20000, align=False, trunc=None, **kw):
    img = bytearray(b"\xff" * size)
    img[0:64] = uimage(kernel_len, name, **kw)
    img[64:64 + kernel_len] = b"\x11" * kernel_len
    if trunc == "kernel":
        img[64 + kernel_len - 4096:64 + kernel_len] = b"\xff" * 4096
    off = 64 + kernel_len
    if align:
        off = (off + 0xffff) & ~0xffff
    if rootfs == "squashfs":
        sb = bytearray(b"\x22" * used)
        sb[0:4] = b"hsqs"
        struct.pack_into("<I", sb, 40, used)
        img[off:off + used] = sb
    elif rootfs == "erofs":
        sb = bytearray(b"\x33" * used)
        struct.pack_into("<I", sb, 1024, 0xE0F5E1E2)
        sb[1024 + 12] = 12
        struct.pack_into("<I", sb, 1024 + 36, used >> 12)
        img[off:off + used] = sb
    if trunc == "rootfs":
        img[off + used - 4096:off + used] = b"\xff" * 4096
    return bytes(img[:size])


def kernel_too_big(S):
    """a header that claims a kernel as large as the whole partition"""
    return uimage(S, "SFP_7.5.3") + b"\x11" * (S - 64)


def rootfs_too_big(S):
    """squashfs bytes_used running past the partition end"""
    img = bytearray(image(S, 0x30000, "SFP_7.5.3"))
    struct.pack_into("<I", img, 64 + 0x30000 + 40, 0xe0000)
    return bytes(img)


def slot_images(d):
    """[(file, ok, kind, kernel, reason, name, size)] — the checker's cases (luci.gpon check_image's rules, in its order)"""
    os.makedirs(d, exist_ok=True)
    S = 0x100000
    O, ST = "MIPS OpenWrt Linux-6.12.94", "SFP_7.5.3"
    rows = [
        ("ours_squashfs", image(S, 0x40000, O), 1, "o", 0x40040, "", O),
        ("ours_erofs_aligned", image(S, 0x40010, O, rootfs="erofs", align=True), 1, "o", 0x40050, "", O),
        ("stock", image(S, 0x30000, ST), 1, "s", 0x30040, "", ST),
        # stock2's real uImage name (the spare's image1, 2026-09-29): an OpenWrt name of the 3.10 lineage is stock, not ours
        ("stock2_openwrt_name", image(S, 0x30000, "MIPS OpenWrt Linux-3.10.108"), 1, "s", 0x30040, "", "MIPS OpenWrt Linux-3.10.108"),
        ("ours_next_kernel", image(S, 0x40000, "MIPS OpenWrt Linux-6.18.1"), 1, "o", 0x40040, "", "MIPS OpenWrt Linux-6.18.1"),
        ("ours_peterpon_name", image(S, 0x40000, "Peter-Pon r606 OpenWrt 6.12.94"), 1, "o", 0x40040, "", "Peter-Pon r606 OpenWrt 6.12.94"),
        ("erased", b"\xff" * S, 0, "e", 0, "empty", ""),
        ("garbage", b"\x00" * S, 0, "b", 0, "no_uimage", ""),
        ("header_crc", image(S, 0x30000, ST, badcrc=True), 0, "b", 0, "header_crc", ""),
        ("arm_kernel", image(S, 0x30000, ST, arch=2), 0, "b", 0, "not_mips_kernel", ST),
        ("kernel_too_big", kernel_too_big(S), 0, "b", 0, "kernel_too_big", ST),
        ("kernel_truncated", image(S, 0x30000, ST, trunc="kernel"), 0, "b", 0, "kernel_truncated", ST),
        ("no_rootfs", image(S, 0x30000, ST, rootfs=None), 0, "b", 0, "no_rootfs", ST),
        ("rootfs_too_big", rootfs_too_big(S), 0, "b", 0, "rootfs_too_big", ST),
        ("rootfs_truncated", image(S, 0x30000, ST, trunc="rootfs"), 0, "b", 0, "rootfs_truncated", ST),
    ]
    out = []
    for name, data, ok, kind, kernel, reason, nm in rows:
        p = os.path.join(d, name + ".bin")
        open(p, "wb").write(data)
        out.append((p, ok, kind, kernel, reason, nm, S))
    return out


def main():
    doc = json.load(open(sys.argv[1], encoding="utf-8"))
    out = sys.argv[2]
    L = ["knowngood %d" % doc["known_good_len"]]
    for c in doc["cases"]:
        env, f, d, x = env_of(doc, c), facts_of(doc, c), c["draft"], c["expect"]
        L.append("case " + c["name"])
        L += ["env %s=%s" % (k, esc(v)) for k, v in env.items()]
        for s, sl in enumerate(f["slots"]):
            L.append("fact slot %d %d %d %d %d %s" % (s, sl["present"], sl["ok"], sl["size"], sl["kernel"], KIND[sl.get("kind")]))
        L.append("fact identical %s" % {True: "1", False: "0", None: "-"}[f.get("identical")])
        # W1435 UH: the board (omng_board_by_id; absent = the default row) and the console fact the page's validator reads —
        # the C test checks the fact IS the board's rule on the case's asc0
        if "console" not in f:
            raise SystemExit("uboot_vec: BROKEN VECTOR: case %s: its facts have no console" % c["name"])
        if c.get("board"):
            L.append("fact board " + tok(c["board"]))
        L.append("fact console %s" % {True: "1", False: "0", None: "-"}[f["console"]])
        if "flashargs" in d:
            L.append(" ".join(["dflash"] + [tok(t) for t in d["flashargs"]]))
        if "addmisc" in d:
            L.append(" ".join(["dmisc"] + [tok(t) for t in d["addmisc"]]))
        for s in (0, 1):
            if "addip%d" % s in d:
                L.append("daddip %d %d" % (s, 1 if d["addip%d" % s] else 0))
        L += ["dset %s=%s" % (k, esc(v)) for k, v in d.get("set", {}).items()]
        L += ["ddel %s" % k for k in d.get("delete", [])]
        p = x.get("parse")
        if p:
            for k in ("flash", "misc"):
                L.append(" ".join(["xparse", k, "1" if p[k]["ok"] else "0"] + [tok(t) for t in p[k]["tokens"]]))
            L.append("xparse addip %d %d" % tuple(p["addip"]))
        for k, v in x["diff"].items():
            L.append("xdiffdel %s" % k if v is None else "xdiff %s=%s" % (k, esc(v)))
        L += ["xfind " + fnd for fnd in x["findings"]]
        for s, t in x.get("expand", {}).items():
            L.append("xexpand %s %s" % (s, esc(t)))
        L.append("end")
    for b in doc["batches"]:
        L += ["batch " + b["name"], "btext " + esc(b["text"]), "bok %d" % (1 if b["ok"] else 0)]
        L += ["bitem " + esc(i) for i in b.get("items", [])]
        L.append("end")
    for n, v in doc["allowed"].items():
        L.append("allow %s %d" % (n if n else "-", v))
    for b in doc["base"]:
        L.append("base %s %s" % (b["env"], b["hash"]))
        L += ["env %s=%s" % (k, esc(v)) for k, v in doc["envs"][b["env"]].items()]
        L.append("endbase")
    ck = doc.get("sf")
    if not ck or not ck.get("cases"):
        raise SystemExit("uboot_vec: BROKEN VECTOR: no sf section (W735)")
    for c in ck["cases"]:
        env, f = env_of(doc, c), facts_of(doc, c)
        L.append("sf " + c["name"])
        L += ["env %s=%s" % (k, esc(v)) for k, v in env.items()]
        for s, sl in enumerate(f["slots"]):
            L.append("fact slot %d %d %d %d %d %s" % (s, sl["present"], sl["ok"], sl["size"], sl["kernel"], KIND[sl.get("kind")]))
        L.append("fact identical %s" % {True: "1", False: "0", None: "-"}[f.get("identical")])
        L.append("smode " + c["mode"])
        L.append("cok %d" % (1 if c["ok"] else 0))
        if not c["ok"]:
            L.append("cwhy " + esc(c["why"]))
        for k, v in c.get("diff", {}).items():
            L.append("cdiffdel %s" % k if v is None else "cdiff %s=%s" % (k, esc(v)))
        L.append("end")
    hx = doc.get("uboot_hex")
    if not hx:
        raise SystemExit("uboot_vec: BROKEN VECTOR: no uboot_hex section (W1186)")
    for v in hx:
        if not isinstance(v.get("s"), str) or not (v.get("v") is None or isinstance(v["v"], int)) or not v.get("why"):
            raise SystemExit("uboot_vec: BROKEN VECTOR: uboot_hex row %r (s string, v int or null, why)" % (v,))
        L.append("hex %s %s" % ("-" if v["v"] is None else "%d" % v["v"], esc(v["s"])))
    for p, ok, kind, kernel, reason, name, size in slot_images(out + ".d"):
        L.append("slotimg %s %d %d %s %d %s %s" % (p, size, ok, kind, kernel, reason or "-", esc(name) if name else "-"))
    open(out, "w").write("\n".join(L) + "\n")
    print("uboot_vec: %d cases, %d batches, %d sf cases, %d hex -> %s" % (len(doc["cases"]), len(doc["batches"]), len(ck["cases"]),
                                                                       len(hx), out))


if __name__ == "__main__":
    main()
