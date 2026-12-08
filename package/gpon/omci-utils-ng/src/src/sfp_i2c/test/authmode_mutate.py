#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""authmode_mutate.py — TASKS #681 (W1047 F1): do sbx_diff's auth-mode rows BITE?

The rule (sfp_daemon.c identity_follow, called by status_tick): the status document's identity — `auth_mode` (A2[232]) among it —
follows the EEPROM when ANOTHER process writes it (the sfp_i2c CLI: config_onu's credential set / clear), which raises no driver
event; a moved field rebuilds the document's tail in the same publish. sbx_diff's dm_auth_cli_clear / dm_auth_cli_set run the
CLI beside the daemon and require the CLI's byte in the document one publish later and at the stop. This script rebuilds
build/mips/sfp_i2c.sbx with ONE source mutation at a time (sbx_mut.py: the exact compile command `make -n` prints) and requires
each mutant to turn both rows UNEXPECTED; the unmutated build must pass the rows first (tools/mutlib.py).

  authmode_mutate.py --make-dir <omci-utils-ng> --mut-dir <scratch dir> --sandbox <port_scoping/omci_utils/sandbox_w472>
rc 0 every mutant CAUGHT · 1 a mutant SURVIVED · 2 BROKEN (as stopflush_mutate.py)
"""
import os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sbx_mut as sm  # noqa: E402

ROWS = "dm_auth_cli_clear|dm_auth_cli_set"
# status_tick's re-read (W1455 EE2 made its body a block: a moved field also restarts the snapshot's settle wait — the needles follow the code)
FOLLOW = "\tif (identity_follow()) {"
REBUILD = "\t\tD.tail_dirty = true;\n\t\tD.snap_at = D.now + SFP_SNAP_SETTLE_MS;"
# (name, file under src/sfp_i2c, old text (must occur exactly once), new text, rows that must go UNEXPECTED)
MUTANTS = [
    # the old refresh rule (r674): the identity copy re-read only at start, on SIGHUP and after a host write
    ("old_refresh_rule", "sfp_daemon.c", FOLLOW, "\tif (0 && identity_follow()) {", ROWS.split("|")),
    # re-read, but the tail not rebuilt: the document keeps the old value until the next event or the stop
    ("follow_no_rebuild", "sfp_daemon.c", REBUILD, "\t\tD.snap_at = D.now + SFP_SNAP_SETTLE_MS;", ROWS.split("|")),
]


def control_ok(r0):
    """the unmutated build passes every row"""
    names = [n for n in r0 if re.match("^(%s)$" % ROWS, n)]
    return len(names) == len(ROWS.split("|")) and all(r0[n] in ("IDENTICAL", "DOCUMENTED") for n in names)


if __name__ == "__main__":
    sys.exit(sm.unexpected_rows_main("authmode_mutate", MUTANTS, "^(%s)$" % ROWS, control_ok))
