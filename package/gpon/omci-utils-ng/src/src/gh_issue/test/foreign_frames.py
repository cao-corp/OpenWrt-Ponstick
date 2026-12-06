# SPDX-License-Identifier: GPL-2.0-only
"""foreign_frames.py -- W1446 part RP: a FOREIGN session (the original ONT's OMCI frames) planted with identity values, for
gh_issue_test.py's foreign / model_data checks. Synthetic canaries, never a unit's value:
  a serial ZQPL13579BDF / ZQPL2468ACE0 in ONU-G 256 (a Get answer, an upload record), a LOID PLANTLOID777 and its password
  PLANTPW1 in 65530, FiberHome's free text PLANTFIBERHOMETEXT0123456 in 65349, the IP host 134's MAC 02:5e:11:22:33:44 and the
  addresses 192.168.10.99 / .100 (a Get answer, two upload records, an OLT Set), a GEM port's Create (service structure).
foreign_scrubbed.txt (beside this file) is what the PATCHED logger (`pon_watch --scrub-omci`, W1446_parts/RP_inner.patch) printed for the
format-3 log gh_issue wrote of exactly these frames, read by the real `omci_trace --mask --file … --hex` (W1446_parts/RP.md §3).
CANARIES: every planted value in each spelling a text could carry it in."""


def msg(tci, mt, cls, inst, content):
    c = bytes(content) + bytes(32 - len(content))
    b = tci.to_bytes(2, "big") + bytes([mt, 0x0a]) + cls.to_bytes(2, "big") + inst.to_bytes(2, "big") + c
    return (b + bytes([0x00, 0x00, 0x00, 0x28]) + (bytes(4) if tci % 2 else b"")).hex()   # 48 B (odd TCI) or 44 B


def frames():
    return [msg(0x0001, 0x4f, 2, 0, b""), msg(0x0001, 0x2f, 2, 0, b"\x00"),
            msg(0x0002, 0x49, 256, 0, b"\x20\x00"),
            msg(0x0002, 0x29, 256, 0, b"\x00\x20\x00" + b"ZQPL" + bytes.fromhex("13579bdf")),
            msg(0x0003, 0x29, 65530, 0, b"\x00\xc0\x00" + b"PLANTLOID777" + bytes(4) + b"PLANTPW1"),
            msg(0x0004, 0x29, 134, 1, b"\x00\x40\x00" + bytes.fromhex("025e11223344")),
            msg(0x0005, 0x48, 65349, 1, b"\x80\x00" + b"PLANTFIBERHOMETEXT0123456"),
            msg(0x0005, 0x28, 65349, 1, b"\x00"),
            msg(0x0007, 0x2e, 2, 0, (134).to_bytes(2, "big") + (1).to_bytes(2, "big") + b"\x40\x00" + bytes.fromhex("025e11223344")),
            msg(0x0008, 0x2e, 2, 0, (134).to_bytes(2, "big") + (1).to_bytes(2, "big") + b"\x10\x00" + bytes.fromhex("c0a80a63")),
            msg(0x0009, 0x2e, 2, 0, (256).to_bytes(2, "big") + (0).to_bytes(2, "big") + b"\x20\x00" + b"ZQPL" + bytes.fromhex("2468ace0")),
            msg(0x000a, 0x48, 134, 1, b"\x10\x00" + bytes.fromhex("c0a80a64")),
            msg(0x0006, 0x44, 268, 0x0101, bytes.fromhex("0101800001000000000000"))]


CANARIES = ["ZQPL", "13579bdf", "2468ace0", "PLANTLOID777", "PLANTPW1", "PLANTFIBER", "025e11223344", "02:5e:11:22:33:44",
            "c0a80a63", "c0a80a64", "192.168.10.99", "192.168.10.100"]
