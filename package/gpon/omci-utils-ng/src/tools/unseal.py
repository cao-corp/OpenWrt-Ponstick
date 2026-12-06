#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""unseal.py — W1446 part RP (TASKS #871, interface I6): open a SEALED BLOCK the module made (`gh_issue seal`), on the host, with
the project's PRIVATE key (the owner's; never in a repository).

    unseal.py KEY.pem FILE [--out OUT]      the plaintext to OUT (default: standard output, binary)
    unseal.py --selftest                    a key pair of its own, a block sealed here the module's way, opened; a tampered byte
                                            refused; a block for another key refused

THE FORMAT (src/gh_issue/gh_seal.c's header is the other half — both must say the same):
  text   line 1 "MA5671A-SEALED-1", then base64 (lines of any length; blanks ignored)
  BLOB   0x01 · E (65: the ephemeral public key, an uncompressed P-256 point) · N (12: the GCM nonce) · C · T (16: the GCM tag)
  Z      ECDH(d, E): the shared x-coordinate (32 bytes) — d the project's private key
  K      HKDF-SHA256(salt = E || R, IKM = Z, info = "MA5671A-SEALED-1 AES-256-GCM key", 32 bytes) — R the project's public key,
         uncompressed (it binds the block to that key)
  P      AES-256-GCM-open(K, N, AAD = "MA5671A-SEALED-1" || E, C || T): the tag MUST verify, else nothing is written
  out    zlib-decompress(P)
Needs python `cryptography`. Exit: 0 opened · 1 refused (not a sealed block, another key, a tampered block — the tag) · 2 usage."""
import base64
import os
import sys
import zlib

MAGIC = b"MA5671A-SEALED-1"
INFO = b"MA5671A-SEALED-1 AES-256-GCM key"
VERSION, POINT, NONCE, TAG = 1, 65, 12, 16


def _crypto():
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    from cryptography.hazmat.primitives.kdf.hkdf import HKDF
    return hashes, serialization, ec, AESGCM, HKDF


class Refused(Exception):
    pass


def blob_of(text):
    lines = text.split(b"\n", 1)
    if lines[0].strip() != MAGIC or len(lines) < 2:
        raise Refused("not a sealed block: its first line is not %s" % MAGIC.decode())
    try:
        blob = base64.b64decode(b"".join(lines[1].split()), validate=True)
    except ValueError:
        raise Refused("not a sealed block: its body is not base64")
    if len(blob) < 1 + POINT + NONCE + TAG or blob[0] != VERSION:
        raise Refused("not a sealed block of version %d" % VERSION)
    return blob


def unseal(key_pem, text):
    hashes, serialization, ec, AESGCM, HKDF = _crypto()
    from cryptography.exceptions import InvalidTag
    priv = serialization.load_pem_private_key(key_pem, password=None)
    if not isinstance(priv, ec.EllipticCurvePrivateKey) or priv.curve.name != "secp256r1":
        raise Refused("the key is not a P-256 private key")
    blob = blob_of(text)
    e, n, ct = blob[1:1 + POINT], blob[1 + POINT:1 + POINT + NONCE], blob[1 + POINT + NONCE:]
    try:
        epub = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), e)
    except ValueError:
        raise Refused("the block's ephemeral key is not a point of P-256")
    z = priv.exchange(ec.ECDH(), epub)
    r = priv.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    k = HKDF(algorithm=hashes.SHA256(), length=32, salt=e + r, info=INFO).derive(z)
    try:
        p = AESGCM(k).decrypt(n, ct, MAGIC + e)            # the tag verified here (InvalidTag otherwise)
    except InvalidTag:
        raise Refused("the block does not open with this key: another key, or it was changed (the tag does not verify)")
    try:
        return zlib.decompress(p)
    except zlib.error:
        raise Refused("the block opened but its content is not zlib data")


def seal(pub_pem, data):
    """the module's sealing, in python (the selftest's own blocks; the module's are made by gh_seal.c)"""
    hashes, serialization, ec, AESGCM, HKDF = _crypto()
    rpub = serialization.load_pem_public_key(pub_pem)
    r = rpub.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    eph = ec.generate_private_key(ec.SECP256R1())
    e = eph.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    z = eph.exchange(ec.ECDH(), rpub)
    k = HKDF(algorithm=hashes.SHA256(), length=32, salt=e + r, info=INFO).derive(z)
    n = os.urandom(NONCE)
    blob = bytes([VERSION]) + e + n + AESGCM(k).encrypt(n, zlib.compress(data, 9), MAGIC + e)
    b = base64.b64encode(blob)
    return MAGIC + b"\n" + b"\n".join(b[i:i + 76] for i in range(0, len(b), 76)) + b"\n"


def selftest():
    hashes, serialization, ec, AESGCM, HKDF = _crypto()

    def pair():
        k = ec.generate_private_key(ec.SECP256R1())
        return (k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()),
                k.public_key().public_bytes(serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo))
    priv, pub = pair()
    other, _ = pair()
    data = os.urandom(3000) + b"PT Inovacao log line\n" * 200
    t = seal(pub, data)
    ok = [("round trip", unseal(priv, t) == data)]
    b = bytearray(blob_of(t))
    b[-20] ^= 1
    bad = MAGIC + b"\n" + base64.b64encode(bytes(b)) + b"\n"
    for name, key, text in (("tampered byte refused", priv, bad), ("another key refused", other, t)):
        try:
            unseal(key, text)
            ok.append((name, False))
        except Refused:
            ok.append((name, True))
    for name, v in ok:
        print(("ok   " if v else "FAIL ") + name)
    return 0 if all(v for _, v in ok) else 1


def main(argv):
    if argv[1:2] == ["--selftest"]:
        return selftest()
    if len(argv) not in (3, 5) or (len(argv) == 5 and argv[3] != "--out"):
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    key = open(argv[1], "rb").read()
    text = open(argv[2], "rb").read()
    try:
        out = unseal(key, text)
    except Refused as e:
        print("unseal: REFUSED: %s" % e, file=sys.stderr)
        return 1
    if len(argv) == 5:
        open(argv[4], "wb").write(out)
    else:
        sys.stdout.buffer.write(out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
