#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mp_mutate.py — every rule of `omng mgmt_probe` is load-bearing (TASKS #604, W779): each MUTANT below (one needle of
src/mgmt_probe replaced) must make its NAMED check FAIL; the unmutated copy must pass every check the mutants use first.

    mp_mutate.py --top <omci-utils-ng> --work <dir> --host-cc "<cc + flags + includes>" --pure "<lib/ PURE sources>"
                 --mips-cc "<cc + flags + includes + link flags>" --mips-lib <librt.a> --qemu Q [--omng <omng>]

Each mutant: a copy of src/mgmt_probe with ONE needle replaced (occurring exactly once, else BROKEN PROBE); from the copy the
host unit test, the MIPS sandbox program and the standalone MIPS program are rebuilt; the named check must then fail:
  unit  build/host mp_test (its "FAIL mp:<name>" lines)
  sbx   mp_sbx.py --only sbx against the mutant's sandbox build
  mips  mp_sbx.py --only mips against the mutant's real program
The runner is tools/mutlib.py (applet_main: control first, mutants in parallel, caught copies removed).
rc 0 every mutant caught · 1 a mutant survived · 2 BROKEN PROBE (the control failing included).
The read-only guard is a safety twin (write_sneaks_in → mips.readonly), as is the signal handler (no_sigterm → sbx.interrupted).
"""
import os, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import mutlib  # noqa: E402

# (name, file, needle, replacement, side unit|sbx|mips, the check that must FAIL)
MUTANTS = [
    ("o5_const", "mp.h", "#define MP_O5               5", "#define MP_O5               6", "unit", "mp:v.not_reaching"),
    ("rx_gt_zero", "mp_core.c", "if (mp_rx(r) > 0) return MP_V_VLAN_NOT_SERVED;",
     "if (mp_tx(r) > 0) return MP_V_VLAN_NOT_SERVED;", "unit", "mp:v.not_reaching"),
    ("tx_guard", "mp_core.c", "if (mp_tx(r) == 0) return MP_V_NO_TX;", "if (0) return MP_V_NO_TX;", "unit", "mp:v.no_tx"),
    ("window_select", "mp_core.c", "if (r->windowed && r->delta_ok) return r->c1.rx_packets - r->c0.rx_packets;",
     "if (0) return r->c1.rx_packets - r->c0.rx_packets;", "unit", "mp:ctr.window_delta"),
    ("parse_tx_col", "mp_core.c", "c->tx_packets = v[9];", "c->tx_packets = v[8];", "unit", "mp:parse.tx"),
    ("parse_exact_name", "mp_core.c", "if ((size_t)(ne - ns) == dn && !strncmp(ns, dev, dn)) {",
     "if (!strncmp(ns, dev, dn)) {", "unit", "mp:parse.exact"),
    ("admin_down_ignored", "mp_core.c", "if (r->link.have && !r->link.up) return MP_V_PORT_DOWN;",
     "if (0 && r->link.have && !r->link.up) return MP_V_PORT_DOWN;", "sbx", "sbx.port_down_admin"),
    ("carrier_down_ignored", "mp_core.c", "if (r->link.carrier_known && !r->link.carrier) return MP_V_PORT_DOWN;",
     "if (0 && r->link.carrier_known && !r->link.carrier) return MP_V_PORT_DOWN;", "sbx", "sbx.port_down_carrier"),
    ("not_o5_ignored", "mp_core.c", "if (r->state >= 0 && r->state != MP_O5) return MP_V_NOT_O5;",
     "if (0) return MP_V_NOT_O5;", "sbx", "sbx.not_o5"),
    ("torn_rx_check", "mgmt_probe.c", "c1.rx_packets >= run.c0.rx_packets && ", "", "sbx", "sbx.window_torn.err"),
    ("no_sigterm_handler", "mgmt_probe.c", "\tsigaction(SIGTERM, &(struct sigaction){ .sa_handler = on_signal }, NULL);\n", "", "sbx",
     "sbx.interrupted"),
    ("write_sneaks_in", "mgmt_probe.c", "\treturn io_read_file(\"/proc/net/dev\", netdev_buf, sizeof netdev_buf);",
     "\t{ extern int open(const char *, int, ...); int fd = open(\"/proc/net/dev\", 2 /* O_RDWR */ | 02000000 /* O_CLOEXEC */);"
     " if (fd >= 0) close(fd); }\n"
     "\treturn io_read_file(\"/proc/net/dev\", netdev_buf, sizeof netdev_buf);", "mips", "mips.readonly"),
    ("window_min", "mgmt_probe.c", "run.window_ms < MP_WINDOW_MIN_MS ||", "", "mips", "mips.usage_window_999"),
]


if __name__ == "__main__":
    sys.exit(mutlib.main("mp_mutate", lambda: mutlib.applet_main("mp_mutate", "mgmt_probe", "mp", "mgmt_probe", MUTANTS)))
