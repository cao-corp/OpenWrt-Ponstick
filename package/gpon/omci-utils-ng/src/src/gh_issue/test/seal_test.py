#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""seal_test.py -- W1446 part RP (TASKS #871, interface I6): THE SEALED BLOCK round trip — the image's dynamic gh_issue under qemu
(its own libmbedcrypto + libz) seals, omci-utils-ng/tools/unseal.py (python `cryptography`) opens.

    seal_test.py --prog build/mips/gh_issue --rootfs ROOT_LANTIQ --work DIR [-k NAME]
    seal_test.py --mutants --rootfs ROOT_LANTIQ --work DIR --prog build/mips/gh_issue

THE KEYS: a P-256 pair made here, in --work (never the project's private key: the brief forbids reading it); the block sealed to
it with `gh_issue seal --key`, which takes the same path as the project's compiled-in key (one PEM reader, one sealer).
CHECKS: round_trip (1 B, 200 kB of random bytes, a 1 MB text: byte for byte), tag_tampered and body_tampered (a flipped byte of
the GCM tag, of the ciphertext: refused, nothing written), other_key (a block for the project's key does not open with ours, and
ours not with a third), cap_in (an input over 2 MiB refused before any work), cap_out (an incompressible input whose block would
pass the gist file bound refused, the bound named), project_key (no --key: sealed to the compiled-in key — its point is the brief's
PEM's, read here with `cryptography`), format (the first line, base64 lines of 76).
MUTANTS (python, unseal.py copied): the tag check skipped (AES-CTR without GCM's tag) must make tag_tampered fail.
Exit: 0 all pass · 1 a check failed / a mutant survived · 2 BROKEN PROBE (no qemu, no openssl, no cryptography, no rootfs)."""
import argparse
import base64
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
UNSEAL = os.path.realpath(os.path.join(HERE, "..", "..", "..", "tools", "unseal.py"))
PROJECT_PEM = (b"-----BEGIN PUBLIC KEY-----\n"
               b"MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEkbgS4HZ6lqXlek9VAO3FD9b3CqW7\n"
               b"0wBnqcSC7eqo+Zht3xB62VWSKoti/Q/nRKTog3E+5XksE9u1OwArFWRWew==\n"
               b"-----END PUBLIC KEY-----\n")
FAILS = []


def check(name, cond, detail=""):
    print(("ok   " if cond else "FAIL ") + name + ("" if cond else ": " + detail))
    if not cond:
        FAILS.append(name)
    return cond


def box(rootfs, work):
    r = os.path.join(work, "root")
    shutil.rmtree(r, ignore_errors=True)
    for sub in ("lib", "usr/lib"):
        os.makedirs(os.path.join(r, sub))
    for f in os.listdir(os.path.join(rootfs, "lib")):
        if f.endswith(".so") or ".so." in f:
            shutil.copy2(os.path.join(rootfs, "lib", f), os.path.join(r, "lib", f), follow_symlinks=False)
    for f in os.listdir(os.path.join(rootfs, "usr/lib")):
        if f.startswith(("libmbed", "libuclient", "libz.")):
            shutil.copy2(os.path.join(rootfs, "usr/lib", f), os.path.join(r, "usr/lib", f), follow_symlinks=False)
    return r


def run(root, prog, *argv):
    # the image's library directories by their HOST paths (qemu_target.py: a probe of /lib must not land on the host's)
    cmd = ["qemu-mips-static", "-cpu", "34Kf", "-L", root, "-E",
           "LD_LIBRARY_PATH=%s:%s" % (os.path.join(root, "usr/lib"), os.path.join(root, "lib")), prog] + list(argv)
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    return p.returncode, p.stdout, p.stderr


def unseal(key, f, out, script=UNSEAL):
    p = subprocess.run([sys.executable, "-I", script, key, f, "--out", out], capture_output=True, text=True, timeout=120)
    return p.returncode, p.stderr


def keypair(work, name):
    k, k8, pub = (os.path.join(work, name + s) for s in (".sec1.pem", ".pem", ".pub.pem"))
    subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", k], check=True, capture_output=True)
    subprocess.run(["openssl", "pkcs8", "-topk8", "-nocrypt", "-in", k, "-out", k8], check=True, capture_output=True)
    subprocess.run(["openssl", "ec", "-in", k, "-pubout", "-out", pub], check=True, capture_output=True)
    return k8, pub


def checks(args, only=None, script=UNSEAL):
    w = args.work
    root = box(args.rootfs, w)
    priv, pub = keypair(w, "own")
    third, _ = keypair(w, "third")

    def want(n):
        return not only or only == n

    def seal(data, key=pub, name="in"):
        src, out = os.path.join(w, name + ".bin"), os.path.join(w, name + ".sealed")
        open(src, "wb").write(data)
        if os.path.exists(out):
            os.unlink(out)
        rc, so, se = run(root, args.prog, "seal", "--in", src, "--out", out, *(["--key", key] if key else []))
        return rc, so, se, out

    if want("round_trip"):
        bad = []
        for name, data in (("one", b"\x00"), ("random", os.urandom(200000)), ("text", b"PT Inovacao log 12 34\n" * 47000)):
            rc, so, se, out = seal(data, name=name)
            back = os.path.join(w, name + ".back")
            urc, ue = unseal(priv, out, back, script) if rc == 0 else (None, "")
            if rc != 0 or urc != 0 or open(back, "rb").read() != data:
                bad.append("%s: seal rc %s %s, unseal rc %s %s" % (name, rc, (so + se)[-200:], urc, ue[-200:]))
        check("round_trip", not bad, "; ".join(bad))
    if want("format") or want("tag_tampered") or want("body_tampered") or want("other_key"):
        rc, so, se, out = seal(os.urandom(5000), name="t")
        text = open(out, "rb").read() if rc == 0 else b""
        lines = text.split(b"\n")
        if want("format"):
            check("format", rc == 0 and lines[0] == b"MA5671A-SEALED-1" and all(len(x) == 76 for x in lines[1:-2]) and
                  0 < len(lines[-2]) <= 76 and lines[-1] == b"" and '"code":"sealed"' in so, repr(text[:120]))
        blob = bytearray(base64.b64decode(b"".join(lines[1:])))
        for name, at in (("tag_tampered", len(blob) - 3), ("body_tampered", 1 + 65 + 12 + 5)):
            if want(name):
                b2 = bytearray(blob)
                b2[at] ^= 0x10
                f = os.path.join(w, name + ".sealed")
                open(f, "wb").write(b"MA5671A-SEALED-1\n" + base64.b64encode(bytes(b2)) + b"\n")
                back = os.path.join(w, name + ".back")
                if os.path.exists(back):
                    os.unlink(back)
                urc, ue = unseal(priv, f, back, script)
                check(name, urc == 1 and not os.path.exists(back) and "REFUSED" in ue, "rc %s %s" % (urc, ue[-200:]))
        if want("other_key"):
            back = os.path.join(w, "other.back")
            urc, ue = unseal(third, out, back, script)
            rc2, so2, se2, out2 = seal(b"for the project", key=None, name="proj")
            urc2, ue2 = unseal(priv, out2, back, script) if rc2 == 0 else (None, "")
            check("other_key", urc == 1 and rc2 == 0 and urc2 == 1, "third %s %s · project-key block %s %s" % (urc, ue[-120:], urc2, ue2[-120:]))
    if want("cap_in"):
        rc, so, se, out = seal(b"x" * (2 * 1024 * 1024 + 1), name="big")
        check("cap_in", rc == 6 and '"code":"too-large"' in so and not os.path.exists(out), so[-300:])
    if want("cap_out"):
        rc, so, se, out = seal(os.urandom(700000), name="noise")        # ~700 kB incompressible: ~950,000 characters sealed
        check("cap_out", rc == 6 and '"code":"too-large"' in so and "900000" in so and not os.path.exists(out), so[-300:])
        rc2, so2, se2, out2 = seal(os.urandom(600000), name="noise_ok")  # ~815,000 characters: under the bound
        check("cap_out_under", rc2 == 0 and os.path.getsize(out2) <= 900000, (so2 + se2)[-300:])
    if want("project_key"):
        from cryptography.hazmat.primitives import serialization
        point = serialization.load_pem_public_key(PROJECT_PEM).public_bytes(serialization.Encoding.X962,
                                                                             serialization.PublicFormat.UncompressedPoint)
        src = open(os.path.join(HERE, "..", "gh_seal.c")).read()
        # the compiled-in PEM is the brief's, byte for byte (line by line in the C source)
        pem_lines = PROJECT_PEM.decode().strip().split("\n")
        rc, so, se, out = seal(b"project", key=None, name="pk")
        check("project_key", all('"%s\\n"' % l in src for l in pem_lines) and len(point) == 65 and rc == 0 and
              "the project's key" in so, so[-200:])


MUTANTS = [
    # (name, needle in unseal.py, replacement, the check that must fail)
    ("tag_check_skipped", "        p = AESGCM(k).decrypt(n, ct, MAGIC + e)            # the tag verified here (InvalidTag otherwise)",
     "        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes\n"
     "        p = Cipher(algorithms.AES(k), modes.CTR(n + b'\\x00\\x00\\x00\\x02')).decryptor().update(ct[:-16])",
     "tag_tampered"),
]


def run_mutants(args):
    bad = 0
    src = open(UNSEAL).read()
    for name, needle, repl, chk in MUTANTS:
        if src.count(needle) != 1:
            print("BROKEN PROBE: mutant %s: its needle is in unseal.py %d times (want 1)" % (name, src.count(needle)))
            bad += 1
            continue
        d = os.path.join(args.work, "mut_" + name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        m = os.path.join(d, "unseal.py")
        open(m, "w").write(src.replace(needle, repl))
        global FAILS
        FAILS = []
        a2 = argparse.Namespace(**vars(args))
        a2.work = os.path.join(d, "w")
        os.makedirs(a2.work)
        checks(a2, chk, script=m)
        caught = chk in FAILS
        print(("caught " if caught else "MISSED ") + name + " (by " + chk + ")")
        bad += 0 if caught else 1
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--prog", required=True)
    ap.add_argument("--rootfs", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("-k", dest="only")
    ap.add_argument("--mutants", action="store_true")
    args = ap.parse_args()
    for tool in ("qemu-mips-static", "openssl"):
        if not shutil.which(tool):
            print("BROKEN PROBE: %s not found" % tool)
            return 2
    try:
        import cryptography  # noqa: F401
    except ImportError:
        print("BROKEN PROBE: python cryptography is not installed")
        return 2
    if not os.path.isfile(os.path.join(args.rootfs, "usr/lib/libmbedcrypto.so.16")):
        print("BROKEN PROBE: %s holds no libmbedcrypto.so.16 (an image rootfs is needed)" % args.rootfs)
        return 2
    os.makedirs(args.work, exist_ok=True)
    if args.mutants:
        return run_mutants(args)
    checks(args, args.only)
    print("%d failed: %s" % (len(FAILS), " ".join(FAILS)) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
